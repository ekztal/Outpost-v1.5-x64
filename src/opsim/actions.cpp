#include <cstring>
#include "actions.h"
#include "newgame.h"
#include "diplomacy.h"
#include "typesets.h"
#include <algorithm>
#include <cstdlib>
#include <map>

namespace opsim {

const char* actionMessage(int r) {
    switch (r) {
    case ACT_OK: return "OK";
    case ACT_OCCUPIED: return "There is already a building at that location.";
    case ACT_BAD_TERRAIN: return "That is not possible on this terrain.";
    case ACT_NOT_HERE: return "You may not place a tile at this location.";
    case ACT_TOO_CLOSE_COMMAND: return "This is too close to an existing Command Center.";
    case ACT_OTHER_SITE: return "An orbital freighter is required for access to additional sites.";
    case ACT_CANT_DOZE_CONSTRUCTION: return "A building under construction cannot be bulldozed.";
    case ACT_CANT_DOZE_COMMAND: return "A Command Center cannot be bulldozed.";
    case ACT_OUT_OF_RANGE: return "Out of communications range by %d spaces.";
    case ACT_OTHER_COLONY: return "You may not doze another colonies buildings.";
    case ACT_BORDER: return "Dangerous Terrain";
    case ACT_NO_TUBE: return "The building must be connected to a tube or another building.";
    case ACT_NO_ROBOT: return "No robot of that kind is available.";
    case ACT_DIG_BEACON: return "A RoboDigger cannot be placed on a mining beacon.";
    case ACT_NO_DIRECTION: return "No digging direction was chosen.";
    case ACT_NO_BEACON: return "A RoboMiner must be placed on a mining beacon or an existing mine.";
    case ACT_BEACON_UNDERGROUND: return "Mining beacons are only found on the surface.";
    case ACT_TOO_DEEP: return "The mine cannot be dug any deeper.";
    case ACT_CANT_DOZE_ROBOT: return "A robot cannot be bulldozed.";
    case ACT_CANCELLED: case ACT_SILENT: return "";
    default: return "That cannot be built.";
    }
}

static MapCell* cellAt(SimContext& ctx, int a, int b, int level) {
    for (auto& m : ctx.w.mapCells) if (m.pos.a == a && m.pos.b == b && m.pos.c == level) return &m;
    return nullptr;
}

int terrainAt(SimContext& ctx, int a, int b, int level, int (*natural)(int, int, int)) {
    MapCell* m = cellAt(ctx, a, b, level);
    if (!m) return natural ? natural(a, b, level) : (level == 0 ? 1 : 7);
    Tile* t = ctx.ix.tile(m->v16);
    if (!t) return m->v14;
    switch (t->bldType) {                                   // FUN_1028_c7b6
    case 1: case 2: case 3: case 4: case 5: return t->bldType;
    case 6: return 7; case 7: return 8; case 8: return 9; case 9: return 6;
    default: return 0;
    }
}

static int mapW(SimContext& ctx) { for (auto& s : ctx.w.landingSites) if (s.pos.a > 0) return s.pos.a; return 300; }
static int mapH(SimContext& ctx) { for (auto& s : ctx.w.landingSites) if (s.pos.b > 0) return s.pos.b; return 150; }

static bool isTube(int type, int axis, int level) {     // FUN_1028_c5a6: XPipe either way, LPipe on the b axis, RPipe on a
    int any = level > 0 ? 0x7f : 0x7a;
    if (level > 0) axis = axis == 0x7b ? 0x7e : 0x7d;
    return type == any || type == axis;
}

// Tile vslot23 (1028:c64a): one of the four neighbours must be a tube of the right axis
static bool tubeAdjacent(SimContext& ctx, int a, int b, int level) {
    struct { int da, db, axis; } n[4] = { {0, -1, 0x7b}, {0, 1, 0x7b}, {-1, 0, 0x7c}, {1, 0, 0x7c} };
    for (auto& d : n) {
        MapCell* m = cellAt(ctx, a + d.da, b + d.db, level); if (!m) continue;
        Tile* t = ctx.ix.tile(m->v16); if (t && isTube(t->bldType, d.axis, level)) return true;
    }
    return false;
}
// FUN_1028_297c: a neighbour a tube may connect to - a cell holding a building (not natural terrain: FUN_1028_c7b6 == 0) whose type is
// not a Beacon 16, an ActiveMine 51 / 52, a Colonist Lander 62, a Cargo Lander 65, Destroyed 72..74, a road 76..78, a UG mine / shaft 96..99,
// 110, or a robot job 115..121.
static bool pipeConnectable(SimContext& ctx, int a, int b, int level) {
    MapCell* m = cellAt(ctx, a, b, level); if (!m) return false;
    Tile* t = ctx.ix.tile(m->v16); if (!t || t->bldType <= 9) return false;
    int ty = t->bldType;
    if (ty == 16 || ty == 51 || ty == 52 || ty == 62 || ty == 65 || (ty >= 72 && ty <= 74) || (ty >= 76 && ty <= 78) || (ty >= 96 && ty <= 99) || ty == 110 || (ty >= 115 && ty <= 121)) return false;
    return true;
}
// Tile_XPipe_x6_vslot23 (1028:2844), the tubes' placement rule: a neighbour that is a tube of the right axis (FUN_1028_c5a6) or a connectable building
static bool pipeAdjacent(SimContext& ctx, int a, int b, int level) {
    struct { int da, db, axis; } n[4] = { {0, -1, 0x7b}, {0, 1, 0x7b}, {-1, 0, 0x7c}, {1, 0, 0x7c} };
    for (auto& d : n) {
        MapCell* m = cellAt(ctx, a + d.da, b + d.db, level); if (!m) continue;
        Tile* t = ctx.ix.tile(m->v16); if (t && isTube(t->bldType, d.axis, level)) return true;
        if (pipeConnectable(ctx, a + d.da, b + d.db, level)) return true;
    }
    return false;
}

static const int16_t kNewColonyStock[37] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100, 100, 100, 100, 40, 40, 70, 50, 50, 30, 30, 30, 0, 100, 0, 0, 0, 0, 0, 0 };   // DS:0x57c4
static int freeRobots(const Colony& c, int type) { return c.blkB[type] - c.blkC[type]; }   // FUN_1038_53ba
bool newColonyAffordable(SimContext& ctx, Colony& p) {                    // FUN_1030_8f04
    (void)ctx;
    for (int t = 1; t <= 4; ++t) if (freeRobots(p, t) <= 1) return false;
    int32_t mpg = colonyAvailable(p, R_MPG);
    for (int r = 0; r < 37; ++r) {
        int need = kNewColonyStock[r]; if (need <= 0) continue;
        if (colonyAvailable(p, r) < need) { if (r > 0x1c) return false; if (mpg < need) return false; mpg -= need; }
    }
    return true;
}
static ActionCheck canPlaceCommand(SimContext& ctx, Colony& col, int a, int b, int level, int (*natural)(int, int, int)) {   // 1030:c52e
    ActionCheck r;
    if (level != 0) { r.result = ACT_BAD_TERRAIN; return r; }
    if (!(b > 1 && a > 1 && b < mapH(ctx) - 1 && a < mapW(ctx) - 1)) { r.result = ACT_BORDER; return r; }   // FUN_1028_c314
    if (cellAt(ctx, a, b, 0)) { r.result = ACT_SILENT; return r; }                                       // an existing cell: refused, no message
    int ter = terrainAt(ctx, a, b, 0, natural);
    if (ter == 0 || ter == 4) { r.result = ACT_BAD_TERRAIN; return r; }
    for (auto& c : ctx.w.colonies) {
        MapCell* cc = ctx.ix.cell(c.v10);
        if (!cc || cc->hdr.v8 != col.hdr.v8) { r.result = ACT_OTHER_SITE; return r; }                      // FUN_1030_bcde < 0
        if (std::abs(cc->pos.a - a) + std::abs(cc->pos.b - b) < 31) { r.result = ACT_TOO_CLOSE_COMMAND; return r; }
    }
    return r;
}

ActionCheck canPlaceBuilding(SimContext& ctx, Colony& col, int typeId, int a, int b, int level, int (*natural)(int, int, int)) {
    ActionCheck r;
    if (typeId == 55) return canPlaceCommand(ctx, col, a, b, level, natural);
    if (typeId <= 9 || typeId >= ctx.tables.typeCount()) { r.result = ACT_UNKNOWN_TYPE; return r; }
    if (typeId == 110) { r.result = ACT_SILENT; return r; }  // Tile_UGGeoTherm_vslot7 (1028:567c): unconditional refusal
    bool ug = typeSetContains(typeId, TS_AllUnderground);
    if ((level > 0) != ug) { r.result = ACT_BAD_TERRAIN; return r; }
    int ter = terrainAt(ctx, a, b, level, natural);
    if (ter == 0) { r.result = ACT_OCCUPIED; return r; }
    if (ter != (level > 0 ? 6 : 5)) { r.result = ACT_BAD_TERRAIN; return r; }            // must be bulldozed first
    // Tile_vslot24 (1028:c522): Manhattan distance to the colony's Command Center (Colony+0x10) at most 30
    if (MapCell* cmd = ctx.ix.cell(col.v10)) {
        int d = std::abs(cmd->pos.a - a) + std::abs(cmd->pos.b - b);
        if (d > 30) { r.result = ACT_OUT_OF_RANGE; r.extra = d - 30; return r; }
    }
    bool tube = typeSetContains(typeId, TS_Pipes) || typeSetContains(typeId, TS_UGPipes);
    if (tube ? !pipeAdjacent(ctx, a, b, level) : (!typeSetContains(typeId, TS_TerrainAndNonTubed) && !tubeAdjacent(ctx, a, b, level))) { r.result = ACT_NO_TUBE; return r; }   // vslot23: tubes connect to a tube or a building too
    // FUN_1028_c314: not within two cells of the map edge
    if (!(b > 1 && a > 1 && b < mapH(ctx) - 1 && a < mapW(ctx) - 1)) { r.result = ACT_BORDER; return r; }
    return r;
}

template <class T> static int32_t nextId(const std::vector<T>& v, int tag) {
    int32_t mx = 0; for (auto& o : v) mx = std::max(mx, o.hdr.v4 & 0xffffff); return (tag << 24) | (mx + 1);
}

static Tile& newTile(SimContext& ctx, MapCell& m, int typeId) {
    Tile t; t.hdr.v4 = ctx.w.allocId(0x07); t.hdr.v8 = m.hdr.v4; t.typeId = (int16_t)typeId; t.bldType = (int16_t)typeId;
    if (typeId == 35 || typeId == 36) t.spewCarry = ctx.rand(0, typeId == 35 ? 5 : 2);   // FUN_1028_3fa2 (Spew ctor, put path): Tile+0x20 = rand(0, div / 2); plain Spew draws nothing
    ctx.w.tiles.push_back(t);
    return ctx.w.tiles.back();
}

static MapCell& cellFor(SimContext& ctx, Colony& col, int a, int b, int level, int ter) {
    if (MapCell* m = cellAt(ctx, a, b, level)) return *m;
    MapCell m; m.hdr.v4 = ctx.w.allocId(0x05);
    for (auto& s : ctx.w.landingSites) { m.hdr.v8 = s.hdr.v4; break; }
    m.pos.a = (int16_t)a; m.pos.b = (int16_t)b; m.pos.c = (int16_t)level;
    m.v12 = (int16_t)(level > 0 ? (ter >= 7 ? ter : 7) : (ter >= 1 && ter <= 4 ? ter : 1));   // natural terrain
    m.v14 = (int16_t)ter; m.tileRef2a = col.hdr.v4;
    ctx.w.mapCells.push_back(m);
    return ctx.w.mapCells.back();
}

static int16_t colonyListKey(const Tile* t) { int ty = t ? t->bldType : 0; return ty >= 0 && ty < 138 ? kColonyListKey[ty] : 0; }
// Colony_vslot2 (1038:52xx): the cell joins the colony's building list unless it is there already. The put (C_1028_8d8e_load
// 1028:8920, FUN_1028_9624) calls it BEFORE the building's tile exists, so the entry's key is that of the cell's current tile
// (0 for a brand-new cell, 35 for natural ground); Cell_SetTile then rewrites it in place (cellTileSet).
static void addToColony(SimContext& ctx, Colony& col, MapCell& m) {
    if (col.refs0c.contains(m.hdr.v4)) return;
    col.refs0c.insert(m.hdr.v4, colonyListKey(ctx.ix.tile(m.v16)));
}
// Cell_SetTile (FUN_1030_7e5a): cell +0x16 = tile, and when the cell belongs to a colony FUN_1038_4b20 -> FUN_1020_c4f4 sets
// its list entry's key from the tile's type (in place; the list is not re-sorted until the next insert)
static void cellTileSet(SimContext& ctx, MapCell& m, const Tile& t) {
    m.v16 = t.hdr.v4;
    if (Colony* c = ctx.ix.colony(m.tileRef2a)) c->refs0c.setKey(m.hdr.v4, colonyListKey(&t));
}

static void tokamakPlaced(SimContext& ctx, int32_t siteId, int32_t colonyId, int typeId, int a, int b, int level, int (*natural)(int, int, int));
// FUN_1028_9624 (type 0x37 on a new cell) + Tile_SeedCommand_vslot6 (1030:c2fa)
static ActionCheck placeCommand(SimContext& ctx, Colony& parentIn, int a, int b, int ter) {
    ActionCheck r; int32_t parentId = parentIn.hdr.v4, site = parentIn.hdr.v8;
    ctx.w.colonies.push_back(newColony(ctx.w, site, 0x08000001, ctx.difficulty ? ctx.difficulty : ctx.w.game.difficulty));
    int32_t newId = ctx.w.colonies.back().hdr.v4;
    ctx.ix.build(ctx.w);
    Colony& nc = *ctx.ix.colony(newId);
    MapCell& m = cellFor(ctx, nc, a, b, 0, ter); int32_t cellId = m.hdr.v4; m.hdr.v8 = site;
    nc.v10 = cellId;
    ctx.w.game.colonyPos.push_back({ (int16_t)a, (int16_t)b, 0 });              // FUN_1018_0196 (sub 0x2f +0x2c list)
    m.tileRef2a = newId; addToColony(ctx, nc, m);                                // Colony_vslot2 before the tile exists (key 0)
    Tile& nt = newTile(ctx, m, 55); cellTileSet(ctx, m, nt);                     // Cell_SetTile: key 13
    nt.extra = { (int16_t)(parentId & 0xffff), (int16_t)((uint32_t)parentId >> 16), 0 };   // Tile+0x20 = parent colony, +0x24 fuel
    ctx.ix.build(ctx.w);
    MapCell* mc = ctx.ix.cell(cellId); Tile* t = ctx.ix.tile(mc->v16); Colony* np = ctx.ix.colony(newId); Colony* parent = ctx.ix.colony(parentId);
    t->type2 = 66; t->type3 = 74; t->state = 4; t->subState = 0; t->w1a = 0;
    t->buildProgress = (int16_t)std::max<int>(1, ctx.tables.build[55].buildTurns);
    mc->tileRef2a = newId; mc->v14 = 5;
    for (int i = 17; i < 37; ++i) np->turn[i] += ctx.tables.build[55].cost[i];   // Tile_vslot6 for the new colony
    if (parent) {
        int32_t ages[91] = {}; colonyPopTake(ctx, *parent, 3, 2, ages); colonyPopAdd(*np, ages);   // Sim_PopLeaving_2(band 3, 2)
        std::memcpy(np->sub.b, parent->sub.b, sizeof np->sub.b); std::memcpy(np->sub.c, parent->sub.c, sizeof np->sub.c);
        for (int res = 0x11; res < 0x25; ++res) {
            int amount = kNewColonyStock[res]; if (amount <= 0) continue;
            colonyDeduct(ctx, *parent, colonyAvailable(*parent, res) < amount ? R_MPG : res, amount);   // MPG stands in
            bool f = false; for (auto& e : mc->m22.e) if (e.first == res) { e.second += amount; f = true; }
            if (!f) mc->m22.insert((int16_t)res, amount);
            colonyAddStock(*np, res, amount);
        }
        for (int type = 1; type <= 4; ++type) {
            for (int k = 0; k < 2; ++k) { ListSixItem u; u.hdr.v4 = ctx.w.allocId(0x06); u.hdr.v8 = cellId; u.typeId = (int16_t)type; ctx.w.listSix.push_back(u); mc = ctx.ix.cell(cellId); mc->list1e.push_back(u.hdr.v4); }   // FUN_1030_7c50
            if (type == 4) { mc = ctx.ix.cell(cellId); mc->v34 = (int16_t)(mc->v34 + 2); }
            ctx.ix.build(ctx.w); parent = ctx.ix.colony(parentId);
            colonyRemoveAsset(ctx, *parent, 2, type);                                  // FUN_1038_44d8
        }
        ctx.post2B(7, parentId);
    }
    ctx.w.game.playerColonyId = newId;                                          // FUN_1010_ed22: the new colony is current
    ctx.ix.build(ctx.w);
    ctx.events.push_back("a new colony was founded at " + std::to_string(a) + "," + std::to_string(b));
    rebelMirror(ctx, 55);                                               // SCPutBldg calls the rebel response after founding the colony too
    return r;
}
ActionCheck placeBuilding(SimContext& ctx, Colony& col, int typeId, int a, int b, int level, int (*natural)(int, int, int), int command) {
    ActionCheck r = canPlaceBuilding(ctx, col, typeId, a, b, level, natural);
    if (r.result != ACT_OK) return r;
    int ter = terrainAt(ctx, a, b, level, natural);
    if (typeId == 55) return placeCommand(ctx, col, a, b, ter);
    MapCell& m = cellFor(ctx, col, a, b, level, ter);
    int32_t cellId = m.hdr.v4;
    Tile* t = ctx.ix.tile(m.v16);
    m.tileRef2a = col.hdr.v4; addToColony(ctx, col, m);                        // Colony_vslot2 before the tile (key of the ground tile / 0)
    if (!t || t->bldType > 9) { Tile& nt = newTile(ctx, m, typeId); m.v16 = nt.hdr.v4; }
    else { t->typeId = t->bldType = (int16_t)typeId; }
    ctx.ix.build(ctx.w);
    MapCell* mc = ctx.ix.cell(cellId); t = ctx.ix.tile(mc->v16);
    cellTileSet(ctx, *mc, *t);                                                  // Cell_SetTile: key of the building type
    bool tube = typeSetContains(typeId, TS_Pipes) || typeSetContains(typeId, TS_UGPipes);
    bool road = typeSetContains(typeId, TS_Roads);
    t->type2 = (int16_t)(tube ? typeId : road ? typeId - 9 : (level > 0 ? 107 : 66));   // Const / UGConst sprite while building; a road's own (C_1030_dc2e_ctor: 76..78 -> 67..69)
    t->type3 = (int16_t)(level > 0 ? 113 : 74);                                // what remains when destroyed
    t->state = 4; t->subState = 0; t->w1a = 0;
    if (command && (typeSetContains(typeId, TS_Police) || typeSetContains(typeId, TS_UGPolice)))
        t->extra.assign(1, (int16_t)command);                                  // Tile+0x20 = the placement dialog's Benevolent (2) / Hostile (1), as Tile_Cops_x4_wndProc writes it (1020:d460)
    t->buildProgress = (int16_t)std::max<int>(1, ctx.tables.build[typeId].buildTurns);
    // (a tube is built like anything else - state 4 for its one BLDGBLD turn - but its construction sprite is the pipe itself, so it looks
    //  placed at once; the original's own SCInternalPutBldg leaves an LPipe at state 4 / progress 1 / type2 123: New Game turn 16 vs the rebuild)
    mc->tileRef2a = col.hdr.v4; mc->v14 = (int16_t)(level > 0 ? 6 : 5);
    for (int i = 17; i < 37; ++i) col.turn[i] += ctx.tables.build[typeId].cost[i];   // Tile_vslot6: reserve the first step
    if (typeId >= 19 && typeId <= 21) tokamakPlaced(ctx, mc->hdr.v8, col.hdr.v4, typeId, a, b, level, natural);
    rebelMirror(ctx, typeId);                                       // SCPutBldg onQueue -> FUN_1028_9600
    return r;
}

static int idleDozers(SimContext& ctx, Colony& col) {
    int busy = 0;
    for (auto& t : ctx.w.tiles) if ((t.bldType == 115 || t.bldType == 119) && t.state == 1) if (MapCell* m = ctx.ix.cell(t.hdr.v8)) if (m->tileRef2a == col.hdr.v4) busy++;
    return col.blkB[1] - busy;
}
ActionCheck bulldoze(SimContext& ctx, Colony& col, int a, int b, int level, int (*natural)(int, int, int), bool (*confirm)()) {
    ActionCheck r;
    // Tile_RoboDoze_x2 vslot7: only natural terrain that is not already Dozed, inside the map, own colony
    if (!(b > 1 && a > 1 && b < mapH(ctx) - 1 && a < mapW(ctx) - 1)) { r.result = ACT_BORDER; return r; }
    int ter = terrainAt(ctx, a, b, level, natural);
    if (ter == 0) {
        MapCell* m = cellAt(ctx, a, b, level); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
        if (!m || !t) { r.result = ACT_OCCUPIED; return r; }
        if (m->tileRef2a != col.hdr.v4) { r.result = ACT_OTHER_COLONY; return r; }
        switch (t->bldType) {
            case 62: case 65: if (t->state == 4) { r.result = ACT_CANT_DOZE_CONSTRUCTION; return r; } break;   // landers still coming down
            case 66: case 75: case 107: r.result = ACT_CANT_DOZE_CONSTRUCTION; return r;
            case 11: case 55: r.result = ACT_CANT_DOZE_COMMAND; return r;
            case 115: case 116: case 117: case 118: case 119: case 120: case 121: r.result = ACT_CANT_DOZE_ROBOT; return r;
            case 16: case 110: r.result = ACT_SILENT; return r;
            default: break;
        }
        // (no state check: Tile_RoboDoze_x2 vslot7 1020:ea20 dozes a destroyed building (state 7) like any other - vslot9 again, SCKillBldg)
        if (idleDozers(ctx, col) <= 0) { r.result = ACT_NO_ROBOT; return r; }   // vslot6 1020:e9d4 reserves a Dozer
        if (confirm && !confirm()) { r.result = ACT_CANCELLED; return r; }
        int32_t cellId = m->hdr.v4;
        int16_t debris = ctx.tables.build[t->bldType].col38;
        addToColony(ctx, col, *m);                                 // Colony_vslot2 (the cell is in the list already; kept for the order's sake)
        destroyTile(ctx, *t);                                      // vslot9: cell stock/units lost; a Tokamak takes its UG half along
        m->m22.e.clear(); m->list1e.clear();                       // FUN_1030_7296 / 730a
        if (t->bldType == 63) monoStationRemoved(ctx.w, cellId);
        t->dead = true;                                            // SCKillBldg (C_1030_e62e) queued: the old tile object goes at priority 1000 of the next turn
        m->v16 = 0;
        Tile& nt = newTile(ctx, *m, level > 0 ? 119 : 115); m->v16 = nt.hdr.v4;
        ctx.ix.build(ctx.w);
        MapCell* mc = ctx.ix.cell(cellId); Tile* dz = ctx.ix.tile(mc->v16);
        cellTileSet(ctx, *mc, *dz);                                // Cell_SetTile: key 35
        dz->type2 = dz->bldType; dz->type3 = (int16_t)(level > 0 ? 6 : 5); dz->state = 1; dz->v14 = 1;   // ground already 5/6: one turn
        dz->debris = debris;
        mc->v14 = (int16_t)(level > 0 ? 6 : 5);
        col.blkC[1]++;                                             // vslot6 1020:e9d4: FUN_1038_57dc(colony, 1, 1) reserves the Dozer
        ctx.events.push_back("Building demolished at " + std::to_string(a) + "," + std::to_string(b));
        return r;
    }
    if (ter == 4 || ter == 5 || ter == 6 || ter == 9) { r.result = ACT_BAD_TERRAIN; return r; }
    if (idleDozers(ctx, col) <= 0) { r.result = ACT_NO_ROBOT; return r; }   // idle dozers: unit type 1 count minus running RoboDoze jobs
    MapCell& m = cellFor(ctx, col, a, b, level, ter);
    int32_t cellId = m.hdr.v4;
    m.tileRef2a = col.hdr.v4; addToColony(ctx, col, m);                 // Colony_vslot2 before the job tile (key of the ground tile / 0)
    Tile& nt = newTile(ctx, m, level > 0 ? 119 : 115); m.v16 = nt.hdr.v4;
    ctx.ix.build(ctx.w);
    MapCell* mc = ctx.ix.cell(cellId); Tile* t = ctx.ix.tile(mc->v16);
    cellTileSet(ctx, *mc, *t);                                         // Cell_SetTile: key 35
    t->type2 = t->bldType; t->type3 = (int16_t)ter; t->state = 1;
    switch (mc->v14) { case 2: case 7: t->v14 = 2; break; case 3: case 8: t->v14 = 3; break; case 5: case 6: t->v14 = 1; break; default: t->v14 = mc->v14; }   // vslot15
    if (t->v14 < 1) t->v14 = 1;
    col.blkC[1]++;                                                     // vslot6 1020:e9d4: FUN_1038_57dc(colony, 1, 1) reserves the Dozer
    return r;
}

// Tokamak vslot6 (1028:4db2, set 41): an MShipTokamak comes off the ship (FUN_1010_988c: the placeable list), the site's
// dug depth grows to level+1 and SCInternalPutBldg puts the underground half (UGTokamak 0x62) one level below
static void tokamakPlaced(SimContext& ctx, int32_t siteId, int32_t colonyId, int typeId, int a, int b, int level, int (*natural)(int, int, int)) {
    GameState& g = ctx.w.game;
    if (typeId == 19) for (auto it = g.placeable.begin(); it != g.placeable.end(); ++it)
        if (it->code == 0x13) { if (--it->count <= 0) { g.placeable.erase(it); if (g.placeable.empty()) g.landersUsedUp = 1; } break; }
    for (auto& l : ctx.w.landingSites) if (l.hdr.v4 == siteId && l.v1c < level + 1) l.v1c = (int16_t)(level + 1);   // FUN_1030_5b3e
    internalPutBldg(ctx, siteId, colonyId, 98, a, b, level + 1, false, natural, 0);
    revealAround(ctx, siteId, colonyId, a, b, level + 1, natural);                                                     // FUN_1028_ccd0
}
int32_t internalPutBldg(SimContext& ctx, int32_t siteId, int32_t colonyId, int typeId, int a, int b, int level,
                        bool terrainOnly, int (*natural)(int, int, int), int ctorArg) {
    MapCell* m = cellAt(ctx, a, b, level);
    if (!m) {
        int ter = natural ? natural(a, b, level) : (level == 0 ? 1 : 7);
        MapCell nm; nm.hdr.v4 = ctx.w.allocId(0x05); nm.hdr.v8 = siteId;
        nm.pos.a = (int16_t)a; nm.pos.b = (int16_t)b; nm.pos.c = (int16_t)level;
        nm.v12 = nm.v14 = (int16_t)ter;
        ctx.w.mapCells.push_back(nm); m = &ctx.w.mapCells.back();
    }
    int32_t cellId = m->hdr.v4;
    if (colonyId) { m->tileRef2a = colonyId; if (Colony* c = ctx.ix.colony(colonyId)) addToColony(ctx, *c, *m); }   // Colony_vslot2: key of the old tile / 0
    if (!typeSetContains(typeId, TS_TerrainOnly) && !terrainOnly) m->v14 = (int16_t)(level < 1 ? 5 : 6);
    if (m->v16) {                                              // C_1030_e62e: the old tile goes away
        int32_t old = m->v16;
        if (Tile* ot = ctx.ix.tile(old)) {
            if (ot->bldType == 63) monoStationRemoved(ctx.w, m->hdr.v4);
            if (ot->bldType >= 115 && ot->bldType <= 121) robotJobDestroyed(ctx, *ot, *m);   // the job tile's dtor (C_1030_e036 family: 115..121) returns its robot
        }
        if (Tile* ot = ctx.ix.tile(old)) ot->dead = true;       // SCKillBldg (C_1030_e62e) is queued: the object goes at priority 1000 (SCKillPending), the slot then becomes a hole
        m->v16 = 0;
    }
    Tile& nt = newTile(ctx, *m, typeId);
    int32_t tileId = nt.hdr.v4;
    bool tube = typeSetContains(typeId, TS_Pipes) || typeSetContains(typeId, TS_UGPipes);
    nt.type2 = (int16_t)(tube ? typeId : level > 0 ? 107 : 66);              // the Pipes ctor keeps its own sprite as the construction sprite (N1: LPipe type2 123)
    nt.type3 = (int16_t)((level > 0 ? 112 : 72) + ctx.rand(0, 2));
    if (typeId == 121) { nt.type2 = 66; nt.type3 = 73; }                       // Tile_RoboDig_x3_ctor_2 (1020:d99e): base ctor (type2 66 for a type outside 79..111, its rand(1,3) drawn) then +0x10 = 0x49
    // base Tile vslot8 (1028:bc7e) = SetState(4): built like a player building (BLDGBLD build turns), then vslot6(1)
    // (1028:bd38) reserves the first construction step in the colony; terrain tiles and beacons stay idle (state 0)
    if (typeId == 115 || typeId == 119) {                             // a bulldozer job (Tile_RoboDoze_x2): ground timer, vslot15
        int g = natural ? natural(a, b, level) : (level > 0 ? 7 : 1);
        nt.state = 1; nt.type2 = (int16_t)typeId; nt.type3 = (int16_t)g;
        nt.v14 = (int16_t)(g == 2 || g == 7 ? 2 : g == 3 || g == 8 ? 3 : 1);
        if (Colony* c = ctx.ix.colony(colonyId)) c->blkC[1]++;         // vslot6 1020:e9d4 (FUN_1038_57dc(colony, 1, 1)): the original's SCInternalPutBldg runs the tile's vslot6, so a doze job put this way (the AI manager's, ai_map 2.2/6) reserves its Dozer. The player's bulldoze() / roboMine() / roboDig() reserve in their own placement code instead.
    } else if (typeId == 16 || typeId <= 9) nt.state = 0;
    else {                                                                   // (tubes too: state 4 for their BLDGBLD turn - the original's put leaves an LPipe at state 4 / progress 1)
        nt.state = 4; nt.buildProgress = (int16_t)ctx.tables.build[typeId].buildTurns;
        if (Colony* c = ctx.ix.colony(colonyId)) for (int i = 17; i < 37; ++i) c->turn[i] += ctx.tables.build[typeId].cost[i];
    }
    if (typeId == 121) { nt.state = 2; nt.v14 = (int16_t)ctorArg; nt.extra = { 0, 0 }; }   // dig target: works ctorArg turns
    if (typeId <= 9) { nt.type2 = nt.type3 = (int16_t)typeId; }
    if (tileExtrasForType(typeId) == TileExtras::DISMINE) nt.extra = { 0, 0, (int16_t)(mineTruckGiven(ctx) ? 1 : 0) };   // 3rd short = DAT_1050_4fbc, written with every such tile   // Tile+0x22 (yield) becomes 100 when the mine completes (Tile_DisMine_x5_vslot14), not here
    cellTileSet(ctx, *m, nt);                                        // Cell_SetTile (1028:8aea): key of the new type
    ctx.ix.build(ctx.w);
    if (typeId >= 19 && typeId <= 21 && !terrainOnly) tokamakPlaced(ctx, siteId, colonyId, typeId, a, b, level, natural);
    return tileId;
}

int maxMineLevels(SimContext& ctx) {
    int v = ctx.w.planets.empty() ? 1 : ctx.w.planets.front().sC;
    return v < 2 ? 4 : v < 5 ? 3 : v < 8 ? 2 : 1;
}

int mineShaftCount(const World& w, WorldIndex& ix, const MapCell& m, bool working) {
    int depth = 4; for (auto& p : w.planets) if (p.hdr.v4 == w.game.planetId || w.planets.size() == 1) { depth = maxDigDepth(p.sC); break; }
    int n = 0;
    for (int level = 0; level <= depth; ++level) {
        const MapCell* c = nullptr; for (auto& x : w.mapCells) if (x.pos.a == m.pos.a && x.pos.b == m.pos.b && x.pos.c == level) { c = &x; break; }
        Tile* t = c ? ix.tile(c->v16) : nullptr; if (!t) break;
        if (typeSetContains(t->bldType, TS_UGMines) && (!working || t->state == 5)) ++n;
    }
    return n;
}

ActionCheck roboMine(SimContext& ctx, Colony& col, int a, int b, int level, int (*natural)(int, int, int)) {
    ActionCheck r;
    if (!(b > 1 && a > 1 && b < mapH(ctx) - 1 && a < mapW(ctx) - 1)) { r.result = ACT_BORDER; return r; }   // FUN_1028_c314
    MapCell* m = cellAt(ctx, a, b, level); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
    if (!t) { r.result = ACT_NO_BEACON; return r; }
    if (t->bldType == 16) { if (level != 0) { r.result = ACT_BEACON_UNDERGROUND; return r; } }
    else if (t->bldType == 96 || t->bldType == 97) {
        if (maxMineLevels(ctx) <= level) { r.result = ACT_TOO_DEEP; return r; }
        int below = terrainAt(ctx, a, b, level + 1, natural);
        if (below == 0 || below == 6) { r.result = ACT_NO_BEACON; return r; }
    } else { r.result = ACT_NO_BEACON; return r; }
    int miners = col.blkB[3], busy = 0;                         // unit type 3 (Miner) less the running jobs
    for (auto& o : ctx.w.tiles) if (o.bldType == 117 && o.state == 2) if (MapCell* om = ctx.ix.cell(o.hdr.v8)) if (om->tileRef2a == col.hdr.v4) busy++;
    if (miners - busy <= 0) { r.result = ACT_NO_ROBOT; return r; }
    int prev = t->bldType;
    m->tileRef2a = col.hdr.v4; addToColony(ctx, col, *m);             // Colony_vslot2 before the job tile (key 35: beacon / UGMine)
    t->typeId = t->bldType = t->type2 = 117; t->type3 = (int16_t)prev;
    cellTileSet(ctx, *m, *t);                                          // Cell_SetTile: key 35
    col.blkC[3]++;                                                     // vslot6 1028:17d8: FUN_1038_57dc(colony, 1, 3) reserves the Miner
    t->state = 2; t->subState = 0; t->w1a = 0; t->v14 = 7;
    return r;
}

// FUN_1028_c8ee: the neighbour in a dig direction (1 down, 2 b-1, 3 b+1, 4 a+1, 5 a-1)
static void digTarget(int mode, int& a, int& b, int& level) {
    switch (mode) { case 1: level++; break; case 2: b--; break; case 3: b++; break; case 4: a++; break; case 5: a--; break; }
}
static int ccDistance(SimContext& ctx, Colony& col, int a, int b) {     // vslot24 (FUN_1030_bcde): Manhattan to the CC cell
    MapCell* cc = ctx.ix.cell(col.v10); if (!cc) return 0;
    return std::abs(cc->pos.a - a) + std::abs(cc->pos.b - b);
}
static int groundAt(SimContext& ctx, int a, int b, int level, int (*natural)(int, int, int)) {
    MapCell* m = cellAt(ctx, a, b, level); if (m) return m->v14;
    return natural ? natural(a, b, level) : (level == 0 ? 1 : 7);
}
static int digTime(int g, int own) {                                   // FUN_1020_e4fa
    switch (g) { case 2: case 5: case 6: case 7: return 4; case 3: case 8: return 5; default: return own + 2; }
}

ActionCheck roboDig(SimContext& ctx, Colony& col, int a, int b, int level, int (*natural)(int, int, int), int (*chooseMode)(int)) {
    ActionCheck r;
    MapCell* m = cellAt(ctx, a, b, level); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
    if (t && t->bldType == 16) { r.result = ACT_DIG_BEACON; return r; }
    int ter = terrainAt(ctx, a, b, level, natural);
    int d = ccDistance(ctx, col, a, b);
    if (d >= 31 && level >= 1) { r.result = ACT_OUT_OF_RANGE; r.extra = d - 30; return r; }
    if (m && m->tileRef2a && m->tileRef2a != col.hdr.v4) { r.result = ACT_OTHER_COLONY; return r; }
    if (!(b > 1 && a > 1 && b < mapH(ctx) - 1 && a < mapW(ctx) - 1)) { r.result = ACT_BORDER; return r; }
    if (level == 0 && ter != 4 && !tubeAdjacent(ctx, a, b, level)) { r.result = ACT_NO_TUBE; return r; }
    int mode = 0;
    if (level == 0) {                                                  // FUN_1020_deac
        if (ter >= 1 && ter <= 3) mode = 1;
        else if (ter == 5) mode = 1;
        else if (ter == 4) { mode = chooseMode ? chooseMode(4) : 0; if (mode != 6) { r.result = mode ? ACT_BAD_TERRAIN : ACT_NO_DIRECTION; return r; } }
        else { r.result = ACT_BAD_TERRAIN; return r; }
    } else {                                                           // FUN_1020_df10
        if (ter == 0) {
            if (!t || t->bldType != 106) { r.result = ACT_OCCUPIED; return r; }
            if (maxMineLevels(ctx) <= level) { r.result = ACT_TOO_DEEP; return r; }
            mode = 1;
        } else if (ter >= 6 && ter <= 9) {
            mode = chooseMode ? chooseMode(ter) : 0;
            if (mode == 0) { r.result = ACT_NO_DIRECTION; return r; }
            if (mode == 1 && maxMineLevels(ctx) <= level) { r.result = ACT_TOO_DEEP; return r; }
            if (mode >= 2 && mode <= 5) {                              // FUN_1020_e652: the target must be natural ground
                int ta = a, tb = b, tl = level; digTarget(mode, ta, tb, tl);
                if (terrainAt(ctx, ta, tb, tl, natural) == 0) { r.result = ACT_OCCUPIED; return r; }
            }
        } else { r.result = ACT_BAD_TERRAIN; return r; }
    }
    int diggers = col.blkB[2], busy = 0;                               // vslot6: one Digger (unit type 2)
    for (auto& o : ctx.w.tiles) if ((o.bldType == 116 || o.bldType == 120) && o.state == 2) if (MapCell* om = ctx.ix.cell(o.hdr.v8)) if (om->tileRef2a == col.hdr.v4) busy++;
    if (diggers - busy <= 0) { r.result = ACT_NO_ROBOT; return r; }
    int type = level > 0 ? 120 : 116;
    if (!m) { MapCell& nm = cellFor(ctx, col, a, b, level, groundAt(ctx, a, b, level, natural)); m = &nm; }
    int32_t cellId = m->hdr.v4;
    int prev = t ? t->bldType : 0;
    m->tileRef2a = col.hdr.v4; addToColony(ctx, col, *m);             // Colony_vslot2 before the job tile (key of the ground tile / 0)
    if (!t) { Tile& nt = newTile(ctx, *m, type); m->v16 = nt.hdr.v4; ctx.ix.build(ctx.w); m = ctx.ix.cell(cellId); t = ctx.ix.tile(m->v16); }
    t->typeId = t->bldType = t->type2 = (int16_t)type; t->type3 = (int16_t)(prev ? prev : ter);
    cellTileSet(ctx, *m, *t);                                          // Cell_SetTile: key 35
    t->state = 2; t->subState = 0; t->w1a = 0;
    t->extra = { (int16_t)mode, 0 };
    col.blkC[2]++;                                                     // vslot6: FUN_1038_57dc(colony, 1, 2) reserves the Digger
    // vslot15: timer
    if (mode == 6) t->v14 = 1;
    else {
        int own = m->v14; int ta = a, tb = b, tl = level; digTarget(mode, ta, tb, tl);
        t->v14 = (int16_t)(digTime(own, own) + digTime(groundAt(ctx, ta, tb, tl, natural), own));
    }
    return r;
}

// FUN_1020_e39c: the digger's own cell becomes ground 5/6 with tile `type` (terrainOnly put)
static void digPutOwn(SimContext& ctx, MapCell& m, int type) {
    m.v14 = (int16_t)(m.pos.c < 1 ? 5 : 6);
    ctx.pendingPuts.push_back({ m.hdr.v8, m.tileRef2a, type, m.pos.a, m.pos.b, m.pos.c, true });
}
static int groundTile(int g) { return g == 6 ? 9 : g == 7 ? 6 : g == 8 ? 7 : g == 9 ? 8 : 0; }   // FUN_1020_e49a

bool stepRobotJob(SimContext& ctx, Tile& t) {
    if ((t.bldType == 116 || t.bldType == 120 || t.bldType == 121) && t.state == 2) {   // Tile_RoboDig_x3_vslot14
        MapCell* m = ctx.ix.cell(t.hdr.v8); if (!m) return false;
        if (t.extra.size() < 2) t.extra.resize(2, 0);
        int mode = t.extra[0];
        --t.v14;
        if (t.extra[1] == 0 && t.bldType == 120) {                    // FUN_1020_e294: mark the sideways target
            if (mode > 1 && mode < 6) {
                int ta = m->pos.a, tb = m->pos.b, tl = m->pos.c; digTarget(mode, ta, tb, tl);
                if (!cellAt(ctx, ta, tb, tl) && ctx.naturalTerrain && ctx.naturalTerrain(ta, tb, tl) == 9) t.v14 = 1;   // no cell there and natural ground 9: the dig is over next turn
                ctx.pendingPuts.push_back({ m->hdr.v8, m->tileRef2a, 121, ta, tb, tl, true, t.v14 + 1 });   // UGTargetDig, works one turn longer than the digger
            }
            t.extra[1] = 1;
        }
        if (t.v14 != 0) { if (mode == 6) t.type2 = 73; return false; }
        // FUN_1020_e08e
        if (t.bldType == 121) { digPutOwn(ctx, *m, groundTile(m->v14)); return true; }
        if (t.bldType == 116) { if (mode == 1) digPutOwn(ctx, *m, 71); else if (mode == 6) digPutOwn(ctx, *m, 1); }
        else {
            if (mode == 1) digPutOwn(ctx, *m, 106);
            else if (mode >= 2 && mode <= 5) digPutOwn(ctx, *m, groundTile(m->v14));
            else if (mode == 6) {
                digPutOwn(ctx, *m, 6);
                for (int da = -1; da <= 1; ++da) for (int db = -1; db <= 1; ++db) if (da || db)      // FUN_1020_dca8
                    if (MapCell* n = cellAt(ctx, m->pos.a + da, m->pos.b + db, m->pos.c)) if (Tile* nt = ctx.ix.tile(n->v16))
                        if (!(nt->bldType >= 1 && nt->bldType <= 9) && !(nt->bldType >= 115 && nt->bldType <= 121) && nt->bldType != 106) { nt->state = 7; nt->typeId = nt->bldType = nt->type3; }
            }
        }
        t.state = 0;
        Colony* col = ctx.ix.colony(m->tileRef2a);
        if (col && t.bldType != 121) col->blkC[2]--;                   // FUN_1038_5804(colony, 1, 2): the Digger is free again (not for a dig target 121)
        if (mode == 6 && col && col->blkB[2] > 0) col->blkB[2]--;     // FUN_1038_43cc: the Digger is lost
        int level = m->pos.c;
        if (mode == 6 && level == 0) return true;
        int ta = m->pos.a, tb = m->pos.b, tl = level; digTarget(mode, ta, tb, tl);
        if (mode == 1) {
            for (auto& s : ctx.w.landingSites) if (s.hdr.v4 == m->hdr.v8 && s.v1c < tl) s.v1c = (int16_t)tl;
            ctx.pendingPuts.push_back({ m->hdr.v8, m->tileRef2a, 106, ta, tb, tl });
        }
        ctx.pendingReveals.push_back({ m->hdr.v8, m->tileRef2a, 0, ta, tb, tl });
        ctx.events.push_back("RoboDigger finished at " + std::to_string(m->pos.a) + "," + std::to_string(m->pos.b) + " level " + std::to_string(level));
        return true;
    }
    if (t.bldType == 117 && t.state == 2) {                    // Tile_RoboMine_vslot14
        if (--t.v14 != 0) return false;
        MapCell* m = ctx.ix.cell(t.hdr.v8); if (!m) return false;
        int level = m->pos.c;
        if (Colony* col = ctx.ix.colony(m->tileRef2a)) col->blkC[3]--;   // FUN_1038_5804(colony, 1, 3): the Miner is free again
        for (auto& s : ctx.w.landingSites) if (s.hdr.v4 == m->hdr.v8 && s.v1c < level + 1) s.v1c = (int16_t)(level + 1);
        t.state = 0;
        ctx.pendingPuts.push_back({ m->hdr.v8, m->tileRef2a, level == 0 ? 51 : 96, m->pos.a, m->pos.b, level });
        ctx.pendingPuts.push_back({ m->hdr.v8, m->tileRef2a, 96, m->pos.a, m->pos.b, level + 1 });
        ctx.events.push_back("RoboMiner finished a mine at " + std::to_string(m->pos.a) + "," + std::to_string(m->pos.b));
        return true;
    }
    if (!((t.bldType == 115 || t.bldType == 119) && t.state == 1)) return false;
    if (--t.v14 > 0) return false;
    MapCell* m = ctx.ix.cell(t.hdr.v8); if (!m) return false;
    int level = m->pos.c;
    m->v14 = (int16_t)(level < 1 ? 5 : 6);                    // Tile_RoboDoze_x2_vslot14
    t.state = 0;
    ctx.pendingPuts.push_back({ m->hdr.v8, m->tileRef2a, level < 1 ? 5 : 9, m->pos.a, m->pos.b, level, false, 1 });   // FUN_1020_ee3a: SCInternalPutBldg(ctorArg 1, Dozed / UGDozed) replaces the job tile (new id; the dtor returns the Dozer)
    if (Colony* c = ctx.ix.colony(m->tileRef2a)) c->blkC[1]--;      // FUN_1038_5804(colony, 1, 1): the Dozer is free again
    ctx.events.push_back("Bulldozing finished at " + std::to_string(m->pos.a) + "," + std::to_string(m->pos.b));
    if (Colony* c = ctx.ix.colony(m->tileRef2a)) if (t.debris > 0) ctx.pendingSewage.push_back({ c->hdr.v4, t.debris });   // SCAddSpew(+0x24 debris)
    t.debris = 0;
    return true;
}

const char* productName(int kind, int id) {
    static const char* const p6[21] = { "None", "Dozer", "Digger", "Miner", "Truck", "Explorer", "PowerSat", "Fuel Cells", "Repair Robots",
        "Air Robots", "Micro Robots", "Law Robots", "Humanoid Workers", "Road Materials", "Robot Spare parts", "(product 15)", "NavSat",
        "Solar Power Sat", "Orbital Observer", "Weather Sat.", "Pause" };
    static const char* const p7[17] = { "None", "Whoopee Cushions", "Bowling Shoes", "Golf Balls", "Salad Spurters", "Fuzzy Dice", "8-Track Tapes",
        "Croquet Mallets", "Neuromancer Games", "Laura Bow 2 HintBks", "Wax Lips", "Beach Balls", "Squirting Flowers", "Chia Figurines",
        "Clothing", "Alien Virus Cure", "Pause" };
    if (kind == 6) return (id >= 0 && id <= 20) ? p6[id] : "?";
    if (kind == 7) return (id >= 0 && id <= 16) ? p7[id] : "?";
    return "?";
}

void setFactoryProduction(Tile& t, int kind, int id) {
    if (t.state != 5 && t.state != 6) return;                          // FUN_1028_bb96 only for working buildings
    t.rt_a4 = 0; t.rt_a6 = (int16_t)(kind == 6 ? id : 0); t.rt_a8 = (int16_t)(kind == 7 ? id : 0); t.rt_aa = 0; t.rt_ac = 0;
    // FUN_1028_c724
    if (t.rt_a6 == 13) t.rt_ac = 1; else if (t.rt_a6 == 7) t.rt_ac = 10; else if (t.rt_a6 != 0) t.rt_ac = 5;
    if (t.rt_ac == 0 && t.rt_a8 != 0) t.rt_ac = 1;
    if (t.rt_aa == 0) t.rt_aa = 1;
    if (t.extra.empty()) t.extra.push_back(0); else t.extra[0] = 0;  // progress counter restarts
}

// FUN_1030_9048(sim, level, colony): is there a Dozed / UGDozed cell (FUN_1030_8fe4: the tile at the point is type 5 or 9) next to one of
// the colony's tubes (typeset 7 on the surface, 8 underground; FUN_1038_4e78 = building-list order, any state)? An XPipe looks both ways on
// both axes, an LPipe along b, an RPipe along a.
static bool tubeEndDozed(SimContext& ctx, Colony& col, int level) {
    int set = level == 0 ? 7 : 8;
    for (auto& ref : col.refs0c) {
        MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
        if (!t || !typeSetContains(t->bldType, set)) continue;
        int a = m->pos.a, b = m->pos.b, l = m->pos.c, ty = t->bldType;
        auto dozed = [&](int x, int y) { MapCell* c = cellAt(ctx, x, y, l); Tile* tt = c ? ctx.ix.tile(c->v16) : nullptr; return tt && (tt->bldType == 5 || tt->bldType == 9); };
        if (ty == 0x7a || ty == 0x7f) { if (dozed(a, b - 1) || dozed(a, b + 1) || dozed(a - 1, b) || dozed(a + 1, b)) return true; }
        else if (ty == 0x7b || ty == 0x7e) { if (dozed(a, b - 1) || dozed(a, b + 1)) return true; }
        else if (ty == 0x7c || ty == 0x7d) { if (dozed(a - 1, b) || dozed(a + 1, b)) return true; }
    }
    return false;
}
// FUN_1030_9d42(sim, list, colony): drop what the colony cannot pay for. Normal economy: a cost above what is available (stock - this turn's
// commitments, FUN_1038_540a) may be covered by MPG - ONE MPG reserve for the whole list, so an item that dips into it leaves less for the
// next; simplified economy (Colony+0x204): power and people only. The free-resources cheat (+0x206) keeps everything.
static void dropUnaffordable(SimContext& ctx, Colony& col, std::vector<int>& items) {
    if (col.v206) return;
    int32_t avail[37] = {}; for (int r = 17; r < 37; ++r) avail[r] = colonyAvailable(col, r);
    int32_t mpg = colonyAvailable(col, R_MPG);
    for (size_t i = 0; i < items.size();) {
        const BldgBuildRec& rec = ctx.tables.build[items[i]];
        bool drop = false;
        if (!col.v204) {
            for (int r = 17; r < 37; ++r) { int32_t need = rec.cost[r]; if (need && avail[r] < need) { if (mpg < need) { drop = true; break; } mpg -= need; } }
        } else drop = colonyAvailable(col, R_Power) < rec.cost[R_Power] || colonyAvailable(col, R_People) < rec.cost[R_People];
        if (drop) items.erase(items.begin() + i); else ++i;
    }
}
std::vector<int> buildOptions(SimContext& ctx, Colony* col, int level) {
    std::vector<int> v; GameState& g = ctx.w.game;
    if (!col) { v.push_back(10); return v; }                                        // FUN_1028_d078: no colony - the Seed lander
    auto idle = [&](int t) { return col->blkB[t] > col->blkC[t]; };                // FUN_1038_53ba(colony, robot type)
    if (level == 0) {
        if (idle(1)) v.push_back(115); if (idle(2)) v.push_back(116); if (idle(3)) v.push_back(117);   // Object_dtor_9 (1030:9296)
        if (newColonyAffordable(ctx, *col)) v.push_back(55);
        for (auto& r : g.placeable) if ((r.code == 0x3e || r.code == 0x41) && r.count > 0) v.push_back(r.code);   // the landers
        if (tubeEndDozed(ctx, *col, 0)) {                                            // Object_dtor_10 (1030:951a), the gated part
            bool shipTokamak = false;
            for (auto& r : g.placeable) if (r.code != 0x3e && r.code != 0x41 && r.count > 0) { v.push_back(r.code); if (r.code == 0x13) shipTokamak = true; }
            for (int t = 10; t < 0x41; ++t) {
                if (t == 0x37 || t == 0x35 || t == 0x36 || t == 0x25 || t == 0x26 || t == 0x27 || t == 0x13) continue;
                if (!g.buildable[t] || (t == 0x14 && shipTokamak)) continue;
                v.push_back(t);
            }
        }
        if (g.buildable[53]) v.push_back(53); else if (g.buildable[54]) v.push_back(54);                          // Object_dtor_10 (1030:951a): avail[53] / avail[54] pick the Smelter tier ([sub35 + 10] + 0x6a / 0x6c)
        if (g.buildable[37]) v.push_back(37); else if (g.buildable[38]) v.push_back(38); else if (g.buildable[39]) v.push_back(39);   // avail[37] / [38] / [39] (+0x4a / 4c / 4e): the Comm. Tower tier
        if (g.products[13]) {                                                        // roads: the first Warehouse holding Road Materials
            for (auto& ref : col->refs0c) { MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
                if (!t || !typeSetContains(t->bldType, 4)) continue;
                bool has = false; for (auto& it : t->items) if (it[1] == 13 && (uint16_t)it[3] > 0) has = true;
                if (has) { v.push_back(76); v.push_back(77); v.push_back(78); break; } }
        }
        for (int t = 0x7a; t < 0x7d; ++t) if (g.buildable[t]) v.push_back(t);
    } else {
        if (idle(1)) v.push_back(119); if (idle(2)) v.push_back(120); if (idle(3)) v.push_back(117);   // Object_dtor_11 (1030:9adc)
        if (tubeEndDozed(ctx, *col, 1)) for (int t = 0x4f; t < 0x70; ++t) if (g.buildable[t]) v.push_back(t);   // Object_dtor_12
        for (int t = 0x7d; t < 0x80; ++t) if (g.buildable[t]) v.push_back(t);
    }
    dropUnaffordable(ctx, *col, v);
    return v;
}

} // namespace opsim

namespace opsim {
// FUN_1028_ccd0: unknown underground cells in the 3x3 around (a,b,level) become known terrain tiles (7 -> 6, 8 -> 7, 9 -> 8)
void revealAround(SimContext& ctx, int32_t site, int32_t colony, int a, int b, int level, int (*natural)(int, int, int)) {
    if (level < 1) return;
    for (int y = std::max(0, b - 1); y <= std::min(mapH(ctx) - 1, b + 1); ++y)          // the original's loops: b outside, a inside (the new cells get their ids in that order)
        for (int x = std::max(0, a - 1); x <= std::min(mapW(ctx) - 1, a + 1); ++x) {
            if (cellAt(ctx, x, y, level)) continue;
            int g = natural ? natural(x, y, level) : 7;
            int type = g == 7 ? 6 : g == 8 ? 7 : g == 9 ? 8 : 0;
            if (type) internalPutBldg(ctx, site, colony, type, x, y, level, false, natural);
        }
}
}
