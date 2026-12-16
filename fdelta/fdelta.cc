// FDelta encoder and decoder.

#include "fdelta.h"

#include "fdelta_internal.h"

namespace fdelta {
namespace {

// Index-based realignment 
constexpr uint32_t INDEX_TABLE_BITS = 14;  // the index has 2^14 slots
constexpr uint64_t INDEX_MIN_MATCH = 12;   // shortest match the index accepts, in bytes


alignas(64) uint32_t indexTable[1u << INDEX_TABLE_BITS];
uint32_t indexGen = 0;

inline uint32_t indexHash(uint64_t k) {
    return static_cast<uint32_t>((k * 0x9E3779B97F4A7C15ull) >>
                                 (64 - INDEX_TABLE_BITS));
}


void buildIndex(const unsigned char* ref, size_t refLen, size_t start) {
    indexGen += 1u << 16;
    if (indexGen == 0) {  // generation wrapped: clear once
        std::memset(indexTable, 0, sizeof(indexTable));
        indexGen = 1u << 16;
    }
    if (refLen < 8 || start > refLen - 8) return;
    const uint32_t gen = indexGen;
    const size_t last = refLen - 8;
    for (size_t o = start; o <= last; o += 9)
        indexTable[indexHash(load_u64(ref + o))] = gen | static_cast<uint32_t>(o);
}


bool searchIndex(const unsigned char* in, uint64_t from, uint64_t inLim,
              const unsigned char* ref, uint64_t refLim, uint64_t floorIn,
              uint64_t* inHit, uint64_t* refHit, uint64_t* len) {
    if (inLim < 8 || from > inLim - 8) return false;
    const uint32_t gen = indexGen;
    const uint64_t lastPos = inLim - 8;
    uint64_t i = from;
    while (i <= lastPos) {
        const uint64_t k = load_u64(in + i);
        const uint32_t slot = indexTable[indexHash(k)];
        if ((slot & 0xFFFF0000u) == gen) {
            uint64_t o = slot & 0xFFFFu;
            if (load_u64(ref + o) == k &&
                (i + 12 > inLim || o + 12 > refLim ||
                 load_u32(in + i + 8) == load_u32(ref + o + 8))) {
                uint64_t bi = i, ro = o;
                while (bi >= floorIn + 8 && ro >= 8 &&
                       memeq_8(in + bi - 8, ref + ro - 8)) {
                    bi -= 8;
                    ro -= 8;
                }
                while (bi > floorIn && ro > 0 && in[bi - 1] == ref[ro - 1]) {
                    --bi;
                    --ro;
                }
                uint64_t m = 8;
                while (i + m + 32 <= inLim && o + m + 32 <= refLim &&
                       memeq_32(in + i + m, ref + o + m))
                    m += 32;
                while (i + m + 8 <= inLim && o + m + 8 <= refLim &&
                       memeq_8(in + i + m, ref + o + m))
                    m += 8;
                while (i + m < inLim && o + m < refLim &&
                       in[i + m] == ref[o + m])
                    ++m;
                const uint64_t total = (i - bi) + m;
                if (total >= INDEX_MIN_MATCH) {
                    *inHit = bi;
                    *refHit = ro;
                    *len = total;
                    return true;
                }
            }
        }
        i += 2;
    }
    return false;
}


static inline bool nextAnchor(const unsigned char* buf, size_t size,
                             uint64_t* anchorId, int64_t* pos) {
    int64_t i = 1;
    uint64_t hash = 0;
    for (; i + 2 < static_cast<int64_t>(size); i += 3) {
        hash <<= 3;
        for (int b = 0; b < 3; ++b) hash += g[buf[i + b]];
        if (!(hash & 0x3100ull)) {
            *anchorId = hash;
            *pos = i;
            return true;
        }
    }
    *anchorId = hash;
    *pos = i;
    return false;
}

} 

uint64_t encode(const unsigned char* inputBuf, uint64_t inputSize,
                const unsigned char* refBuf, uint64_t refSize,
                unsigned char* outputBuf) {
    deltaPtr = outputBuf;

    const unsigned char* const inBeg = inputBuf;
    const unsigned char* const refBeg = refBuf;
    uint64_t inLen = inputSize;
    uint64_t refLen = refSize;
    const unsigned char* inEnd = inBeg + inLen;
    const unsigned char* refEnd = refBeg + refLen;

    // Last positions where an N-byte compare is still in bounds.
    const unsigned char* inLast128 =
        (inLen >= 128) ? inEnd - 128 : inBeg;
    const unsigned char* refLast128 =
        (refLen >= 128) ? refEnd - 128 : refBeg;
    const unsigned char* inLast8 =
        (inLen >= 8) ? inEnd - 8 : inBeg;
    const unsigned char* refLast8 = (refLen >= 8)
                                           ? refEnd - 8
                                           : refBeg;

    uint64_t inPos = 0;      // input cursor
    uint64_t refPos = 0;  // reference cursor
    uint64_t suffixLen = 0;
    uint64_t suffixRefPos = 0;


    size_t pendAddr = 0, pendLen = 0;
    auto flushCOPY = [&]() {
        if (pendLen != 0) {
            emitCOPY(pendAddr, pendLen);
            pendLen = 0;
        }
    };
    auto queueADD = [&](const unsigned char* data, size_t len) {
        if (len == 0) return;
        flushCOPY();
        emitADD(data, len);
    };
    auto queueCOPY = [&](size_t addr, size_t len) {
        if (len == 0) return;
        if (pendLen != 0 && addr == pendAddr + pendLen) {
            pendLen += len;
            return;
        }
        flushCOPY();
        pendAddr = addr;
        pendLen = len;
    };

    // Index-based realignment
    bool indexBuilt = false;
    auto indexRealign = [&]() -> bool {
        uint64_t hitIn, hitRef, mlen;
        if (!searchIndex(inBeg, inPos, inLen, refBeg, refLen,
                      inPos, &hitIn, &hitRef, &mlen))
            return false;
        if (hitIn > inPos)
            queueADD(inBeg + inPos, static_cast<size_t>(hitIn - inPos));
        queueCOPY(static_cast<size_t>(hitRef), static_cast<size_t>(mlen));
        inPos = hitIn + mlen;
        refPos = hitRef + mlen;
        return true;
    };

    auto realignAtAnchor = [&](uint64_t hitIn, uint64_t hitRef) {
        const unsigned char* lowerIn = inBeg + inPos;
        const unsigned char* lowerRef = refBeg + refPos;
        const unsigned char* qIn = inBeg + hitIn;
        const unsigned char* qRef = refBeg + hitRef;
        while (qIn >= lowerIn + 8 && qRef >= lowerRef + 8) {
            if (load_u64(qIn - 8) != load_u64(qRef - 8)) break;
            qIn -= 8;
            qRef -= 8;
        }
        while (qIn > lowerIn && qRef > lowerRef && qIn[-1] == qRef[-1]) {
            --qIn;
            --qRef;
        }
        if (qIn > lowerIn) {
            queueADD(lowerIn, static_cast<size_t>(qIn - lowerIn));
        }
        if (qRef != (refBeg + hitRef)) {
            queueCOPY(static_cast<size_t>(qRef - refBeg),
                      static_cast<size_t>((refBeg + hitRef) - qRef));
        }
        inPos = hitIn;
        refPos = hitRef;
    };


    auto matchAnchor = [&](uint64_t anchorId, uint32_t from, uint64_t anchorIn,
                           uint32_t* outRef) -> bool {
        uint32_t cand;
        if (!refAnchors.findFrom(from, anchorId, cand)) return false;
        uint64_t m = 0;
        while (m < 32 && anchorIn >= inPos + m + 8 &&
               cand >= refPos + m + 8 &&
               memeq_8(inBeg + anchorIn - m - 8, refBeg + cand - m - 8))
            m += 8;
        if (m < 32) return false;
        *outRef = cand;
        return true;
    };

    // Common suffix: trim it now, emit it as the last COPY.
    {
        const unsigned char* tailIn = inEnd;
        const unsigned char* tailRef = refEnd;
        while (tailIn >= inBeg + 8 && tailRef >= refBeg + 8 &&
               memeq_8(tailIn - 8, tailRef - 8)) {
            tailIn -= 8;
            tailRef -= 8;
        }
        while (tailIn > inBeg && tailRef > refBeg &&
               tailIn[-1] == tailRef[-1]) {
            --tailIn;
            --tailRef;
        }

        uint64_t newSuffixLen = static_cast<uint64_t>(inEnd - tailIn);
        if (newSuffixLen != 0) {
            suffixLen = newSuffixLen;
            suffixRefPos = static_cast<uint64_t>(tailRef - refBeg);
            inLen = static_cast<uint64_t>(tailIn - inBeg);
            refLen = static_cast<uint64_t>(tailRef - refBeg);
            inEnd = tailIn;
            refEnd = tailRef;
            inLast128 =
                (inLen >= 128) ? inEnd - 128 : inBeg;
            refLast128 =
                (refLen >= 128) ? refEnd - 128 : refBeg;
            inLast8 = (inLen >= 8)
                            ? inEnd - 8
                            : inBeg;
            refLast8 = (refLen >= 8)
                              ? refEnd - 8
                              : refBeg;
        }
    }

    for (;;) {
        // ---- byte-wise comparison ----
        const unsigned char* pIn = inBeg + inPos;
        const unsigned char* pRef = refBeg + refPos;
        while (pIn + 64 <= inEnd && pRef + 64 <= refEnd &&
               memeq_64(pIn, pRef)) {
            pIn += 64;
            pRef += 64;
        }
        if ((inBeg + inPos) < inLast8 &&
            (refBeg + refPos) < refLast8) {
            while (pIn <= inLast8 && pRef <= refLast8 &&
                   memeq_8(pIn, pRef)) {
                pIn += 8;
                pRef += 8;
            }
        }
        while (pIn < inEnd && pRef < refEnd && *pIn == *pRef) {
            ++pIn;
            ++pRef;
        }
        {
            uint64_t advanced = static_cast<uint64_t>(pIn - (inBeg + inPos));
            if (advanced != 0) {
                queueCOPY(refPos, advanced);
                inPos += advanced;
                refPos += advanced;
            }
        }

        if (indexBuilt) {
            if (indexRealign()) continue;
            break;  // no match left: the rest is one ADD
        }

        if (UNLIKELY((inBeg + inPos + 128) > inLast128 ||
                     (refBeg + refPos + 128) > refLast128 ||
                     (inBeg + inPos + 8) >= inEnd ||
                     (refBeg + refPos + 8) >= refEnd)) {
            break;
        }

        // fixed-size probing 
        {
            uint32_t probeLeft = 128;
            uint64_t scanIn = inPos;
            uint64_t scanRef = refPos;
            bool match = false;
            while (probeLeft > 0 && (inBeg + scanIn) <= inLast128 &&
                   (refBeg + scanRef) <= refLast128) {
                match = memeq_8(inBeg + scanIn, refBeg + scanRef);
                if (match) break;
                scanIn += 8;
                scanRef += 8;
                probeLeft -= 8;
            }
            match = memeq_64(inBeg + scanIn, refBeg + scanRef);
            if (match) {
                queueADD(inBeg + inPos, scanIn - inPos);
                inPos = scanIn;
                refPos = scanRef;
                continue;
            }
        }

        uint64_t scanRef = refPos;
        uint64_t scanIn = inPos;

        refAnchors.clear();
        {
            uint64_t n = 8;
            scanRef += 8;
            while (scanRef < refLen && n > 0) {
                uint64_t hash;
                int64_t i;
                const size_t size = refLen - scanRef;
                const bool cut =
                    nextAnchor(refBuf + scanRef, size, &hash, &i);
                scanRef += i;
                if (cut) refAnchors.add(hash, scanRef);
                n--;
            }
        }

        scanIn = inPos;
        uint32_t matchedRefPos = refPos;
        uint64_t inAnchorId[9];
        uint64_t inAnchorPos[9];
        uint32_t inAnchorCount = 0;
        uint64_t inAnchorsTried = 0;
        {
            uint64_t n = 8;
            while (scanIn < inLen && n > 0) {
                uint64_t hash;
                int64_t i;
                const size_t size = inLen - scanIn;
                const bool hit =
                    nextAnchor(inputBuf + scanIn, size, &hash, &i);
                scanIn += i;
                if (hit) {
                    if (matchAnchor(hash, 0, scanIn, &matchedRefPos)) {
                        n = 1;  // stop after this anchor
                    }
                    inAnchorId[inAnchorCount] = hash;
                    inAnchorPos[inAnchorCount] = scanIn;
                    ++inAnchorCount;
                }
                ++inAnchorsTried;
                --n;
            }
        }
        if (matchedRefPos != refPos) {
            realignAtAnchor(scanIn, matchedRefPos);
            continue;
        }

        const uint32_t oldAnchorCount = refAnchors.count;
        {
            uint64_t n = 8;
            scanRef += 8;
            while (scanRef < refLen && n > 0) {
                uint64_t hash;
                int64_t i;
                const size_t size = refLen - scanRef;
                const bool cut =
                    nextAnchor(refBuf + scanRef, size, &hash, &i);
                scanRef += i;
                if (cut) refAnchors.add(hash, scanRef);
                n--;
            }
        }

        matchedRefPos = refPos;
        {
            for (uint32_t j = 0; j < inAnchorCount; ++j) {
                if (matchAnchor(inAnchorId[j], oldAnchorCount, inAnchorPos[j],
                             &matchedRefPos)) {
                    scanIn = inAnchorPos[j];
                    break;
                }
            }
            uint64_t n = 16 - inAnchorsTried;
            while (matchedRefPos == refPos &&
                   scanIn < inLen && n > 0) {
                uint64_t hash;
                int64_t i;
                const size_t size = inLen - scanIn;
                const bool hit =
                    nextAnchor(inputBuf + scanIn, size, &hash, &i);
                scanIn += i;
                if (hit && matchAnchor(hash, 0, scanIn, &matchedRefPos)) {
                    n = 1;  // stop after this anchor
                }
                --n;
            }
        }
        if (matchedRefPos != refPos) {
            realignAtAnchor(scanIn, matchedRefPos);
            continue;
        }

        if (!indexBuilt) {
            buildIndex(refBeg, static_cast<size_t>(refLen),
                     static_cast<size_t>(refPos));
            indexBuilt = true;
        }
        if (indexRealign()) continue;
        break;  // no match left in the reference: the rest is one ADD
    }

    if (LIKELY(inPos < inLen)) {
        queueADD(inBeg + inPos, static_cast<size_t>(inLen - inPos));
    }
    if (suffixLen != 0) {
        queueCOPY(static_cast<size_t>(suffixRefPos),
                  static_cast<size_t>(suffixLen));
    }
    flushCOPY();

    return static_cast<uint64_t>(deltaPtr - outputBuf);
}

uint64_t decode(const unsigned char* deltaBuf, uint64_t deltaSize,
                const unsigned char* refBuf, uint64_t refSize,
                unsigned char* outputBuf) {
    if (!deltaBuf || !refBuf || !outputBuf)
        throw std::invalid_argument("null pointer argument");

    const unsigned char* p = deltaBuf;
    const unsigned char* end = deltaBuf + deltaSize;
    unsigned char* out = outputBuf;

    while (p < end) {
        uint8_t header = static_cast<uint8_t>(*p++);
        uint8_t type = header & 0xC0u;
        uint32_t len = header & INLINE_LEN_MAX;
        if (len == INLINE_LEN_MAX) {
            len = INLINE_LEN_MAX + readVarint(p, end);
        }

        if (type == T_ADD) {
            if (static_cast<std::size_t>(end - p) < len)
                throw std::runtime_error("truncated ADD data");
#if defined(__AVX2__)
            if (len <= 32) {  // one 32-byte move; callers provide slack
                _mm256_storeu_si256(
                    reinterpret_cast<__m256i*>(out),
                    _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)));
            } else {
                std::memcpy(out, p, len);
            }
#else
            std::memcpy(out, p, len);
#endif
            out += len;
            p += len;
            continue;
        }

        uint32_t addr = 0;
        if (type == T_COPY_A8) {
            if (p >= end) throw std::runtime_error("truncated COPY address");
            addr = static_cast<uint32_t>(*p++);
        } else if (type == T_COPY_A16) {
            if (static_cast<std::size_t>(end - p) < 2)
                throw std::runtime_error("truncated COPY address");
            addr = static_cast<uint32_t>(p[0]) |
                   (static_cast<uint32_t>(p[1]) << 8);
            p += 2;
        } else {
            addr = readVarint(p, end);
        }

        if (static_cast<uint64_t>(addr) + len > refSize)
            throw std::runtime_error("COPY out of bounds");
#if defined(__AVX2__)
        if (len <= 32) {
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(out),
                                _mm256_loadu_si256(
                                    reinterpret_cast<const __m256i*>(refBuf + addr)));
            out += len;
            continue;
        }
#endif
        std::memcpy(out, refBuf + addr, len);
        out += len;
    }

    return static_cast<uint64_t>(out - outputBuf);
}

}  // namespace fdelta

uint64_t fdelta_encode(const unsigned char* input, uint64_t inputSize,
                       const unsigned char* ref, uint64_t refSize,
                       unsigned char* out) {
    return fdelta::encode(input, inputSize, ref, refSize, out);
}

uint64_t fdelta_decode(const unsigned char* delta, uint64_t deltaSize,
                       const unsigned char* ref, uint64_t refSize,
                       unsigned char* out) {
    return fdelta::decode(delta, deltaSize, ref, refSize, out);
}
