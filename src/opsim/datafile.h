// opsim/datafile.h - BLDGBLD.DAT / BLDGOPS.DAT (obfuscated CSV) -> records
// Layouts recovered from BldgBuildRec_ParseLine (1030:4d3a) / BldgOpsRec_ParseLine (1030:4c52).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "resources.h"

namespace opsim {

// One BLDGBLD.DAT row: build cost per resource index (0..36) + two shorts. 0x98 bytes in the original.
struct BldgBuildRec {
    int32_t cost[kResourceCount] = {};   // cost[R_MetalA] etc.
    int16_t buildTurns = 0;              // col37: turns to complete (completion = world.turn + buildTurns)
    int16_t col38 = 0;                   // col38: meaning TBD (10 for Seed/SpacePort, 2 for RMono)
};

// One BLDGOPS.DAT row: per-turn operational flow per resource + 8 shorts. 0xae bytes in the original
// (0x94 longs, 0x10 shorts, then 10 runtime bytes filled from the save game).
struct BldgOpsRec {
    int32_t ops[kResourceCount] = {};
    int16_t morale = 0;      // col37: per-turn morale contribution (Tile_vslot18 reads BldgOpsRec+0x94)
    int16_t col38 = 0;       // col38: meaning TBD
    int16_t col39 = 0, col40 = 0, col41 = 0, col42 = 0, col43 = 0, col44 = 0;
};

struct BldgTables {
    std::vector<std::string>  names;   // row index == building/tile type id
    std::vector<BldgBuildRec> build;
    std::vector<BldgOpsRec>   ops;
    int typeCount() const { return (int)names.size(); }
    int typeIdOf(const std::string& name) const;   // -1 if unknown
};

// TextFile_LoadAndDecode: every byte with the C ctype "control" flag clear had 0x80 added on disk.
std::string decodeObfuscatedText(const std::string& raw);
bool loadBldgTables(const std::string& gameDir, BldgTables& out, std::string* err = nullptr);
const char* typeDisplayName(int typeId);   // FUN_1020_bd80 (typenames.cpp)

} // namespace opsim
