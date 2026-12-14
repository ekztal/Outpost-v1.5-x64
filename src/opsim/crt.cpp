#include "crt.h"
#include <cstring>
#include <vector>

namespace opsim {

// FUN_1000_4ceb: swap width bytes
static void crtSwap(char* a, char* b, size_t width) {
    char tmp[64];
    while (width) { size_t n = width < sizeof tmp ? width : sizeof tmp; std::memcpy(tmp, a, n); std::memcpy(a, b, n); std::memcpy(b, tmp, n); a += n; b += n; width -= n; }
}

// FUN_1000_4aea, transcribed from the disassembly (analysis/disassembly-full.txt 1000:4aea..4ce8). Far pointers are flat here.
void crtQsort(void* base, size_t num, size_t width, int (*cmp)(const void*, const void*)) {
    if (width == 0 || num < 2) return;                                    // 1000:4af6..4b02
    char* b = (char*)base;
    {                                                                      // 1000:4b0a: already in order? cmp(next, cur) >= 0 for every pair
        char* p = b;
        bool sorted = true;
        for (size_t i = num - 1; i; --i, p += width) if (cmp(p + width, p) < 0) { sorted = false; break; }
        if (sorted) return;
    }
    struct Range { char* lo; char* hi; };
    std::vector<Range> st;                                                 // the (lo, hi) pairs pushed on the machine stack; the top one is worked on
    st.push_back({ b, b + (num - 1) * width });                            // 1000:4b67..4b6c
    while (!st.empty()) {                                                  // LAB_1000_4b7d
        size_t top = st.size() - 1;
        char* lo = st[top].lo; char* hi = st[top].hi;
        if (!(lo < hi)) { st.pop_back(); continue; }                       // LAB_1000_4b81 / 4b95
        char* H = hi;                                                      // [BP-2]:[BP-4]  last element found > pivot (or the swap target)
        char* L = lo;                                                      // [BP-6]:[BP-8]  last element found < pivot (or the swap source)
        char* loguy = lo; char* higuy = hi + width;
        for (;;) {                                                         // LAB_1000_4bba
            for (;;) {                                                     // LAB_1000_4bbc: scan up from lo + width, hi itself is never compared
                loguy += width;
                if (loguy == hi) break;
                int c = cmp(loguy, lo);
                if (c > 0) break;
                if (c != 0) L = loguy;
            }
            for (;;) {                                                     // LAB_1000_4bf6: scan down from hi
                higuy -= width;
                int c = cmp(lo, higuy);
                if (c > 0) break;
                if (c == 0) { if (higuy == lo) break; continue; }
                H = higuy;
            }
            if (!(loguy < higuy)) break;                                   // 1000:4c2e: higuy <= loguy -> partition done
            crtSwap(loguy, higuy, width);                                  // 1000:4c38
            H = higuy; L = loguy;
        }
        crtSwap(lo, higuy, width);                                         // LAB_1000_4c58: the pivot goes to higuy
        // 1000:4c6c..4c9b: (hi - H) + (lo - L) < 0 ?  i.e. is the upper part (H..hi) smaller than the lower (lo..L)?
        if ((hi - H) >= (L - lo)) { st[top].lo = H; st.push_back({ lo, L }); }   // 1000:4c9d: lower part on top (worked on first), upper part stays
        else { st[top].hi = L; st.push_back({ H, hi }); }                        // LAB_1000_4cc4: upper part on top
    }
}

}
