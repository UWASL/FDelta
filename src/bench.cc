// delta_bench: encode every (input, base) chunk pair of a dataset with one
// encoder and report delta compression efficiency (DCE) and encode
// throughput. Only the encode call (including the LZ4 pass) is timed; reading
// chunks from disk is not.
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "encoder.h"

namespace fs = std::filesystem;

static void usage(const char* prog) {
    std::cerr
        << "Usage: " << prog << " -e ENCODER -d DATASET_DIR [options]\n\n"
        << "  -e ENCODER      fdelta | gdelta | edelta | ddelta | xdelta | zdelta\n"
        << "  -d DATASET_DIR  directory with chunks/ and meta/delta_map.csv\n"
        << "  -n PAIRS        encode only the first PAIRS pairs (default: all)\n"
        << "  --verify        decode every delta and check it matches the input\n"
        << "  --no-lz4        skip the LZ4 pass over each delta\n";
}

int main(int argc, char* argv[]) {
    std::string encoderName;
    fs::path datasetDir;
    uint64_t maxPairs = UINT64_MAX;
    bool verify = false;
    bool useLz4 = true;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::cerr << "missing value for " << a << "\n";
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-e") {
            encoderName = value();
        } else if (a == "-d") {
            datasetDir = value();
        } else if (a == "-n") {
            maxPairs = std::stoull(value());
        } else if (a == "--verify") {
            verify = true;
        } else if (a == "--no-lz4") {
            useLz4 = false;
        } else if (a == "-h" || a == "--help") {
            usage(argv[0]);
            return 0;
        } else {
            std::cerr << "unknown argument: " << a << "\n";
            usage(argv[0]);
            return 2;
        }
    }
    if (encoderName.empty() || datasetDir.empty()) {
        usage(argv[0]);
        return 2;
    }

    std::unique_ptr<DeltaEncoder> enc(makeEncoder(encoderName));
    if (!enc) {
        std::cerr << "unknown encoder: " << encoderName << "\n";
        return 2;
    }
    enc->useLz4 = useLz4;

    const fs::path chunkDir = datasetDir / "chunks";
    const fs::path mapPath = datasetDir / "meta" / "delta_map.csv";
    std::ifstream map(mapPath);
    if (!map) {
        std::cerr << "cannot open " << mapPath << "\n";
        return 1;
    }

    uint64_t pairs = 0, skipped = 0, mismatches = 0;
    uint64_t inputBytes = 0, deltaBytes = 0;
    double encodeSeconds = 0.0;
    std::vector<uint8_t> deltaCopy(MAX_DELTA_SIZE + BUF_SLACK);

    std::string line;
    std::getline(map, line);  // header
    while (pairs < maxPairs && std::getline(map, line)) {
        // delta_id,original_hash,base_hash,...  (later columns are ignored)
        std::istringstream ss(line);
        std::string deltaId, inputHash, baseHash;
        std::getline(ss, deltaId, ',');
        std::getline(ss, inputHash, ',');
        std::getline(ss, baseHash, ',');
        if (inputHash.empty() || baseHash.empty()) continue;

        if (!enc->loadBase(chunkDir / baseHash) ||
            !enc->loadInput(chunkDir / inputHash)) {
            std::cerr << "skipping pair " << deltaId
                      << ": chunk missing or larger than 64 KB\n";
            ++skipped;
            continue;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const uint64_t n = enc->encode();
        const auto t1 = std::chrono::steady_clock::now();
        encodeSeconds += std::chrono::duration<double>(t1 - t0).count();
        inputBytes += enc->inputSize;
        deltaBytes += n;
        ++pairs;

        if (verify) {
            std::memcpy(deltaCopy.data(), enc->encodedOutputBuf, n);
            uint64_t m = 0;
            try {
                m = enc->decode(deltaCopy.data(), n);
            } catch (const std::exception& e) {
                m = UINT64_MAX;
            }
            if (m != enc->inputSize ||
                std::memcmp(enc->outputBuf, enc->inputBuf, enc->inputSize) != 0) {
                std::cerr << "round trip failed for pair " << deltaId << "\n";
                ++mismatches;
            }
        }
    }

    if (pairs == 0) {
        std::cerr << "no pairs encoded\n";
        return 1;
    }

    const double mb = static_cast<double>(inputBytes) / (1024.0 * 1024.0);
    const double dce =
        100.0 * (1.0 - static_cast<double>(deltaBytes) /
                           static_cast<double>(inputBytes));
    std::cout << std::fixed << std::setprecision(3)
              << "encoder:      " << encoderName << "\n"
              << "dataset:      " << datasetDir.string() << "\n"
              << "pairs:        " << pairs << "\n"
              << "input_bytes:  " << inputBytes << "\n"
              << "delta_bytes:  " << deltaBytes << "\n"
              << "encode_s:     " << encodeSeconds << "\n"
              << "throughput:   " << mb / encodeSeconds << " MB/s\n"
              << "dce:          " << dce << " %\n";
    if (skipped) std::cout << "skipped:      " << skipped << "\n";
    if (verify) std::cout << "round_trip:   "
                          << (mismatches ? "FAILED" : "ok") << " ("
                          << mismatches << " mismatches)\n";
    return mismatches ? 1 : 0;
}
