// opsim/newgame.h - building a World from nothing (catalog/newgame_map.md): cmd 0xcb (FUN_1008_087e) and the
// SCSelect / SCGenKids turns of the New Game screens, the Seed landing (SCPutBldg 1028:93d4 -> FUN_1028_9624) and the
// seed base (Tile_Seed_stepConstruct 1028:2e40).
#pragma once
#include <functional>
#include <string>
#include "sim.h"

namespace opsim {
Colony newColony(World& w, int32_t siteId, int32_t owner, int difficulty);   // Colony_ctor_2 1038:3222 defaults

// DS:0x51b8: the 21 stars (index 1..21)
struct StarRec { int nameId; const char* name; int count; int a, b, c; int tpl[4]; };
extern const StarRec kStars[22];
// DS:0x5332: planet templates 1..10
struct PlanetTpl { int kind; int32_t l18; int16_t s8[8]; int nAvail, lo, hi, site0; const char* terrain; const char* background; };
extern const PlanetTpl kPlanetTpls[11];
// Star Selection control id 0x1a0..0x1b4 -> world star index (FUN_1008_d818)
int starForControl(int controlId);
// FUN_1030_2f1a deposit count range by planet kind; FUN_1030_2fac max dig depth
bool depositRange(int kind, int& lo, int& hi);
int maxDigDepth(int kind);

// Step 1 (cmd 0xcb): empty world, ColonyTech 0x08000001/0x08000002, MapHeader 0xff000001 and the 21 stars; turn 0.
// Also the fresh subsystems (sub 0x35 availability, sub 8/9, 0x2d ...). The world is saved as version 4.
void newWorld(World& w);
// Step 4 (Destination, FUN_1038_bc30): SCSelect(0x01000000 + star): the other stars go, the star's planets are made
// (random site lists, RNG order: per planet the count, then the picks).
void selectStar(SimContext& ctx, int starIndex);
// Step 6 (Orbital Launch 0x16e): SCSelect(0x02000000 + slot): the other planets go and the planet's landing sites are
// made with their deposits. siteSize(mapIndex, w, h) gives the site picture size (5nn.bmp).
void selectPlanet(SimContext& ctx, int planetSlot, const std::function<bool(int, int&, int&)>& siteSize);
// The planet template of the current planet (ResLibr+0xe82: terrain sheet / background), 0 if none
int currentPlanetTemplate(const World& w);

// Seed placement check (Tile_Seed_vslot7 1028:2c28): result ids as actions.h (1720 border, 1704 terrain)
int canPlaceSeed(SimContext& ctx, int32_t siteId, int a, int b, int (*naturalTerrain)(int, int, int));
// SCPutBldg of the Seed Lander: colony 0x04000001 + Seed (state 4, completes at the next SCConstruct), trip losses,
// colonists aboard, the other landing sites pruned, the rebels' Seed at a random spot (colony 0x04000002).
bool placeSeed(SimContext& ctx, int32_t siteId, int a, int b, int (*naturalTerrain)(int, int, int));
// Called by SCConstruct when a Seed (10) becomes operational: the seed base around it (FUN_1028_2f18 / 3246).
void seedCompleted(SimContext& ctx, Tile& seed);
// Tile_SeedCommand_vslot14 (type 11 completes): landers become placeable (FUN_1010_9794), life support counter.
void seedCommandCompleted(SimContext& ctx, Tile& cmd);
// Lander placement (types 62 Colonist Lander / 65 Cargo Lander, and the ship buildings 18/19 once landed):
// within 5 cells of the Seed (1717), takes one from the placeable list (FUN_1010_988c).
int placeLander(SimContext& ctx, Colony& col, int typeId, int a, int b, int level, int (*naturalTerrain)(int, int, int));
// Colonist Lander / Cargo Lander completion (FUN_1020_cefc / cac2)
void landerCompleted(SimContext& ctx, Tile& t);

} // namespace opsim
