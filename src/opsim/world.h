// opsim/world.h - in-memory world loaded from a .OPS save (lists 4 = colonies, 8 = sites so far)
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <algorithm>
#include "resources.h"
#include "savefile.h"
#include "rules.h"

namespace opsim {

struct ByteReader {
    const std::string& b; size_t pos, end;
    ByteReader(const std::string& bytes, size_t start, size_t size) : b(bytes), pos(start), end(start + size) {}
    bool ok() const { return pos <= end; }
    size_t left() const { return end > pos ? end - pos : 0; }
    int16_t  s16(); int32_t s32(); uint32_t u32();
    void     raw(void* dst, size_t n);
    std::string cstr();           // FUN_1008_7c6e: bytes until NUL
    void skip(size_t n) { pos += n; }
};

// Every world object starts with Obj_LoadHeader (FUN_1030_1730): two longs at +4 and +8.
struct ObjHeader { int32_t v4 = 0, v8 = 0; void read(ByteReader& r); };

// Colony+0xc: the colony's building list, C_1020_c834 (1020:c444; base C_1030_2044). Capacity (+0x10) entries of 6 bytes
// (cell id, key); a zero id is a free slot. The key is kColonyListKey[bldType of the cell's tile] (DS:0x4ea4) taken when the
// cell is inserted (Colony_vslot2 1038:52xx -> vslot3 1020:c5b4: BEFORE the building's tile exists, so a new cell gets key 0)
// and rewritten in place by Cell_SetTile (FUN_1030_7e5a -> FUN_1038_4b20 -> FUN_1020_c4f4). An insert marks the list dirty
// (+0x1c) and the next get / find (vslot1 1020:c54a, FUN_1020_c6de, FUN_1020_c4a8) sorts the whole capacity by key with the
// CRT qsort (FUN_1020_c6a4 -> FUN_1000_4aea, comparator FUN_1020_c7fa = key difference) - free slots (key 0) first. The qsort
// is not stable, so which of two same-key buildings (two AgriDomes, two Storages) comes first - and is debited first by
// Colony_Consume - is whatever the partitions leave; that is why it is ported literally (crtQsort).
// Everything that walks the list goes through begin()/end()/operator[], which sort first when dirty, as the original's getters do.
struct ColonyList {
    using Entry = std::pair<int32_t,int16_t>;
    mutable std::vector<Entry> e;                      // +0x18 items, size = capacity (+0x10)
    int32_t used = 0;                                  // +8 (entries ever taken; only tested != 0 before a sort)
    int32_t initial = 200, growth = 100;               // +0xc / +0x14: C_1020_c834(100, 200) in Colony_ctor_2; the loader uses max(n, 200)
    mutable bool dirty = false;                        // +0x1c
    mutable bool loadSort = false;                     // rebuild only: the loader's sort (vslot7) is deferred to the first use, so that a save nobody
                                                       // touched still round-trips byte for byte (the original re-saves TUTOR's list sorted: T0.OPS)
    void sort() const;                                 // FUN_1020_c6a4: qsort when there are items and used != 0; clears dirty
    void sortIfDirty() const { if (dirty || loadSort) sort(); }
    void finishLoad(uint32_t n);                       // FUN_1008_7548: n entries appended raw, capacity max(n, 200), then vslot7 (1020:c694) sorts
    bool contains(int32_t id) const;                   // Colony_vslot2's duplicate scan (get by index: sorts first)
    void insert(int32_t id, int16_t key);              // C_1020_c834_vslot3: first free slot (after a sort if dirty), grows by `growth`, marks dirty
    void setKey(int32_t id, int16_t key);              // FUN_1020_c4f4: find (sorts if dirty), key := table[type]; does NOT mark dirty
    size_t size() const { return e.size(); }
    bool empty() const { return e.empty(); }
    std::vector<Entry>::iterator begin() { sortIfDirty(); return e.begin(); }
    std::vector<Entry>::iterator end() { return e.end(); }
    std::vector<Entry>::const_iterator begin() const { sortIfDirty(); return e.begin(); }
    std::vector<Entry>::const_iterator end() const { return e.end(); }
    Entry& operator[](size_t i) { sortIfDirty(); return e[i]; }
    const Entry& operator[](size_t i) const { sortIfDirty(); return e[i]; }
};
extern const int16_t kColonyListKey[138];              // DS:0x4ea4: list key per building type (0 for type 0 = no tile)

// Colony_vslot4 (1038:6118). Field names are offsets in the original 0x21e-byte object.
struct Colony {
    ObjHeader hdr;
    ColonyList refs0c;                                 // FUN_1008_7548: n x (long, short)
    int32_t v10 = 0; int16_t v18 = 0, v1a = 0, v1c = 0; int32_t v1e = 0; int16_t v22 = 0, v24 = 0;
    int32_t stock[kResourceCount] = {};               // +0x26 .. per resource index: recomputed by SCSetup as the sum of this colony's building inventories (MapCell.m22)
    int32_t turn[kResourceCount] = {};                // +0xba .. this turn's commitments (Colony_GetStock = stock - turn)
    int32_t blkB[21] = {}, blkC[21] = {};             // +0x14e, +0x1a2 (index-remapped in v1 saves)
    struct Sub1f6 { uint8_t a[0x16c], b[0xc], c[0xc], d[0x18]; int16_t s1a8; int32_t l1aa; int32_t l170 = 0; int16_t s1ae = 0; } sub;  // FUN_1030_33f0
    std::string name;                                  // +0x1fa (heap string)
    int16_t v1fe = 0; int32_t colonyId = 0;            // +0x1fe, +0x200 (0x8000002 = none/rebel)
    int16_t v204 = 0, v206 = 0, v208 = 0, v20a = 0, v20c = 0, v20e = 0;
    int16_t v220 = 0; int32_t v222 = 0;                // version >= 2 only
    int16_t plague = 0, plagueCured = 0;               // +0x214 plague turns left, +0x216 people cured (Plague_Start/Tick 1038:362e/3698; not saved)
    bool read(ByteReader& r, int version);
};

// ColonyTech (vtable 1030:293c, "Site" in early notes; list 8, dcbSC13), one per colony, 0x3b2 bytes. Loader Site_vslot4
// (1030:232e): header + listener list + five fixed blocks. Tech ids 0..130 index the research trees
// (catalog/resources/research_trees.json): tech[] = points left (-1 = not yet started, 0 = researched),
// turns[] = turns left (ctor default 25), turnFlag[] = "counted this turn" (cleared by SCSetup).
struct ColonyTech {
    ObjHeader hdr; std::vector<int32_t> list0c;
    int16_t tech[131] = {};        // +0x10
    int16_t blk116[67] = {};       // +0x116 (0x86 bytes)
    int16_t aiTopics[5] = {};      // +0x19c: topics the AI researcher works on (+1 point/turn each when flag +0x152 is set)
    int16_t turns[131] = {};       // +0x1a6
    int16_t turnFlag[131] = {};    // +0x2ac
    bool read(ByteReader& r, int version);
};
using Site = ColonyTech;

// FUN_1008_7bc8: three shorts (a, b, c) -> FUN_1008_3e76(obj, c, (a<<16)|b): a packed position/value
struct Triple { int16_t a = 0, b = 0, c = 0; void read(ByteReader& r) { a = r.s16(); b = r.s16(); c = r.s16(); } };

// WList1Item_vslot4 (1030:5e70): star system
struct StarSystem {
    ObjHeader hdr; std::vector<int32_t> list0c;
    std::string name; Triple pos; std::vector<int16_t> planetIds;   // +10 count, +0xc array
    bool read(ByteReader& r, int version);
};
// WList2Item_vslot4 (1030:2c8a): planet
struct Planet {
    ObjHeader hdr; std::vector<int32_t> list0c;
    int16_t kind = 0; std::string name; Triple pos; int16_t sC = 0; int32_t lE = 0; uint8_t blk12[16] = {};
    std::vector<int16_t> siteIds; int16_t v14 = 0, v16 = 0, v18 = 0, v1a = 0;
    bool read(ByteReader& r, int version);
};
// FUN_1030_581e: landing site
struct LandingSite {
    ObjHeader hdr; std::vector<int32_t> list0c;
    int16_t siteIndex = 0, s2 = 0; std::string name; std::vector<Triple> entries; Triple pos; int16_t v1c = 0;
    // entries = the site's known ore deposits (site data +0x16/+0x1a). Site_GetData (1030:4782) also generates hidden
    // ones (+0x1c, 10% of the planet's deposit count) at new-game time for explorers to find. The rebuild preserves
    // the remaining list in optional section f0; original saves have no hidden-deposit data.
    std::vector<Triple> hidden;
    bool read(ByteReader& r, int version);
};

// FUN_1008_77cc: u16 n, then n x (short key, long value) -> a small keyed map (FUN_1020_ba3e / bb8a)
struct KeyedLongs {
    std::vector<std::pair<int16_t,int32_t>> e;
    void read(ByteReader& r) { int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { int16_t k = r.s16(); int32_t v = r.s32(); e.push_back({k, v}); } }
    // FUN_1020_bba4: a new key takes a free slot (key 0) or grows the table, and the table is sorted by key (FUN_1020_bc72, qsort on the key) -
    // so the entries are always in key order, with the free (key 0) slots first
    void insert(int16_t k, int32_t v) {
        bool placed = false;
        for (auto& x : e) if (x.first == 0) { x.first = k; x.second = v; placed = true; break; }
        if (!placed) e.push_back({k, v});
        std::stable_sort(e.begin(), e.end(), [](const std::pair<int16_t,int32_t>& a, const std::pair<int16_t,int32_t>& b) { return a.first < b.first; });   // the whole table, whatever order it was in
    }
};

// Shipment (C_1038_78de, 0x2a bytes): a truck load on the road (save section 0x17 list A, MonoTrain cargo, MonoStation
// waiting list). Shipment_Load 1038:774e / Shipment_Save 75ca, v >= 2 only, fields in disk order.
struct Shipment {
    std::vector<int32_t> route;         // +0x04 remaining waypoint cell ids (u32 n + n longs)
    int32_t source = 0;                 // +0x08 source cell id
    KeyedLongs load;                    // +0x0e multi-resource load (smelter / mine legs)
    int16_t res = 0, product = 0, luxury = 0;   // +0x0c single resource, +0x12 product (robot type), +0x14 luxury good
    int32_t qty = 0;                    // +0x16 units (a map: the total); 0 = delivered
    Triple pos;                         // +0x1a current position
    int32_t target = 0;                 // +0x20 current waypoint cell id
    int16_t mp = 0, trucks = 0, waiting = 0;   // +0x24 movement points, +0x26 trucks carrying it, +0x28 waiting at a MonoStation
    bool read(ByteReader& r);
};
// MonoTrain (C_1030_b932, 0x14 bytes; FUN_1030_b836 / b768): cell, position, direction 1..4, shipments on board
struct MonoTrain { int32_t cell = 0; Triple pos; int16_t dir = 0; std::vector<Shipment> cargo; bool read(ByteReader& r); };

// Tile_Load (1028:b81a). On disk (list 7, dcbSC12): u16 typeId (the loader reads it first to pick the class),
// then header (2 longs), 3 shorts (bldType/type2/type3), state, subState, w1a, then state-specific extras.
enum class TileExtras { NONE, ONE_SHORT, TWO_SHORTS, FACTORY, WAREHOUSE, DISMINE, LONG_V2, MONOSTATION, SMELTER, TEN_BYTES, LONG_SHORT, ROBOCMD, ROBODOZE, ROBODIG };
TileExtras tileExtrasForType(int typeId);
int remapTypeIdV1(int id);   // FUN_1008_73ea, applied to every saved type id when version < 2
int remapUnitTypeV1(int id); // FUN_1008_72bc: unit / product type ids and Colony.blkB/blkC indices in v1 files (swaps 4 and 5)

struct Tile {
    std::vector<int16_t> extra;         // subclass-specific trailing data, decoded by kind (see tileExtrasForType)
    std::vector<std::vector<int16_t>> items;   // factory queue / warehouse inventory records (5 shorts each)
    int16_t typeId = 0; ObjHeader hdr;
    int16_t bldType = 0, type2 = 0, type3 = 0, state = 0, subState = 0, w1a = 0;
    int16_t v14 = 0;                    // states 1-3: one short into +0x14
    int16_t buildProgress = 0;          // state 4: short into BldgBuildRec+0x94 (buildTurns slot)
    int16_t rt_a4 = 0, rt_a6 = 0, rt_a8 = 0, rt_aa = 0, rt_ac = 0;   // state 5: BldgOpsRec runtime shorts (rt_aa = current output rate)
    int32_t l20 = 0;                    // the long Shared_vslot4_1030_dec4 reads from v2 on (RoboDoze / RoboDig / RoboMine / RoboExplr; 0 in every save seen)
    int32_t spewCarry = 0;              // Tile+0x20 for Spew2/3: remainder carried between turns
    int32_t accA = 0, accB = 0;         // Smelters: Tile+0x20/+0x24 remainder accumulators (OreMinB -> PrecA halves, OreMinC -> PrecB thirds)
    KeyedLongs out;                     // Smelters: Tile+0x28 refined output waiting for trucks (saved as the SMELTER extras)
    // RoboCommand (Tile_RoboCmd_x2, 56/57): 10 robot slots of 12 bytes at Tile+0x20 (vslot4 1030:d72e / vslot3 d61c):
    // due = turn the robot wears out (registration turn + 200), type = robot/product id, flag (+0x26, 3 in v1 files;
    // FUN_1030_d340 sets 0 for ground robots 1-4/12, 1 otherwise), l28 = long (+0x28, unknown). cursor = Tile+0x98, the
    // next robot type to fetch from a Warehouse (FUN_1030_d0a8/d56a), not saved.
    struct RobotSlot { int32_t due = 0; int16_t type = 0, flag = 0; int32_t l28 = 0; } robots[10];
    int16_t robotCursor = 1;
    std::vector<Shipment> waiting;      // MonoStation (63) Tile+0x20: shipments waiting for a train (v >= 2)
    int16_t monoTrain = 0;              // monorail track +0x20: a train stands here (MonoTrain_Tick, for drawing; not saved)
    int16_t debris = 0;                 // RoboDoze +0x24: BLDGBLD col38 of a demolished building, delivered as sewage (not saved)
    int32_t owner1c = 0;                // Tile+0x1c: 0x8000001 for buildings the player sneaked into the rebel colony (RebelBuilder_SneakBuild; not saved)
    int16_t robotsAdopted = 0;          // DAT_1050_5812 (a global, written with every RoboCommand in v>=4 files)
    bool dead = false;                  // replaced during a SCConstruct pass (the original leaves a hole in its tile array); erased at the end of the pass, not saved
    bool read(ByteReader& r, int version, uint32_t* sessionRngState = nullptr);
};


// MapCell_init (1030:778c): one terrain grid cell (list 5, dcbSC10)
struct MapCell {
    ObjHeader hdr; Triple pos; int16_t v12 = 0, v14 = 0; int32_t v16 = 0;   // v16 = this cell's Tile id (0x07…), FUN_1030_73a8
    std::vector<int32_t> list1e; KeyedLongs m22, m26; int32_t tileRef2a = 0;   // tileRef resolved via FUN_1028_e1ec(world, id)
    int16_t v32 = 0, v34 = 0; std::vector<int32_t> list36;                      // version >= 2
    std::vector<std::vector<int16_t>> items3a, items3e;                         // version >= 2: two lists of 5-short records
    bool read(ByteReader& r, int version);
};

// Shared_vslot4_1028_b2c8: list 6 item = hdr + one remapped type id (14-byte objects)
struct ListSixItem { ObjHeader hdr; int16_t typeId = 0; bool read(ByteReader& r, int version); };
// C_1030_1cbc_vslot4 (g_MapHeader): hdr + listener list + u16 n + n shorts
struct MapHeader { ObjHeader hdr; std::vector<int32_t> list0c; std::vector<int16_t> ids; bool read(ByteReader& r, int version); };

// Subsystem 0x2b (Sub2B, ctor 1010:02e0), save section 06 (Sub2B_load 1010:0ad2 writes / 1010:0c7c reads): the colony
// newspaper. pending = (message id, colony id) items not yet read; Object_dtor_6 (1010:043a) ignores an item already
// pending. firstBirth/firstDeath (+0xe/+0x10) make messages 0xc and 0xd once-per-game ("First Baby Born",
// "Colonists Mourn First Death"). tail = the remaining shorts (UI enable states DS:0x0e28 / 0x0ea8), kept as read.
struct NewspaperState {
    bool loaded = false;
    std::vector<std::pair<int16_t, int32_t>> pending;
    int16_t firstBirth = 0, firstDeath = 0;
    // DS:0xe22 / 0xea2 button tables of subsystem 0x2b (FUN_1010_089e sets record n-1): the A.I. Interface buttons
    // 0x11c Diplomacy, 0x11d Trade, 0x11e Feature Naming, 0x120 Master Reports, 0x121 Evacuation, 0x122 News Briefs,
    // 0x123 Macromanagement, 0x125 Panic, 0x126 Help, 0x127 Launch Order (enabled flags), and the Macromanagement
    // buttons 0x1851, 0x1852, 0x1841. Saved after the stories: 10 shorts (+3 when version > 2).
    int16_t aiButtons[10] = { 1, 0, 0, 0, 0, 0, 1, 1, 1, 0 }, macroButtons[3] = { 0, 1, 1 };
    int16_t v1Slot0 = 0;                 // v1 files: the first saved short (the loader maps it to button 0, then overwrites it)
    std::vector<int16_t> tail;          // bytes after the button flags (none in the known files)
};

// The subsystems the original saves ahead of the world (FUN_1008_7006, DS:0x320): sections 01-05, 07 and (v>=2)
// 14-17. A loaded game keeps the bytes it read (written back verbatim) unless `generated` is set by a new game.
struct ShipRecord { int16_t code = 0, count = 0; };
struct GameState {
    bool generated = false;
    // 01 sub 8 (ship, ctor FUN_1010_95aa): cargo (+0xa), placeable on the planet (+0xe), rebels' share (+0x12),
    //    +0x1a colonist countdown active, +0x1c countdown (10), +0x1e colonists still aboard
    std::vector<ShipRecord> cargo, placeable, rebelShare; int16_t countdownOn = 0, countdown = 10, aboard = 0;
    int16_t landersUsedUp = 0, landersMoved = 0;          // +0x16 / +0x18 (not saved)
    // 02 sub 0x2f: current planet / star / site, the player's colony, colony positions (+0x2c.., cap +0x32)
    int32_t planetId = 0, starId = 0, siteId = 0, playerColonyId = 0; int16_t posCap = 0; std::vector<Triple> colonyPos;
    // 03 sub 0x35 (ctor FUN_1010_6700): buildable flag per type id, factory products, +0x148
    int16_t buildable[138] = {}, products[21] = {}; int16_t s148 = 0x33;
    bool availDirty = false;            // research changed section 03 in a loaded game: write it instead of the saved bytes
    uint32_t modelled = 0;              // bit n: section n of the loaded file re-serializes byte-identically, so it is written from this state
    // 04 sub 2: AI name (+0x68), player name (+0x6c), difficulty DAT_1050_13ae, automatic trucking (+0x82, v>=2)
    std::string aiName, playerName; int16_t difficulty = 0, trucking = 1;
    // 05 sub 0x2d: three shorts of unknown meaning (ctor: 0, 4, 0)
    int16_t s2d[3] = { 0, 4, 0 };
    // 07 sub 9: satellites and probes, codes 0x83..0x89 (count, deployed)
    int16_t satCount[7] = {}, satDeployed[7] = {};
    // 14 sub 0x3b diplomacy relation records (Sub3B save 1008:e5da / load e70e, v >= 2): colonies A/B (symmetric),
    // state (1 trade agreement, 2 broken by the player, 3 hostile), turn of the last change, "re-opened before" flag
    struct DiploRec { int32_t a = 0, b = 0; int16_t state = 0; int32_t turn = 0; int16_t flag = 0; };
    std::vector<DiploRec> diplo;
    // 15 sub 0x3f +0xe (Build in Rebel Colony: busy until this turn); 16 sub 0x40 (+0x22 and the AI builder records)
    int32_t s3fE = 0; int16_t s40_22 = 0;
    struct AiBuilder { std::string name; int16_t on = 0; int32_t colonyId = 0; int16_t track = 0; int16_t step = 0; };
    std::vector<AiBuilder> aiBuilders;
    // not saved: sub 6 probe targets (+0x4e, +0x28 probes left), sub 0x36 destination star, sub 0x39 planet slot
    std::vector<int> probeTargets; int probesLeft = 4; int destinationStar = 0; int planetSlot = 0;
    // sub 0x2c (class 1008:ec00, not saved): the editor interview. +0xa answer (1..5, 0 = none), +0xc turn it is due;
    // interviewRequested = the WM_COMMAND 0x106 FUN_1028_76da posts (the host opens dialog 459 and calls interviewAnswer)
    int16_t interviewAnswer = 0; int32_t interviewTurn = 0; bool interviewRequested = false;
    int satIndex(int code) const { return code >= 0x83 && code <= 0x89 ? code - 0x83 : -1; }
    int cargoCount(int code) const { for (auto& r : cargo) if (r.code == code) return r.count; return 0; }
    int placeableCount(int code) const { for (auto& r : placeable) if (r.code == code) return r.count; return 0; }
};

struct World {
    GameState game;
    NewspaperState newspaper;           // dcbSC06
    int32_t turnCounter = 0;            // World+0 (long) in the original; used by Tile_PayConstructionStep tier skipping
    int32_t globals36[9] = {};         // dcbSC09: the 36-byte block at DAT_1050_5736
    int32_t mapHdrA = 0; int16_t mapHdrB = 0; MapHeader mapHeader;   // dcbSC0a: mapHdrA = World+0 = the turn counter (loaded into turnCounter)
    int32_t sec0b[2] = {};             // dcbSC0b (8 bytes)
    std::vector<ListSixItem> listSix;  // dcbSC11
    std::vector<MapCell>     mapCells;      // dcbSC10
    std::vector<Tile>        tiles;         // dcbSC12
    std::vector<StarSystem>  starSystems;   // dcbSC0c
    std::vector<Planet>      planets;       // dcbSC0d
    std::vector<LandingSite> landingSites;  // dcbSC0e
    int version = 0;
    std::vector<Colony> colonies;   // dcbSC0f
    std::vector<Site>   sites;      // dcbSC13
    // dcbSC17 (DAT_1050_5a64, Load_Section23_TwoLists 1038:7c02, v >= 2): trucks on the road and monorail trains
    std::vector<Shipment> shipments; std::vector<MonoTrain> trains; bool transportLoaded = false;
    std::string log;
    // Runtime only: constructor RNG state handed to the next SimContext; never serialized in .OPS.
    uint32_t loadRngState = 1;
    bool load(const SaveFile& sv, uint32_t sessionRngState = 1);
    // FUN_1030_5c8a: next id of a tag; keeps the saved counters (section 09) ahead of every id in use
    int32_t allocId(int tag);          // FUN_1030_5c8a: the lowest free slot of the class array when its hole flag is set, else counter + 1
    uint8_t holeFlag[9] = {};           // ObjArray+4 per class: set when an object is removed (FUN_1030_13f6), cleared when a free-slot search fails (FUN_1030_12ca); 0 after a load
};

} // namespace opsim
