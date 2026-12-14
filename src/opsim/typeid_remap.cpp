// FUN_1008_73ea: building type ids stored by version-1 saves -> current ids
#include "world.h"
namespace opsim {
int remapTypeIdV1(int id) {
    static const short tbl[129] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 27, 28, 29, 30, 31, 32, 33, 34,
        35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50,
        51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63, 65, 66, 71,
        72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87,
        88, 89, 90, 91, 92, 93, 94, 95, 96, 97, 98, 99, 100, 101, 102, 103,
        104, 105, 106, 107, 108, 109, 110, 112, 113, 114, 115, 116, 117, 118, 119, 120,
        121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136,
        137,
    };
    return (id >= 0 && id < 129) ? tbl[id] : id;
}
} // namespace opsim

namespace opsim {
// FUN_1008_72bc (version < 2): 1..19 identity except 4 <-> 5; anything else -> 0
int remapUnitTypeV1(int id) { if (id == 4) return 5; if (id == 5) return 4; return (id >= 1 && id <= 19) ? id : 0; }
}
