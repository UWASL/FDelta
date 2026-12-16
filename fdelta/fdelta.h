#pragma once
#include <cstdint>


uint64_t fdelta_encode(const unsigned char* input, uint64_t inputSize,
                       const unsigned char* reference, uint64_t referenceSize,
                       unsigned char* out);


uint64_t fdelta_decode(const unsigned char* delta, uint64_t deltaSize,
                       const unsigned char* reference, uint64_t referenceSize,
                       unsigned char* out);
