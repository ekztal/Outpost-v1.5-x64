// opsim/actions.h - player commands that change the world between turns (the map-tool commands of the original):
// placing a building (SCPutBldg, 1028:93d4 -> FUN_1028_9624, checks = Tile vslot7 1028:bc90) and bulldozing with a
// RoboDozer (Tile_RoboDoze_x2, vslot7 1020:ea20, timer vslot15 1020:ecb0, completion vslot14 1020:ed3c).
#pragma once
#include <string>
#include "sim.h"

namespace opsim {

// Results are the original's message string ids (catalog/resources/strings.rc) so the UI can show the same text.
enum ActionResult {
    ACT_OK = 0,
    ACT_OCCUPIED = 1703,          // "There is already a building at that location."
    ACT_BAD_TERRAIN = 1704,       // "That is not possible on this terrain."
    ACT_NOT_HERE = 1709,          // "You may not place a tile at this location."
    ACT_TOO_CLOSE_COMMAND = 1710, // 0x6ae: "This is too close to an existing Command Center."
    ACT_OTHER_SITE = 1711,        // DAT_1050_50ca = 0x6af (different site/level for the comm-range check)
    ACT_CANT_DOZE_CONSTRUCTION = 1713,
    ACT_CANT_DOZE_COMMAND = 1716,
    ACT_OUT_OF_RANGE = 1718,      // "Out of communications range by %d spaces."  (extra = spaces)
    ACT_OTHER_COLONY = 1719,
    ACT_BORDER = 1720,
    ACT_DIG_BEACON = 1705,        // 0x6a9: not on a mining beacon
    ACT_NO_DIRECTION = 1714,      // 0x6b2: no dig direction chosen
    ACT_NO_BEACON = 1706,         // 0x6aa: a RoboMiner needs a survey beacon or a mine shaft
    ACT_BEACON_UNDERGROUND = 1707,// 0x6ab
    ACT_TOO_DEEP = 1708,          // 0x6ac: the planet's depth limit            // 0x6b8: within two cells of the map edge ("Dangerous Terrain")
    ACT_NO_TUBE = 1,              // vslot23 failed: no tube / building connection next to the cell
    ACT_NO_ROBOT = 2,             // no idle robot of the required kind
    ACT_UNKNOWN_TYPE = 3,
    ACT_CANCELLED = 4,            // the player answered No to "Do you want to doze this building?" (1512)
    ACT_SILENT = 5,               // refused without a message (mining beacon 16, UGGeoTherm 110)
    ACT_CANT_DOZE_ROBOT = 1712,   // "A robot cannot be bulldozed."
};
const char* actionMessage(int result);   // English text (strings.rc) for the result ids above

struct ActionCheck { int result = ACT_OK; int extra = 0; };

// Natural or saved terrain/building type at a position (FUN_1028_c7b6 mapping: 1..4 surface terrain, 5 Dozed,
// 6 UGDozed, 7/8/9 underground terrain; 0 = a building or nothing known).
int terrainAt(SimContext& ctx, int a, int b, int level, int (*naturalTerrain)(int a, int b, int level) = nullptr);

ActionCheck canPlaceBuilding(SimContext& ctx, Colony& col, int typeId, int a, int b, int level,
                             int (*naturalTerrain)(int, int, int) = nullptr);
// command: Tile_Cops_x4_wndProc (1020:d460) asks Benevolent (2) / Hostile (1) while placing a Police building and the
// put stores the answer in Tile+0x20 (the morale term, Tile_Cops_x4_vslot18 1020:d4ca, and the crime pass read it).
ActionCheck placeBuilding(SimContext& ctx, Colony& col, int typeId, int a, int b, int level,
                          int (*naturalTerrain)(int, int, int) = nullptr, int command = 0);
// Bulldozing a building (Tile_RoboDoze_x2_wndProc 1020:ea20, sim_gaps 3): after the checks the player is asked
// (strings 1512 / 1403, Yes/No) through `confirm` (nullptr = yes); then the building is destroyed at once, with no
// refund and the cell's stock lost, and a 1-turn dozer job delivers BLDGBLD col38 as sewage when it completes.
ActionCheck bulldoze(SimContext& ctx, Colony& col, int a, int b, int level,
                     int (*naturalTerrain)(int, int, int) = nullptr, bool (*confirm)() = nullptr);

// Factory production (FUN_1010_ae92 kind 6/7 -> FUN_1030_7f1a / 7eda -> FUN_1028_bb96 + FUN_1028_c724):
// kind 6 = product (rt_a6: 1 Dozer, 2 Digger, 3 Miner, 4 Truck, 5 Explorer, 6 PowerSat, 7 Fuel Cells, 8 Repair Robots,
// 9 Air Robots, 10 Micro Robots, 11 Law Robots, 12 Humanoid Workers, 13 Road Materials, 14 Robot Spare parts, 15 ?,
// 16 NavSat, 17 Solar Power Sat, 18 Orbital Observer, 19 Weather Sat., 20 Pause); kind 7 = luxury good (rt_a8, 1..15,
// 16 Pause). The other runtime fields are reset; the batch length rt_ac is derived: product 13 -> 1 turn,
// 7 -> 10 turns, none -> 1 if a luxury good is set, otherwise 5; rt_aa (batch size) is at least 1.
// A new Command Center (type 55, Tile_SeedCommand wndProc 1030:c52e / vslot6 1030:c2fa; SCPutBldg FUN_1028_9624): on
// untouched terrain (no cell yet, not impassable), off the map border, at least 31 cells from every colony's Command
// (a colony on another site: 1711). Placing it founds a new colony (Colony_ctor_2 defaults, owner 0x08000001, the
// position appended to section 02's list, Tile+0x20 = the parent colony); construction start moves 2 workers, 2
// Dozers / Diggers / Miners / Trucks and DS:0x57c4's stock (MetalA-D 100, PrecA/B 40, MinA 70, MinB/C 50, FusionA-C 30,
// Food 100; MPG stands in for a missing resource) from the parent, and posts newspaper story 7.
bool newColonyAffordable(SimContext& ctx, Colony& parent);   // FUN_1030_8f04 (the tile picker lists the Command only then)
// FUN_1030_8e3c: the Tile Properties window's build list for the colony on `level` (0 surface, else underground), in the original's
// order: robot jobs for idle robots, the Command when a new colony is affordable, the landers; then - only when a Dozed cell touches one
// of the colony's tubes (FUN_1030_9048) - the ship's other items and the buildable types, the upgrade chains, roads when a Warehouse holds
// Road Materials, the tubes; finally everything the colony cannot pay for is dropped (FUN_1030_9d42). No colony yet -> the Seed.
std::vector<int> buildOptions(SimContext& ctx, Colony* col, int level);
const char* productName(int kind, int id);   // FUN_1020_c222 (kind 6) / FUN_1020_c2f8 (kind 7)
void setFactoryProduction(Tile& t, int kind, int id);

// SCInternalPutBldg (C_1028_8d8e, vslot2 1028:8920): puts a finished tile of typeId at (a,b,level) without any
// placement check: finds or creates the cell (the site's map, FUN_1030_64ce / e2ac 0x500), gives it to the colony
// (colony vslot8 + FUN_1030_73ee), dozes the ground (5 surface / 6 underground) unless the type is terrain or
// terrainOnly is set, replaces the tile that was there (SCDestroyTile C_1030_e62e) and creates the new one
// (FUN_1028_e2e0 0x700: Const/UGConst sprite, random rubble 72..74 / 112..114). Returns the new tile id or 0.
// Used by explorers (beacon 16, 1038:4918), RoboMine completion (51 / 96, 1028:199a), robot dozing and the landing.
int32_t internalPutBldg(SimContext& ctx, int32_t siteId, int32_t colonyId, int typeId, int a, int b, int level,
                        bool terrainOnly = false, int (*naturalTerrain)(int, int, int) = nullptr, int ctorArg = 0);
void revealAround(SimContext& ctx, int32_t site, int32_t colony, int a, int b, int level, int (*naturalTerrain)(int, int, int) = nullptr);

// RoboMiner (Tile_RoboMine, type 117): placement check wndProc 1028:1824 (a survey beacon 16 on the surface, or a mine
// shaft 96/97 whose level is above the planet's depth limit FUN_1030_2fac and whose cell below is still undug), reserves
// one Miner (vslot6 1028:17d8) and works 7 turns (vslot15 1028:1b1e). Completion (vslot14 1028:199a): the Miner
// returns, the site's dug depth grows, and SCInternalPutBldg puts a surface mine 51 (or a shaft 96) at the level and a
// shaft 96 one level below.
ActionCheck roboMine(SimContext& ctx, Colony& col, int a, int b, int level, int (*naturalTerrain)(int, int, int) = nullptr);
int maxMineLevels(SimContext& ctx);
// FUN_1028_1106 / FUN_1028_1024: the Mine Shaft tiles (set 0x13, any state - or only the working ones, state 5) of the mine's column (a, b), from the surface down to the
// planet's depth limit (FUN_1030_2fac); the walk stops at the first level without a cell. The Mining Summary shows the first as "Number of Levels" and
// 15 x the second as "Ore Output" (FUN_1028_1416: every working shaft puts 15 ore a turn into the surface cell).
int mineShaftCount(const World& w, WorldIndex& ix, const MapCell& m, bool working);

// RoboDigger (Tile_RoboDig_x3: 116 surface, 120 underground, 121 = the target marker of a sideways dig; vtable 1020:e792).
// Placement wndProc 1020:da4e: not on a beacon (1705), comm range (vslot24, 1718), own colony, border, a tube next to it
// on the surface unless the ground is impassable; surface (FUN_1020_deac): natural 1..3 or Dozed -> dig down (mode 1),
// impassable -> only Self-Destruct; underground (FUN_1020_df10): on a UG Air Shaft (106) -> down, on UG terrain -> the
// "Select Dig Direction" dialog (kind 4: 1 down, 2..5 sideways, 6 self-destruct). Reserves a Digger (vslot6), timer from
// the ground of both cells (vslot15 1020:e558 / FUN_1020_e4fa), works while state 2 (vslot14 1020:e628), completion
// FUN_1020_e08e: surface -> Surface Air Shaft 71 and UG Air Shaft 106 one level down; underground down -> 106 + 106 below;
// sideways -> the target cell (121 marker placed at the first step, FUN_1020_e294) is opened; self-destruct destroys the
// eight neighbours (FUN_1020_dca8) and the Digger. FUN_1028_ccd0 then reveals the 3x3 around the target.
// chooseMode is called for the dialog cases with the ground code (4 surface impassable, 6..9 underground) and returns
// the mode (0 = cancelled).
ActionCheck roboDig(SimContext& ctx, Colony& col, int a, int b, int level, int (*naturalTerrain)(int, int, int),
                    int (*chooseMode)(int ground));   // FUN_1030_2fac: from the planet (+0xc): <2 -> 4, <5 -> 3, <8 -> 2, else 1

// Robot jobs advance in SCConstruct (state 1 = working). Returns true when the tile finished and changed type.
bool stepRobotJob(SimContext& ctx, Tile& t);
void robotJobDestroyed(SimContext& ctx, Tile& job, MapCell& cell);   // C_1030_e036_dtor_2 (1030:dcf4): the job's robot comes back to its RoboCommand slot (sim.cpp)
void flushPuts(SimContext& ctx);                                     // apply ctx.pendingPuts / pendingReveals now (SCInternalPutBldg runs when queued)

} // namespace opsim
