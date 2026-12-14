// opsim/diplomacy.cpp - diplomacy (subsystem 0x3b), trade (0x3c), TaskDiplo / TaskTrade and Build in Rebel Colony
// (subsystem 0x3f + RebelBuilder_SneakBuild). Spec: catalog/diplomacy_trade_map.md.
#include "diplomacy.h"
#include <algorithm>
#include <cstdio>
#include "sim.h"
#include "actions.h"
#include "typesets.h"
#include "resources.h"

namespace opsim {
namespace {

constexpr int32_t kPlayer = 0x8000001, kRebelOwner = 0x8000002, kRebelColony = 0x4000002;
#include "rebel_responses.inc"

const Colony* colonyById(const World& w, int32_t id) { for (auto& c : w.colonies) if (c.hdr.v4 == id) return &c; return nullptr; }
Colony* colonyById(World& w, int32_t id) { for (auto& c : w.colonies) if (c.hdr.v4 == id) return &c; return nullptr; }
const Colony* colonyByName(const World& w, const std::string& n) { for (auto& c : w.colonies) if (c.name == n) return &c; return nullptr; }
int difficulty(SimContext& ctx) { return ctx.difficulty ? ctx.difficulty : ctx.w.game.difficulty; }

// Diplo_FindByNames 1008:e8cc: the record whose colonies carry these names (either order)
GameState::DiploRec* findByNames(World& w, const std::string& x, const std::string& y) {
    for (auto& r : w.game.diplo) {
        const Colony* a = colonyById(w, r.a); const Colony* b = colonyById(w, r.b); if (!a || !b) continue;
        if ((a->name == x && b->name == y) || (a->name == y && b->name == x)) return &r;
    }
    return nullptr;
}
const GameState::DiploRec* findByNames(const World& w, const std::string& x, const std::string& y) { return findByNames(const_cast<World&>(w), x, y); }
bool noneOrSelf(const std::string& other, const std::string& own) { return other == "None" || other == own; }   // string 0x531

// Diplo_ReconcileRoll 1008:e9a4
bool reconcileRoll(SimContext& ctx, const GameState::DiploRec& r) {
    uint32_t elapsed = (uint32_t)(ctx.w.turnCounter - r.turn); int d = difficulty(ctx); uint32_t wait = 0;
    if (d == 1 || d == 2) wait = r.flag ? 10 : 30; else if (d == 3) wait = r.flag ? 20 : 40; else if (d == 4) wait = r.flag ? 30 : 50;
    if (elapsed > wait) { int roll = ctx.rand(1, 100); int chance = r.state == 2 ? 50 : r.state == 3 ? 25 : 0; return roll < chance; }
    return false;
}

// ---- RebelBuilder (C_1020_ba36): origins next to the rebel Seed (FUN_1020_b97e), places relative to them
struct Pt { int a = 0, b = 0, l = 0; };
bool rebelOrigin(SimContext& ctx, bool ug, Pt& o) {
    Colony* rc = colonyById(ctx.w, kRebelColony); if (!rc) return false;
    MapCell* m = ctx.ix.cell(rc->v10); if (!m) return false;
    o = ug ? Pt{ m->pos.a - 1, m->pos.b - 1, 1 } : Pt{ m->pos.a - 1, m->pos.b + 1, 0 };   // DS:0x4236 / 0x4230
    return true;
}
MapCell* cellAt(SimContext& ctx, int32_t site, int a, int b, int l) {
    for (auto& m : ctx.w.mapCells) if (m.hdr.v8 == site && m.pos.a == a && m.pos.b == b && m.pos.c == l) return &m;
    return nullptr;
}
bool siteSize(SimContext& ctx, int32_t site, int& w, int& h) { for (auto& s : ctx.w.landingSites) if (s.hdr.v4 == site) { w = s.pos.a; h = s.pos.b; return true; } return false; }
bool spotInBounds(SimContext& ctx, int32_t site, const Pt& p) {                 // FUN_1020_b1ae: 12 cells off every edge
    int w = 0, h = 0; if (!siteSize(ctx, site, w, h)) return false;
    return p.a > 11 && p.b > 11 && p.a < w - 11 && p.b < h - 11;
}
bool spotFree(SimContext& ctx, int32_t site, const Pt& p) {                     // FUN_1020_b240: no building (types > 9)
    if (MapCell* m = cellAt(ctx, site, p.a, p.b, p.l)) if (Tile* t = ctx.ix.tile(m->v16)) if (t->bldType > 9) return false;
    return spotInBounds(ctx, site, p);
}
int32_t put(SimContext& ctx, int32_t site, int type, const Pt& p, bool terrainOnly = false, int32_t colony = kRebelColony) {
    int32_t id = internalPutBldg(ctx, site, colony, type, p.a, p.b, p.l, terrainOnly, ctx.naturalTerrain);
    ctx.ix.build(ctx.w); return id;
}
// FUN_1020_ac6e: lay a tube on the spiral arm that was just finished
void spiralTube(SimContext& ctx, int32_t site, bool ug, int r, int dir) {
    Pt p; if (!rebelOrigin(ctx, ug, p)) return;
    if (dir == 0) p.a += r; else if (dir == 1) p.b += r; else if (dir == 2) p.a -= r;
    if (spotInBounds(ctx, site, p) && spotFree(ctx, site, p)) put(ctx, site, ug ? 0x7f : 0x7a, p);
}
// FUN_1020_b2da: walk the spiral round the origin until a free spot turns up
bool spiralSpot(SimContext& ctx, int32_t site, bool ug, Pt& out) {
    int& dir = ctx.rebelSpiral.dir[ug ? 1 : 0]; int& r = ctx.rebelSpiral.r[ug ? 1 : 0];
    for (int guard = 0; guard < 4000; ++guard) {
        Pt p; if (!rebelOrigin(ctx, ug, p)) return false;
        if (dir == 0) { p.a += r; p.b -= 1; } else if (dir == 1) { p.a -= 1; p.b += r; } else if (dir == 2) { p.a -= r; p.b -= 1; }
        if (spotInBounds(ctx, site, p) && spotFree(ctx, site, p)) { out = p; return true; }
        if (dir == 0 || dir == 2) p.b += 2; else p.a += 2;
        if (spotInBounds(ctx, site, p) && spotFree(ctx, site, p)) { out = p; return true; }
        if (++dir > 2) { dir = 0; r++; }
        spiralTube(ctx, site, ug, r, dir);
    }
    return false;
}
// FUN_1020_ad90: open up the rock round an underground building (natural 7/8/9 -> tiles 6/7/8)
void openRock(SimContext& ctx, int32_t site, const Pt& p, int32_t colony) {
    int w = 0, h = 0; if (!siteSize(ctx, site, w, h)) return;
    int a0 = std::max(0, p.a - 1), a1 = std::min(w - 1, p.a + 1), b0 = std::max(0, p.b - 1), b1 = std::min(h - 1, p.b + 1);
    for (int b = b0; b <= b1; ++b) for (int a = a0; a <= a1; ++a) {
        if (cellAt(ctx, site, a, b, p.l)) continue;                             // only raw terrain (no object yet)
        int n = ctx.naturalTerrain ? ctx.naturalTerrain(a, b, p.l) : 0;
        if (n >= 7 && n <= 9) put(ctx, site, n - 1, Pt{ a, b, p.l }, true, colony);
    }
}

// FUN_1038_4f54 / FUN_1020_b0aa: a matching building counts in any state.
bool hasBuildingSet(SimContext& ctx, const Colony& colony, int set) {
    for (auto& ref : colony.refs0c) if (MapCell* m = ctx.ix.cell(ref.first))
        if (Tile* t = ctx.ix.tile(m->v16)) if (typeSetContains(t->bldType, set)) return true;
    return false;
}
// FUN_1020_abc0: the selected response is an internal placement, with no recursive player-build response.
int32_t putOnSpiral(SimContext& ctx, int type) {
    Colony* rc = colonyById(ctx.w, kRebelColony); if (!rc) return 0;
    bool ug = typeSetContains(type, TS_AllUnderground); int32_t site = rc->hdr.v8;
    Pt p; if (!spiralSpot(ctx, site, ug, p)) return 0;
    int32_t id = put(ctx, site, type, p);
    if (ug) openRock(ctx, site, p, kRebelColony);
    return id;
}

// TaskDiplo onQueue (flag 1): TaskDiplo_RebelsBuildTradeMission 1030:e410
void buildTradeMission(SimContext& ctx, int32_t other) {
    Colony* c = colonyById(ctx.w, other); if (!c) return;
    for (auto& ref : c->refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(m->v16)) if (t->bldType == 33) return;   // FUN_1038_4fd8
    Colony* rc = colonyById(ctx.w, kRebelColony); Pt o; if (!rc || !rebelOrigin(ctx, false, o)) return;
    int32_t site = rc->hdr.v8;
    put(ctx, site, 0x7a, Pt{ o.a - 3, o.b + 2, 0 });
    put(ctx, site, 0x7a, Pt{ o.a - 2, o.b + 3, 0 });
    put(ctx, site, 33, Pt{ o.a - 3, o.b + 3, 0 });
    ctx.events.push_back(rc->name + ": the rebels are building a Trade Mission");
}

// ---- trade
int resourceUnit(int idx) { if (idx >= 17 && idx <= 21) return 2; if (idx == 22 || idx == 30) return 3; if (idx == 29 || idx == 33) return 4; return 1; }   // 1018:456a
int assetUnit(int id) { switch (id) { case 7: return 9; case 8: return 10; case 12: return 25; case 13: return 3; } return 8; }                          // 1018:451e
int peopleUnit(int g) { return g == 3 ? 22 : g == 4 ? 23 : 20; }                                                                                         // 1018:45d4
int listIndex(int category) { return std::clamp(category - 0x188, 0, 5); }
bool playerOwned(const Colony& c) { return (c.colonyId & 0xffffff) == 1; }
int32_t assetCount(SimContext& ctx, Colony& c, int id) {                       // idle robots of a type in the RoboCommands (FUN_1030_ce2e)
    int32_t n = 0;
    for (auto& ref : c.refs0c) if (MapCell* m = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(m->v16)) if (typeSetContains(t->bldType, TS_RoboCommand))
        for (auto& s : t->robots) if (s.type == id && s.flag == 0) n++;
    return n;
}
void fillList(SimContext& ctx, int category) {                                 // TradeInv_Fill* for the own colony
    TradeModel& m = ctx.trade; auto& v = m.lists[listIndex(category)]; v.clear();
    Colony* c = colonyById(ctx.w, colonyIdByName(ctx.w, m.own));
    auto placeholder = [&](int kind, int str) { TradeItem it; it.kind = kind; it.strId = str; v.push_back(it); };
    switch (category) {
    case 0x188:                                                                // TradeInv_FillResources 1008:d3ae
        if (c) for (int r = 33; r >= 17; --r) { int32_t s = colonyAvailable(*c, r); if (!s) continue; TradeItem it; it.kind = TK_RESOURCE; it.id = r; it.qty = s; it.name = resourceName(r); v.push_back(it); }
        if (v.empty()) placeholder(TK_RESOURCE, 0x43e);
        break;
    case 0x189:                                                                // TradeInv_FillBuildings d4f6
        if (c) for (auto& ref : c->refs0c) if (MapCell* mc = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(mc->v16)) {
            if ((t->state != 5 && t->state != 6) || t->owner1c == kRebelOwner || t->owner1c == c->colonyId || typeSetContains(t->bldType, 52)) continue;
            TradeItem it; it.kind = TK_BUILDING; it.id = t->hdr.v4; it.type = t->bldType; it.qty = 1;
            char b[96]; std::snprintf(b, sizeof b, "%s #%02ld", typeDisplayName(t->bldType), (long)(t->hdr.v4 & 0xffffff)); it.name = b; v.push_back(it); }
        if (v.empty()) placeholder(TK_BUILDING, 0x442);
        break;
    case 0x18a:                                                                // TradeInv_FillMines d1c6
        if (c && c->colonyId != kRebelOwner) for (auto& ref : c->refs0c) if (MapCell* mc = ctx.ix.cell(ref.first)) if (Tile* t = ctx.ix.tile(mc->v16)) {
            if ((t->state != 5 && t->state != 6) || !typeSetContains(t->bldType, TS_ActiveMines)) continue;
            TradeItem it; it.kind = TK_MINE; it.id = t->hdr.v4; it.qty = 1;
            char b[96]; std::snprintf(b, sizeof b, "%s #%02ld", typeDisplayName(t->bldType), (long)(t->hdr.v4 & 0xffffff)); it.name = b; v.push_back(it); }
        if (v.empty()) placeholder(TK_MINE, 0x441);
        break;
    case 0x18b:                                                                // TradeInv_FillPeople cfa0
        if (c) for (int g = 2; g <= 4; ++g) { int32_t n = colonyPopBand(*c, g); if (n <= 0) continue; TradeItem it; it.kind = TK_PEOPLE; it.id = g; it.qty = n; it.strId = 0x42e + g; v.push_back(it); }
        if (v.empty()) placeholder(TK_PEOPLE, 0x440);
        break;
    case 0x18c:                                                                // TradeInv_FillAssets cda2: idle robots by type 1..20
        if (c) for (int id = 1; id < 21; ++id) { int32_t n = assetCount(ctx, *c, id); if (!n) continue; TradeItem it; it.kind = TK_ASSET; it.id = id; it.qty = n; it.name = productName(6, id); v.push_back(it); }
        if (v.empty()) placeholder(TK_ASSET, 0x43f);
        break;
    case 0x18d: {                                                              // TradeInv_FillColonies cbc4
        int n = 0; if (c) for (auto& o : ctx.w.colonies) if (o.colonyId == c->colonyId) n++;
        if (c && n > 1) for (auto& o : ctx.w.colonies) if (o.colonyId == c->colonyId && o.hdr.v4 != 0x4000001) { TradeItem it; it.kind = TK_COLONY; it.id = o.hdr.v4; it.qty = 1; it.name = o.name; v.push_back(it); }
        if (v.empty()) placeholder(TK_COLONY, 0x43d);
        break; }
    }
    if (m.strings) for (auto& it : v) if (it.strId) it.name = m.strings(it.strId);
    m.built[listIndex(category)] = true;
}
int32_t offerValue(SimContext& ctx) {                                          // Trade_OfferValue 1018:427c
    TradeModel& m = ctx.trade; auto& v = tradeCategoryList(ctx, m.category);
    if (m.index < 0 || m.index >= (int)v.size()) return 0;
    const TradeItem& it = v[m.index]; int32_t val = 0;
    if (m.category == 0x188) val = m.qty * resourceUnit(it.id);
    else if (m.category == 0x18b) val = m.qty * peopleUnit(it.id);
    else if (m.category == 0x18c) val = m.qty * assetUnit(it.id);
    return val + val * m.mood / 100;
}
// DS:0x411c counts and the entry tables 0x40b6.. ({kind, id}: 1 resource, 2 asset, 4 people)
struct Entry { int kind, id; };
const std::vector<Entry>& counterEntries(int u) {
    static const std::vector<Entry> none, e1 = { {1,26},{1,27},{1,28},{1,23},{1,24},{1,25} }, e2 = { {1,17},{1,18},{1,19},{1,20},{1,21} },
        e3 = { {2,13},{1,22},{1,30} }, e4 = { {1,33} }, e8 = { {2,2},{2,1},{2,3},{2,14},{2,4} }, e9 = { {2,7} }, e10 = { {2,8} },
        e20 = { {4,1} }, e22 = { {4,2} }, e23 = { {4,3} }, e25 = { {2,12} };
    switch (u) { case 1: return e1; case 2: return e2; case 3: return e3; case 4: return e4; case 8: return e8; case 9: return e9; case 10: return e10;
                 case 20: return e20; case 22: return e22; case 23: return e23; case 25: return e25; }
    return none;
}
TradeItem makeCounterItem(int32_t v, const Entry& e) {                        // Trade_MakeCounterItem 1018:3ee6
    TradeItem it;
    if (e.kind == 1) { it.kind = TK_RESOURCE; it.id = e.id; it.qty = v / resourceUnit(e.id); it.name = resourceName(e.id); }
    else if (e.kind == 2) { it.kind = TK_ASSET; it.id = e.id; it.qty = v / assetUnit(e.id); it.name = productName(6, e.id); }
    else { static const int grp[5] = { 0, 2, 3, 4, 4 }, unit[5] = { 0, 20, 22, 23, 10 }; it.kind = TK_PEOPLE; it.id = grp[e.id]; it.qty = v / unit[e.id]; it.strId = 0x42f + e.id; }
    if (it.qty == 0) it.qty = 1;
    return it;   // people names (strId) are resolved by the caller
}
// TaskTrade_TakeFromSource 1038:2c82 (at queue time)
void takeFromSource(SimContext& ctx, TradeItem& it, Colony& dest, Colony& src) {
    switch (it.kind) {
    case TK_RESOURCE: colonyDeduct(ctx, src, it.id, it.qty); break;
    case TK_BUILDING:
        if (it.id) { if (Tile* t = ctx.ix.tile(it.id)) t->owner1c = dest.hdr.v4; }   // Tile_TransferToColony (tile+0x1c = dest id)
        else for (int32_t i = 0; i < it.qty; ++i) rebelSneakBuild(ctx, it.type);
        break;
    case TK_MINE: if (Tile* t = ctx.ix.tile(it.id)) if (MapCell* m = ctx.ix.cellOf(*t)) { m->tileRef2a = dest.hdr.v4; ctx.ix.build(ctx.w); } break;   // Mine_TransferToColony [?]
    case TK_PEOPLE:
        std::fill(std::begin(it.ages), std::end(it.ages), 0);
        if (playerOwned(src)) colonyPopTake(ctx, src, it.id, it.qty, it.ages);
        else it.ages[it.id == 3 ? 25 : it.id == 4 ? 55 : 10] = it.qty;   // a pop delta: Workers +0x64, Scientists +0xdc, else Students +0x28
        break;
    case TK_ASSET:
        if (it.id == 12) { if (playerOwned(src)) src.sub.l170 -= it.qty; }
        else colonyRemoveAsset(ctx, src, it.qty, it.id);
        break;
    case TK_COLONY:
        if (Colony* c = colonyById(ctx.w, it.id)) {                           // Colony_SetOwner (+ PushAttitude 600 x2, twice)
            c->colonyId = dest.colonyId; c->v204 = c->v206 = 0;
            diploSetOpenByIds(ctx, it.id, 0x4000001);
        }
        break;
    }
}
void giveToDest(SimContext& ctx, const TradeItem& it, Colony& dest) {          // TaskTrade_GiveToDest 1038:2f92 (next sim step)
    if (it.kind == TK_RESOURCE) colonyGiveResource(ctx, dest, it.qty, it.id);
    else if (it.kind == TK_PEOPLE) colonyPopAdd(dest, it.ages);
    else if (it.kind == TK_ASSET) {
        if (it.id != 12) { if (it.id >= 0 && it.id < 21) dest.blkB[it.id] += it.qty; }   // Colony_AddAsset
        else if (playerOwned(dest)) dest.sub.l170 += it.qty;
    }
}

} // namespace

// ---------------------------------------------------------------- diplomacy
int32_t colonyIdByName(const World& w, const std::string& name) { const Colony* c = colonyByName(w, name); return c ? c->hdr.v4 : 0; }
std::vector<int32_t> diploColonyList1(const World& w) { std::vector<int32_t> v; for (auto& c : w.colonies) if (c.colonyId != kRebelOwner) v.push_back(c.hdr.v4); return v; }
std::vector<int32_t> diploColonyList2(const World& w) { std::vector<int32_t> v; for (auto& c : w.colonies) v.push_back(c.hdr.v4); return v; }

int diploStatusText(const World& w, const std::string& other, const std::string& own) {        // Diplo_StatusText 1008:e320
    if (noneOrSelf(other, own)) return 0x443;
    const GameState::DiploRec* r = findByNames(w, other, own);
    if (!r) return 0x444;
    switch (r->state) { case 0: case 2: return 0x444; case 1: return 0x445; case 3: return 0x446; }
    return 0x443;
}
int diploButtonMask(const World& w, const std::string& other, const std::string& own) {        // Diplo_ButtonMask 1008:e2a4
    if (noneOrSelf(other, own)) return 0;
    const GameState::DiploRec* r = findByNames(w, other, own);
    if (!r) return 1;
    switch (r->state) { case 1: return 2; case 2: case 3: return 1; }
    return 0;
}
bool diploIsOpenByIds(const World& w, int32_t a, int32_t b) {                                   // 1008:dfa6
    for (auto& r : w.game.diplo) if (((r.a == a && r.b == b) || (r.a == b && r.b == a)) && r.state == 1) return true;
    return false;
}
void diploSetOpenByIds(SimContext& ctx, int32_t a, int32_t b) {                                 // 1008:de58
    for (auto& r : ctx.w.game.diplo) if ((r.a == a && r.b == b) || (r.a == b && r.b == a)) { r.state = 1; r.turn = ctx.w.turnCounter; return; }
    GameState::DiploRec r; r.a = a; r.b = b; r.state = 1; r.turn = ctx.w.turnCounter; ctx.w.game.diplo.push_back(r);
}
void diploBreak(SimContext& ctx, const std::string& other, const std::string& own) {           // Diplo_SetStateByNames(m, 2, ..) 1008:e05e
    if (GameState::DiploRec* r = findByNames(ctx.w, other, own)) { r->turn = ctx.w.turnCounter; r->state = 2; }
    bool any = false; for (auto& r : ctx.w.game.diplo) if (r.state == 1) any = true;
    if (!any) ctx.diploTasks.push_back({ ctx.w.turnCounter, 0, 0, 0 });                         // TaskDiplo(flag 0): Trade button off
}
bool diploCanOpen(SimContext& ctx, const std::string& other, const std::string& own) {         // 1008:e10c
    GameState::DiploRec* r = findByNames(ctx.w, other, own);
    if (!r || r->state == 0 || r->state == 1) return true;
    if (r->state == 2 || r->state == 3) return reconcileRoll(ctx, *r);
    return false;
}
void diploOpen(SimContext& ctx, const std::string& other, const std::string& own) {            // Diplo_OpenPending 1008:e164
    GameState::DiploRec* r = findByNames(ctx.w, other, own);
    if (!r) { GameState::DiploRec n; n.a = colonyIdByName(ctx.w, own); n.b = colonyIdByName(ctx.w, other); n.state = 1; n.turn = ctx.w.turnCounter; ctx.w.game.diplo.push_back(n); r = &ctx.w.game.diplo.back(); }
    else if (r->state == 1) return;
    else { if (r->state == 2 || r->state == 3) r->flag = 1; r->state = 1; }
    ctx.diploTasks.push_back({ ctx.w.turnCounter + 1, 1, r->a, r->b });
}
void diploTurnTick(SimContext& ctx) {                                                            // Diplo_TickBroken_stub 1008:df4a
    for (auto& r : ctx.w.game.diplo) if (r.state == 2 || r.state == 3) (void)reconcileRoll(ctx, r);
}
void runDiploTasks(SimContext& ctx) {
    std::vector<DiploTask> keep;
    for (auto& t : ctx.diploTasks) {
        if (t.due > ctx.w.turnCounter) { keep.push_back(t); continue; }
        if (t.flag) buildTradeMission(ctx, t.other);                            // onQueue 1030:e328
        ctx.w.newspaper.aiButtons[1] = (int16_t)t.flag;                           // run 1030:e300: Sub2B_SetAIButtonEnabled(flag, 2)
    }
    ctx.diploTasks = keep;
    for (auto& t : ctx.tradeTasks) {                                               // TaskTrade run 1038:2b2e
        if (Colony* o = colonyById(ctx.w, t.other)) giveToDest(ctx, t.mine, *o);
        if (Colony* m = colonyById(ctx.w, t.own)) giveToDest(ctx, t.theirs, *m);
    }
    ctx.tradeTasks.clear();
}

// ---------------------------------------------------------------- trade
bool tradeCanTrade(const World& w, const std::string& other, const std::string& own) {
    if (noneOrSelf(other, own)) return false;
    const GameState::DiploRec* r = findByNames(w, other, own); return r && r->state == 1;
}
void tradeSetColonies(SimContext& ctx, const std::string& other, const std::string& own) {      // Trade_SetColonies 1018:3cda
    TradeModel& m = ctx.trade;
    if (!m.init) { m.init = true; m.max = ctx.rand(8, 12); }                                      // Trade_ctor
    m.own = own; m.other = other; for (auto& b : m.built) b = false; for (auto& l : m.lists) l.clear();
}
bool tradeSameOwner(SimContext& ctx) {
    const Colony* a = colonyByName(ctx.w, ctx.trade.own); const Colony* b = colonyByName(ctx.w, ctx.trade.other);
    return a && b && a->colonyId == b->colonyId;
}
const std::vector<TradeItem>& tradeCategoryList(SimContext& ctx, int category) {                // Trade_GetCategoryList 1018:3b9e
    int k = listIndex(category); if (!ctx.trade.built[k]) fillList(ctx, category); return ctx.trade.lists[k];
}
void tradeSetOffer(SimContext& ctx, int32_t qty, int index, int category) { ctx.trade.qty = qty; ctx.trade.index = index; ctx.trade.category = category; }
int32_t tradeItemQty(SimContext& ctx, int index, int category) {
    auto& v = tradeCategoryList(ctx, category); if (index < 0 || index >= (int)v.size()) return 0;
    return v[index].qty > 0xffff ? -1 : v[index].qty;
}
bool tradeOfferText(SimContext& ctx, std::string& out) {                                          // Trade_OfferText 1018:34b6
    TradeModel& m = ctx.trade; auto& v = tradeCategoryList(ctx, m.category);
    if ((m.category != 0x188 && m.category != 0x18b && m.category != 0x18c) || m.index < 0 || m.index >= (int)v.size()) return false;
    char b[256]; std::snprintf(b, sizeof b, "%ld ", (long)m.qty); out = b; out += v[m.index].name;
    return true;
}
bool tradeMakeCounterOffer(SimContext& ctx, std::string& out) {                                   // Trade_MakeCounterOffer 1018:35b0
    TradeModel& m = ctx.trade; int32_t now = ctx.w.turnCounter;
    if (now <= m.lastTurn) return false;
    if (m.count >= m.max) { m.lastTurn = now; m.count = 0; m.max = ctx.rand(8, 12); return false; }
    int32_t v = offerValue(ctx); int lo = 1, hi = 25; if (v < hi) hi = v;
    int u; do { u = ctx.rand(lo, hi); } while (counterEntries(u).empty());                       // Trade_PickCounterItem 1018:435e
    auto& e = counterEntries(u); int k = e.size() == 1 ? 1 : ctx.rand(1, (int)e.size());
    m.counter = makeCounterItem(v, e[k - 1]); m.hasCounter = true; m.count++;
    if (m.counter.strId && m.strings) m.counter.name = m.strings(m.counter.strId);
    char b[256]; std::snprintf(b, sizeof b, "%ld ", (long)m.counter.qty); out = b; out += m.counter.name;
    return true;
}
void tradeAccept(SimContext& ctx) {                                                               // Trade_Accept 1018:3710
    TradeModel& m = ctx.trade; auto& v = tradeCategoryList(ctx, m.category);
    if (m.index < 0 || m.index >= (int)v.size() || !m.hasCounter) return;
    TradeTask t; t.mine = v[m.index]; t.mine.qty = m.qty; t.theirs = m.counter; m.hasCounter = false;
    t.own = colonyIdByName(ctx.w, m.own); t.other = colonyIdByName(ctx.w, m.other);
    Colony* own = colonyById(ctx.w, t.own); Colony* other = colonyById(ctx.w, t.other);
    if (own && other) { takeFromSource(ctx, t.mine, *other, *own); takeFromSource(ctx, t.theirs, *own, *other); }   // onQueue 1038:2ac2
    ctx.tradeTasks.push_back(t);
    for (auto& b : m.built) b = false;
}
void tradeTurnTick(SimContext& ctx) {                                                             // Trade_MoodStep 1018:3d6c
    TradeModel& m = ctx.trade;
    if (!m.init) { m.init = true; m.max = ctx.rand(8, 12); }                                      // Sub3C ctor 1018:331c: subsystem 0x3c is created on its first Op_GetSubsystem (SCEndSim of the first turn) and draws rand(8,12) then
    int& mood = m.mood; int d = difficulty(ctx);
    switch (mood) {
    case 0: if (d <= 2) mood = 10; else if (d == 3) mood = ctx.rand(1, 100) < 50 ? 10 : -10; else if (d == 4) mood = -10; break;
    case 10: mood = 20; break; case 20: mood = 30; break; case -10: mood = -20; break; case -20: mood = -30; break;
    case 30: case -30: if (ctx.w.turnCounter % 5 == 0) mood = 0; break;
    }
}

// ---------------------------------------------------------------- Build in Rebel Colony
bool rebelBuildEnabled(const World& w) {
    const Colony* r = colonyById(w, kRebelColony);
    return diploIsOpenByIds(w, kRebelColony, 0x4000001) && r && r->colonyId == kRebelOwner;
}
bool rebelBuildBusy(const World& w) { return w.turnCounter <= w.game.s3fE; }                     // RebelBuild_IsBusy 1008:c83a
std::vector<int> rebelBuildList(const World& w) {                                                // RebelBuild_FillList 1008:c882
    std::vector<int> v; for (int t = 0; t < 138; ++t) if (typeSetContains(t, TS_WorkerStaffed) && w.game.buildable[t]) v.push_back(t);
    return v;
}
void rebelBuild(SimContext& ctx, int type) {                                                     // RebelBuild_Build 1008:c79a
    rebelSneakBuild(ctx, type);
    ctx.w.game.s3fE = ctx.tables.build[type].buildTurns + ctx.w.turnCounter;
}
void rebelMirror(SimContext& ctx, int type) {
    if (type == 10) return;                                            // FUN_1020_b872: the rebel Seed (new game only)
    Colony* rc = colonyById(ctx.w, kRebelColony);
    if (!rc || rc->colonyId != kRebelOwner) return;
    if (type < 0 || type >= 138) return;
    int d = difficulty(ctx), table = d == 1 || d == 2 ? 0 : d == 4 ? 2 : 1;
    int response = kRebelResponses[table][type];
    if (response == 0) return;
    // FUN_1020_b0aa: -1 copies directly. Positive lists first ensure a CHAP, then draw before any placement RNG.
    if (response > 0) {
        bool needsChap = false;
        if (!ctx.rebelSpiral.chapChecked) {
            ctx.rebelSpiral.chapChecked = true;
            needsChap = !hasBuildingSet(ctx, *rc, 11);
        }
        const auto& choices = kRebelChoices[response];
        type = needsChap ? 42 : choices.types[ctx.rand(0, choices.count - 1)];
    }
    if (putOnSpiral(ctx, type)) ctx.events.push_back(std::string("the rebels are building a ") + typeDisplayName(type));
}
void rebelTurn152(SimContext& ctx) {                                   // Sim_Rebel 1028:78b8 -> FUN_1020_a49a
    Colony* rc = colonyById(ctx.w, kRebelColony); if (!rc || rc->colonyId != kRebelOwner) return;
    Pt origin; if (!rebelOrigin(ctx, false, origin)) return;
    put(ctx, rc->hdr.v8, 122, origin);                                 // the zero offset is relative to the surface origin
    if (!hasBuildingSet(ctx, *rc, TS_Smelters) && putOnSpiral(ctx, 53))
        ctx.events.push_back("the rebels are building a Smelter");
}
void rebelSneakBuild(SimContext& ctx, int type) {                                                // RebelBuilder_SneakBuild 1020:a6ee
    Colony* rc = colonyById(ctx.w, kRebelColony);
    if (!rc || rc->colonyId != kRebelOwner) return;
    int32_t id = putOnSpiral(ctx, type); if (!id) return;
    if (Tile* t = ctx.ix.tile(id)) t->owner1c = kPlayer;
    ctx.events.push_back(std::string("sneaked a ") + typeDisplayName(type) + " into the rebel colony");
}

} // namespace opsim
