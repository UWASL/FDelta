
// Ddelta: A Deduplication-Inspired Fast Delta Compression Approach
//
// Implementation follows: Wen Xia et al., "Ddelta: A deduplication-inspired
// fast delta compression approach", Performance Evaluation 79 (2014) 258-272.
//
// Section 3.5 encoding workflow (four steps):
//   Step 1 - Chunk-level prefix + suffix scan, both ends toward center (Section 3.3)
//   Step 2 - Gear-based chunking (Algorithm 2) + Spooky fingerprinting (Algorithm 1)
//   Step 3 - String-level greedy scan adjacent to identified duplicates (Section 3.3)
//   Step 4 - Encode as Copy/Insert instructions (Section 3.4)
//
// Performance optimisations applied:
//   • Thread-local Sindex with generation stamp  → no 256 KB memset per call
//   • Thread-local flat Chunk arrays             → zero heap allocation for chunking
//   • Thread-local output buffer                 → direct pointer writes, no vector ops
//   • 64-bit XOR comparison throughout           → 8× throughput on byte-scan loops


#include "ddelta.h"
#include <cstring>
#include <stdexcept>



static constexpr uint32_t GEAR_MASK    = 0xF8000000u;
static constexpr uint32_t GEAR_MATCH   = 0x00000000u;
static constexpr uint32_t MAX_STR_LEN  = 65536u;         // safety cap


static constexpr uint32_t SINDEX_BITS  = 13;
static constexpr uint32_t SINDEX_SIZE  = 1u << SINDEX_BITS;  // 8 192
static constexpr uint32_t SINDEX_MASK  = SINDEX_SIZE - 1u;

static constexpr uint32_t MAX_CHUNKS   = 8192u;

static constexpr uint32_t ENC_BUF_SIZE = 256u * 1024u;  // 256 KB

// Delta record types (Section 3.4)
static constexpr uint8_t OP_COPY   = 0;
static constexpr uint8_t OP_INSERT = 1;


struct Chunk   { uint32_t off, len; };

// Sindex slot: generation-stamped so we never need to clear the table.
struct SEntry  { uint32_t pos, stamp; };

static thread_local SEntry   g_sindex[SINDEX_SIZE];   //  64 KB
static thread_local Chunk    g_slink[MAX_CHUNKS];      //  64 KB
static thread_local Chunk    g_tlink[MAX_CHUNKS];      //  64 KB
static thread_local uint8_t  g_enc_out[ENC_BUF_SIZE]; // 256 KB
static thread_local uint32_t g_stamp = 0;             // current generation

// Bump generation. On overflow, reset to 1 and do a full clear (once per ~4 B calls).
static inline void sindex_new_gen() {
    if (__builtin_expect(++g_stamp == 0, 0)) {
        __builtin_memset(g_sindex, 0, sizeof(g_sindex));
        g_stamp = 1;
    }
}

static inline bool sindex_get(uint32_t idx, uint32_t& pos_out) {
    if (g_sindex[idx].stamp == g_stamp) { pos_out = g_sindex[idx].pos; return true; }
    return false;
}

static inline void sindex_set(uint32_t idx, uint32_t pos) {
    g_sindex[idx] = {pos, g_stamp};
}



static inline void write_u8(uint8_t*& p, uint8_t v)   { *p++ = v; }

static inline void write_u32(uint8_t*& p, uint32_t v) {
    __builtin_memcpy(p, &v, 4); p += 4;
}

static inline uint32_t read_u32(const uint8_t*& p) {
    uint32_t v; __builtin_memcpy(&v, p, 4); p += 4; return v;
}

static inline void write_bytes(uint8_t*& p, const uint8_t* src, uint32_t n) {
    __builtin_memcpy(p, src, n); p += n;
}


// Forward scan: how many bytes match starting at (a, b), up to max_len?
static inline uint32_t match_fwd(const uint8_t* a, const uint8_t* b, uint32_t max_len) {
    uint32_t n = 0;
    while (n + 8 <= max_len) {
        uint64_t va, vb;
        __builtin_memcpy(&va, a + n, 8);
        __builtin_memcpy(&vb, b + n, 8);
        uint64_t diff = va ^ vb;
        if (diff) return n + (uint32_t)(__builtin_ctzll(diff) >> 3);
        n += 8;
    }
    while (n < max_len && a[n] == b[n]) ++n;
    return n;
}

// Backward scan: how many bytes match going backward from (a-1, b-1), up to max_len?
// In little-endian, loading 8 bytes ending at ptr[-1] puts ptr[-1] in the MSB,
// so clzll finds the most-significant (last-in-memory-order) differing byte.
static inline uint32_t match_bwd(const uint8_t* a, const uint8_t* b, uint32_t max_len) {
    uint32_t n = 0;
    while (n + 8 <= max_len) {
        uint64_t va, vb;
        __builtin_memcpy(&va, a - n - 8, 8);
        __builtin_memcpy(&vb, b - n - 8, 8);
        uint64_t diff = va ^ vb;
        if (diff) return n + (uint32_t)(__builtin_clzll(diff) >> 3);
        n += 8;
    }
    while (n < max_len && a[-1 - (int)n] == b[-1 - (int)n]) ++n;
    return n;
}



static uint32_t scan_prefix(const uint8_t* src, uint32_t src_size,
                             const uint8_t* tgt, uint32_t tgt_size) {
    return match_fwd(src, tgt, std::min(src_size, tgt_size));
}

static uint32_t scan_suffix(const uint8_t* src, uint32_t src_size,
                             const uint8_t* tgt, uint32_t tgt_size,
                             uint32_t prefix_len) {
    uint32_t limit = std::min(src_size, tgt_size) - prefix_len;
    return match_bwd(src + src_size, tgt + tgt_size, limit);
}



static uint32_t GearChunking(const uint8_t* buf, uint32_t size,
                              Chunk* out, uint32_t max_out) {
    uint32_t fp = 0, last = 0, n = 0;
    for (uint32_t pos = 0; pos < size; ++pos) {
        fp = (fp << 1) + GEAR[buf[pos]];
        uint32_t cur_len = pos - last + 1;
        if (__builtin_expect((fp & GEAR_MASK) == GEAR_MATCH
                             || cur_len >= MAX_STR_LEN, 0)) {
            if (__builtin_expect(n < max_out, 1))
                out[n++] = {last, cur_len};
            last = pos + 1;
            fp   = 0;
        }
    }
    if (last < size && n < max_out)
        out[n++] = {last, size - last};
    return n;
}



static void initMatch(const Chunk* slink, uint32_t n,
                      const uint8_t* src, uint32_t base_off) {
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t abs_off = base_off + slink[i].off;
        uint64_t f   = SpookyHash::Hash64(src + abs_off, slink[i].len, 0);
        uint32_t idx = static_cast<uint32_t>(f & SINDEX_MASK);
        sindex_set(idx, abs_off);
    }
}



static int64_t findMatch(const uint8_t* src, uint32_t src_size,
                         const uint8_t* str,  uint32_t len) {
    uint64_t f   = SpookyHash::Hash64(str, len, 0);
    uint32_t idx = static_cast<uint32_t>(f & SINDEX_MASK);

    uint32_t pos;
    if (!sindex_get(idx, pos))   return -1;     // No matched fingerprint
    if ((uint64_t)pos + len > src_size) return -1;
    if (std::memcmp(src + pos, str, len) == 0)  return pos;  // Match
    return -1;                                               // Hash collision
}


static uint32_t ComputDelta(const uint8_t* src, uint32_t src_size,
                             const uint8_t* tgt, uint32_t tgt_size) {
    uint8_t* out = g_enc_out;
    uint8_t* p   = out;

    // Header: 4-byte magic + 4-byte target size
    static const uint8_t MAGIC[4] = {'D','D','L','E'};
    write_bytes(p, MAGIC, 4);
    write_u32(p, tgt_size);

    if (tgt_size == 0) return (uint32_t)(p - out);


    const uint32_t pre = scan_prefix(src, src_size, tgt, tgt_size);
    const uint32_t suf = scan_suffix(src, src_size, tgt, tgt_size, pre);

    // Emit prefix COPY
    if (pre > 0) {
        write_u8(p, OP_COPY); write_u32(p, pre); write_u32(p, 0u);
    }

    const uint32_t s_mid_start = pre,  s_mid_end = src_size - suf;
    const uint32_t t_mid_start = pre,  t_mid_end = tgt_size - suf;

    if (t_mid_start < t_mid_end) {


        uint32_t n_slink = GearChunking(src + s_mid_start, s_mid_end - s_mid_start,
                                         g_slink, MAX_CHUNKS);
        sindex_new_gen();
        initMatch(g_slink, n_slink, src, s_mid_start);

        uint32_t n_tlink = GearChunking(tgt + t_mid_start, t_mid_end - t_mid_start,
                                         g_tlink, MAX_CHUNKS);

        uint32_t t_cur    = t_mid_start;
        uint32_t pi_start = t_mid_start;
        uint32_t pi_end   = t_mid_start;

        for (uint32_t ti = 0; ti < n_tlink; ) {
            // Skip chunks already consumed by a previous greedy extension
            while (ti < n_tlink) {
                uint32_t chunk_end = t_mid_start + g_tlink[ti].off + g_tlink[ti].len;
                if (chunk_end > t_cur) break;
                ++ti;
            }
            if (ti >= n_tlink) break;

            uint32_t chunk_end = t_mid_start + g_tlink[ti].off + g_tlink[ti].len;
            if (chunk_end > t_mid_end) chunk_end = t_mid_end;

            uint32_t str_off = t_cur;
            uint32_t str_len = chunk_end - t_cur;
            if (str_len == 0) { ++ti; continue; }

            // Algorithm 1: pos ← findMatch(src, Sindex, str, len)
            int64_t mpos = findMatch(src, src_size, tgt + str_off, str_len);

            if (mpos < 0) {
                // No match → extend pending INSERT
                pi_end = str_off + str_len;
                t_cur  = pi_end;
                ++ti;
                continue;
            }

            uint32_t m_src = (uint32_t)mpos;
            uint32_t m_len = str_len;


            // Backward: steal bytes from the tail of the pending INSERT
            {
                uint32_t max_back = std::min({
                    pi_end - pi_start,          // bytes in pending INSERT
                    m_src   - s_mid_start,      // room in src going left
                    t_cur   - t_mid_start       // room in tgt going left
                });
                uint32_t back = match_bwd(src + m_src, tgt + t_cur, max_back);
                if (back) {
                    pi_end -= back;
                    m_src  -= back;
                    t_cur  -= back;
                    m_len  += back;
                }
            }

            // Emit accumulated INSERT (if any)
            if (pi_end > pi_start) {
                uint32_t ins_len = pi_end - pi_start;
                write_u8(p, OP_INSERT); write_u32(p, ins_len);
                write_bytes(p, tgt + pi_start, ins_len);
            }

            // Forward extension
            {
                uint32_t fwd_avail_src = src_size   - (m_src + m_len);
                uint32_t fwd_avail_tgt = t_mid_end  - (t_cur + m_len);
                m_len += match_fwd(src + m_src + m_len,
                                   tgt + t_cur + m_len,
                                   std::min(fwd_avail_src, fwd_avail_tgt));
            }

            // Emit COPY
            write_u8(p, OP_COPY); write_u32(p, m_len); write_u32(p, m_src);
            t_cur += m_len;

            // Reset pending INSERT window
            pi_start = t_cur;
            pi_end   = t_cur;

            // Advance Tlink past consumed chunks
            while (ti < n_tlink) {
                uint32_t ce = t_mid_start + g_tlink[ti].off + g_tlink[ti].len;
                if (ce > t_cur) break;
                ++ti;
            }
        }

        // Flush any trailing INSERT
        pi_end = t_mid_end;
        if (pi_end > pi_start) {
            uint32_t ins_len = pi_end - pi_start;
            write_u8(p, OP_INSERT); write_u32(p, ins_len);
            write_bytes(p, tgt + pi_start, ins_len);
        }
    }

    // Emit suffix COPY (Step 1 right end)
    if (suf > 0) {
        write_u8(p, OP_COPY); write_u32(p, suf); write_u32(p, src_size - suf);
    }

    return (uint32_t)(p - out);
}



static uint32_t DecodeDelta(const uint8_t* delta, uint32_t delta_size,
                             const uint8_t* src,   uint32_t src_size,
                             uint8_t*       out,   uint32_t out_capacity) {
    const uint8_t* p   = delta;
    const uint8_t* end = delta + delta_size;

    if (delta_size < 8) throw std::runtime_error("delta too small");
    if (p[0]!='D'||p[1]!='D'||p[2]!='L'||p[3]!='E') throw std::runtime_error("bad magic");
    p += 4;

    uint32_t tgt_size = read_u32(p);
    if (tgt_size > out_capacity) throw std::runtime_error("output too small");

    uint8_t* wp  = out;
    uint8_t* wend = out + tgt_size;

    while (p < end) {
        if (end - p < 5) throw std::runtime_error("opcode truncated");
        uint8_t  op  = *p++;
        uint32_t len = read_u32(p);

        if (op == OP_COPY) {
            if (end - p < 4) throw std::runtime_error("COPY truncated");
            uint32_t off = read_u32(p);
            if ((uint64_t)off + len > src_size) throw std::runtime_error("COPY OOB");
            if (wp + len > wend)                throw std::runtime_error("COPY overflow");
            __builtin_memcpy(wp, src + off, len);
            wp += len;
        } else if (op == OP_INSERT) {
            if (p + len > end)   throw std::runtime_error("INSERT truncated");
            if (wp + len > wend) throw std::runtime_error("INSERT overflow");
            __builtin_memcpy(wp, p, len);
            wp  += len;
            p   += len;
        } else {
            throw std::runtime_error("unknown op");
        }
    }

    if (wp != wend) throw std::runtime_error("size mismatch");
    return tgt_size;
}

// ============================================================
// Public C interface
// ============================================================

int DDeltaEncode(uint8_t* input, uint64_t input_size,
                 uint8_t* base,  uint64_t base_size,
                 uint8_t* delta, uint64_t* delta_size) {
    if (!input || !base || !delta || !delta_size) return -1;
    try {
        uint32_t n = ComputDelta(base,  (uint32_t)base_size,
                                 input, (uint32_t)input_size);
        __builtin_memcpy(delta, g_enc_out, n);
        *delta_size = n;
        return (int)n;
    } catch (...) { return -1; }
}

int DDeltaDecode(uint8_t* delta,  uint64_t delta_size,
                 uint8_t* base,   uint64_t base_size,
                 uint8_t* output, uint64_t* output_size) {
    if (!delta || !base || !output || !output_size) return -1;
    try {
        uint32_t n = DecodeDelta(delta,  (uint32_t)delta_size,
                                 base,   (uint32_t)base_size,
                                 output, (uint32_t)*output_size);
        *output_size = n;
        return (int)n;
    } catch (...) { return -1; }
}
