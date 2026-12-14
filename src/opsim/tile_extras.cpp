// generated from catalog/tile_factory.json: building type id -> load-extras kind
#include "world.h"
namespace opsim {
TileExtras tileExtrasForType(int typeId) {
    switch (typeId) {
        case 11: case 55: case 112: case 113: case 114: return TileExtras::LONG_SHORT;   // SeedCommand (Command 55 -> same class via factory default label)
        case 12: case 53: case 54: return TileExtras::SMELTER;
        case 14: case 30: case 31: case 32: case 91: case 92: return TileExtras::FACTORY;   // Shared_vslot4_1028_0374 (SeedFact, Fact_x3, UGFact_x2)
        case 16: case 51: case 52: case 96: case 97: return TileExtras::DISMINE;
        case 40: case 41: case 93: case 94: case 95: case 84: case 85: case 86: case 49: case 50: case 108: case 109: return TileExtras::ONE_SHORT;   // HotLab_x5, UGUniv_x3, Cops_x4 (1020:d41a)
        case 45: case 46: return TileExtras::TEN_BYTES;
        case 56: case 57: return TileExtras::ROBOCMD;
        case 58: case 59: return TileExtras::WAREHOUSE;
        case 63: return TileExtras::MONOSTATION;
        case 115: case 119: return TileExtras::ROBODOZE;   // Tile_RoboDoze_x2 (1020:e994): Shared_vslot4_1030_dec4 (a long from v2) + one short
        case 116: case 120: case 121: return TileExtras::ROBODIG;   // Tile_RoboDig_x3 (1020:e70e): dec4 (a long from v2) + two shorts
        case 117: case 118: return TileExtras::LONG_V2;
        // (empirical v1 additions removed after the id-remap fix)
        default: return TileExtras::NONE;
    }
}
} // namespace opsim
