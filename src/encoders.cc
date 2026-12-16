// Thin adapters from each encoder's API to DeltaEncoder.
#include <iostream>

#include "ddelta.h"
#include "edelta.h"
#include "encoder.h"
#include "fdelta.h"
#include "gdelta.h"
#include "xdelta3.h"
#include "zdlib.h"

namespace {

class FDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        uint64_t n = fdelta_encode(inputBuf, inputSize, baseBuf, baseSize,
                                   outputBuf);
        return finalizeEncodedDelta(n);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        return fdelta_decode(payload, payloadSize, baseBuf, baseSize,
                             outputBuf);
    }
};

class GDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        gencode(inputBuf, static_cast<uint32_t>(inputSize), baseBuf,
                static_cast<uint32_t>(baseSize), &outputBuf,
                reinterpret_cast<uint32_t*>(&outputSize));
        return finalizeEncodedDelta(outputSize);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        outputSize = 0;
        gdecode(payload, static_cast<uint32_t>(payloadSize), baseBuf,
                static_cast<uint32_t>(baseSize), &outputBuf,
                reinterpret_cast<uint32_t*>(&outputSize));
        return outputSize;
    }
};

class EDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        EDeltaEncode(inputBuf, static_cast<uint32_t>(inputSize), baseBuf,
                     static_cast<uint32_t>(baseSize), outputBuf, &outputSize);
        return finalizeEncodedDelta(outputSize);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        EDeltaDecode(payload, static_cast<uint32_t>(payloadSize), baseBuf,
                     static_cast<uint32_t>(baseSize), outputBuf, &outputSize);
        return outputSize;
    }
};

class DDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        DDeltaEncode(inputBuf, static_cast<uint32_t>(inputSize), baseBuf,
                     static_cast<uint32_t>(baseSize), outputBuf, &outputSize);
        return finalizeEncodedDelta(outputSize);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        outputSize = MAX_DELTA_SIZE;  // DDeltaDecode reads this as capacity
        DDeltaDecode(payload, static_cast<uint32_t>(payloadSize), baseBuf,
                     static_cast<uint32_t>(baseSize), outputBuf, &outputSize);
        return outputSize;
    }
};

class XDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        xd3_encode_memory(inputBuf, static_cast<uint32_t>(inputSize), baseBuf,
                          static_cast<uint32_t>(baseSize), outputBuf,
                          &outputSize, MAX_CHUNK_SIZE, XD3_COMPLEVEL_1);
        return finalizeEncodedDelta(outputSize);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        xd3_decode_memory(payload, static_cast<uint32_t>(payloadSize), baseBuf,
                          static_cast<uint32_t>(baseSize), outputBuf,
                          &outputSize, MAX_CHUNK_SIZE, 0);
        return outputSize;
    }
};

class ZDeltaEncoder final : public DeltaEncoder {
   public:
    uint64_t encode() override {
        uLongf n = static_cast<uLongf>(MAX_CHUNK_SIZE);
        int rc = zd_compress(baseBuf, static_cast<uLong>(baseSize), inputBuf,
                             static_cast<uLong>(inputSize), outputBuf, &n);
        if (rc != ZD_OK) {
            std::cerr << "zdelta: encode failed (" << rc << ")\n";
            return 0;
        }
        outputSize = n;
        return finalizeEncodedDelta(outputSize);
    }
    uint64_t decode(uint8_t* delta, uint64_t deltaSize) override {
        uint8_t* payload;
        uint64_t payloadSize;
        prepareDeltaForDecode(delta, deltaSize, &payload, &payloadSize);
        uLongf n = static_cast<uLongf>(MAX_CHUNK_SIZE);
        int rc = zd_uncompress(baseBuf, static_cast<uLong>(baseSize),
                               outputBuf, &n, payload,
                               static_cast<uLong>(payloadSize));
        if (rc != ZD_OK) return 0;
        outputSize = n;
        return outputSize;
    }
};

}  // namespace

DeltaEncoder* makeEncoder(const std::string& name) {
    if (name == "fdelta") return new FDeltaEncoder();
    if (name == "gdelta") return new GDeltaEncoder();
    if (name == "edelta") return new EDeltaEncoder();
    if (name == "ddelta") return new DDeltaEncoder();
    if (name == "xdelta") return new XDeltaEncoder();
    if (name == "zdelta") return new ZDeltaEncoder();
    return nullptr;
}
