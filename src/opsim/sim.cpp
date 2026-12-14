#include "sim.h"
#include "typesets.h"
#include "research.h"
#include "actions.h"
#include "newgame.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdlib>
#include <map>
#include <tuple>

namespace opsim {

static int idx(int32_t id) { return id & 0xffffff; }

void WorldIndex::build(World& w) {
    auto fit = [](auto& v, int n) { if ((int)v.size() <= n) v.resize(n + 1, nullptr); };
    cellById.clear(); tileById.clear(); colonyById.clear();
    for (auto& m : w.mapCells) { fit(cellById, idx(m.hdr.v4)); cellById[idx(m.hdr.v4)] = &m; }
    for (auto& t : w.tiles)    { fit(tileById, idx(t.hdr.v4)); tileById[idx(t.hdr.v4)] = &t; }
    for (auto& c : w.colonies) { fit(colonyById, idx(c.hdr.v4)); colonyById[idx(c.hdr.v4)] = &c; }
    for (auto& u : w.listSix)  { fit(unitById, idx(u.hdr.v4)); unitById[idx(u.hdr.v4)] = &u; }
}
ListSixItem* WorldIndex::unit(int32_t id) const { return ((id >> 24) == 0x06 && idx(id) < (int)unitById.size()) ? unitById[idx(id)] : nullptr; }
MapCell* WorldIndex::cell(int32_t id) const   { return ((id >> 24) == 0x05 && idx(id) < (int)cellById.size())   ? cellById[idx(id)]   : nullptr; }
Tile*    WorldIndex::tile(int32_t id) const   { return ((id >> 24) == 0x07 && idx(id) < (int)tileById.size())   ? tileById[idx(id)]   : nullptr; }
Colony*  WorldIndex::colony(int32_t id) const { return ((id >> 24) == 0x04 && idx(id) < (int)colonyById.size()) ? colonyById[idx(id)] : nullptr; }

int32_t colonyAvailable(const Colony& c, int res) {
    int32_t s = c.stock[res], t = c.turn[res];
    return s > t ? s - t : 0;
}
void colonyAddStock(Colony& c, int res, int32_t amount) { c.stock[res] += amount; }

static int32_t keyedGet(const KeyedLongs& k, int res) { for (auto& e : k.e) if (e.first == res) return e.second; return 0; }
static void    keyedSet(KeyedLongs& k, int res, int32_t v) { for (auto& e : k.e) if (e.first == res) { e.second = v; return; } k.insert((int16_t)res, v); }   // FUN_1020_bb8a
static void    keyedAdd(KeyedLongs& k, int res, int32_t v) { keyedSet(k, res, keyedGet(k, res) + v); }                                                             // FUN_1020_bb70
static int32_t cellGet(const MapCell& m, int res) { int32_t v = 0; for (auto& e : m.m22.e) if (e.first == res) v = e.second; return v; }
static void cellAdd(MapCell& m, int res, int32_t v);
static void cellSet(MapCell& m, int res, int32_t v) { for (auto& e : m.m22.e) if (e.first == res) { e.second = v; return; } m.m22.insert((int16_t)res, v); }

static void cellAdd(MapCell& m, int res, int32_t v) { cellSet(m, res, cellGet(m, res) + v); }   // FUN_1030_7ddc

// FUN_1038_52b8: subtract from the colony total, then drain the amount out of the buildings that hold it
void colonyDeduct(SimContext& ctx, Colony& c, int res, int32_t amount) {   // FUN_1038_52b8: stock -= amount, then the cells of the colony's building list (+0xc) in list order
    colonyAddStock(c, res, -amount);
    if (res == R_People) return;
    for (auto& ref : c.refs0c) {
        MapCell* m = ctx.ix.cell(ref.first); if (!m) continue;
        int32_t have = cellGet(*m, res);
        if (!have) continue;
        if (have < amount) { amount -= have; cellSet(*m, res, 0); }
        else { cellSet(*m, res, have - amount); amount = 0; }
        if (!amount) return;
    }
}

// Rebuild only (pass 75): before the AI-manager doze-job reservation was fixed (actions.cpp internalPutBldg) a save
// could hold blkC below the number of running robot jobs, or negative after their completions, which made the Tile
// Picker offer robots that were not free ("No robot of that kind is available."). Raise blkC to at least the running
// jobs. The original's own saves (and saves made by this build) are already consistent, so this changes nothing there.
void repairRobotReservations(World& w, WorldIndex& ix) {
    for (auto& c : w.colonies) {
        int running[4] = { 0, 0, 0, 0 };
        for (auto& m : w.mapCells) {
            if (m.tileRef2a != c.hdr.v4) continue;
            Tile* t = ix.tile(m.v16); if (!t) continue;
            int type = 0;
            if ((t->bldType == 115 || t->bldType == 119) && t->state == 1) type = 1;       // RoboDoze job working
            else if ((t->bldType == 116 || t->bldType == 120) && t->state == 2) type = 2;  // RoboDig job
            else if (t->bldType == 117 && t->state == 2) type = 3;                         // RoboMine job
            if (type) ++running[type];
        }
        for (int t = 1; t <= 3; ++t) if (c.blkC[t] < running[t]) c.blkC[t] = running[t];
        for (int t = 0; t < 21; ++t) if (c.blkC[t] < 0) c.blkC[t] = 0;
    }
}

// FUN_1038_5464 = Colony_Setup: recompute the colony totals from its buildings' inventories, unit counts and population
static void colonySetup(SimContext& ctx, Colony& c) {
    std::memset(c.stock, 0, sizeof c.stock);               // Colony_Setup_a
    std::memset(c.blkB, 0, sizeof c.blkB);                 // Colony_Setup_b
    for (auto& m : ctx.w.mapCells)                         // Colony_ApplyBuildingEntry over each building's inventory
        if (m.tileRef2a == c.hdr.v4)
            for (auto& e : m.m22.e) if (e.first >= 0 && e.first < kResourceCount) colonyAddStock(c, e.first, e.second);
    // unit counts per unit type (list-6 objects referenced from each cell's id list) -> blkB[type]++
    for (auto& m : ctx.w.mapCells) if (m.tileRef2a == c.hdr.v4) for (auto id : m.list1e) { auto* u = ctx.ix.unit(id); if (u && u->typeId >= 0 && u->typeId < 21) c.blkB[u->typeId]++; }
    // People (res 36) = adults (age bands 3+4 = s1ae+1 .. 75; v1 saves do not store s1ae, the ctor default is 16) + the long at pop+0x170
    const int32_t* ages = reinterpret_cast<const int32_t*>(c.sub.a); int adultFrom = c.sub.s1ae + 1;
    int32_t people = 0; for (int a = adultFrom; a <= 75 && a < 91; ++a) people += ages[a];
    if (people == 0) for (int a = 4; a <= adultFrom - 1; ++a) people += ages[a];   // if no adults, children count
    people += c.sub.l170; colonyAddStock(c, R_People, people);
}
// FUN_1038_56d6 = Colony_ResetTurnTotals(colony, alsoResetCells): clear turn[]; with the flag also Tile_ResetTurn (clear demand maps)
static void colonyResetTurn(SimContext& ctx, Colony& c, bool alsoCells) {
    std::memset(c.turn, 0, sizeof c.turn);
    if (alsoCells) for (auto& m : ctx.w.mapCells) if (m.tileRef2a == c.hdr.v4) m.m26.e.clear();
}

// ---- SCSetup (15999): Colony_Setup for every non-rebel colony, ColonyTech_ClearTurnBlock for every tech record
struct SCSetup : SimTask {
    SCSetup() : SimTask(15999, "SCSetup") {}
    void run(SimContext& ctx) override {
        for (auto& c : ctx.w.colonies) {
            if (c.colonyId == 0x8000002) continue;                 // the rebel colony is skipped
            colonySetup(ctx, c);
            colonyResetTurn(ctx, c, true);
        }
        repairRobotReservations(ctx.w, ctx.ix);                    // rebuild only (pass 75): heal blkC of saves made before the AI-manager doze-job reservation fix
        for (auto& s : ctx.w.sites) std::memset(s.turnFlag, 0, sizeof s.turnFlag);   // ColonyTech_ClearTurnBlock (0x106 bytes at +0x2ac)
    }
};

// ---- Tile state machine (FUN_1028_bdac = Tile_SetState). State 6 = "suspended": the previous state is parked in
// subState and the only way out of 6 is back to that parked state.
void tileSetState(Tile& t, int s) {
    if (t.state == s) return;
    if (t.state == 6) { if (t.subState == s) { t.state = t.subState; t.subState = 0; } return; }
    if (s != 6) { t.state = (int16_t)s; return; }          // (the original also frees/reallocates the cost record here)
    t.subState = t.state; t.state = 6;
}

// Tile_vslot25 (1028:ced2) = Tile_CheckServices: w1a bit 2 = powered, bit 1 = life-support/command reach. A missing
// service records one unit of demand (Power / LifeA) in the cell's demand map and suspends the building.
static void cellDemand(MapCell& m, int res, int32_t v) { for (auto& e : m.m26.e) if (e.first == res) { e.second = v; return; } m.m26.insert((int16_t)res, v); }   // FUN_1030_7d7c -> FUN_1020_bb8a: the value is SET (a second check in the turn overwrites), not added
static bool tileCheckServices(SimContext& ctx, Tile& t) {
    MapCell* cell = ctx.ix.cellOf(t);
    bool noPower = !(t.w1a & 2), noLife = !(t.w1a & 1);
    if (noPower && cell) cellDemand(*cell, R_Power, 1);
    if (noLife && cell) cellDemand(*cell, R_LifeA, 1);
    if (noPower || noLife) { tileSetState(t, 6); return false; }
    return true;
}

// Tile_CanAdvanceConstruction / Tile_PayConstructionStep (1028:cb04 / c952) work on whatever cost record the tile's
// +0x14 pointer holds: the BldgBuildRec while under construction (state 4), the BldgOpsRec once operational (5/6).
// FUN_1028_cb04: can the colony pay the record this turn? Every short resource is recorded in the cell's demand map as
// need - have (the red rows of the Structure / Construction Summary, FUN_1030_7d7c) and the check goes on through the
// record. Power (35) and People (36) must be in stock; a material shortage is covered by MPG (33), the whole need taken from
// the MPG budget. Simplified economy (Colony+0x204): Power / People only. Unlimited resources (+0x206): always.
static bool tileCanPay(SimContext& ctx, Colony& col, MapCell* cell, const int32_t* cost) {
    (void)ctx;
    if (col.v206) return true;
    bool ok = true;
    if (col.v204) {
        for (int i : { (int)R_Power, (int)R_People }) {
            int32_t have = colonyAvailable(col, i), need = cost[i];
            if (have < need) { if (cell) cellDemand(*cell, i, need - have); ok = false; }
        }
        return ok;
    }
    int32_t mpg = colonyAvailable(col, R_MPG);
    for (int i = 17; i < 37; ++i) {
        int32_t need = cost[i], have = colonyAvailable(col, i);
        if (have >= need) continue;
        if (i == R_Power || i == R_People || mpg < need) { if (cell) cellDemand(*cell, i, need - have); ok = false; }
        else mpg -= need;
    }
    return ok;
}
static void tilePay(SimContext& ctx, Colony& col, Tile& t, const int32_t* cost) {
    if (col.v206) return;
    if (typeSetContains(t.typeId, TS_Tier2)) { if (ctx.w.turnCounter % 10 == 0) return; }   // tier-2 buildings skip every 10th turn
    else if (typeSetContains(t.typeId, TS_Tier3)) { if (ctx.w.turnCounter % 5 == 0) return; }   // tier-3 every 5th
    if (!col.v204) {
        for (int i = 0; i < 37; ++i) {
            int32_t need = cost[i]; if (!need) continue;
            int32_t have = colonyAvailable(col, i);
            if (have < need) { colonyDeduct(ctx, col, R_MPG, need - have); need = have; }
            if (need) colonyDeduct(ctx, col, i, need);
        }
    } else {
        if (cost[R_Power]) colonyDeduct(ctx, col, R_Power, cost[R_Power]);
        if (cost[R_People]) colonyDeduct(ctx, col, R_People, cost[R_People]);
    }
}

// Warehouse luxury goods (records whose +8 luxury field is set): Tile_StorageCapacity 1028:6302 sums their quantity;
// FUN_1028_6356(t, kind, n) takes n units of a kind (0 = any luxury except Alien Virus Cure 15), dropping empty records.
static int32_t tileLuxury(const Tile& t) { int32_t n = 0; for (auto& it : t.items) if (it.size() > 4 && it[2] != 0) n += (uint16_t)it[3]; return n; }
static uint32_t tileTakeLuxury(Tile& t, int kind, uint32_t n) {
    uint32_t taken = 0;
    for (size_t i = 0; i < t.items.size() && n;) {
        auto& it = t.items[i];
        if (it.size() < 5 || it[2] == 0 || (kind && it[2] != kind) || (it[2] == 15 && kind != 15)) { ++i; continue; }
        uint32_t qty = (uint16_t)it[3];
        if (n < qty) { uint32_t unit = qty ? (uint16_t)it[4] / qty : 0; it[3] = (int16_t)(qty - n); it[4] = (int16_t)((uint16_t)it[4] - n * unit); taken += n; return taken; }
        n -= qty; taken += qty; t.items.erase(t.items.begin() + i);
    }
    return taken;
}
static int32_t colonyLuxury(SimContext& ctx, Colony& c) {
    int32_t n = 0;
    for (auto& ref : c.refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* w = ctx.ix.tile(m->v16)) if (w->state == 5 && typeSetContains(w->bldType, TS_Warehouses)) n += tileLuxury(*w);
    return n;
}
static uint32_t colonyTakeLuxury(SimContext& ctx, Colony& c, int kind, uint32_t n) {
    uint32_t taken = 0;
    for (auto& ref : c.refs0c) { if (taken >= n) break; if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* w = ctx.ix.tile(m->v16)) if (w->state == 5 && typeSetContains(w->bldType, TS_Warehouses)) taken += tileTakeLuxury(*w, kind, n - taken); }
    return taken;
}

// Tile_vslot10 (1028:be2a) = Tile_TryResume: a suspended (6) building comes back to 5 when its services are present and
// this turn's operating costs can be met (and are paid). Class overrides add their own gates.
static void tileTryResumeBase(SimContext& ctx, Tile& t);
// Tile_DisMine_x5_vslot10 (1028:0ea6), the override for mines (16 beacon, 51/52 surface, 96/97 shafts). Mine extras:
// extra[0] = Tile+0x22 (a shaft's remaining yield; set to 100 when a mine completes), extra[1] = Tile+0x20 (ore cursor).
static bool liveShaftBelow(SimContext& ctx, const Tile& mine) {    // FUN_1028_1556
    MapCell* m = ctx.ix.cellOf(mine); if (!m) return false;
    int depth = 0; for (auto& s : ctx.w.landingSites) depth = std::max<int>(depth, s.v1c);
    for (int lv = 1; lv <= depth; ++lv) {
        MapCell* below = nullptr; for (auto& c : ctx.w.mapCells) if (c.pos.a == m->pos.a && c.pos.b == m->pos.b && c.pos.c == lv) { below = &c; break; }
        Tile* t = below ? ctx.ix.tile(below->v16) : nullptr; if (!t) return false;
        if (!typeSetContains(t->bldType, TS_UGMines) && t->bldType != 0x75) return false;
        if (t->state != 9) return true;
    }
    return false;
}
static void tileTryResume(SimContext& ctx, Tile& t) {
    int id = t.bldType;
    if (id == 16 || id == 51 || id == 52 || id == 96 || id == 97) {
        if (id == 16) return;
        if (t.extra.size() < 2) t.extra.resize(2, 0);
        if (typeSetContains(id, TS_UGMines)) {
            if (t.extra[0] < 1) { if (t.state == 5 || t.state == 6) t.state = 9; return; }
        } else if (typeSetContains(id, TS_ActiveMines) && t.state != 7 && t.state != 4) {
            if (!liveShaftBelow(ctx, t)) { t.state = 9; return; }
            if (t.state == 9) t.state = 5;
        }
        tileTryResumeBase(ctx, t);
        if (t.state == 5) t.extra[0]--;
        return;
    }
    if (typeSetContains(id, TS_HotLabs) || typeSetContains(id, TS_UGLabs)) {   // Tile_HotLab_x5_vslot10 (1030:c76c): a lab with no topic (0 / 0x70 None / 0x71 Pause) stays suspended - it costs nothing
        if (t.state != 5 && t.state != 6) return;
        int topic = t.extra.empty() ? 0 : t.extra[0];
        if (topic == 0 || topic == kTopicNone || topic == kTopicPause) { tileSetState(t, 6); return; }
    }
    tileTryResumeBase(ctx, t);
    if (id == 44 && t.state == 5)                                 // Tile_Nano_vslot10 (1028:2700): an operational Nanotech Facility keeps the simplified economy on
        if (MapCell* cell = ctx.ix.cellOf(t)) if (Colony* col = ctx.ix.colonyOf(*cell)) col->v204 = 1;
}
static void tileTryResumeBase(SimContext& ctx, Tile& t) {
    if (t.state != 6) return;
    MapCell* cell = ctx.ix.cellOf(t); Colony* col = cell ? ctx.ix.colonyOf(*cell) : nullptr;
    if (!col) return;
    if (col->colonyId == 0x8000002) { tileSetState(t, 5); return; }   // the rebel colony runs everything for free
    // Tile_Fact/SeedFact/UGFact: no product selected (rt_a6 == 20) or rt_a8 == 16 -> stays suspended
    { int id = t.typeId; bool fact = id == 14 || (id >= 30 && id <= 32) || id == 91 || id == 92;   // Tile_SeedFact / Tile_Fact_x3 / Tile_UGFact_x2
      if (fact && (t.rt_a6 == 0x14 || t.rt_a8 == 0x10)) return; }
    if (typeSetContains(t.typeId, TS_Roads)) { tileSetState(t, 5); return; }   // Tile_LRoad_x3_vslot10: roads need nothing
    if (!tileCheckServices(ctx, t)) return;
    const int32_t* cost = ctx.tables.ops[t.bldType].ops;               // the record of the tile's current type (+0xc): a Seed Command that became a Command (55) pays the Command's row (People 1), as the original's +0x14 pointer does
    int lux = (t.bldType >= 87 && t.bldType <= 89) ? 1 : t.bldType == 101 ? 2 : 0;   // UGCommercial 1028:5412 / UGRed 1028:5b42
    if (lux && (col->v204 || col->v206)) lux = 0;                                     // simplified / free economy: straight to 5
    if (!tileCanPay(ctx, *col, cell, cost)) { tileSetState(t, 6); return; }
    if (lux) {                                                                         // FUN_1028_c0f0(t, n): n Luxury in the warehouses
        int32_t have = colonyLuxury(ctx, *col);
        if (have < lux) { if (cell) cellDemand(*cell, 0x1d, lux - have); tileSetState(t, 6); return; }
    }
    tilePay(ctx, *col, t, cost);
    if (lux) colonyTakeLuxury(ctx, *col, 0, lux);                                       // FUN_1028_c00a -> 6356
    tileSetState(t, 5);
}

// ---- SCProdSched (13999): Colony_ScheduleProduction (1038:3fca) for every non-rebel colony.
// Suspends every operational building, recomputes tube connectivity from the power sources (bit 2) and the
// command/chapel life-support sources (bit 1) through XPipe/LPipe/RPipe tiles (UG variants below the surface,
// UGCore tiles link a level to the one above), then lets each building try to resume (paying its operating costs).
struct SCProdSched : SimTask {
    SCProdSched() : SimTask(13999, "SCProdSched") {}
    struct Grid { std::map<std::tuple<int,int,int>, MapCell*> at; MapCell* cell(int a, int b, int level) const { auto it = at.find({a, b, level}); return it == at.end() ? nullptr : it->second; } };
    void run(SimContext& ctx) override {
        Grid grid; for (auto& m : ctx.w.mapCells) grid.at[{m.pos.a, m.pos.b, m.pos.c}] = &m;
        for (auto& c : ctx.w.colonies) if (c.colonyId != 0x8000002) schedule(ctx, c, grid);
    }
    // FUN_1038_5be8: can the connection step onto the cell at `pos`? Only through a tube of the right axis
    // (b-axis = LPipe 123, a-axis = RPipe 124, XPipe 122 either way; 125-127 underground) or any building, not a dead tile (state 7).
    static bool stepInto(SimContext& ctx, const Grid& grid, int a, int b, int level, int axisType, int mask) {
        MapCell* m = grid.cell(a, b, level); if (!m) return false;
        Tile* tile = tileOfCell(ctx, *m); if (!tile) return false;
        int any = 0x7a; if (level > 0) { any = 0x7f; axisType = (axisType == 0x7b) ? 0x7e : 0x7d; }
        if ((tile->w1a & mask) == 0 && (tile->bldType == any || tile->bldType == axisType || typeSetContains(tile->bldType, TS_AllOperationalBuildings)) && tile->state != 7) {
            tile->w1a |= mask; return true;
        }
        return false;
    }
    static Tile* tileOfCell(SimContext& ctx, MapCell& m) { return ctx.ix.tile(m.v16); }   // FUN_1030_73a8: MapCell+0x16 = tile id (cached pointer at +0x1a)
    // FUN_1038_5cc6: flood the mask through tubes on one level, starting from the colony's flagged buildings
    static void propagate(SimContext& ctx, const Grid& grid, std::vector<Tile*>& tiles, std::vector<MapCell*>& cells, int level, int mask) {
        bool changed;
        do {
            changed = false;
            for (size_t i = 0; i < cells.size(); ++i) {
                if (!cells[i] || !tiles[i] || cells[i]->pos.c != level || !(tiles[i]->w1a & mask)) continue;
                int a = cells[i]->pos.a, b = cells[i]->pos.b;
                changed |= stepInto(ctx, grid, a, b - 1, level, 0x7b, mask);
                changed |= stepInto(ctx, grid, a, b + 1, level, 0x7b, mask);
                changed |= stepInto(ctx, grid, a - 1, b, level, 0x7c, mask);
                changed |= stepInto(ctx, grid, a + 1, b, level, 0x7c, mask);
            }
        } while (changed);
    }
    static bool isPowerSource(Tile& t) {        // Tile vslot21 overrides: SeedPower always; SolrPwrRecvr/Tokamaks when operational (1028:4bd0); Command while fuelled (+0x24 > 0)
        if (t.bldType == 13) return true;
        if (t.bldType == 18 || (t.bldType >= 19 && t.bldType <= 21)) return t.state == 5 || t.state == 6;
        if (t.bldType == 55) return t.extra.size() > 2 && t.extra[2] > 0;
        return false;
    }
    static bool isLifeSource(Tile& t) {         // Tile vslot20 overrides: SeedCommand always, Command while fuelled, Chap/Chap2 when operational and powered
        if (t.bldType == 11) return true;
        if (t.bldType == 55) return t.extra.size() > 2 && t.extra[2] > 0;
        if (t.bldType == 42 || t.bldType == 43) return (t.state == 5 || t.state == 6) && (t.w1a & 2);
        return false;
    }
    void schedule(SimContext& ctx, Colony& c, const Grid& grid) {
        std::vector<Tile*> tiles; std::vector<MapCell*> cells;
        for (auto& ref : c.refs0c) {                             // colony's building list: cell ids
            MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? tileOfCell(ctx, *m) : nullptr;
            cells.push_back(m); tiles.push_back(t);
            if (t) { t->w1a = 0; if (t->state == 5) tileSetState(*t, 6); }
        }
        // FUN_1038_3fca: Colony+0x204 = (DAT_1050_13ae == 1) every turn - the Beginner difficulty IS the simplified economy
        // (only Power and People are paid, nothing else is consumed). A finished Nanotech Facility sets it again in its
        // vslot10 below. (The rebuild kept the saved value before, so a Beginner colony paid every material: Kyle's
        // ALLDIES.OPS ran out of minerals and MPG and everyone died by turn 368; the original goes on.)
        { int dif = ctx.difficulty ? ctx.difficulty : ctx.w.game.difficulty; c.v204 = dif == 1 ? 1 : 0; }
        for (size_t i = 0; i < tiles.size(); ++i) {              // FUN_1038_5a96: power sources seed bit 2
            Tile* t = tiles[i]; if (!t || !typeSetContains(t->bldType, TS_PowerSourcesIncCommand2) || !isPowerSource(*t)) continue;
            t->w1a = 3; tileTryResume(ctx, *t); t->w1a = 2;
        }
        propagate(ctx, grid, tiles, cells, 0, 2);
        for (size_t i = 0; i < tiles.size(); ++i) {              // FUN_1038_5b3c: command/chapels seed bit 1
            Tile* t = tiles[i]; if (!t || !typeSetContains(t->bldType, TS_CommandAndChapels) || !isLifeSource(*t)) continue;
            t->w1a |= 1; tileTryResume(ctx, *t);
        }
        propagate(ctx, grid, tiles, cells, 0, 1);
        int levels = 0; for (auto& s : ctx.w.landingSites) if (s.hdr.v4 == c.hdr.v8) levels = s.v1c;   // FUN_1030_5b1c: LandingSite+0x1c = number of underground levels
        for (int level = 1; level <= levels; ++level) {
            for (size_t i = 0; i < tiles.size(); ++i) {          // FUN_1038_58e6: a UGCore on this level is fed by the cell straight above it
                Tile* t = tiles[i]; if (!t || !cells[i] || !typeSetContains(t->typeId, TS_UGCore) || cells[i]->pos.c != level) continue;
                MapCell* above = grid.cell(cells[i]->pos.a, cells[i]->pos.b, level - 1); Tile* ta = above ? tileOfCell(ctx, *above) : nullptr;
                if (ta && (ta->w1a & 3) == 3) { t->w1a = 3; tileTryResume(ctx, *t); }
            }
            propagate(ctx, grid, tiles, cells, level, 3);
        }
        for (auto* t : tiles) if (t && typeSetContains(t->typeId, TS_TerrainAndNonTubed)) { t->w1a = 3; tileTryResume(ctx, *t); }   // FUN_1038_5a16
        for (auto* t : tiles) if (t && t->state != 5) tileTryResume(ctx, *t);
    }
};

// ---- SCConstruct (12999): Tile_stepConstruct for tiles in state 1..4 (only state 4 does anything in the base class)
// ---- SCRoboMove (14999, 1038:290e): FUN_1038_4918 for the player colony (0x4000001): with n explorers (Colony+0x20e),
// every 32-2n turns one hidden deposit of the colony's landing site becomes known (site data +0x1a++/+0x1c--). If the
// cell there holds a building (type > 9) nothing is announced; otherwise message 0x100000 (C_1028_8d8e) goes to the
// map subsystem (DAT_1050_5748). The other half, TransportQueue_Tick (1038:7a76), moves the trucks on their routes
// (DAT_1050_5a64 = World::shipments); robot jobs themselves advance in SCConstruct.
static void transportTick(SimContext& ctx);
static void truckRoutes(SimContext& ctx, Colony& c);
struct SCRoboMove : SimTask {
    SCRoboMove() : SimTask(14999, "SCRoboMove") {}
    void run(SimContext& ctx) override { explorers(ctx); transportTick(ctx); }   // FUN_1038_4918, then TransportQueue_Tick 1038:7a76
    static void explorers(SimContext& ctx) {
        Colony* c = ctx.ix.colony(0x4000001); if (!c || c->hdr.v4 != 0x4000001) return;
        LandingSite* site = nullptr; for (auto& l : ctx.w.landingSites) if (l.hdr.v4 == c->hdr.v8) site = &l;
        if (!site || site->hidden.empty()) return;
        int n = c->v20e; if (n < 1 || n > 10) return;
        int every = 32 - 2 * n;
        if (ctx.w.turnCounter % every != 0) return;
        Triple p = site->hidden.front(); site->hidden.erase(site->hidden.begin()); site->entries.push_back(p);
        for (auto& m : ctx.w.mapCells) if (m.pos.a == p.a && m.pos.b == p.b && m.pos.c == p.c) {
            if (Tile* t = ctx.ix.tile(m.v16)) if (t->typeId < 1 || t->typeId > 9) return;
            break;
        }
        internalPutBldg(ctx, c->hdr.v8, c->hdr.v4, 16, p.a, p.b, p.c);   // C_1028_8d8e_ctor_1(.., 0, 16, pos, colony, site)
        ctx.events.push_back("Explorer found an ore deposit at " + std::to_string(p.a) + "," + std::to_string(p.b));
    }
};
static Site* colonyTech(SimContext& ctx, const Colony& c);
static int16_t techFlag(const Site* s, int idx);
static void roboCommandAdopt(SimContext& ctx, Tile& rc);   // below, with the RoboCommand helpers
static void mineCompleted(SimContext& ctx, Tile& t);        // below, with the unit helpers
static void createUnits(SimContext& ctx, MapCell& cell, int n, int type);
static Tile* roadMaterials(SimContext& ctx, Colony& col);   // below, with the warehouse helpers
static void warehouseTake(Tile& t, uint32_t n, int product);
struct SCConstruct : SimTask {
    SCConstruct() : SimTask(12999, "SCConstruct") {}
    void run(SimContext& ctx) override {
        auto& tiles = ctx.w.tiles;
        // SCConstruct_run (1028:6e96) walks the tile ObjArray by SLOT (slot = id) from 0 to the slot count the iterator captured - one past the
        // highest slot - and SCInternalPutBldg runs the moment it is queued: a tile created during the pass is stepped in the same pass only if
        // its slot lies ahead of the iterator - the next counter id (a mine shaft with 0 build turns completes and is mined this turn), but not
        // one that reuses a hole below the current slot (the shaft of a RoboMiner job on slot 0x94 landing in slot 1 waits a turn: scenario P3).
        // A replaced tile leaves a hole (ctx.holdTileErase).
        int32_t bound = ctx.w.globals36[7];
        for (auto& t : tiles) if (!t.dead) bound = std::max(bound, t.hdr.v4 & 0xffffff);
        bound += 1;
        ctx.holdTileErase = true;
        for (int32_t s = 0; s <= bound; ++s) {
            size_t i = tiles.size();
            for (size_t k = 0; k < tiles.size(); ++k) if (!tiles[k].dead && (tiles[k].hdr.v4 & 0xffffff) == s) { i = k; break; }
            if (i == tiles.size()) continue;
            if (tiles[i].state == 1 || tiles[i].state == 2) {               // RoboDozer / Digger / Miner jobs (vslot14)
                bool done = stepRobotJob(ctx, tiles[i]);
                if (!ctx.pendingPuts.empty() || !ctx.pendingReveals.empty()) flushPuts(ctx);   // also the sideways dig target (121) queued by FUN_1020_e294 at the first step: SCInternalPutBldg runs this turn
                if (done) continue;
            }
            if (tiles[i].state != 4) continue;
            Tile& t = tiles[i];
            MapCell* cell = ctx.ix.cellOf(t); Colony* col = cell ? ctx.ix.colonyOf(*cell) : nullptr;
            if (!col) continue;
            const BldgBuildRec& rec = ctx.tables.build[t.typeId];
            if (typeSetContains(t.bldType, TS_Roads)) {                 // Tile_LRoad_x3_stepConstruct (1030:d994): a road step also needs a Warehouse holding
                if (col->colonyId == 0x8000002) t.buildProgress--;      // Road Materials (product 13) and eats one unit of it; nothing happens at completion
                else {
                    if (!tileCanPay(ctx, *col, cell, rec.cost)) continue;
                    Tile* wh = roadMaterials(ctx, *col); if (!wh) continue;   // FUN_1030_dace
                    t.buildProgress--;
                    payStep(ctx, *col, t, rec);
                    warehouseTake(*wh, 1, 13);                               // FUN_1030_da22 (the same search again: the first such Warehouse in list order)
                }
                if (t.buildProgress < 1) { t.state = 5; flushPuts(ctx); }
                continue;
            }
            if (col->colonyId == 0x8000002) { t.buildProgress--; }
            else {
                if (!tileCanPay(ctx, *col, cell, rec.cost)) continue;
                t.buildProgress--;
                payStep(ctx, *col, t, rec);
            }
            if (t.buildProgress >= 1) continue;
            t.state = 5;                                              // Tile_SetState(5): operational, then the subclass's vslot14 work
            int ty = t.typeId, bt = t.bldType;
            if (ty == 10) seedCompleted(ctx, t);                      // Tile_Seed_stepConstruct
            else if (ty == 11) seedCommandCompleted(ctx, t);          // SeedCommand vslot14
            else if (ty == 62 || ty == 65) landerCompleted(ctx, t);   // landers
            else if (bt == 55) { if (t.extra.size() < 3) t.extra.resize(3, 0); t.extra[2] = 100; }        // Command vslot14 (1030:c1b2): 100 turns of fuel
            else if (bt == 63) monoStationCompleted(ctx, t);
            else if (bt >= 84 && bt <= 86) {                                                            // UGUniv vslot14: +0x20 = 100 (+100 with tech 97)
                if (t.extra.empty()) t.extra.push_back(0);
                t.extra[0] = 100; if (techFlag(colonyTech(ctx, *col), 97) == 0) t.extra[0] += 100;
            }
            else if (bt == 16 || bt == 51 || bt == 52 || bt == 96 || bt == 97) mineCompleted(ctx, t);   // Tile_DisMine_x5_vslot14
            else if (typeSetContains(bt, TS_Storage)) { if (MapCell* m = ctx.ix.cellOf(t)) createUnits(ctx, *m, 2, 4); }   // Tile_Storage_x2_stepConstruct (1028:45b0): two trucks (FUN_1030_7c50(cell, 2, type 4)) when it reaches state 5
            else if (bt >= 27 && bt <= 29) {                                                            // Tile_AgriDome_x3_vslot15 (1030:be80), the SetState(5) hook: Food every turn,
                t.rt_a4 = 30; t.rt_ac = 1; t.rt_aa = (int16_t)(bt == 27 ? 10 : bt == 28 ? 11 : 12);     // 10 / 11 / 12 a turn plus one for each researched topic 12, 14, 118
                const Site* tech = colonyTech(ctx, *col);
                for (int idx : { 0xc, 0xe, 0x76 }) if (techFlag(tech, idx) == 0) t.rt_aa++;
            }
            else if (bt == 44) col->v204 = 1;                                                           // Tile_Nano_stepConstruct (1028:272e): Colony+0x204, the simplified economy from now on
            else if (bt == 15 && col->colonyId != 0x8000002) ctx.post2B(0xe, col->hdr.v4);             // Tile_SpacePort_stepConstruct (1028:4194): newspaper story 0xe (not for the rebels)
            else if (typeSetContains(bt, TS_RoboCommand)) roboCommandAdopt(ctx, t);                    // Tile_RoboCmd_x2_vslot14: only the completing step adopts
            flushPuts(ctx);                                           // puts queued by the completion handlers exist at once
        }
        ctx.holdTileErase = false;
        ctx.ix.build(ctx.w);
    }
    // Tile_PayConstructionStep (1028:c952): tier-2 buildings skip every 10th turn, tier-3 every 5th
    static void payStep(SimContext& ctx, Colony& col, Tile& t, const BldgBuildRec& rec) {
        if (col.v206) return;
        if (typeSetContains(t.typeId, TS_Tier2)) { if (ctx.w.turnCounter % 10 == 0) return; }
        else if (typeSetContains(t.typeId, TS_Tier3)) { if (ctx.w.turnCounter % 5 == 0) return; }
        if (!col.v204) {
            for (int i = 0; i < 37; ++i) {
                int32_t need = rec.cost[i]; if (!need) continue;
                int32_t have = colonyAvailable(col, i);
                if (have < need) { colonyDeduct(ctx, col, R_MPG, need - have); need = have; }
                if (need) colonyDeduct(ctx, col, i, need);
            }
        } else {
            if (rec.cost[R_Power]) colonyDeduct(ctx, col, R_Power, rec.cost[R_Power]);
            if (rec.cost[R_People]) colonyDeduct(ctx, col, R_People, rec.cost[R_People]);
        }
    }
};

// ---- SCPower (5999, SCPower_run 1028:a9f4): stepPower (vslot13) for every tile whose bldType is in set 12
// {13, 18, 19, 20, 21, 55, 110}, with on = (state == 5). A plant *sets* its own cell's Power each turn (KeyedLongs_Add
// replaces the entry), so power is produced per turn, not stored. SeedCommand (11) is not in the set: it only counts its
// fuel down in SCFactory and becomes a Command (55) when it runs out (sim_gaps 1.3). UGTokamaks and UGGeoTherm give nothing.
struct SCPower : SimTask {
    SCPower() : SimTask(5999, "SCPower") {}
    void run(SimContext& ctx) override {
        for (auto& t : ctx.w.tiles) { if (t.dead) continue;
            if (!typeSetContains(t.bldType, TS_PowerSourcesIncCommand)) continue;
            MapCell* cell = ctx.ix.cellOf(t); if (!cell) continue;
            bool on = t.state == 5;
            switch (t.bldType) {
                case 13: cellSet(*cell, R_Power, on ? 50 : 0); break;                                   // SeedPower 1028:35b0
                case 18: if (solarSatelliteActive(ctx)) cellSet(*cell, R_Power, on ? 1000 : 0); break;   // SolrPwrRecvr 1028:43f6 (no else)
                case 19: case 20: case 21: cellSet(*cell, R_Power, on ? 1000 : 0); break;               // Tokamak class 1028:4f30
                case 55: {                                                                               // Command 1030:c12e
                    if (t.extra.size() < 3) t.extra.resize(3, 0);
                    int16_t& fuel = t.extra[2];
                    if (fuel < 1) cellSet(*cell, R_Power, 0);
                    else { cellSet(*cell, R_Power, on ? 50 : 0); fuel--; }
                    if (fuel > 0 && fuel < 25) { if (Colony* col = ctx.ix.colonyOf(*cell)) col->v1fe = 1; }
                    break; }
                default: break;                                                                          // 110 UGGeoTherm: stub
            }
        }
    }
    // FUN_1010_65d0(sub 9, 0x83) > 0: at least one Solar Power Satellite deployed (powers every receiver)
    static bool solarSatelliteActive(SimContext& ctx) { return ctx.w.game.satDeployed[0] > 0; }
};

// ---- Population helpers (the Colony+0x1f6 object: long[91] people by age at +4, s1ae = last "child" age)
static int32_t* popAges(Colony& c) { return reinterpret_cast<int32_t*>(c.sub.a); }
static void popBand(const Colony& c, int band, int& lo, int& hi) {       // FUN_1030_3948
    int kid = c.sub.s1ae;
    switch (band) { case 1: lo = 0; hi = 3; break; case 2: lo = 4; hi = kid; break; case 3: lo = kid + 1; hi = 39; break;
                    case 4: lo = 40; hi = 75; break; case 5: lo = 76; hi = 90; break; default: lo = 0; hi = 90; }
}
static int32_t popBandTotal(Colony& c, int band) { int lo, hi; popBand(c, band, lo, hi); int32_t t = 0; for (int a = lo; a <= hi && a < 91; ++a) t += popAges(c)[a]; return t; }   // FUN_1030_38f2
static int32_t popTotal(Colony& c) { int32_t t = 0; for (int a = 0; a < 91; ++a) t += popAges(c)[a]; return t; }   // FUN_1030_38b8
static int manhattan(const MapCell& a, const MapCell& b) { return a.hdr.v8 != b.hdr.v8 ? -1 : std::abs(a.pos.a - b.pos.a) + std::abs(a.pos.b - b.pos.b); }   // FUN_1030_bd74 (no level term!)
// FUN_1038_4d6e: the colony's operational (state 5) buildings whose type is in a set
static std::vector<MapCell*> colonyBuildingsIn(SimContext& ctx, Colony& c, int set) {
    std::vector<MapCell*> out;
    for (auto& ref : c.refs0c) { MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; if (t && t->state == 5 && typeSetContains(t->bldType, set)) out.push_back(m); }
    return out;
}
static Site* colonyTech(SimContext& ctx, const Colony& c) { for (auto& s : ctx.w.sites) if (s.hdr.v4 == c.colonyId) return &s; return nullptr; }   // FUN_1038_3fb0: World.find(Colony+0x200 owner)
static int16_t techFlag(const Site* s, int idx) { return (s && idx >= 0 && idx < 131) ? s->tech[idx] : 0; }   // ColonyTech+0x10 + idx*2; 0 = researched (FUN_1030_25b2 returns 1 when != 0... see notes)

// ---- Population mechanics (Colony+0x1f6 object; see popBand). Deaths are taken from a band evenly (FUN_1030_375a with a
// band) or from the oldest age downwards (band 0, also clears the per-band death carries at +0x18c).
static void popKill(Colony& c, int band, int32_t n) {
    int32_t* ages = popAges(c);
    if (band == 0) {
        for (int a = 90; a >= 0 && n > 0; --a) { int32_t take = std::min(n, ages[a]); ages[a] -= take; n -= take; }   // FUN_1030_3a3a
    } else {
        int lo, hi; popBand(c, band, lo, hi); int count = hi - lo + 1; if (count < 1) return;
        int32_t each = n / count, rem = n - each * count;
        for (int a = lo; a <= hi; ++a) { ages[a] -= each; if (rem) { ages[a]--; rem--; } if (ages[a] < 0) ages[a] = 0; }
    }
    std::memset(c.sub.d, 0, sizeof c.sub.d);
}
static void postEvent(SimContext& ctx, const Colony& c, const char* what, int32_t n) { ctx.events.push_back(c.name + ": " + what + " " + std::to_string(n)); }

// ---- SCPop (8999): C_1028_a6f6 (name "SCPop") — food, housing, births, deaths and life support for every live colony.
struct SCPop : SimTask {
    SCPop() : SimTask(8999, "SCPop") {}
    // FUN_1028_a3ae: one Food feeds ten people; a shortfall queues SCStarve (1..3 random deaths, difficulty-dependent)
    static void feed(SimContext& ctx, Colony& c) {
        if (c.v204 && techFlag(colonyTech(ctx, c), 0x82) == 0) return;   // simplified economy with "Food Production" (130) researched: no food needed
        int32_t pop = popTotal(c), food = colonyAvailable(c, R_Food);
        if (food == 0 && c.colonyId != 0x8000002 && pop > 0) { postEvent(ctx, c, "no food left", 0); ctx.post2B(0x11, c.hdr.v4); }
        int32_t fed = pop;
        if ((int64_t)food * 10 < pop) {
            fed = food * 10;
            int lo = 1, hi = 3;                                           // SCStarve_vslot2: difficulty 1-2 -> exactly 1, 4 -> 2..3, otherwise 1..3
            if (ctx.difficulty == 1 || ctx.difficulty == 2) { lo = 1; hi = 1; } else if (ctx.difficulty == 4) { lo = 2; hi = 3; }
            int32_t deaths = ctx.rand(lo, hi);
            postEvent(ctx, c, "starvation deaths", deaths);
            if (c.colonyId != 0x8000002) { ctx.post37(2, c.hdr.v4, c.v208, (int16_t)deaths); ctx.post2B(0xd, c.hdr.v4); }   // SCStarve_vslot2 1028:af08
            popKill(c, 0, deaths);                                        // SCStarve_run (priority 4999, same turn)
        }
        colonyDeduct(ctx, c, R_Food, (fed + 9) / 10);
    }
    // FUN_1028_a28a: housing. Returns people per operational residence (100 if none); sets the morale term v20a and the
    // per-turn crime term v20c from it.
    static int32_t housing(SimContext& ctx, Colony& c) {
        int32_t res = (int32_t)colonyBuildingsIn(ctx, c, TS_UGResidences).size();
        int32_t ratio = res == 0 ? 100 : popTotal(c) / res;
        if (ratio < 25)      { c.v20a = 1;   c.v20c = -1; return ratio; }
        if (ratio < 50)      { c.v20a = 0;   c.v20c = 0;  return ratio; }
        if (ratio < 75)      c.v20a = -5; else if (ratio < 85) c.v20a = -10; else if (ratio < 100) c.v20a = -15; else c.v20a = -20;
        c.v20c = 1; return ratio;
    }
    // FUN_1028_a4ee: births and natural deaths (only while housing is not overcrowded)
    static void grow(SimContext& ctx, Colony& c) {
        int32_t* ages = popAges(c);
        ages[0] += (int32_t)colonyBuildingsIn(ctx, c, TS_UGRed).size();   // FUN_1030_3548: +1 infant per operational set-38 building
        if (ctx.w.turnCounter % 12 == 0) {
            for (int a = 90; a > 0; --a) ages[a] = ages[a - 1]; ages[0] = 0;   // FUN_1030_387c: everyone ages a year (90+ vanish)
            int32_t adults = popBandTotal(c, 3) + popBandTotal(c, 4); int div = c.sub.s1a8 ? c.sub.s1a8 : 5;   // FUN_1028_a61e
            int32_t births = adults / div;
            if (births && c.colonyId != 0x8000002) { postEvent(ctx, c, "births", births); ctx.post2B(0xc, c.hdr.v4); ages[0] = births; }
        }
        if (c.v204 && techFlag(colonyTech(ctx, c), 0x82) == 0) return;   // simplified economy + Food Production researched: no natural deaths
        const int16_t* divisor = reinterpret_cast<const int16_t*>(c.sub.b);   // pop+0x174: per band
        const int16_t* chance  = reinterpret_cast<const int16_t*>(c.sub.c);   // pop+0x180: % chance per turn
        int32_t* carry = reinterpret_cast<int32_t*>(c.sub.d);                 // pop+0x18c
        for (int band = 1; band < 6; ++band) {
            if (!chance[band] || ctx.rand(1, 100) > chance[band]) continue;
            int step = divisor[band] ? 100 / divisor[band] : 100;             // FUN_1028_a188
            int32_t acc = popBandTotal(c, band) + carry[band];
            int32_t deaths = acc / step; carry[band] = acc - deaths * step;
            if (deaths) { popKill(c, band, deaths); if (c.colonyId != 0x8000002) { postEvent(ctx, c, "natural deaths", deaths); ctx.post37(2, c.hdr.v4, c.v208, (int16_t)deaths); ctx.post2B(0xd, c.hdr.v4); } }
        }
    }
    // FUN_1038_42cc: without any life-support source (set 45 building whose vslot20 is true) people die: 1, 2, 4, 8 … per turn
    static void lifeSupport(SimContext& ctx, Colony& c) {
        bool any = false;
        for (MapCell* m : colonyBuildingsIn(ctx, c, TS_CommandAndChapels)) if (Tile* t = ctx.ix.tile(m->v16)) if (SCProdSched::isLifeSource(*t)) any = true;
        if (any) { c.sub.l1aa = 0; return; }
        int32_t pop = popTotal(c); if (!pop) { if (ctx.resetAirDeathsAtZero) c.sub.l1aa = 0; return; }   // deliberate change 2 (ctx.resetAirDeathsAtZero): an empty colony starts over at 1
        c.sub.l1aa = c.sub.l1aa == 0 ? 1 : c.sub.l1aa * 2; if (c.sub.l1aa > pop) c.sub.l1aa = pop;
        popKill(c, 0, c.sub.l1aa); postEvent(ctx, c, "life-support deaths", c.sub.l1aa); if (c.colonyId != 0x8000002) ctx.post37(2, c.hdr.v4, c.v208, (int16_t)c.sub.l1aa);
        if (ctx.resetAirDeathsAtZero && popTotal(c) == 0) c.sub.l1aa = 0;   // the toll that emptied the colony does not carry over to the next arrivals
    }
    void run(SimContext& ctx) override {
        // FUN_1010_96d0 (C_1028_a6f6_addListener 1028:9efc): colonists still aboard die once the 10-turn grace is over
        { GameState& g = ctx.w.game;
          if (g.countdownOn && g.placeableCount(62) > 0) {                 // (a loaded game too: the original ticks whatever the save says)
              if (g.countdown > 0) g.countdown--;
              if (g.countdown == 0 && g.aboard > 0) {                        // FUN_1010_96d0: the same turn the countdown reaches 0 (not the next)
                  int k = ctx.w.turnCounter <= 50 ? 1 : ctx.w.turnCounter <= 60 ? 5 : 10;
                  k = std::min<int>(k, g.aboard); g.aboard = (int16_t)(g.aboard - k);
                  ctx.post37(2, g.playerColonyId, 0, k, 0); ctx.post2B(0x14, g.playerColonyId);
              }
          } }
        for (auto& c : ctx.w.colonies) {
            if (!c.v1fe) continue;
            if (c.colonyId != 0x8000002) feed(ctx, c);
            if (housing(ctx, c) < 100) grow(ctx, c);
            if (c.colonyId != 0x8000002) lifeSupport(ctx, c);
        }
    }
};

// ---- Trucks. Units of type 4 in a cell's unit list are trucks; each carries 50 (FUN_1038_1a30: count * 100 / 2).
static int trucksAt(SimContext& ctx, const MapCell& m) { int n = 0; for (auto id : m.list1e) if (auto* u = ctx.ix.unit(id)) if (u->typeId == 4) n++; return n; }
static int32_t storageRoom(const MapCell& m) { int32_t total = 0; for (auto& e : m.m22.e) if (e.first > 0) total += e.second; return 1000 - total; }   // FUN_1028_45e2/478a
// FUN_1028_3c32: 0 when the smelter's vslot16 says "full", else 1000 - the total that vslot16 summed up.
// Tile_SeedSmelter_vslot16 (1028:36bc): the output map's values at 4..28, full as soon as the sum passes 249 (the Seed Smelter's
// store is small: that is why the original stops hauling ore to it for turns at a time). Tile_Smelter_x2_vslot16 (1028:3c60):
// the same sum with 999 as the limit, and then every entry of the map is added once more (the 1000 - total room counts the
// products twice; kept as the original has it).
static int32_t smelterRoom(const Tile& t) {
    bool seed = t.bldType == 12; int32_t total = 0, limit = seed ? 249 : 999;
    for (int i = 4; i < 0x1d; ++i) { total += keyedGet(t.out, i); if (total > limit) return 0; }
    if (!seed) for (auto& e : t.out.e) { total += e.second; if (total > 999) return 0; }
    return 1000 - total;
}

// ---- Warehouses (Tile_Warehouse_x2, 58/59): Tile+0x20 list of goods records {+4 ?, +6 product, +8 luxury good, +10 qty,
// +0xc size} = Tile.items[k][0..4]. Capacity 100 size units (FUN_1028_67d4 sum, vslot16 "full" at >= 100).
static int32_t itemsSize(const Tile& t) { int32_t s = 0; for (auto& it : t.items) s += (uint16_t)it[4]; return s; }
static int32_t warehouseRoom(const Tile& t) { if (t.state != 5) return 0; int32_t u = itemsSize(t); return u < 100 ? 100 - u : 0; }   // FUN_1028_62c8
static bool warehouseFull(const Tile& t) { return itemsSize(t) >= 100; }                                                              // vslot16
static int warehouseCount(const Tile& t, int product) { for (auto& it : t.items) if (it[1] == product) return (uint16_t)it[3]; return 0; }   // FUN_1028_6744
// FUN_1028_6228: take n units of a product, dropping records that run out
static void warehouseTake(Tile& t, uint32_t n, int product) {
    for (size_t i = 0; i < t.items.size();) {
        auto& it = t.items[i]; if (it[1] != product) { ++i; continue; }
        uint32_t qty = (uint16_t)it[3];
        if (n < qty) { uint32_t unit = (uint16_t)it[4] / qty; it[3] = (int16_t)(qty - n); it[4] = (int16_t)((uint16_t)it[4] - n * unit); return; }
        n -= qty; t.items.erase(t.items.begin() + i);
        if (n == 0) return;
    }
}
// FUN_1028_6408: merge into a record with the same (+4, product, luxury), else append
// FUN_1030_dace / da22: the first Warehouse (set 4) in the colony's building-list order that holds Road Materials (product 13)
static Tile* roadMaterials(SimContext& ctx, Colony& col) {
    for (auto& ref : col.refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(m->v16))
        if (typeSetContains(t->bldType, TS_Warehouses) && warehouseCount(*t, 13) > 0) return t;
    return nullptr;
}
// FUN_1028_6408: merge into the record with the same (+4, product, luxury), else the record list's vslot1 (Shared_vslot1_1008_58a6) puts
// the new record at the HEAD of the list (the save, warehouseTake and the transfers walk it head first)
static void warehouseAdd(Tile& t, const std::vector<int16_t>& rec) {
    bool merged = false;
    for (auto& it : t.items) if (it[0] == rec[0] && it[1] == rec[1] && it[2] == rec[2]) { it[3] += rec[3]; it[4] += rec[4]; merged = true; }
    if (!merged) t.items.insert(t.items.begin(), rec);
}

// ---- Units (list 6). FUN_1030_7c50: create n units of a type in a cell (trucks also count into MapCell+0x34);
// FUN_1030_6e9c: remove n units of a type from a cell and destroy them (FUN_1028_e332).
static void createUnits(SimContext& ctx, MapCell& cell, int n, int type) {
    if (type == 4) cell.v34 = (int16_t)(cell.v34 + n);
    for (int i = 0; i < n; ++i) {
        ListSixItem u; u.hdr.v4 = ctx.w.allocId(0x06); u.hdr.v8 = cell.hdr.v4; u.typeId = (int16_t)type;
        ctx.w.listSix.push_back(u); cell.list1e.push_back(u.hdr.v4);
    }
    ctx.ix.build(ctx.w);
}
static void removeUnits(SimContext& ctx, MapCell& cell, int n, int type) {
    for (size_t i = 0; i < cell.list1e.size() && n > 0;) {
        ListSixItem* u = ctx.ix.unit(cell.list1e[i]);
        if (u && u->typeId == type) {
            int32_t id = cell.list1e[i]; cell.list1e.erase(cell.list1e.begin() + i); --n;
            auto& v = ctx.w.listSix; v.erase(std::remove_if(v.begin(), v.end(), [&](const ListSixItem& x) { return x.hdr.v4 == id; }), v.end()); ctx.w.holeFlag[6] = 1;   // FUN_1030_13f6 sets the unit array's hole flag
            ctx.ix.build(ctx.w);
        } else ++i;
    }
}

// ---- RoboCommand robot slots (Tile_RoboCmd_x2). Every robot the colony has is registered in a slot for 200 turns.
static int robotFreeSlots(const Tile& t) { int n = 0; for (auto& s : t.robots) if (s.due == 0) n++; return n; }   // FUN_1030_d144
static bool robotHasType(const Tile& t, int type, int except = -1) { for (int i = 0; i < 10; ++i) if (i != except && t.robots[i].type == type) return true; return false; }   // cf3a / d36e
// FUN_1030_d0a8 + d56a: the next robot type to look for: 1 2 3 4 12 8 9 11 5, then around again
static int robotNextType(Tile& t) {
    int cur = t.robotCursor, nx;
    switch (cur) { case 1: nx = 2; break; case 2: nx = 3; break; case 3: nx = 4; break; case 4: nx = 12; break; case 8: nx = 9; break;
                   case 9: nx = 11; break; case 11: nx = 5; break; case 12: nx = 8; break; default: nx = 1; break; }
    t.robotCursor = (int16_t)nx; return cur;
}
// FUN_1030_d180: put a robot in the first free slot (wears out in 200 turns) and bring it onto the map: Explorers raise
// the colony's explorer count (Colony+0x20e, max 10, FUN_1038_48e0), the rest become units in the RoboCommand's cell.
static void robotRegister(SimContext& ctx, Tile& rc, int type) {
    for (auto& s : rc.robots) {
        if (s.due != 0) continue;
        s.due = ctx.w.turnCounter + 200; s.type = (int16_t)type;
        s.flag = (type == 1 || type == 2 || type == 3 || type == 4 || type == 12) ? 0 : 1;   // FUN_1030_d340
        MapCell* cell = ctx.ix.cellOf(rc); if (!cell) return;
        if (type == 5) { if (Colony* c = ctx.ix.colonyOf(*cell)) c->v20e = (int16_t)std::min(10, c->v20e + 1); }
        else createUnits(ctx, *cell, 1, type);
        return;
    }
}

// FUN_1030_d3b2: a worn-out robot is renewed for another 200 turns if a Repair Robot (8) is registered here (another
// slot) or at another RoboCommand of the colony, and a Warehouse can give up one unit of product 7.
static bool robotRenew(SimContext& ctx, Tile& rc, int slot) {
    MapCell* cell = ctx.ix.cellOf(rc); Colony* col = cell ? ctx.ix.colonyOf(*cell) : nullptr; if (!col) return false;
    if (!robotHasType(rc, 8, slot)) {
        bool found = false;
        for (MapCell* m : colonyBuildingsIn(ctx, *col, TS_RoboCommand)) { Tile* o = ctx.ix.tile(m->v16); if (o && o != &rc && robotHasType(*o, 8)) { found = true; break; } }
        if (!found) return false;
    }
    for (MapCell* m : colonyBuildingsIn(ctx, *col, TS_Warehouses)) {
        Tile* wh = ctx.ix.tile(m->v16);
        if (wh && warehouseCount(*wh, 7)) { warehouseTake(*wh, 1, 7); rc.robots[slot].due = ctx.w.turnCounter + 200; return true; }
    }
    return false;
}
// Tile_RoboCmd_x2_vslot12 (1030:d26c, from SCFactory): robots past their due turn are renewed or taken off the map.
static void roboCommandStep(SimContext& ctx, Tile& rc) {
    for (int i = 0; i < 10; ++i) {
        auto& s = rc.robots[i];
        if (s.due == 0 || (uint32_t)s.due > (uint32_t)ctx.w.turnCounter) continue;
        if (robotRenew(ctx, rc, i)) continue;
        if (MapCell* cell = ctx.ix.cellOf(rc)) {
            if (s.type == 5) { if (Colony* c = ctx.ix.colonyOf(*cell)) c->v20e = (int16_t)std::max(0, c->v20e - 1); }   // FUN_1038_4900
            else removeUnits(ctx, *cell, 1, s.type);
        }
        s.due = 0; s.type = 0; s.flag = 0;
    }
}
// Tile_RoboCmd_x2_vslot14 (1030:cac2, from SCConstruct): the first RoboCommand to be operational (DAT_1050_5812, once
// per game) takes over the Dozers, Diggers, Miners and Trucks parked at the Command Center and tops the trucks up to 4.
static void roboCommandAdopt(SimContext& ctx, Tile& rc) {
    if (rc.state != 5) return;
    for (auto& t : ctx.w.tiles) if (typeSetContains(t.bldType, TS_RoboCommand) && t.robotsAdopted) return;
    for (auto& t : ctx.w.tiles) if (typeSetContains(t.bldType, TS_RoboCommand)) t.robotsAdopted = 1;
    MapCell* cell = ctx.ix.cellOf(rc); Colony* col = cell ? ctx.ix.colonyOf(*cell) : nullptr; if (!col) return;
    MapCell* cc = ctx.ix.cell(col->v10); if (!cc) return;
    size_t n = cc->list1e.size(); int trucks = 0, free = robotFreeSlots(rc);
    for (size_t i = 0; i < n && free; ++i) {
        if (i >= cc->list1e.size()) break;                 // the original indexes the shrinking list the same way
        ListSixItem* u = ctx.ix.unit(cc->list1e[i]); if (!u) continue;
        int type = u->typeId;
        if (type < 1 || type > 4) continue;
        if (type == 4) trucks++;
        removeUnits(ctx, *cc, 1, type); robotRegister(ctx, rc, type); --free;
    }
    for (; trucks < 4; ++trucks) robotRegister(ctx, rc, 4);
}
// Tile_DisMine_x5_vslot14 (1028:0fa4) on reaching state 5: the shaft's yield (Tile+0x22) becomes 100, and an ActiveMine gets a truck in its cell
// when it is the session's first (DAT_1050_4fbc) or automatic trucking is on (Settings +0x82)
// DAT_1050_4fbc: set when the first Mine got its truck. The original saves it as the third short of EVERY Beacon / Mine / Shaft tile (Tile_DisMine_x5_vslot3 1028:1452,
// v >= 2) and the last tile read restores it, so here it lives in those tiles' extra[2] (kept equal on all of them) plus the session flag.
bool mineTruckGiven(SimContext& ctx) {
    if (ctx.firstMineTruck) return true;
    for (auto& x : ctx.w.tiles) if (!x.dead && tileExtrasForType(x.typeId) == TileExtras::DISMINE && x.extra.size() > 2 && x.extra[2]) return true;
    return false;
}
static void mineCompleted(SimContext& ctx, Tile& t) {
    if (t.extra.size() < 3) t.extra.resize(3, 0);
    t.extra[0] = 100;
    if (typeSetContains(t.bldType, TS_ActiveMines) && (!mineTruckGiven(ctx) || ctx.w.game.trucking)) {
        ctx.firstMineTruck = true;
        for (auto& x : ctx.w.tiles) if (!x.dead && tileExtrasForType(x.typeId) == TileExtras::DISMINE) { if (x.extra.size() < 3) x.extra.resize(3, 0); x.extra[2] = 1; }
        if (MapCell* m = ctx.ix.cellOf(t)) createUnits(ctx, *m, 1, 4);
    }
}
// C_1030_e036_dtor_2 (1030:dcf4): a robot job tile (115..120) destroyed with Tile+0x24 == 0 returns its robot: the first slot of that robot type
// with flag 3 in the colony's RoboCommands (set 0x1e, building-list order) gets flag 0 and +0x28 = 0 (FUN_1030_cbf0). (Tile+0x24 != 0 names an
// object for FUN_1030_cc44 instead - the rebuild never sets it.)
void robotJobDestroyed(SimContext& ctx, Tile& job, MapCell& cell) {
    int type = (job.bldType == 115 || job.bldType == 119) ? 1 : (job.bldType == 116 || job.bldType == 120) ? 2 : job.bldType == 117 ? 3 : 0;   // FUN_1030_dfcc (0 for an Explorer or a dig target - the search then clears the first EMPTY slot still flagged 3)
    if (job.l20 != 0) return;
    Colony* col = ctx.ix.colony(cell.tileRef2a); if (!col) col = ctx.ix.colony(0x4000001); if (!col) return;
    for (MapCell* m : colonyBuildingsIn(ctx, *col, TS_RoboCommand)) {
        Tile* rc = ctx.ix.tile(m->v16); if (!rc) continue;
        for (auto& s : rc->robots) if (s.type == type && s.flag == 3) { s.flag = 0; s.l28 = 0; return; }
    }
}
void flushPuts(SimContext& ctx) {
    auto puts = std::move(ctx.pendingPuts); ctx.pendingPuts.clear();
    auto revs = std::move(ctx.pendingReveals); ctx.pendingReveals.clear();
    for (auto& pp : puts) internalPutBldg(ctx, pp.site, pp.colony, pp.type, pp.a, pp.b, pp.level, pp.terrainOnly, ctx.naturalTerrain, pp.ctorArg);
    for (auto& pp : revs) revealAround(ctx, pp.site, pp.colony, pp.a, pp.b, pp.level, ctx.naturalTerrain);
}

// ---- SCMoveBas (10000): the delivery half of SCMove. A truck load scheduled last turn arrives at its cell if the
// building there is still of the same type (C_1030_eb40_addListener); Storage only takes what fits (FUN_1030_ea50).
struct SCMoveBas : SimTask {
    SCMoveBas() : SimTask(10000, "SCMoveBas") {}
    void run(SimContext& ctx) override {
        auto& q = ctx.deliveries;
        for (size_t i = 0; i < q.size();) {
            if (q[i].dueTurn > ctx.w.turnCounter) { ++i; continue; }
            MapCell* m = ctx.ix.cell(q[i].cellId); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
            if (t && t->bldType == q[i].typeId) {
                int32_t room = typeSetContains(q[i].typeId, TS_Storage) ? storageRoom(*m) : 99999;
                for (auto& e : q[i].goods.e) { int32_t take = std::min(room, e.second); cellAdd(*m, e.first, take); room -= take; if (room <= 0) break; }
            }
            q.erase(q.begin() + i);
        }
    }
};

// ---- SCMove (9999): per colony, logistics (SCMove_run 1038:0c00), in the original order: robots from Warehouses to
// RoboCommand (FUN_1038_0e78), factory output to Warehouses (FUN_1038_1220), mines -> smelters (FUN_1038_19a0 when
// Settings+0x82, deliveries arrive next turn) and smelters -> Storage (FUN_1038_1940, immediate); then the v2 truck
// routes (FUN_1038_1c3e, truckRoutes).
struct SCMove : SimTask {
    SCMove() : SimTask(9999, "SCMove") {}
    void run(SimContext& ctx) override {
        for (auto& c : ctx.w.colonies) {
            warehousesToRoboCommand(ctx, c);
            factoriesToWarehouses(ctx, c);
            auto smelters = colonyBuildingsIn(ctx, c, TS_Smelters);
            if (!smelters.empty()) {
                if (ctx.autoTruckMines && ctx.w.game.trucking) minesToSmelters(ctx, c, smelters);   // Settings+0x82 "automatic trucking" (Preferences: Trucking is Automatic / Manual)
                smeltersToStorage(ctx, c, smelters);
            }
            truckRoutes(ctx, c);                                 // FUN_1038_1c3e: v2 truck routes
        }
    }
    // FUN_1038_0e78 -> 0e00 -> 0d8e: every RoboCommand fills its free slots from every Warehouse, one robot of each type
    // per pass through the type cycle.
    static void warehousesToRoboCommand(SimContext& ctx, Colony& c) {
        auto whs = colonyBuildingsIn(ctx, c, TS_Warehouses); if (whs.empty()) return;
        for (MapCell* rcCell : colonyBuildingsIn(ctx, c, TS_RoboCommand)) {
            Tile* rc = ctx.ix.tile(rcCell->v16); if (!rc) continue;
            for (MapCell* whCell : whs) {
                Tile* wh = ctx.ix.tile(whCell->v16); if (!wh) continue;
                int first = robotNextType(*rc), cur = first, free = robotFreeSlots(*rc);
                if (!free) continue;
                do {
                    if (warehouseCount(*wh, cur)) { warehouseTake(*wh, 1, cur); --free; robotRegister(ctx, *rc, cur); }
                    if (!free) break;
                    cur = robotNextType(*rc);
                } while (cur != first);
            }
        }
    }
    // FUN_1038_1220 / 11b0: surface factories first; if one of them found no Warehouse with room, the UG factories wait.
    static void factoriesToWarehouses(SimContext& ctx, Colony& c) {
        auto whs = colonyBuildingsIn(ctx, c, TS_Warehouses); if (whs.empty()) return;
        auto each = [&](int set) { for (MapCell* f : colonyBuildingsIn(ctx, c, set)) { Tile* t = ctx.ix.tile(f->v16); if (t && !factoryToWarehouses(ctx, whs, *t)) return false; } return true; };
        if (!each(TS_Factories)) return;
        each(TS_UGFactories);
    }
    // C_1018_56ce_ctor_1 (1038:0f8c): move the factory's finished goods (Tile+0x22 list) into each Warehouse that is not
    // full, at most min(room, 100) size units per record. The original computes the room once per Warehouse and, on a
    // partial move, reduces the record's size by that amount rather than by qty*unit; both kept. A full Warehouse is
    // dropped from the list (the index still advances, so the next one is skipped this pass). Returns whether any
    // Warehouse had room.
    static bool factoryToWarehouses(SimContext& ctx, std::vector<MapCell*>& whs, Tile& f) {
        bool any = false;
        for (size_t i = 0; i < whs.size(); ++i) {
            Tile* wh = ctx.ix.tile(whs[i]->v16); if (!wh) continue;
            if (warehouseFull(*wh)) { whs.erase(whs.begin() + i); continue; }   // (i still advances, as in the original)
            any = true;
            uint32_t room = (uint32_t)warehouseRoom(*wh);
            for (size_t k = 0; k < f.items.size();) {
                auto& it = f.items[k];
                uint32_t qty = (uint16_t)it[3]; if (!qty) { ++k; continue; }
                uint32_t unit = (uint16_t)it[4] / qty; if (!unit) unit = 1;
                uint32_t amt = std::min<uint32_t>(room, 100); if (!amt) break;
                uint32_t n = amt / unit; if (!n) break;
                std::vector<int16_t> rec = { it[0], it[1], it[2], 0, 0 };
                if (n < qty) { it[4] = (int16_t)((uint16_t)it[4] - amt); it[3] = (int16_t)(qty - n); ++k; }
                else { n = qty; f.items.erase(f.items.begin() + k); }
                rec[3] = (int16_t)n; rec[4] = (int16_t)(n * unit);
                warehouseAdd(*wh, rec);
            }
        }
        return any;
    }
    // FUN_1038_13da / 134a: the next building in the list with room, advancing the cursor
    static MapCell* nextWithRoom(SimContext& ctx, std::vector<MapCell*>& list, size_t& cursor, int32_t& room, bool smelter) {
        while (cursor < list.size()) {
            MapCell* m = list[cursor++]; Tile* t = ctx.ix.tile(m->v16); if (!t) return nullptr;
            room = smelter ? smelterRoom(*t) : storageRoom(*m);
            if (room > 0) return m;
        }
        room = 0; return nullptr;
    }
    // The mines FUN_1038_19a0 hauls from: FUN_1038_4d6e(colony, set 2) = the operational (state 5) mines in list order. Deliberate change (Kyle, pass 62w, ctx.haulDeadMines):
    // the Mined-Out ones (state 9) follow them for as long as their cell still holds ore - hauling stops once a mine is both dead and empty. They come after the live
    // mines, so a Smelter with little room (the Seed Smelter's 249) is never taken from a working mine to empty a dead one.
    static std::vector<MapCell*> haulableMines(SimContext& ctx, Colony& c) {
        auto mines = colonyBuildingsIn(ctx, c, TS_ActiveMines);
        if (!ctx.haulDeadMines) return mines;
        std::vector<MapCell*> dead;
        for (auto& ref : c.refs0c) {
            MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
            if (!t || t->state != 9 || !typeSetContains(t->bldType, TS_ActiveMines)) continue;
            int32_t ore = 0; for (int r = 4; r < 14; ++r) ore += cellGet(*m, r);
            if (ore > 0 && std::find(dead.begin(), dead.end(), m) == dead.end()) dead.push_back(m);   // (a cell listed twice is hauled once)
        }
        mines.insert(mines.end(), dead.begin(), dead.end());
        return mines;
    }
    static void minesToSmelters(SimContext& ctx, Colony& c, std::vector<MapCell*>& smelters) {
        auto mines = haulableMines(ctx, c);
        if (mines.empty()) return;
        size_t cur = 0; int32_t room = 0;
        MapCell* dst = nextWithRoom(ctx, smelters, cur, room, true); if (!dst) return;
        static const bool traceMines = std::getenv("OUTPOST_TRACE_MINES") != nullptr;
        for (MapCell* mine : mines) {
            Tile* mt = ctx.ix.tile(mine->v16); if (!mt) continue;
            int32_t cap = trucksAt(ctx, *mine) * 50; if (!cap || mine->m22.e.empty()) continue;
            KeyedLongs batch; if (mt->extra.size() < 2) mt->extra.resize(2, 4); int first = mt->extra[1], last = 0;
            int ore = rotateOre(*mt);                                 // FUN_1028_0d80: current ore index, then advance
            if (traceMines) std::fprintf(stderr, "    minesToSmelters: mine %08x cell %08x cap %d cursor %d -> %d, dst %08x room %d\n", mt->hdr.v4, mine->hdr.v4, cap, first, mt->extra[1], dst ? dst->hdr.v4 : 0, room);
            for (;;) {                                                // FUN_1038_16f2: round the ores until the cursor is back at the last ore taken (or at the first one when nothing was)
                int32_t amt = cellGet(*mine, ore);
                if (amt) {
                    int32_t take = std::min({amt, cap, room});
                    cap -= take; room -= take; keyedSet(batch, ore, take); cellSet(*mine, ore, amt - take); last = ore;
                    if (room == 0) {
                        ctx.deliveries.push_back({ctx.w.turnCounter + 1, dst->hdr.v4, ctx.ix.tile(dst->v16)->bldType, batch}); batch = KeyedLongs();   // FUN_1038_1ac6
                        dst = nextWithRoom(ctx, smelters, cur, room, true); if (!dst) return;
                    }
                }
                if (cap == 0 || room == 0) break;
                ore = rotateOre(*mt);
                if (ore == last || (last == 0 && ore == first)) break;
            }
            if (!batch.e.empty()) ctx.deliveries.push_back({ctx.w.turnCounter + 1, dst->hdr.v4, ctx.ix.tile(dst->v16)->bldType, batch});
        }
    }
    static int rotateOre(Tile& mine) { if (mine.extra.size() < 2) mine.extra.resize(2, 4); int cur = mine.extra[1]; int next = (cur >= 4 && cur < 13) ? cur + 1 : 4; mine.extra[1] = (int16_t)next; return cur; }   // FUN_1028_0d80 + 1646: Tile+0x20 = extra[1]   // FUN_1028_0d80 + 1646
    static void smeltersToStorage(SimContext& ctx, Colony& c, std::vector<MapCell*>& smelters) {
        auto storages = colonyBuildingsIn(ctx, c, TS_Storage);
        if (storages.empty()) return;
        size_t cur = 0; int32_t room = 0;
        MapCell* dst = nextWithRoom(ctx, storages, cur, room, false); if (!dst) return;
        for (MapCell* sm : smelters) {
            int32_t cap = trucksAt(ctx, *dst) * 50; if (!cap) continue;      // trucks are counted at the Storage end of this leg
            Tile* st = ctx.ix.tile(sm->v16); if (!st) continue;
            KeyedLongs batch;
            for (size_t i = 0; i < st->out.e.size(); ++i) {
                int idx = st->out.e[i].first; int32_t amt = st->out.e[i].second;
                if (!amt || idx <= 13 || idx >= 29) continue;
                int32_t take = std::min({amt, cap, room});
                cap -= take; room -= take; keyedSet(batch, idx, take); st->out.e[i].second = amt - take;
                if (room == 0) {
                    deliver(ctx, *dst, batch); batch = KeyedLongs();            // FUN_1038_1b3a
                    dst = nextWithRoom(ctx, storages, cur, room, false); if (!dst) return;
                    cap = trucksAt(ctx, *dst) * 50;
                }
                if (cap == 0 || room == 0) break;
            }
            if (!batch.e.empty()) deliver(ctx, *dst, batch);
        }
    }
    static void deliver(SimContext& ctx, MapCell& storage, const KeyedLongs& goods) {
        int32_t room = storageRoom(storage); (void)ctx;
        for (auto& e : goods.e) { int32_t take = std::min(room, e.second); cellAdd(storage, e.first, take); room -= take; if (room <= 0) break; }
    }
};

// ==== Trucks on routes (v2): SCMove_TruckRoutes (1038:1c3e) and the transport queue DAT_1050_5a64 (TransportQueue_Tick
// 1038:7a76, run from SCRoboMove). A cell with assigned trucks (MapCell+0x32 = v32, +0x34 = v34 parked) and a route
// (+0x36 = list36, waypoint cell ids) sends its goods as Shipments: one per 100 size units and truck. A shipment moves
// 60 movement points a turn along its waypoints; at the last one it is delivered and its trucks are parked at the
// source again. Pending records (+0x3a = items3a, from Transfer Assets) go first; goods that cannot be stored at the
// destination wait there in its arrived list (+0x3e = items3e). Records are 5 shorts {res, product, luxury, qty, size}.
static int productSize(int type) { switch (type) { case 4: return 6; case 6: case 15: case 16: case 17: case 18: case 19: return 10; case 7: return 2; case 13: case 14: return 1; default: return 3; } }   // FUN_1020_c3b4
static int luxurySize(int id) { return id == 15 ? 1 : 3; }                                                                            // FUN_1020_c42e
static void parkTrucks(MapCell& m, int n) { m.v34 = (int16_t)std::min<int>(n, m.v32); }                                              // FUN_1030_6c4c
static Shipment newShipment(SimContext& ctx, MapCell& src, int trucks) {   // C_1038_78de ctors: route copy, start at the source, first waypoint
    Shipment s; s.source = src.hdr.v4; s.trucks = (int16_t)trucks; s.pos = src.pos; s.route = src.list36;
    for (size_t i = 0; i < s.route.size(); ++i) if (s.route[i]) { s.target = s.route[i]; s.route.erase(s.route.begin() + i); break; }   // FUN_1010_8fba
    (void)ctx; return s;
}
static int32_t loadTotal(const KeyedLongs& k) { int32_t t = 0; for (auto& e : k.e) t += e.second; return t; }   // FUN_1020_ba94
// FUN_1030_6a2c: merge into the arrived list (+0x3e) by (res, product, luxury)
static void cellArrive(MapCell& m, std::vector<int16_t> rec) {
    for (auto& it : m.items3e) if (it.size() >= 5 && it[0] == rec[0] && it[1] == rec[1] && it[2] == rec[2]) { it[3] += rec[3]; it[4] += rec[4]; return; }
    m.items3e.push_back(rec);
}
// FUN_1038_201a: ship (part of) the first pending record with up to trucks*100 size units in ONE shipment
static bool dispatchPending(SimContext& ctx, MapCell& cell) {
    if (cell.items3a.empty()) return false;
    std::vector<int16_t> rec = cell.items3a.front(); cell.items3a.erase(cell.items3a.begin()); rec.resize(5, 0);   // FUN_1030_6b16
    int trucks = cell.v34; int32_t cap = trucks * 100; int used = 0; bool shipped = false;
    auto ship = [&](Shipment s) { ctx.w.shipments.push_back(s); shipped = true; };
    uint16_t qty = (uint16_t)rec[3];
    if (rec[0]) {
        uint32_t n = std::min<uint32_t>(qty, (uint32_t)cap); rec[3] = (int16_t)(qty - n);
        used = (int)((n + 99) / 100);
        Shipment s = newShipment(ctx, cell, used); s.res = rec[0]; s.qty = (int32_t)n; ship(s);
    } else if (rec[1] || rec[2]) {
        int unit = rec[1] ? productSize(rec[1]) : luxurySize(rec[2]);
        int32_t size = (int32_t)qty * unit; if (size > cap) size = cap;
        int32_t n = size / unit; rec[3] = (int16_t)(qty - n);
        used = (size + 99) / 100;
        Shipment s = newShipment(ctx, cell, used); if (rec[1]) s.product = rec[1]; else s.luxury = rec[2]; s.qty = n; ship(s);
    }
    if (shipped) parkTrucks(cell, trucks - used);
    if (rec[3] != 0) cell.items3a.push_back(rec);                                                       // FUN_1030_6c66(cell, 0, rec)
    return shipped;
}
// FUN_1038_2306: a factory ships its shelf (Tile+0x22), one record (at most 100 size units) per truck
static void factoryLeg(SimContext& ctx, MapCell& cell, Tile& t) {
    int trucks = cell.v34; std::vector<std::vector<int16_t>> keep;   // [port] records with nothing to ship are kept aside (the original would spin on them)
    while (!t.items.empty()) {
        std::vector<int16_t> it = t.items.front(); t.items.erase(t.items.begin()); it.resize(5, 0);
        uint16_t qty = (uint16_t)it[3]; if (!qty) continue;                                     // empty record: deleted
        if (!it[1] && !it[2]) { keep.push_back(it); continue; }
        int unit = it[1] ? productSize(it[1]) : luxurySize(it[2]);
        int32_t size = std::min<int32_t>((int32_t)qty * unit, 100), n = size / unit;
        it[3] = (int16_t)(qty - n);
        if (it[3] != 0) t.items.push_back(it);                                                  // the rest goes back on the shelf (its size field is not reduced, as in the original)
        Shipment s = newShipment(ctx, cell, 1); if (it[1]) s.product = it[1]; else s.luxury = it[2]; s.qty = n;
        ctx.w.shipments.push_back(s);
        if (--trucks == 0) break;
    }
    for (auto& k : keep) t.items.push_back(k);
    parkTrucks(cell, trucks);
}
// FUN_1038_24e8: a smelter ships its output map (Tile+0x28) in loads of 100
static void smelterLeg(SimContext& ctx, MapCell& cell, Tile& t) {
    int trucks = cell.v34; int32_t cap = 100; KeyedLongs load;
    for (size_t i = 0; i < t.out.e.size(); ++i) {
        int idx = t.out.e[i].first; int32_t amt = t.out.e[i].second; if (!amt) continue;
        int32_t take = std::min(amt, cap);
        t.out.e[i].second = amt - take; keyedAdd(load, idx, take); cap -= take;
        if (cap == 0) {
            Shipment s = newShipment(ctx, cell, 1); s.load = load; s.qty = loadTotal(load); ctx.w.shipments.push_back(s);
            load = KeyedLongs();
            if (--trucks == 0) break;
            cap = 100;
        }
    }
    if (loadTotal(load)) { Shipment s = newShipment(ctx, cell, 1); s.load = load; s.qty = loadTotal(load); ctx.w.shipments.push_back(s); }   // (the partial load's truck is not counted off)
    parkTrucks(cell, trucks);
}
static int rotateOreCursor(Tile& mine) { if (mine.extra.size() < 2) mine.extra.resize(2, 4); int cur = mine.extra[1]; int next = (cur >= 4 && cur < 13) ? cur + 1 : 4; mine.extra[1] = (int16_t)next; return cur; }   // FUN_1028_0d80
// FUN_1038_26ee: a mine ships the ore in its cell, round robin over the ores
static void mineLeg(SimContext& ctx, MapCell& cell, Tile& t) {
    int trucks = cell.v34; int32_t cap = 100; KeyedLongs load;
    int first = rotateOreCursor(t), ore = first;
    do {
        int32_t amt = cellGet(cell, ore);
        if (amt) {
            int32_t take = std::min(amt, cap);
            cellSet(cell, ore, amt - take); keyedAdd(load, ore, take); cap -= take;
            if (cap == 0) {
                Shipment s = newShipment(ctx, cell, 1); s.load = load; s.qty = loadTotal(load); ctx.w.shipments.push_back(s);
                load = KeyedLongs();
                if (--trucks == 0) break;
                cap = 100;
            }
        }
        ore = rotateOreCursor(t);
        if (first == 0) first = ore;
    } while (first != ore);
    if (loadTotal(load)) { Shipment s = newShipment(ctx, cell, 1); s.load = load; s.qty = loadTotal(load); ctx.w.shipments.push_back(s); }
    parkTrucks(cell, trucks);
}
static void truckRoutes(SimContext& ctx, Colony& c) {
    for (auto& ref : c.refs0c) {
        MapCell* m = ctx.ix.cell(ref.first); if (!m || m->v34 == 0 || m->list36.empty()) continue;
        if (dispatchPending(ctx, *m)) continue;
        Tile* t = ctx.ix.tile(m->v16); if (!t) continue;
        if (typeSetContains(t->bldType, TS_Smelters)) smelterLeg(ctx, *m, *t);
        else if (typeSetContains(t->bldType, TS_ActiveMines)) mineLeg(ctx, *m, *t);
        else if (typeSetContains(t->bldType, TS_Factories) || typeSetContains(t->bldType, TS_UGFactories)) factoryLeg(ctx, *m, *t);
    }
}
static MapCell* cellAtPos(SimContext& ctx, const Triple& p) { for (auto& m : ctx.w.mapCells) if (m.pos.a == p.a && m.pos.b == p.b && m.pos.c == p.c) return &m; return nullptr; }
// Shipment_StepCost (1038:6e1a) of entering the cell at p
static int stepCost(SimContext& ctx, const Triple& p) {
    MapCell* m = cellAtPos(ctx, p); int code;
    if (!m) { int g = ctx.naturalTerrain ? ctx.naturalTerrain(p.a, p.b, p.c) : (p.c ? 7 : 1); code = g >= 7 ? g - 1 : g; }   // ground code -> tile type
    else { Tile* t = ctx.ix.tile(m->v16); code = t ? t->bldType : 0; }
    if (code >= 1 && code <= 9) { switch (code) { case 1: return 20; case 2: case 6: return 60; case 3: case 7: return 120; case 4: case 8: return 240; default: return 15; } }
    if (typeSetContains(code, TS_Roads)) return 12;
    if (typeSetContains(code, TS_Monorail) || code == 63) return 10;
    return 15;
}
// FUN_1038_6d24: one step toward the target: the a axis first, then b, then the level (only from a Core / UGCore cell)
static bool stepToward(SimContext& ctx, const Shipment& s, const MapCell& tgt, Triple& next) {
    int da = tgt.pos.a - s.pos.a, db = tgt.pos.b - s.pos.b, dl = tgt.pos.c - s.pos.c;
    if (!da && !db && !dl) return false;
    next = s.pos;
    if (da) { next.a = (int16_t)(next.a + (da < 0 ? -1 : 1)); return true; }
    if (db) { next.b = (int16_t)(next.b + (db < 0 ? -1 : 1)); return true; }
    MapCell* here = cellAtPos(ctx, s.pos); Tile* t = here ? ctx.ix.tile(here->v16) : nullptr;
    if (t && (t->bldType == 71 || t->bldType == 106)) { next.c = (int16_t)(next.c + (dl < 0 ? -1 : 1)); return true; }   // FUN_1038_6c68
    return false;                                                                                                  // (treated as arrived)
}
// Object_dtor_15 (1038:7356): unload at the destination
static void deliver(SimContext& ctx, Shipment& s, MapCell& d) {
    Tile* t = ctx.ix.tile(d.v16); int type = t ? t->bldType : 0;
    auto intoCell = [&]() {                                                                     // Object_dtor_13
        if (!s.load.e.empty()) { for (auto& e : s.load.e) if (e.second) cellAdd(d, e.first, e.second); }
        else if (s.res) cellAdd(d, s.res, s.qty);
        else if (s.product) createUnits(ctx, d, s.qty, s.product);
        else if (s.luxury) cellArrive(d, { 0, 0, s.luxury, (int16_t)s.qty, (int16_t)(luxurySize(s.luxury) * s.qty) });
    };
    auto waitThere = [&]() {                                                                    // Object_dtor_14
        if (!s.load.e.empty()) { for (auto& e : s.load.e) if (e.second) cellArrive(d, { e.first, 0, 0, (int16_t)e.second, (int16_t)e.second }); }
        else if (s.res) cellArrive(d, { s.res, 0, 0, (int16_t)s.qty, (int16_t)s.qty });
        else if (s.product) { createUnits(ctx, d, s.qty, s.product); cellArrive(d, { 0, s.product, 0, (int16_t)s.qty, (int16_t)(productSize(s.product) * s.qty) }); }
        else if (s.luxury) cellArrive(d, { 0, 0, s.luxury, (int16_t)s.qty, (int16_t)(luxurySize(s.luxury) * s.qty) });
    };
    if (t && typeSetContains(type, TS_Warehouses)) {
        if (warehouseRoom(*t) >= s.qty && (s.product || s.luxury)) {
            if (s.product) warehouseAdd(*t, { 0, s.product, 0, (int16_t)s.qty, (int16_t)(productSize(s.product) * s.qty) });
            else warehouseAdd(*t, { 0, 0, s.luxury, (int16_t)s.qty, (int16_t)(luxurySize(s.luxury) * s.qty) });
        } else waitThere();
    } else if (t && typeSetContains(type, TS_Storage)) {
        if ((s.res || !s.load.e.empty()) && storageRoom(d) >= s.qty) intoCell(); else waitThere();
    } else intoCell();
    if (MapCell* src = ctx.ix.cell(s.source)) parkTrucks(*src, src->v34 + s.trucks);         // the trucks are back at the source
    s.res = s.product = s.luxury = 0; s.qty = 0; s.load.e.clear();
}
// Shipment_Advance (1038:6a0e)
static void shipmentAdvance(SimContext& ctx, Shipment& s) {
    if (s.waiting) return;
    MapCell* tgt = ctx.ix.cell(s.target);
    s.mp = (int16_t)(s.mp + 60);
    for (int guard = 0; guard < 10000; ++guard) {
        Triple next;
        if (!tgt || !stepToward(ctx, s, *tgt, next)) {
            int32_t nxt = 0; for (size_t i = 0; i < s.route.size(); ++i) if (s.route[i]) { nxt = s.route[i]; s.route.erase(s.route.begin() + i); break; }
            if (!nxt) { if (tgt) deliver(ctx, s, *tgt); else s.qty = 0; return; }
            Tile* tt = tgt ? ctx.ix.tile(tgt->v16) : nullptr;
            if (tt && tt->bldType == 63) { s.waiting = 1; s.target = nxt; return; }               // MonoStation (set 64): wait for a train
            s.target = nxt; tgt = ctx.ix.cell(nxt);
            continue;
        }
        int cost = stepCost(ctx, next);
        if (s.mp < cost) break;
        s.mp = (int16_t)(s.mp - cost); s.pos = next;
    }
}
static bool shipmentDone(Shipment& s) {                                                       // FUN_1038_6b3c
    if (!s.res && !s.product && !s.luxury && s.load.e.empty() && s.qty) s.qty = 0;
    return s.qty == 0;
}
// ---- Monorail trains (C_1030_b932). A train is created when a MonoStation completes next to a MonoXFormer (vslot14
// 1028:20b6 / 21ba, FUN_1038_79b2) and removed with the station (FUN_1038_79f2). Track: LMono 22 runs along b, RMono 23
// along a, XMono 24 is a junction. In 1.51 the train can never enter a station (FUN_1030_b2aa only accepts set 66 =
// 22..24), the junction connection bits are stubs (FUN_1028_1c1c / 20b0 return 0, so a junction just reverses the train,
// FUN_1030_b142) and nothing ever puts a shipment into a station's list: trains run back and forth and carry nothing,
// and shipments that reach a MonoStation wait there. All of that is kept.
static Tile* tileAtPos(SimContext& ctx, int a, int b, int c) { Triple p{ (int16_t)a, (int16_t)b, (int16_t)c }; MapCell* m = cellAtPos(ctx, p); return m ? ctx.ix.tile(m->v16) : nullptr; }
static bool isTrack(Tile* t) { return t && typeSetContains(t->bldType, TS_Monorail); }
static MapCell* trainNext(SimContext& ctx, MonoTrain& tr) {                                    // FUN_1030_b578
    if (!cellAtPos(ctx, tr.pos)) return nullptr;
    int a = tr.pos.a, b = tr.pos.b, c = tr.pos.c;
    auto at = [&](int na, int nb) -> MapCell* { Triple p{ (int16_t)na, (int16_t)nb, (int16_t)c }; MapCell* m = cellAtPos(ctx, p); return m && isTrack(ctx.ix.tile(m->v16)) ? m : nullptr; };   // FUN_1030_b2aa
    MapCell* n = nullptr;
    switch (tr.dir) {
    case 0:                                                                                       // FUN_1030_b344: first track around
        if ((n = at(a, b - 1))) tr.dir = 1; else if ((n = at(a, b + 1))) tr.dir = 3; else if ((n = at(a - 1, b))) tr.dir = 4; else if ((n = at(a + 1, b))) tr.dir = 2;
        break;
    case 1: case 3: n = at(a, tr.dir == 1 ? b - 1 : b + 1); if (n) { int ty = ctx.ix.tile(n->v16)->bldType; if (ty != 22 && ty != 24 && ty != 63) n = nullptr; } break;
    case 2: case 4: n = at(tr.dir == 2 ? a + 1 : a - 1, b); if (n) { int ty = ctx.ix.tile(n->v16)->bldType; if (ty != 23 && ty != 24 && ty != 63) n = nullptr; } break;
    default: break;
    }
    if (n) tr.pos = n->pos;
    return n;
}
static void monoTrainTick(SimContext& ctx, MonoTrain& tr) {                                    // MonoTrain_Tick 1030:affc
    auto flag = [&](MapCell* m, int v) { Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; if (t && (t->bldType == 22 || t->bldType == 23 || t->bldType == 25 || t->bldType == 26)) t->monoTrain = (int16_t)v; };
    MapCell* cur = cellAtPos(ctx, tr.pos); flag(cur, 0);
    for (int i = 0; i < 6; ++i) {
        MapCell* n = trainNext(ctx, tr); if (!n) break;
        cur = n; int ty = ctx.ix.tile(n->v16)->bldType;
        if (ty == 24 || ty == 63) tr.dir = (int16_t)(tr.dir == 1 ? 3 : tr.dir == 2 ? 4 : tr.dir == 3 ? 1 : tr.dir == 4 ? 2 : tr.dir);   // FUN_1030_b142 with no connection bits
        if (ty == 63) break;                                                                      // FUN_1030_b454 (unreachable in 1.51)
    }
    flag(cur, 1);
}
void monoStationCompleted(SimContext& ctx, Tile& st) {                                         // Tile_MonoStation_vslot14
    MapCell* m = ctx.ix.cellOf(st); if (!m) return;
    int a = m->pos.a, b = m->pos.b, c = m->pos.c;
    Tile* n[4] = { tileAtPos(ctx, a, b - 1, c), tileAtPos(ctx, a, b + 1, c), tileAtPos(ctx, a - 1, b, c), tileAtPos(ctx, a + 1, b, c) };
    for (Tile* t : n) if (t && t->bldType == 64) { MonoTrain tr; tr.cell = m->hdr.v4; tr.pos = m->pos; ctx.w.trains.push_back(tr); return; }
}
void monoStationRemoved(World& w, int32_t cellId) {                                            // FUN_1038_79f2
    w.trains.erase(std::remove_if(w.trains.begin(), w.trains.end(), [&](const MonoTrain& t) { return t.cell == cellId; }), w.trains.end());
}
static void transportTick(SimContext& ctx) {                                                  // TransportQueue_Tick 1038:7a76
    for (auto& s : ctx.w.shipments) shipmentAdvance(ctx, s);
    auto& v = ctx.w.shipments; v.erase(std::remove_if(v.begin(), v.end(), [](Shipment& s) { return shipmentDone(s); }), v.end());
    for (auto& tr : ctx.w.trains) monoTrainTick(ctx, tr);
}

// ---- Player commands for trucks (the Transit menu of the tile popup)
std::vector<CellAsset> cellAssets(SimContext& ctx, MapCell& m) {                              // FUN_1018_5292
    std::vector<CellAsset> out;
    for (int r = 0x21; r >= 0; --r) if (int32_t v = cellGet(m, r)) out.push_back({ 1, r, v });
    if (Tile* t = ctx.ix.tile(m.v16)) if (typeSetContains(t->bldType, TS_Warehouses))
        for (auto& it : t->items) {
            if (it.size() < 5) continue;
            int p = it[1]; if (p == 7 || p == 13 || p == 14) out.push_back({ 5, p, (uint16_t)it[3] });
            if (it[2]) out.push_back({ 6, it[2], (uint16_t)it[3] });
        }
    for (auto& it : m.items3e) {
        if (it.size() < 5) continue;
        if (it[0]) out.push_back({ 1, it[0], (uint16_t)it[3] });
        if (it[1]) out.push_back({ 5, it[1], (uint16_t)it[3] });
        if (it[2]) out.push_back({ 6, it[2], (uint16_t)it[3] });
    }
    return out;
}
bool cellHasAssets(SimContext& ctx, MapCell& m) {                                             // FUN_1030_69cc
    if (!m.items3e.empty()) return true;
    if (loadTotal(m.m22)) return true;
    Tile* t = ctx.ix.tile(m.v16);
    return t && typeSetContains(t->bldType, TS_Warehouses) && itemsSize(*t) != 0;
}
void transferAssets(SimContext& ctx, MapCell& m, const CellAsset& a, int n) {                 // FUN_1018_50ea + FUN_1030_6c66(cell, 1, rec)
    if (n <= 0) return;
    std::vector<int16_t> rec = { 0, 0, 0, (int16_t)n, 0 };
    if (a.kind == 1) rec[0] = (int16_t)a.id; else if (a.kind == 5) rec[1] = (int16_t)a.id; else if (a.kind == 6) rec[2] = (int16_t)a.id; else return;
    m.items3a.push_back(rec);
    if (rec[1]) removeUnits(ctx, m, n, rec[1]);
    else if (rec[0]) cellAdd(m, rec[0], -n);
    else if (Tile* t = ctx.ix.tile(m.v16)) if (typeSetContains(t->bldType, TS_Warehouses)) tileTakeLuxury(*t, 0, (uint32_t)n);
}
// FUN_1038_3aa6: trucks not assigned to a route: idle RoboCommand truck slots, or the truck units at the SeedCommand
static int seedCommandTrucks(SimContext& ctx, Colony& c, MapCell** where) {
    for (auto& ref : c.refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(m->v16)) if (t->bldType == 11) {
        if (where) *where = m; int n = 0; for (auto id : m->list1e) if (auto* u = ctx.ix.unit(id)) if (u->typeId == 4) n++; return n; }
    if (where) *where = nullptr; return 0;
}
int idleTrucks(SimContext& ctx, Colony& c) {
    auto rcs = colonyBuildingsIn(ctx, c, TS_RoboCommand);
    if (rcs.empty()) return seedCommandTrucks(ctx, c, nullptr);
    int n = 0; for (MapCell* m : rcs) if (Tile* rc = ctx.ix.tile(m->v16)) for (auto& s : rc->robots) if (s.type == 4 && s.flag == 0) n++;   // FUN_1030_ce2e
    return n;
}
// C_1038_8c2e_vslot30: FUN_1030_6c1a(cell, n) then FUN_1038_387e moves the difference between the cell and the pool
void assignTrucks(SimContext& ctx, Colony& c, MapCell& m, int n) {
    int old = m.v32;
    m.v32 = (int16_t)n; m.v34 = (int16_t)(m.v34 + (n - old)); if (m.v32 < 0) m.v32 = 0;
    if (n == old) return;
    auto rcs = colonyBuildingsIn(ctx, c, TS_RoboCommand);
    if (rcs.empty()) {
        MapCell* sc = nullptr; seedCommandTrucks(ctx, c, &sc); if (!sc) return;
        if (n < old) createUnits(ctx, *sc, old - n, 4); else removeUnits(ctx, *sc, n - old, 4);
        return;
    }
    int k = n < old ? old - n : n - old;
    for (MapCell* rm : rcs) {
        Tile* rc = ctx.ix.tile(rm->v16); if (!rc) continue;
        for (auto& s : rc->robots) {
            if (!k) return;
            if (n < old) { if (s.type == 4 && s.l28 == m.hdr.v4) { s.flag = 0; s.l28 = 0; --k; } }       // FUN_1030_cc44 (broken ones aside)
            else if (s.type == 4 && s.l28 == 0) { s.l28 = m.hdr.v4; s.flag = 2; --k; }                    // FUN_1030_ce72
        }
    }
}

// ---- SCRchSched (11999): stepProduce on operational HotLabs (set 17) and UGLabs (set 18) = Tile_HotLab_x5_vslot12.
// The lab's topic is Tile+0x20 (extra[0]); 0 = idle, 0x70 = finished/None, 0x71 = Pause. Research (FUN_1030_23e2) takes
// points off ColonyTech.tech[topic] at the colony's rate and one turn off ColonyTech.turns[topic] per turn; a topic is
// done when both reach 0 (topic 1 "Basic Research" is repeatable). FUN_1030_26ac applies the completion effects.
struct SCRchSched : SimTask {
    SCRchSched() : SimTask(11999, "SCRchSched") {}
    // FUN_1030_2852: research points per turn from colony morale
    static int researchRate(const Colony& c, uint32_t turn) {
        int m = c.v18;
        if (m < 250) return (turn & 1) ? 1 : 0;
        if (m < 450) return (turn % 3) ? 1 : 0;
        if (m < 550) return 1;
        if (m < 750) return (turn % 3) ? 1 : 2;
        return 2;
    }
    // FUN_1030_26ac: effects of a finished topic on every colony of the same owner
    static void applyEffects(SimContext& ctx, Site& tech, int topic) {
        for (auto& c : ctx.w.colonies) {
            if (c.colonyId != (int32_t)(tech.hdr.v4)) continue;   // ColonyTech.hdr.v4 (0x08…) == Colony+0x200 owner id
            int16_t* chance = reinterpret_cast<int16_t*>(c.sub.c);
            if (topic == 18) { chance[1] -= 25; if (chance[1] < 1) chance[1] = 1; }                                     // Embryology: infant mortality
            else if (topic == 10 || topic == 16 || topic == 17 || topic == 19) { for (int b = 1; b < 6; ++b) { chance[b]--; if (chance[b] < 1) chance[b] = 1; } }   // death chances -1
            else if (topic == 95 || topic == 101 || topic == 102 || (topic >= 107 && topic <= 111)) { c.v1a = c.v18; c.v18 = (int16_t)std::min(1000, c.v18 + 25); }   // +25 morale
        }
    }
    // FUN_1030_23e2: returns true when the topic is (now) researched
    static bool advance(SimContext& ctx, Site& tech, Colony& col, int topic, bool /*hotLab*/) {
        if (topic < 0 || topic >= kTechCount) return false;
        if (tech.tech[topic] < 0) tech.tech[topic] = (int16_t)kResearchTopics[topic].cost;   // first turn: load the cost
        if (tech.tech[topic] != 0) {
            int rate = researchRate(col, (uint32_t)ctx.w.turnCounter);
            bool ai = false;
            if (tech.blk116[(0x152 - 0x116) / 2]) for (int k = 0; k < 5; ++k) if (tech.aiTopics[k] == topic) ai = true;   // ColonyTech+0x152 flag + AI topic list
            if (ai) rate++;
            tech.tech[topic] = (int16_t)std::max(0, tech.tech[topic] - rate);
            if (!tech.turnFlag[topic]) { tech.turnFlag[topic] = 1; tech.turns[topic] = (int16_t)std::max(0, tech.turns[topic] - 1); }
            if (tech.tech[topic] || tech.turns[topic]) { if (!tech.tech[topic]) tech.tech[topic] = 1; return false; }
            ctx.events.push_back(col.name + ": researched " + std::string(kResearchTopics[topic].name ? kResearchTopics[topic].name : "?"));
            if (tech.hdr.v4 == 0x8000001) researchCompleted(ctx, topic);   // FUN_1010_6cf8 (effects go to the player)
            applyEffects(ctx, tech, topic);
            if (ai) for (int k = 0; k < 5; ++k) if (tech.aiTopics[k] == topic) tech.aiTopics[k] = 0;
        }
        return true;
    }
    // Tile_HotLab_x5_vslot12 (1030:c7b0) on one lab
    static void labStep(SimContext& ctx, Tile& t) {
        bool hot = typeSetContains(t.bldType, TS_HotLabs), ug = typeSetContains(t.bldType, TS_UGLabs);
        if (!(hot || ug) || t.state != 5 || t.extra.empty()) return;
        int topic = t.extra[0];
        if (topic == 0 || topic == kTopicNone || topic == kTopicPause) return;
        MapCell* cell = ctx.ix.cellOf(t); Colony* col = cell ? ctx.ix.colonyOf(*cell) : nullptr; if (!col) return;
        Site* tech = colonyTech(ctx, *col); if (!tech) return;
        if (advance(ctx, *tech, *col, topic, hot)) {
            if (topic == 1) tech->tech[1] = 100;            // Basic Research repeats
            else t.extra[0] = kTopicNone;
        }
    }
    void run(SimContext& ctx) override { for (auto& t : ctx.w.tiles) if (!t.dead) labStep(ctx, t); }
};

// Lab_SetTopic (1010:a5ec): a lab switches topic. A topic not yet started holds -1 - (labs on it) in the player's
// ColonyTech (0x08000001) tech[]: the old topic gets one lab fewer, the new one one more (0x70 None is not counted).
void labSetTopic(World& w, Tile& lab, int topic) {
    if (lab.extra.empty()) lab.extra.push_back(0);
    int old = lab.extra[0]; if (old == topic) return;
    ColonyTech* tech = nullptr; for (auto& s : w.sites) if (s.hdr.v4 == 0x8000001) tech = &s;
    auto ok = [&](int t) { return tech && t >= 0 && t < kTechCount; };
    if (old != kTopicNone && ok(old) && tech->tech[old] < 0) tech->tech[old] = (int16_t)(tech->tech[old] + 1);
    lab.extra[0] = (int16_t)topic;                                                              // tile vslot2
    if (topic != kTopicNone && ok(topic) && tech->tech[topic] < 0) tech->tech[topic] = (int16_t)(tech->tech[topic] - 1);
}

// ---- Destruction (Tile vslot9 = Tile_clearRec 1028:b514): the building becomes state 7 (ruin, drawn as type3), its
// cell inventory, demand map and unit list are emptied (FUN_1030_7296/72d0/730a).
void destroyTile(SimContext& ctx, Tile& t) {
    t.state = 7; t.subState = 0; t.w1a = 0;
    MapCell* m = ctx.ix.cell(t.hdr.v8);
    if (m) { m->m22.e.clear(); m->m26.e.clear(); m->list1e.clear(); }
    if (m && t.bldType >= 19 && t.bldType <= 21)                         // Tokamak vslot9 (1028:4cd6): the UG half goes too
        for (auto& u : ctx.w.mapCells) if (u.pos.a == m->pos.a && u.pos.b == m->pos.b && u.pos.c == m->pos.c + 1 && u.hdr.v8 == m->hdr.v8)
            if (Tile* ut = ctx.ix.tile(u.v16)) if ((ut->bldType == 98 || ut->bldType == 99) && ut->state != 7) destroyTile(ctx, *ut);
}
// FUN_1028_6b40: an explosion destroys the building and its eight neighbours (terrain and robots are spared, 1028:6d24)
static void explode(SimContext& ctx, Tile& t) {
    MapCell* c = ctx.ix.cell(t.hdr.v8); if (!c) return;
    int a = c->pos.a, b = c->pos.b, lv = c->pos.c;
    destroyTile(ctx, t);
    for (auto& m : ctx.w.mapCells) {
        if (m.pos.c != lv || std::abs(m.pos.a - a) > 1 || std::abs(m.pos.b - b) > 1 || (m.pos.a == a && m.pos.b == b)) continue;
        Tile* n = ctx.ix.tile(m.v16); if (!n) continue;
        int ty = n->bldType; if ((ty >= 1 && ty <= 9) || (ty >= 0x73 && ty <= 0x79)) continue;
        destroyTile(ctx, *n);
    }
}

// ---- SCEvent (4999): random disasters (FUN_1028_7fb6 / 7c4e / 7dfc), plague (75bc) and the story layer (Sim_Rebel).
struct SCEvent : SimTask {
    SCEvent() : SimTask(4999, "SCEvent") {}
    // FUN_1028_7742: a DIRT facility (set 24) within `radius` tiles protects a building
    static bool protectedByDirt(SimContext& ctx, Colony& c, MapCell& at, int radius) {   // bd74 = -1 (another site) also counts
        for (MapCell* d : colonyBuildingsIn(ctx, c, TS_DirtFactories)) if (manhattan(*d, at) <= radius) return true;
        return false;
    }
    // FUN_1028_7fb6 (Hot Labs, news 0x1d), 7c4e (Nanotech: Dirt only lowers the odds), 7dfc (Tokamaks)
    enum Disaster { HotLab, Nano, Tokamak };
    static void disasters(SimContext& ctx, int set, Disaster kind) {
        int diff = ctx.difficulty;
        for (auto& c : ctx.w.colonies) {
            if (c.colonyId == 0x8000002) continue;
            for (MapCell* m : colonyBuildingsIn(ctx, c, set)) {
                Tile* t = ctx.ix.tile(m->v16); if (!t || t->state != 5) continue;
                if (kind == HotLab) { int topic = t->extra.empty() ? 0 : t->extra[0]; if (topic == 0 || topic == 0x70 || topic == 0x71) continue; }
                int rnd = ctx.rand(1, 100); bool dirt = protectedByDirt(ctx, c, *m, 4);
                bool hit = kind == HotLab ? (rnd <= (diff < 3 ? 5 : 20) && !dirt)
                         : kind == Nano   ? rnd <= (dirt ? (diff == 3 ? 6 : 12) : 25)
                                          : (rnd <= (diff == 3 ? 5 : 30) && !dirt);
                if (!hit) continue;
                static const char* what[3] = { "a Hot Lab exploded;", "a Nanotech accident;", "a Tokamak failed;" };
                ctx.events.push_back(c.name + ": " + what[kind] + " destroyed at " + std::to_string(m->pos.a) + "," + std::to_string(m->pos.b));
                if (kind == HotLab) ctx.post37(0x1d, c.hdr.v4, 0, 1);   // C_1028_87e0 announces itself; C_1028_90d6 / b1f4 do not
                explode(ctx, *t);
            }
        }
    }
    // FUN_1038_362e / 3698
    static void plagueStart(SimContext& ctx, Colony& c) {
        if (c.plague) return;
        bool med = false; for (auto& r : c.refs0c) if (MapCell* m = ctx.ix.cell(r.first)) if (Tile* t = ctx.ix.tile(m->v16)) if (typeSetContains(t->bldType, 31)) med = true;   // FUN_1038_4f54(c, set 0x1f UGMed): any state
        c.plague = med ? 40 : 20; c.plagueCured = 0;
        ctx.post37(0x38, c.hdr.v4, 0, 1);
        ctx.events.push_back(c.name + ": plague outbreak (news 0x38)");
    }
    static void plagueTick(SimContext& ctx, Colony& c) {
        if (!c.plague) return;
        int32_t sick = popTotal(c) - c.plagueCured;
        if (sick > 0) {
            uint32_t need = (uint32_t)(sick + 3) / 5;                // one Alien Virus Cure (luxury 15) cures five
            c.plagueCured = (int16_t)(c.plagueCured + 5 * colonyTakeLuxury(ctx, c, 15, need));
        }
        sick = popTotal(c) - c.plagueCured;
        if (sick != 0) { int32_t n = std::max<int32_t>(1, sick / c.plague); popKill(c, 0, n); postEvent(ctx, c, "plague deaths", n); }
        c.plague--;
    }
    void run(SimContext& ctx) override {
        int turn = ctx.w.turnCounter, diff = ctx.difficulty;
        GameState& g = ctx.w.game;
        if (turn > 11 && turn % 50 == 0) disasters(ctx, TS_HotLabs, HotLab);
        if (diff > 2 && turn > 2 && (turn - 2) % 20 == 0) disasters(ctx, 42, Nano);
        if (diff > 2 && turn > 3 && turn % 20 == 0) disasters(ctx, TS_Tokamaks, Tokamak);
        if (g.interviewTurn != 0 && g.interviewTurn == turn) {                       // FUN_1028_76da
            g.interviewRequested = true; g.interviewTurn = 0;
            ctx.events.push_back("the editor requests an interview");
        }
        // FUN_1028_767e (AI report every 100 turns while ColonyTech 0x08000001 +0x152 is set) runs in SCAiInput (aimanager.cpp)
        if (turn % 123 == 0 && turn >= 150) {                                        // FUN_1028_75bc
            for (auto& c : ctx.w.colonies) if (ctx.rand(1, 100) < 6) plagueStart(ctx, c);
            for (auto& c : ctx.w.colonies) plagueTick(ctx, c);
        }
        simRebel(ctx);
    }
    // FUN_1038_43cc(colony, n, type): n robots of a type break down: idle ones only (blkB - blkC, FUN_1038_53ba);
    // the count drops and RoboCommand slots holding that type are freed (FUN_1030_cf78, the unit leaves the map).
    // Explorers (5) just lower Colony+0x20e.
    static void loseRobots(SimContext& ctx, Colony& c, int n, int type) {
        if (type == 5) { c.v20e = (int16_t)std::max(0, c.v20e - n); return; }
        if (type < 0 || type > 20 || c.blkB[type] <= c.blkC[type]) return;
        c.blkB[type] = std::max<int32_t>(0, c.blkB[type] - n);
        for (MapCell* m : colonyBuildingsIn(ctx, c, TS_RoboCommand)) {
            Tile* rc = ctx.ix.tile(m->v16); if (!rc) continue;
            for (int i = 0; i < 10 && n; ++i) if (rc->robots[i].type == type) {
                if (type == 5) c.v20e = (int16_t)std::max(0, c.v20e - 1); else removeUnits(ctx, *m, 1, type);
                rc->robots[i] = Tile::RobotSlot(); --n;
            }
            if (!n) break;
        }
    }
    // Sim_Rebel's messages 0xf, 0x10 and 0x1d go to the advisor queue (subsystem 0x2b, colony 0x4000001).
    // Its 0x7a/0x35 and 0x7b/0x14 arguments are building types, handled by rebelTurn152 / rebelArrival.
    static void message(SimContext& ctx, const std::string& who, int id, const char* what) {
        char b[16]; std::snprintf(b, sizeof b, "0x%x", id); ctx.events.push_back(who + (who.empty() ? "" : ": ") + what + " (msg " + b + ")");
        if (id == 0xf || id == 0x10 || id == 0x1d) ctx.post2B(id, 0x4000001);
    }
    // C_1028_932c posts its story news to subsystem 0x37: Object_dtor_5(sub, 0, 0, 1, 0, kind)
    static void news(SimContext& ctx, int kind, const char* what) {
        char b[16]; std::snprintf(b, sizeof b, "0x%x", kind); ctx.events.push_back(std::string(what) + " (news " + b + ")");
        ctx.post37(kind, 0, 1, 0);
    }
    // FUN_1020_a54c(step): the rebels' arrival sequence. Their arrival point (DAT_1048_4230, set by FUN_1020_b97e from colony
    // 0x4000002's seed cell: (x - 1, y + 1, 0)) is the base; steps 0..5 (turns 15..20) put an LPipe (0x7b) at (a, b - 3 - step),
    // any other step (turn 21) a Tokamak (0x14) at (a, b - 9) - SCInternalPutBldg(site = sub 0x2f +0x20, colony 0x4000002).
    static void rebelArrival(SimContext& ctx, int step) {
        Colony* c2 = ctx.ix.colony(0x4000002); if (!c2 || c2->hdr.v4 != 0x4000002) return;
        MapCell* seed = ctx.ix.cell(c2->v10); if (!seed) return;
        int a = seed->pos.a - 1, b = seed->pos.b + 1;
        int type = (step < 0 || step > 5) ? 0x14 : 0x7b, bb = (step < 0 || step > 5) ? b - 9 : b - 3 - step;
        internalPutBldg(ctx, ctx.w.game.siteId, 0x4000002, type, a, bb, 0, false, ctx.naturalTerrain, 0);
        ctx.ix.build(ctx.w);
    }
    // Sim_Rebel (1028:78b8): the scripted story layer, keyed to the turn counter.
    static void simRebel(SimContext& ctx) {
        int32_t turn = ctx.w.turnCounter;
        Colony* c1 = ctx.ix.colony(0x4000001); if (c1 && c1->hdr.v4 != 0x4000001) c1 = nullptr;
        Colony* c2 = ctx.ix.colony(0x4000002); if (c2 && c2->hdr.v4 != 0x4000002) c2 = nullptr;
        if (turn == 152) rebelTurn152(ctx);
        if (turn > 14 && turn < 22) rebelArrival(ctx, turn - 15);                                  // FUN_1020_a54c(turn - 15)
        if (turn % 125 == 0 && ctx.rand(1, 100) < 26)
            for (auto& c : ctx.w.colonies) if (c.colonyId != 0x8000002) { loseRobots(ctx, c, 1, 4); break; }
        if (turn == 5 && c2) c2->name = "Rebel";                                            // FUN_1038_4d3c
        if (turn == 300) message(ctx, "", 0xf, "story message");
        if (turn == 61 && ctx.difficulty != 1) {
            for (auto& c : ctx.w.colonies) {                                                   // FUN_1030_34da: harsher mortality
                int16_t* div = reinterpret_cast<int16_t*>(c.sub.b); int16_t* ch = reinterpret_cast<int16_t*>(c.sub.c);
                div[1] = div[2] = div[3] = div[4] = 1; div[5] = 4;
                ch[1] = 50; ch[2] = ch[3] = ch[4] = 10; ch[5] = 75;
                std::memset(c.sub.d, 0, sizeof c.sub.d);
            }
            message(ctx, "", 0x10, "living conditions harden");
        }
        if (turn == 150) {                                                                     // FUN_1028_780c: seed equipment wears out
            auto expire = [&](Colony* c) {
                if (!c) return false; bool any = false;
                for (auto& r : c->refs0c) if (MapCell* m = ctx.ix.cell(r.first)) if (Tile* t = ctx.ix.tile(m->v16)) if (typeSetContains(t->bldType, 37) && t->state != 7) { destroyTile(ctx, *t); any = true; }
                return any;
            };
            if (expire(c1)) message(ctx, c1->name, 0x1d, "the seed equipment has worn out");
            expire(c2);
        }
        if (ctx.difficulty > 2) {
            if (!ctx.eventTurnsSet) initEventSchedule(ctx);
            for (int i = 1; i < 9; ++i) {
                if (ctx.eventTurns[i] != turn) continue;
                bool fire = true; int r = ctx.rand(1, 100);
                if (i == 7 && r > 50) fire = false; else if (i == 8 && r > 25) fire = false;
                int k = ctx.rand(0, 10);
                if (i == 7) ctx.eventTurns[7] = turn + 110 + k; else if (i == 8) ctx.eventTurns[8] = turn + 100 + k;
                if (fire) storyEvent(ctx, i);   // the posted C_1028_932c task runs after Sim_Rebel's own reschedule
            }
        }
    }
    static void initEventSchedule(SimContext& ctx) {
        static const int32_t base[9] = { 0, 250, 350, 450, 450, 550, 650, 115, 150 };
        for (int i = 1; i < 9; ++i) { int d = ctx.rand(0, 29); if (ctx.rand(1, 2) & 1) d = -d; ctx.eventTurns[i] = base[i] + d; }
        ctx.eventTurnsSet = true;
    }
    // C_1028_932c (1028:9114): story events 1-6 are messages to subsystem 0x37; 7 = an explorer is lost (50 %),
    // 8 = a digger breaks down; both reschedule themselves.
    static void storyEvent(SimContext& ctx, int i) {
        static const int ids[7] = { 0, 0x16, 0x17, 0x18, 0x1b, 0x1f, 0x24 };
        int32_t turn = ctx.w.turnCounter;
        Colony* c1 = ctx.ix.colony(0x4000001);
        if (i <= 6) { news(ctx, ids[i], "story event"); return; }
        if (i == 7) {
            ctx.eventTurns[7] = turn + ctx.rand(0, 20) + 110;
            if (ctx.rand(1, 100) > 50) return;
            if (c1) c1->v20e = (int16_t)std::max(0, c1->v20e - 1);
            news(ctx, 0x2c, "an explorer was lost");
        } else {
            int k = ctx.rand(0, 20); ctx.eventTurns[8] = turn + k + 100;
            if (c1) loseRobots(ctx, *c1, 1, 2);
            news(ctx, 0x2d, "a digger broke down");
        }
    }
};

// ---- SCMines (7999): stepMine (vslot11) for operational ActiveMine/ActiveMine2/UGMine/UGMine2. Only the underground
// shafts (set 19) do anything: each adds a fixed yield per ore (DAT_1050_4fbe = 2,1,1,1,1,1,1,3,2,2 for indices 4..13)
// into the *surface* mine's cell at the same (a,b), which holds at most 500 ore in total (Tile_DisMine_x5_vslot16).
struct SCMines : SimTask {
    SCMines() : SimTask(7999, "SCMines") {}
    static const int32_t* oreYield() { static const int32_t y[10] = { 2, 1, 1, 1, 1, 1, 1, 3, 2, 2 }; return y; }
    void run(SimContext& ctx) override {
        std::map<std::pair<int,int>, MapCell*> surface;
        for (auto& m : ctx.w.mapCells) if (m.pos.c == 0) surface[{m.pos.a, m.pos.b}] = &m;
        for (auto& t : ctx.w.tiles) { if (t.dead) continue;
            if (t.state != 5) continue;
            int id = t.bldType;
            if (!(id == 51 || id == 52 || id == 96 || id == 97)) continue;
            if (!typeSetContains(id, TS_UGMines)) continue;                 // surface mines: base stepMine does nothing
            MapCell* own = ctx.ix.cellOf(t); if (!own) continue;
            MapCell* top = own->pos.c == 0 ? own : surface[{own->pos.a, own->pos.b}];   // FUN_1028_121e
            if (!top) continue;
            int32_t total = 0; for (int r = 4; r < 14; ++r) total += cellGet(*top, r);
            if (total > 500) { if (!t.extra.empty()) t.extra[0]++; continue; }   // full surface mine: the shaft's yield (Tile+0x22) is not used up this turn
            int32_t room = 500 - total;
            for (int i = 0; i < 10 && room > 0; ++i) {
                int32_t amt = std::min<int32_t>(oreYield()[i], room);
                cellAdd(*top, 4 + i, amt); room -= amt;
            }
        }
    }
};

// ---- SCMorale (3999): SCMorale_run (1030:ecf8). Colony fields: v18 morale (0..1000), v1a previous morale,
// v22 crime index (0..100), v24 health index (0..100), v20a housing morale term, v20c crime added per turn (both set by SCPop).
struct SCMorale : SimTask {
    SCMorale() : SimTask(3999, "SCMorale") {}
    // Planet_GetKind (1030:2aaa) of the current planet, reduced by difficulty (sim_gaps 5.1)
    static int planetPenalty(SimContext& ctx) {
        int pen = 0;
        for (auto& p : ctx.w.planets) if (p.hdr.v4 == ctx.w.game.planetId) pen = p.sC;
        if (!pen && ctx.w.planets.size() == 1) pen = ctx.w.planets.front().sC;
        if (pen < 2) pen = 0;
        switch (ctx.difficulty) {
            case 1: case 2: if (pen >= 7) pen -= 2; else if (pen >= 4) pen -= 1; break;
            case 3: if (pen >= 7) pen -= 1; break;
            default: break;
        }
        return pen;
    }
    // FUN_1038_4760 (+ FUN_1038_45e4): update the crime and health indices
    static void updateCrime(SimContext& ctx, Colony& c) {
        c.v22 += c.v20c;
        auto reds = colonyBuildingsIn(ctx, c, TS_UGRed), cops = colonyBuildingsIn(ctx, c, TS_UGPolice);
        if (cops.empty()) c.v22 += (int16_t)reds.size();
        else for (MapCell* red : reds) {
            int r = 1;                                                       // FUN_1028_5a94: first police station within 4 tiles decides
            for (MapCell* cop : cops) if (manhattan(*red, *cop) < 5) { Tile* ct = ctx.ix.tile(cop->v16); int mode = ct && !ct->extra.empty() ? ct->extra[0] : 0; r = mode == 2 ? 2 : mode == 1 ? 3 : 1; break; }
            if (r == 2) { if ((ctx.w.turnCounter & 1) == 0) c.v22++; } else if (r != 3) c.v22++;
        }
        // health: population balance (children vs infants, older vs younger adults) and universities
        int32_t bal = (popBandTotal(c, 2) - popBandTotal(c, 1)) + (popBandTotal(c, 4) - popBandTotal(c, 3)) + c.v24;
        c.v24 += bal < 1 ? -1 : 1;
        c.v24 += 2 * (int16_t)colonyBuildingsIn(ctx, c, TS_UGUniversities).size();
        c.v24 = std::clamp<int16_t>(c.v24, 0, 100);
        c.sub.s1ae = 20;   // FUN_1030_3258: the original's table lookup on v24/10 always lands on 20 (children are ages 4..20)
        if (c.v24 > 50) c.v22--; if (c.v24 < 50) c.v22++;
        if (c.v18 < 250) c.v22 += 2; else if (c.v18 < 450) c.v22 += 1; else if (c.v18 > 549) c.v22 += (c.v18 < 750) ? -1 : -2;
        c.v22 = std::clamp<int16_t>(c.v22, 0, 100);
    }
    // Tile vslot18 = per-turn morale contribution: BLDGOPS col37 for operational buildings; police stations override
    static int moraleOf(SimContext& ctx, Colony& c, Tile& t) {
        if (typeSetContains(t.bldType, TS_Police) || typeSetContains(t.bldType, TS_UGPolice)) {   // Tile_Cops_x4_vslot18
            if (!t.extra.empty() && t.extra[0] == 2) return 1;
            return techFlag(colonyTech(ctx, c), 99) == 0 ? 0 : -1;
        }
        return t.state == 5 ? ctx.tables.ops[t.bldType].morale : 0;
    }
    // FUN_1038_4e78: the colony's cells whose building type is in a set, in any state
    static std::vector<MapCell*> anyStateIn(SimContext& ctx, Colony& c, int set) {
        std::vector<MapCell*> out;
        for (auto& ref : c.refs0c) { MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; if (t && typeSetContains(t->bldType, set)) out.push_back(m); }
        return out;
    }
    // SCMorale_CountUnsafeTokamaks (1038:01c0): Tokamaks in ANY state with another colony building (not set 48) on the same
    // level within |da|+|db| < 6 (another site counts as near), one per Tokamak
    static int unsafeTokamaks(SimContext& ctx, Colony& c) {
        int n = 0;
        for (MapCell* tok : anyStateIn(ctx, c, TS_Tokamaks)) {
            for (auto& ref : c.refs0c) {
                MapCell* m = ctx.ix.cell(ref.first); if (!m || m == tok || m->pos.c != tok->pos.c) continue;
                Tile* t = ctx.ix.tile(m->v16); if (!t || typeSetContains(t->bldType, TS_TerrainRoadsRobotsPipes)) continue;
                if (manhattan(*tok, *m) < 6) { n++; break; }
            }
        }
        return n;
    }
    // SCMorale_InterviewEffect (1038:008e): the answer the player gave the editor (player colony only)
    static int interviewEffect(SimContext& ctx, Colony& c) {
        if (c.hdr.v4 != 0x4000001) return 0;
        GameState& g = ctx.w.game; int r = ctx.rand(1, 100), ret = 0;
        switch (g.interviewAnswer) {
            case 1: ctx.post2B(0x15, c.hdr.v4); ret = -1; break;
            case 2: ret = -1; break;
            case 3: ctx.post2B(0x16, c.hdr.v4); ret = 1; break;
            case 4: if (r < 50) { ctx.post2B(0x17, c.hdr.v4); ret = 2; } else { ctx.post2B(0x18, c.hdr.v4); ret = -2; } break;
            case 5: ctx.post2B(0x19, c.hdr.v4); ret = r < 50 ? 2 : -2; break;
            default: break;
        }
        g.interviewAnswer = 0;                                                        // FUN_1008_eb74(s, 0)
        if (g.interviewTurn == 0 && c.v18 <= 200) g.interviewTurn = ctx.w.turnCounter + 30 + ctx.rand(0, 8);
        return ret;
    }
    // FUN_1038_349e: a colony that has lost all its people changes sides
    static void changeSides(SimContext& ctx, Colony& c) {
        c.colonyId = c.colonyId == 0x8000001 ? 0x8000002 : 0x8000001;
        c.v1a = c.v18 = 600; c.v204 = c.v206 = 0;
        for (auto& ref : c.refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) { m->m22.e.clear(); m->list36.clear(); }   // Tile_SetOwnerColony: inventory and route cleared
        ctx.events.push_back(c.name + " has changed sides");
    }
    // Migrate (C_1028_9c52): Sim_PopLeaving_2(pop, 0, n) takes people from random ages; run() adds them to the target
    static void migrate(SimContext& ctx, Colony& from, Colony& to, int32_t n) {
        int32_t* src = popAges(from); int32_t* dst = popAges(to);
        n = std::min(n, popTotal(from));
        while (n > 0) { int age = ctx.rand(0, 90); int32_t take = std::min(n, src[age]); src[age] -= take; dst[age] += take; n -= take; }
        std::memset(from.sub.d, 0, sizeof from.sub.d);
        postEvent(ctx, from, "people left for", popTotal(to));
        if (popTotal(from) == 0) { ctx.post2B(from.colonyId == 0x8000002 ? 0x1f : 0xb, from.hdr.v4); changeSides(ctx, from); }
    }
    // 1038:08d4 -> 0340 (m <= 200) / 05d8 (m >= 800): stage (Colony+0x1c) and amount (+0x1e) of the migration
    static void migration(SimContext& ctx, int m, Colony& c) {
        Colony* rebels = nullptr; for (auto& o : ctx.w.colonies) if (o.colonyId == 0x8000002 && popTotal(o) > 0) { rebels = &o; break; }
        if (!rebels) return;
        uint32_t turn = (uint32_t)ctx.w.turnCounter;
        int stage = 0; int32_t base = 0, amount = 0; bool due = true;
        auto pick = [&](int st, int div, uint32_t every) { stage = st; due = every == 0 || turn % every == 0; amount = due ? base / div : 0; };
        if (m <= 200) {
            base = popTotal(c);
            if (m == 0) pick(8, 4, 0); else if (m <= 10) pick(7, 10, 0); else if (m <= 25) pick(6, 20, 0); else if (m <= 50) pick(5, 100, 0);
            else if (m <= 75) pick(4, 100, 3); else if (m <= 100) pick(3, 100, 5); else if (m <= 150) pick(2, 100, 10); else pick(1, 100, 20);
        } else if (m >= 800) {
            base = popTotal(*rebels);
            if (m >= 1000) pick(16, 4, 0); else if (m >= 990) pick(15, 10, 0); else if (m >= 975) pick(14, 20, 0); else if (m >= 950) pick(13, 100, 0);
            else if (m >= 925) pick(12, 100, 3); else if (m >= 900) pick(11, 100, 5); else if (m >= 850) pick(10, 100, 10); else pick(9, 100, 20);
        } else return;
        if (!due) return;
        if (stage == c.v1c) amount = std::min<int32_t>(c.v1e, base);
        if (amount == 0 && base > 0) amount = 1;
        c.v1c = (int16_t)stage; c.v1e = amount;
        if (amount <= 0) return;
        if (m <= 200) {
            Colony* to = ctx.ix.colony(c.colonyId == 0x8000001 ? 0x4000002 : 0x4000001);
            if (to && to != &c) migrate(ctx, c, *to, amount);
        } else migrate(ctx, *rebels, c, amount);
    }
    // SCMorale_NewsAndRiots (1038:095e)
    static void newsAndRiots(SimContext& ctx, int m, Colony& c) {
        int turn = ctx.w.turnCounter;
        if (turn % 10 == 0) { if (m < 201) ctx.post37(0x3f, c.hdr.v4, 0, 1); else if (m >= 800) ctx.post37(0x3e, c.hdr.v4, 0, 1); }
        int crime = c.v22, N = crime >= 75 ? 5 : crime >= 60 ? 15 : crime >= 50 ? 30 : 0;
        if (!N || turn % N) return;
        auto cops = colonyBuildingsIn(ctx, c, TS_UGPolice);
        for (MapCell* r : anyStateIn(ctx, c, 15)) {
            bool near = false; for (MapCell* cop : cops) if (manhattan(*r, *cop) < 6) { near = true; break; }
            if (near) continue;
            ctx.pendingPuts.push_back({ c.hdr.v8, c.hdr.v4, 101, r->pos.a, r->pos.b, r->pos.c });   // RiotToRedLight 1028:5ca0
            ctx.events.push_back(c.name + ": riot - a residence became a Red Light District");
            break;
        }
    }
    void run(SimContext& ctx) override {
        int pen = planetPenalty(ctx);
        for (auto& c : ctx.w.colonies) {
            if (!c.v1fe || c.colonyId == 0x8000002 || popTotal(c) == 0) continue;
            int pos = c.v18, neg = 0;
            updateCrime(ctx, c);
            neg = c.v22 / 10;
            if (c.v24 >= 51) pos++; else if (c.v24 < 50) neg--;
            for (auto& ref : c.refs0c) { MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; if (!t || t->state != 5) continue; int v = moraleOf(ctx, c, *t); if (v < 0) neg += v; else pos += v; }
            neg -= pen;
            neg -= unsafeTokamaks(ctx, c) - c.v20a;                           // v20a = housing morale term set by SCPop (+1 … -20)
            int ev = interviewEffect(ctx, c); if (ev < 0) neg += ev; else pos += ev;
            pos = std::clamp(pos, 0, 1000);
            int morale = std::clamp(pos + neg, 0, 1000);
            c.v1a = c.v18; c.v18 = (int16_t)morale;                           // Colony_SetMorale 1038:4d0e
            if (c.hdr.v4 == 0x4000001) migration(ctx, morale, c);
            newsAndRiots(ctx, morale, c);
        }
    }
};

int editorInterviewAnswer(World& w, int answer, int rnd) {
    static const int ids[6][3] = { {0}, {10, 11, 12}, {13, 14}, {15, 16}, {17, 18}, {19, 20} };
    static const int count[6] = { 0, 3, 2, 2, 2, 2 };
    if (answer < 0 || answer > 5) answer = 0;
    w.game.interviewAnswer = (int16_t)answer;
    if (!count[answer]) return 0;
    return ids[answer][(rnd < 0 ? -rnd : rnd) % count[answer]];
}

// ---- SCAddSpew (1000): queued sewage lands in the colony's first operational Spew (SCAddSpew_run 1028:6926)
struct SCAddSpew : SimTask {
    SCAddSpew() : SimTask(1000, "SCAddSpew") {}
    void run(SimContext& ctx) override {
        for (auto& ps : ctx.pendingSewage) {
            Colony* c = ctx.ix.colony(ps.first); if (!c) continue;
            auto spews = colonyBuildingsIn(ctx, *c, TS_Spew);
            if (!spews.empty()) cellAdd(*spews.front(), R_Sewage, ps.second);
        }
        ctx.pendingSewage.clear();
    }
};

// ---- SCPrelimAlloc (2999): for every colony (rebels included) recompute the totals, clear turn[] and reserve
// (FUN_1038_518c -> FUN_1038_5770 adds to turn[]) the next turn's costs of every building in state 4/5 that can be met,
// so the between-turns UI shows "available = stock - committed".
void colonyPrelimAlloc(SimContext& ctx, Colony& c) {              // one colony's share of SCPrelimAlloc (also what the Debug window runs after an edit)
    colonySetup(ctx, c);
    colonyResetTurn(ctx, c, false);
    if (c.v206) return;
    for (auto& ref : c.refs0c) {
        MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
        if (!t || (t->state != 4 && t->state != 5)) continue;
        const int32_t* cost = t->state == 4 ? ctx.tables.build[t->bldType].cost : ctx.tables.ops[t->bldType].ops;   // the record of the current type (+0xc), see tileTryResumeBase
        for (int i = 17; i < 37; ++i) {
            if (c.v204 && i != R_Power && i != R_People) continue;
            if (colonyAvailable(c, i) >= cost[i]) c.turn[i] += cost[i];
        }
    }
}
struct SCPrelimAlloc : SimTask {
    SCPrelimAlloc() : SimTask(2999, "SCPrelimAlloc") {}
    void run(SimContext& ctx) override { for (auto& c : ctx.w.colonies) colonyPrelimAlloc(ctx, c); }
};

// ---- SCFactory (6999): stepProduce for operational tiles (sim_gaps 2)
struct SCFactory : SimTask {
    SCFactory() : SimTask(6999, "SCFactory") {}
    void run(SimContext& ctx) override {
        for (auto& t : ctx.w.tiles) { if (t.dead) continue;
            if (t.state != 5) continue;
            MapCell* cell = ctx.ix.cellOf(t); if (!cell) continue;
            const std::string& n = ctx.tables.names[t.typeId];
            if (n.rfind("AgriDome", 0) == 0) {                       // Tile_AgriDome_x3_stepProduce
                int32_t cur = cellGet(*cell, R_Food); uint32_t room = cur < 1000 ? 1000 - cur : 0;
                uint32_t rate = (uint16_t)t.rt_aa;                   // BldgOpsRec runtime +0xaa = current output rate
                cellAdd(*cell, R_Food, (int32_t)std::min(room, rate));
            } else if (n.rfind("Spew", 0) == 0) {                    // Tile_Spew_x3_stepProduce: sewage -> MPG
                int32_t sewage = cellGet(*cell, R_Sewage); cellSet(*cell, R_Sewage, 0);
                uint32_t out = (uint32_t)sewage;
                if (n != "Spew") { uint32_t div = (n == "Spew2") ? 10 : 5; uint32_t acc = out + (uint32_t)t.spewCarry; t.spewCarry = (int32_t)(acc % div); out = acc + acc / div; }
                cellAdd(*cell, R_MPG, (int32_t)out);
            } else if (typeSetContains(t.bldType, TS_Smelters)) smelterStep(ctx, t, *cell);
            else if (isFactory(t.bldType)) factoryStep(ctx, t, *cell);
            else if (typeSetContains(t.bldType, TS_RoboCommand)) roboCommandStep(ctx, t);
            else if (t.bldType == 11) {                              // SeedCommand vslot12 (1030:c10e): fuel countdown, then it is a Command
                if (t.extra.size() < 3) t.extra.resize(3, 0);
                if (t.extra[2] > 0) t.extra[2]--; else t.bldType = 55;
            }
            else if (typeSetContains(t.bldType, TS_HotLabs)) SCRchSched::labStep(ctx, t);   // not excluded here: Hot Labs step twice a turn
            else if (t.bldType == 45 || t.bldType == 46) {           // TerraForm 1028:4aca: while switched on (Tile+0x20)
                if (!t.extra.empty() && t.extra[0]) terraformTick(ctx);
            }
            else if (typeSetContains(t.bldType, TS_UGResidences)) {  // UGResident 1028:5d0e: 1 sewage a turn
                if (Colony* col = ctx.ix.colonyOf(*cell)) ctx.pendingSewage.push_back({col->hdr.v4, 1});
            }
            else if (t.bldType >= 84 && t.bldType <= 86) {           // UGUniv 1028:6008 (in its tryResume): +0x20 counts down
                if (!t.extra.empty() && t.extra[0] > 0) t.extra[0]--;
            }
        }
    }
    // Planet_TerraformTick (1030:2a2c) on the current planet: +0x18 counts down from 10000, +0x16/+0x1a = progress flags
    static void terraformTick(SimContext& ctx) {
        Planet* p = nullptr; for (auto& q : ctx.w.planets) if (q.hdr.v4 == ctx.w.game.planetId) p = &q;
        if (!p && ctx.w.planets.size() == 1) p = &ctx.w.planets.front();
        if (!p) return;
        if (p->v18 > 0) p->v18--;
        if (p->v16 == 0) p->v16 = 1;
        if (p->v1a == 0) p->v1a = 2;
        if (p->v18 <= 0) { if (p->v16 != 2) ctx.events.push_back("terraforming complete (news 0x21)"); p->v16 = 2; p->v1a = 1; ctx.post37(0x21, 0, 0, 1); }   // posted on every tick once done, as in the original
    }
    static bool isFactory(int id) { return id == 14 || (id >= 30 && id <= 32) || id == 91 || id == 92; }   // SeedFact, Fact/2/3, UGFact/2
    // Shared_vslot12_1028_0582: a factory advances its progress counter (Tile+0x20 = extra[0]) once a turn, modulated by
    // colony morale (FUN_1028_081e: <250 half speed, <450 lose a step every 3rd turn, 550..749 gain one every 3rd turn,
    // >=750 double speed). When progress reaches rt_ac (turns per batch) and the output shelf holds < 30 units, a product
    // record {type rt_a6, qty rt_aa, size unitSize*qty} is appended (type 12 instead adds a person to the population);
    // the secondary product rt_a8 works the same way. Every factory but SeedFact emits 1 Sewage per turn (SCAddSpew).
    static void factoryStep(SimContext& ctx, Tile& t, MapCell& cell) {
        Colony* col = ctx.ix.colonyOf(cell);
        if (t.extra.empty()) t.extra.push_back(0);
        auto advance = [&]() {
            int16_t& p = t.extra[0]; p++;
            int morale = col ? col->v18 : 500; uint32_t turn = (uint32_t)ctx.w.turnCounter;
            if (morale < 250) { if ((turn & 1) == 0) p--; }
            else if (morale < 450) { if (turn % 3 == 0) p--; }
            else if (morale >= 750) p++;
            else if (morale >= 550) { if (turn % 3 == 0) p++; }
        };
        auto shelfFull = [&]() { int32_t total = 0; for (auto& it : t.items) { total += it.size() > 4 ? it[4] : 0; if (total >= 30) return true; } return false; };   // Shared_vslot16_1028_04ee
        auto unitSize = [](int type) { switch (type) { case 4: return 6; case 6: case 15: case 16: case 17: case 18: case 19: return 10; case 7: return 2; case 13: case 14: return 1; default: return 3; } };   // FUN_1020_c3b4
        if (t.rt_a6 && t.rt_ac) {
            advance();
            if (t.extra[0] >= t.rt_ac) {
                if (!shelfFull()) {
                    if (t.rt_a6 == 12) { if (col) col->sub.l170++; }
                    else t.items.push_back({ 0, t.rt_a6, 0, t.rt_aa, (int16_t)(unitSize(t.rt_a6) * t.rt_aa) });
                }
                t.extra[0] = 0;
            }
        }
        if (t.rt_a8 && t.rt_ac) {
            advance();
            if (t.extra[0] >= t.rt_ac) {
                if (!shelfFull()) t.items.push_back({ 0, 0, t.rt_a8, t.rt_aa, (int16_t)((t.rt_a8 == 15 ? 1 : 3) * t.rt_aa) });   // FUN_1020_c42e
                t.extra[0] = 0;
            }
        }
        if (t.bldType != 14 && col) ctx.pendingSewage.push_back({col->hdr.v4, 1});
    }
    // Shared_vslot12_1028_3958 (SeedSmelter/Smelter/Smelter2): refine every ore sitting in the smelter's cell into
    // the output map at Tile+0x28 (trucks move it on to Storage; see SCMove). Ore A-D yield half (an odd turn rounds a
    // lone unit up), fusion ores and MinA/B/C yield 1:1; every 2nd OreMinB also makes a PrecA, every 3rd OreMinC a PrecB.
    static void smelterStep(SimContext& ctx, Tile& t, MapCell& cell) {
        Colony* col = ctx.ix.colonyOf(cell);
        bool odd = ctx.w.turnCounter & 1;
        for (int ore = 4; ore < 14; ++ore) {
            int32_t n = cellGet(cell, ore); if (!n) continue;
            cellSet(cell, ore, 0); if (col) colonyAddStock(*col, ore, -n);
            int32_t out = n, idx = 0;
            switch (ore) {
                case 4: case 5: case 6: case 7: out = n >> 1; if (!out && odd) out = 1; idx = 17 + (ore - 4); break;   // -> MetalA..D
                case 8: case 9: case 10: idx = 26 + (ore - 8); break;                                                   // -> FusionA..C
                case 11: idx = 23; break;                                                                                // -> MinA
                case 12: idx = 24; t.accA += n; { int32_t half = t.accA >> 1; t.accA -= half * 2; if (half) keyedSet(t.out, 21, half); } break;      // -> MinB (+PrecA)
                case 13: idx = 25; t.accB += n; { int32_t third = t.accB / 3; t.accB -= third * 3; if (third) keyedSet(t.out, 22, third); } break;    // -> MinC (+PrecB)
            }
            if (out && idx) keyedAdd(t.out, idx, out);
        }
    }
};

// ---- SCEndSim (999, 1028:6ff6): end-of-turn checks.
struct SCEndSim : SimTask {
    SCEndSim() : SimTask(999, "SCEndSim") {}
    void run(SimContext& ctx) override {
        ctx.endState = 0;
        bool anyLive = false, allDead = true;
        for (auto& c : ctx.w.colonies) {
            if (!c.v1fe || c.colonyId == 0x8000002) continue;
            anyLive = true;
            if (popTotal(c) >= 1) { allDead = false; break; }
        }
        if (anyLive && allDead) { ctx.endState = 1; ctx.events.push_back("All colonists have died (end of game)"); ctx.post37(6, 0, 1, 0); }   // news kind 6 (text 0x631)
        bool player = false; for (auto& c : ctx.w.colonies) if (c.colonyId == 0x8000001) player = true;
        if (!player && ctx.ix.colony(0x4000001)) {                    // the player's colony is gone: DAT_1050_4fe8, most A.I. buttons off
            ctx.endState = 2;
            for (int n : { 1, 2, 3, 4, 5, 7, 8, 10 }) ctx.w.newspaper.aiButtons[n - 1] = 0;
        }
        Site* tech = nullptr; for (auto& s : ctx.w.sites) if (s.hdr.v4 == 0x8000001) tech = &s;
        if (tech) {
            static const int launch[] = { 4, 42, 75, 84, 44, 60, 61 };   // Astrophysics, ET Mining, Orbital Mechanics, Heavy Lifter, Mathematics, Wind Tunnels, Spacecraft Testing
            bool ready = true;
            for (int id : launch) { int v = tech->tech[id] >= 0 && tech->turns[id] <= tech->tech[id] ? tech->tech[id] : tech->turns[id]; if (v) { ready = false; break; } }   // FUN_1030_2242
            if (ready) {
                bool massDriver = false, spacePort = false;
                for (auto& c : ctx.w.colonies) {
                    if (c.colonyId == 0x8000002) continue;
                    if (!massDriver && !colonyBuildingsIn(ctx, c, 34).empty()) massDriver = true;   // FUN_1028_740c(set 0x22)
                    if (!spacePort && !colonyBuildingsIn(ctx, c, 36).empty()) spacePort = true;     // set 0x24
                    if (massDriver && spacePort) break;
                }
                if (massDriver && spacePort) { ctx.endState = 3; ctx.events.push_back("The colony is ready to launch"); ctx.post37(0x14, 0, 1, 0); }   // news 0x14: enables Launch Order
            }
        }
        if (ctx.ix.colony(0x4000001)) { diploTurnTick(ctx); tradeTurnTick(ctx); }   // FUN_1008_df4a (sub 0x3b), FUN_1018_34a6 (sub 0x3c)
        // the rest (FUN_1038_3ba0 RoboCommand cache per colony) is display state
    }
};
// ---- helpers for the trade transfers (diplomacy.cpp)
int32_t colonyPopBand(Colony& c, int band) { return popBandTotal(c, band); }
void colonyPopTake(SimContext& ctx, Colony& c, int band, int32_t n, int32_t out[91]) {   // Sim_PopLeaving_2 (1030:3694)
    int32_t* ages = popAges(c);
    auto take = [&](int a) { int32_t t = std::min(n, ages[a]); ages[a] -= t; n -= t; out[a] += t; };   // FUN_1030_3a3a
    if (band >= 1 && band <= 5) { int lo, hi; popBand(c, band, lo, hi); for (int a = hi; a >= lo && n > 0; --a) if (a < 91) take(a); }   // FUN_1030_39dc
    else while (n > 0) { if (popTotal(c) == 0) break; take(ctx.rand(0, 90)); }
}
void colonyPopAdd(Colony& c, const int32_t in[91]) { int32_t* ages = popAges(c); for (int a = 0; a < 91; ++a) ages[a] += in[a]; }   // FUN_1030_355c
// Colony_RemoveAsset (1038:43cc): Explorers are a counter; other robots come off the asset count and out of the RoboCommands
void colonyRemoveAsset(SimContext& ctx, Colony& c, int32_t qty, int id) {
    if (id == 5) { c.v20e = (int16_t)std::max(0, c.v20e - 1); return; }        // FUN_1038_4900 (one, whatever qty)
    if (id < 0 || id > 20 || c.blkB[id] <= c.blkC[id]) return;                 // FUN_1038_53ba
    c.blkB[id] -= qty; if (c.blkB[id] < 0) c.blkB[id] = 0;
    for (auto& ref : c.refs0c) {                                                // FUN_1038_4e78(set 0x1e): any state
        MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
        if (!t || !typeSetContains(t->bldType, TS_RoboCommand)) continue;
        for (int i = 0; i < 10 && qty; ++i) if (t->robots[i].type == id) {       // FUN_1030_cf78: the first slot of that type
            removeUnits(ctx, *m, 1, id); t->robots[i] = Tile::RobotSlot(); --qty; i = -1;
        }
        if (!qty) break;
    }
}
// FUN_1038_3cc0: goods arriving at a colony. Food fills the food stores (set 0x27) up to 1000 each, MPG goes to the first
// set-10 building, everything else into Storage (set 3) up to its room; what does not fit is lost.
void colonyGiveResource(SimContext& ctx, Colony& c, int32_t qty, int res) {
    auto cells = [&](int set) { std::vector<MapCell*> v; for (auto& ref : c.refs0c) { MapCell* m = ctx.ix.cell(ref.first); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; if (t && typeSetContains(t->bldType, set)) v.push_back(m); } return v; };
    if (res == R_Food) {
        for (MapCell* m : cells(0x27)) { int32_t room = 1000 - cellGet(*m, R_Food); if (room <= 0) continue; if (qty <= room) { cellAdd(*m, R_Food, qty); return; } cellAdd(*m, R_Food, room); qty -= room; }
    } else if (res == R_MPG) {
        auto v = cells(10); if (!v.empty()) cellAdd(*v.front(), res, qty);
    } else {
        for (MapCell* m : cells(TS_Storage)) { int32_t room = storageRoom(*m); if (room <= 0) continue; if (qty <= room) { cellAdd(*m, res, qty); return; } cellAdd(*m, res, room); qty -= room; }
    }
}
void fillResources(SimContext& ctx) { for (auto& c : ctx.w.colonies) c.v206 = 1; }   // SCFillResources_run (1028:83b4)

struct Stub : SimTask { Stub(int p, const char* n) : SimTask(p, n) {} void run(SimContext&) override {} };
// SCKillBldg (C_1030_e62e, priority 1000): the kill tasks queued when a tile was replaced run here - FUN_1028_e332 -> FUN_1030_13f6 removes the
// object from the class array and sets the array's hole flag, so later ids are the lowest free slots (World::allocId)
struct SCKillPending : SimTask {
    SCKillPending() : SimTask(1000, "SCKillBldg") {}
    void run(SimContext& ctx) override {
        auto& tiles = ctx.w.tiles; size_t n = tiles.size();
        tiles.erase(std::remove_if(tiles.begin(), tiles.end(), [](const Tile& x) { return x.dead; }), tiles.end());
        if (tiles.size() != n) { ctx.w.holeFlag[7] = 1; ctx.ix.build(ctx.w); }
    }
};
// TaskDiplo (1030:e4ea) / TaskTrade (1038:309a): one-shot tasks at priority 10999 queued by the diplomacy and trade dialogs
struct SCDiplo : SimTask { SCDiplo() : SimTask(10999, "TaskDiplo") {} void run(SimContext& ctx) override { runDiploTasks(ctx); } };

std::vector<std::unique_ptr<SimTask>> makeStandardTasks() {
    std::vector<std::unique_ptr<SimTask>> v;
    v.push_back(std::make_unique<SCSetup>());
    v.push_back(std::make_unique<SCRoboMove>());
    v.push_back(std::make_unique<SCProdSched>());
    v.push_back(std::make_unique<SCConstruct>());
    v.push_back(std::make_unique<Stub>(12999, "SCGenKids"));
    v.push_back(std::make_unique<SCRchSched>());
    v.push_back(makeAiInputTask());
    v.push_back(std::make_unique<SCMoveBas>());
    v.push_back(std::make_unique<SCMove>());
    v.push_back(std::make_unique<SCPop>());
    v.push_back(std::make_unique<SCMines>());
    v.push_back(std::make_unique<SCFactory>());
    v.push_back(std::make_unique<SCPower>());
    v.push_back(std::make_unique<SCEvent>());
    // SCStarve (4999) is queued by SCPop's food check and handled there; SCFillResources / SCKillColony /
    // SCKillRebelColony are one-shot tasks posted by menu commands 0x102/0x103/0x104 (C_1020_623c_vslot16), and
    // building placement (C_1028_8688, command 0x101) is opsim::placeBuilding — none of them run every turn.
    v.push_back(std::make_unique<SCMorale>());
    v.push_back(std::make_unique<SCPrelimAlloc>());
    v.push_back(std::make_unique<SCAddSpew>());
    v.push_back(std::make_unique<SCKillPending>());
    v.push_back(std::make_unique<SCEndSim>());
    v.push_back(std::make_unique<SCDiplo>());
    return v;
}

void runTurn(SimContext& ctx, std::vector<std::unique_ptr<SimTask>>& tasks, std::string* trace) {
    std::stable_sort(tasks.begin(), tasks.end(), [](auto& a, auto& b) { return a->priority > b->priority; });
    auto shots = std::move(ctx.oneShots); ctx.oneShots.clear();
    std::stable_sort(shots.begin(), shots.end(), [](auto& a, auto& b) { return a.priority > b.priority; });
    size_t k = 0;
    auto runShots = [&](int above) { for (; k < shots.size() && shots[k].priority > above; ++k) { if (trace) { *trace += shots[k].name; *trace += '\n'; } ctx.curTask = shots[k].name.c_str(); shots[k].run(ctx); if (ctx.afterTask) ctx.afterTask(shots[k].name.c_str()); } };
    for (auto& t : tasks) { runShots(t->priority); if (trace) { *trace += t->name; *trace += '\n'; } ctx.curTask = t->name.c_str(); t->run(ctx); if (ctx.afterTask) ctx.afterTask(t->name.c_str()); }
    ctx.curTask = "oneShot"; runShots(-1); ctx.curTask = "";
    ctx.w.turnCounter++;
}
bool moveColonistsAllowed(Colony& from, int32_t qty) {                 // FUN_1010_5120
    int32_t adults = popBandTotal(from, 3) + popBandTotal(from, 4);
    return adults > 0xffff || (adults >= 0 && (uint32_t)(uint16_t)qty <= (uint32_t)adults);
}
void moveColonists(SimContext& ctx, int32_t fromId, int32_t toId, int32_t qty) {
    Colony* from = ctx.ix.colony(fromId); if (!from) return;
    auto ages = std::make_shared<std::array<int32_t, 91>>(); ages->fill(0);
    int lo, hi, lo4, hi4; popBand(*from, 3, lo, hi); popBand(*from, 4, lo4, hi4);   // Sim_PopLeaving_1 1030:35a4 (onQueue)
    int32_t n = qty, *src = popAges(*from);
    while (n > 0) {
        int32_t left = 0; for (int a = lo; a <= hi4 && a < 91; ++a) left += src[a]; if (!left) break;
        int a = ctx.rand(lo, hi4); int32_t t = std::min(n, src[a]); src[a] -= t; n -= t; (*ages)[a] += t;
    }
    ctx.oneShots.push_back({ 1000, "SCMoveColonists", [toId, ages](SimContext& c) {          // C_1028_8fb0 run: FUN_1030_355c
        if (Colony* to = c.ix.colony(toId)) { int32_t* d = popAges(*to); for (int a = 0; a < 91; ++a) d[a] += (*ages)[a]; } } });
}
void cheatForceMorale(SimContext& ctx, int32_t colonyId, int morale) {
    ctx.oneShots.push_back({ 999, morale == 1 ? "SCForceMorale max" : "SCForceMorale min", [colonyId, morale](SimContext& c) {
        if (!morale) return;
        if (Colony* col = c.ix.colony(colonyId)) { int16_t v = morale == 1 ? 1000 : 0; col->v1a = col->v18; col->v18 = v; } } });   // Colony_PushAttitude 1038:4d0e
}
void cheatFillResources(SimContext& ctx) { ctx.oneShots.push_back({ 3999, "SCFillResources", [](SimContext& c) { fillResources(c); } }); }
void cheatDisaster(SimContext& ctx, int disaster) {
    static const int kind[8] = { 0, 0x24, 0x16, 0x17, 0x18, 0x1b, 0x1c, 0x1f };            // FUN_1008_aaa8
    if (disaster < 1 || disaster > 7) return; int k = kind[disaster];
    ctx.oneShots.push_back({ 3999, "SCKillColony", [k](SimContext& c) { c.post37(k, 0, 1, 0); } });
}
void cheatKillRebels(SimContext& ctx) { ctx.oneShots.push_back({ 3999, "SCKillRebelColony", [](SimContext&) {} }); }

} // namespace opsim
