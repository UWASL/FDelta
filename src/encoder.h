// Common wrapper around every delta encoder. Each encoder reads `inputBuf`
// and `baseBuf` and writes its raw delta to `outputBuf`; the delta is then
// compressed with LZ4, the same way for every encoder.
#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "lz4.h"

constexpr uint64_t MAX_CHUNK_SIZE = 64 * 1024;
constexpr uint64_t MAX_DELTA_SIZE = LZ4_COMPRESSBOUND(MAX_CHUNK_SIZE);
constexpr uint64_t BUF_SLACK = 64;  // fdelta's decoder copies 32 bytes at a time

// LZ4 acceleration for the delta compression pass. Deltas are a few hundred
// bytes, so LZ4's fixed per-call cost dominates; a 1 KB hash table
// (LZ4_MEMORY_USAGE=10, set in the Makefile) and acceleration 16 reduce it.
// Applied identically to all encoders.
constexpr int LZ4_ACCEL = 16;

class DeltaEncoder {
   public:
    virtual ~DeltaEncoder() {
        delete[] inputBuf;
        delete[] baseBuf;
        delete[] lz4Buffer;
        // outputBuf is owned by the encoder subclass that may replace it.
    }

    uint8_t* inputBuf;
    uint64_t inputSize = 0;

    uint8_t* baseBuf;
    uint64_t baseSize = 0;

    uint8_t* outputBuf;  // raw delta on encode, rebuilt input on decode
    uint64_t outputSize = 0;
    uint8_t* encodedOutputBuf;  // final delta (LZ4 output, or outputBuf)

    bool useLz4 = true;
    uint8_t* lz4Buffer;

    DeltaEncoder() {
        inputBuf = new uint8_t[MAX_CHUNK_SIZE + BUF_SLACK]();
        baseBuf = new uint8_t[MAX_CHUNK_SIZE + BUF_SLACK]();
        outputBuf = new uint8_t[MAX_DELTA_SIZE + BUF_SLACK]();
        lz4Buffer = new uint8_t[MAX_DELTA_SIZE + BUF_SLACK]();
        encodedOutputBuf = outputBuf;
    }

    // Encode inputBuf against baseBuf. Returns the final delta size; the
    // delta is in encodedOutputBuf.
    virtual uint64_t encode() = 0;
    // Rebuild the input into outputBuf. Returns its size.
    virtual uint64_t decode(uint8_t* delta, uint64_t deltaSize) = 0;

    uint64_t finalizeEncodedDelta(uint64_t rawSize) {
        if (!useLz4) {
            encodedOutputBuf = outputBuf;
            return rawSize;
        }
        const int n = LZ4_compress_fast(
            reinterpret_cast<const char*>(outputBuf),
            reinterpret_cast<char*>(lz4Buffer), static_cast<int>(rawSize),
            static_cast<int>(MAX_DELTA_SIZE), LZ4_ACCEL);
        encodedOutputBuf = lz4Buffer;
        return static_cast<uint64_t>(n);
    }

    void prepareDeltaForDecode(uint8_t* delta, uint64_t deltaSize,
                               uint8_t** payload, uint64_t* payloadSize) {
        if (!useLz4) {
            *payload = delta;
            *payloadSize = deltaSize;
            return;
        }
        const int n = LZ4_decompress_safe(
            reinterpret_cast<const char*>(delta),
            reinterpret_cast<char*>(lz4Buffer), static_cast<int>(deltaSize),
            static_cast<int>(MAX_DELTA_SIZE));
        *payload = lz4Buffer;
        *payloadSize = static_cast<uint64_t>(n < 0 ? 0 : n);
    }

    bool loadInput(const std::filesystem::path& p) {
        return loadFile(p, inputBuf, &inputSize);
    }
    bool loadBase(const std::filesystem::path& p) {
        return loadFile(p, baseBuf, &baseSize);
    }

   private:
    static bool loadFile(const std::filesystem::path& p, uint8_t* buf,
                         uint64_t* size) {
        std::ifstream f(p, std::ios::binary | std::ios::ate);
        if (!f) return false;
        const std::streamoff n = f.tellg();
        if (n < 0 || static_cast<uint64_t>(n) > MAX_CHUNK_SIZE) return false;
        f.seekg(0);
        f.read(reinterpret_cast<char*>(buf), n);
        *size = static_cast<uint64_t>(n);
        return static_cast<bool>(f);
    }
};

// Returns nullptr for an unknown name.
DeltaEncoder* makeEncoder(const std::string& name);
