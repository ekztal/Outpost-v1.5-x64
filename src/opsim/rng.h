// Original MSVC RNG and FUN_1008_612e range mapping, shared by loading and simulation.
#pragma once
#include <cstdint>
namespace opsim {
inline int originalRawRand(uint32_t& state) {
    state = state * 214013u + 2531011u;
    return (int)((state >> 16) & 0x7fff);
}
inline int originalRandBucket(int raw, int lo, int hi) {
    int n = hi - lo + 1;
    if (n <= 0) return lo;
    long step = 0x7fff / n; int value = lo; long k = 1;
    while (value <= hi) { if ((long)raw <= k * step) break; ++value; ++k; }
    return value > hi ? hi : value;
}
inline int originalRand(uint32_t& state, int lo, int hi) {
    return originalRandBucket(originalRawRand(state), lo, hi);
}
}
