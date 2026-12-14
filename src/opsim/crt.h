// Microsoft C 16-bit CRT routines the original calls whose exact behaviour is visible in the game state.
#pragma once
#include <cstddef>

namespace opsim {

// qsort (FUN_1000_4aea, hand-written assembly): quicksort with the first element as pivot, two scans, an explicit range stack
// (smaller part first) and a pre-check that returns at once when every cmp(next, cur) >= 0. It is NOT stable: equal keys end up
// in whatever order the partitions leave them, and the game sorts its colony building lists and keyed maps with it - so the
// order of two buildings with the same key (which one is debited first) depends on this exact algorithm.
void crtQsort(void* base, size_t num, size_t width, int (*cmp)(const void*, const void*));

}
