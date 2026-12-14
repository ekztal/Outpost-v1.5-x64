// opsim/newgame.cpp - see newgame.h (reference: catalog/newgame_map.md)
#include "newgame.h"
#include "actions.h"
#include "diplomacy.h"
#include "typesets.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace opsim {

const StarRec kStars[22] = {
    {},
    {1444, "Tau Ceti", 3, 185, 95, -35, {1, 2, 4}},
    {1446, "Alpha Centauri B", 2, 320, 55, 5, {4, 10}},
    {1445, "Alpha Centauri A", 2, 320, 55, 15, {1, 4}},
    {1447, "Epsilon Eridani", 2, 5, 75, 60, {2, 9}},
    {1576, "70 Ophiuchi A", 2, 250, 105, 90, {4, 7}},
    {1448, "Eta Cassiopeiae A", 2, 80, 110, 45, {1, 4}},
    {1449, "Sigma Draconis", 4, 30, 80, -75, {1, 2, 3, 4}},
    {1450, "36 Ophiuchi A", 1, 280, 55, -80, {8}},
    {1451, "36 Ophiuchi B", 1, 290, 55, -70, {10}},
    {1452, "HR 7703 A", 1, 200, 95, -30, {7}},
    {1453, "82 Eridani", 2, 50, 90, 20, {4, 8}},
    {1454, "Beta Hydri", 2, 10, 105, -10, {3, 4}},
    {1455, "HR 8832", 2, 190, 115, 5, {1, 5}},
    {1456, "Barnard's Star", 1, 50, 60, -10, {5}},
    {1457, "Wolf 359", 1, 140, 60, 20, {5}},
    {1458, "Sirius", 1, 230, 75, -75, {5}},
    {1459, "Ross 248", 1, 275, 55, 50, {5}},
    {1460, "Procyon", 1, 95, 85, 40, {5}},
    {1461, "Kruger 60", 1, 212, 55, -50, {5}},
    {1462, "Alpha Aquilae", 1, 302, 100, -45, {5}},
    {1577, "Delta Pavonis", 4, 300, 90, 25, {1, 3, 4, 6}},
};

const PlanetTpl kPlanetTpls[11] = {
    {},
    {9, 66000, {0, 6, 1, 6, 7, 8, 0, 1}, 2, 1, 1, 29, "272.bmp", "204.bmp"},
    {7, 22000, {0, 4, 7, 3, 0, 0, 0, 0}, 3, 2, 3, 26, "268.bmp", "208.bmp"},
    {2, 30, {0, 5, 7, 2, 0, 0, 0, 0}, 20, 8, 13, 31, "276.bmp", "220.bmp"},
    {1, 4400, {0, 2, 4, 5, 0, 5, 4, 0}, 25, 10, 14, 0, "260.bmp", "211.bmp"},
    {10, 370, {}, 0, 0, 0, 0, nullptr, nullptr},
    {10, 110, {}, 0, 0, 0, 0, nullptr, nullptr},
    {10, 10, {}, 0, 0, 0, 0, nullptr, nullptr},
    {8, 6, {0, 3, 7, 3, 2, 0, 0, 0}, 10, 5, 8, 56, "274.bmp", "222.bmp"},
    {4, 4300, {0, 0, 6, 3, 3, 0, 0, 1}, 4, 2, 3, 66, "266.bmp", "218.bmp"},
    {3, 4300, {0, 1, 5, 5, 1, 1, 0, 1}, 5, 3, 5, 51, "264.bmp", "212.bmp"},
};

int starForControl(int ctl) {
    static const int map[21] = { 20, 3, 2, 14, 12, 4, 11, 6, 10, 13, 19, 5, 9, 8, 18, 17, 7, 16, 1, 15, 21 };
    return ctl >= 0x1a0 && ctl <= 0x1b4 ? map[ctl - 0x1a0] : 0;
}

bool depositRange(int kind, int& lo, int& hi) {
    switch (kind) {
    case 1: case 2: case 8: case 9: lo = 25; hi = 45; return true;
    case 3: case 4: case 5: lo = 10; hi = 15; return true;
    case 6: lo = 10; hi = 25; return true;
    case 7: lo = 25; hi = 55; return true;
    default: lo = hi = 0; return false;
    }
}
int maxDigDepth(int kind) { return kind < 2 ? 4 : kind < 5 ? 3 : kind < 8 ? 2 : 1; }

// ---- fresh objects -------------------------------------------------------------------------------------------------
static ColonyTech newColonyTech(int32_t id) {                         // Site_ctor_2 1030:2112
    ColonyTech t; t.hdr.v4 = id; t.hdr.v8 = 0;
    for (int i = 0; i < 131; ++i) { t.tech[i] = -1; t.turns[i] = 25; }
    for (int i : { 0, 2, 3, 8, 26, 32, 45, 58, 92, 106, 112, 114, 115, 119, 121 }) { t.tech[i] = 0; t.turns[i] = 0; }
    return t;
}

void newWorld(World& w) {
    w = World();
    w.version = 4;
    w.turnCounter = 0; w.mapHdrA = 0; w.mapHdrB = 0;
    w.sites.push_back(newColonyTech(w.allocId(8)));                   // 0x08000001 (player)
    w.sites.push_back(newColonyTech(w.allocId(8)));                   // 0x08000002 (rebels)
    // SCSelect(0xff000000) + turn: MapHeader (FUN_1028_ebee) and its children, the 21 stars
    w.mapHeader.hdr.v4 = (int32_t)0xff000001; w.mapHeader.hdr.v8 = 0;
    for (int i = 1; i <= 21; ++i) {
        w.mapHeader.ids.push_back((int16_t)i);
        StarSystem s; s.hdr.v4 = w.allocId(1); s.hdr.v8 = (int32_t)0xff000001;
        s.name = kStars[i].name; s.pos.a = (int16_t)kStars[i].a; s.pos.b = (int16_t)kStars[i].b; s.pos.c = (int16_t)kStars[i].c;
        for (int k = 0; k < kStars[i].count; ++k) s.planetIds.push_back((int16_t)kStars[i].tpl[k]);
        w.starSystems.push_back(s);
        w.mapHeader.list0c.push_back(s.hdr.v4);
    }
    GameState& g = w.game;
    g = GameState(); g.generated = true;
    // sub 0x35 ctor FUN_1010_6700
    for (int t : { 20, 27, 30, 34, 37, 42, 47, 49, 53, 55, 56, 58, 60, 76, 77, 78, 79, 82, 84, 87, 90, 91, 93, 101, 104, 108, 122, 123, 124, 125, 126, 127 })
        g.buildable[t] = 1;
    for (int p : { 1, 2, 3, 4, 5, 7, 13 }) g.products[p] = 1;
    g.s148 = 0x33;
    g.countdown = 10;
    w.newspaper = NewspaperState(); w.newspaper.loaded = true;   // button flags: the DS defaults
    w.sec0b[0] = w.sec0b[1] = 0;
}

static StarSystem* findStar(World& w, int32_t id) { for (auto& s : w.starSystems) if (s.hdr.v4 == id) return &s; return nullptr; }
static Planet* findPlanet(World& w, int32_t id) { for (auto& p : w.planets) if (p.hdr.v4 == id) return &p; return nullptr; }

// FUN_1028_e372: every other object of the tag is deleted and dropped from its parent's child list
template <class T> static void pruneOthers(std::vector<T>& v, int32_t keep, std::vector<int32_t>* parentList) {
    for (auto& o : v) if (o.hdr.v4 != keep && parentList) for (auto& c : *parentList) if (c == o.hdr.v4) c = 0;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const T& o) { return o.hdr.v4 != keep; }), v.end());
}

void selectStar(SimContext& ctx, int starIndex) {
    World& w = ctx.w;
    int32_t starId = 0x01000000 | starIndex;
    w.game.starId = starId;                                             // sub2F+0x1a (vslot2, at queue time)
    pruneOthers(w.starSystems, starId, &w.mapHeader.list0c);
    StarSystem* star = findStar(w, starId); if (!star) return;
    // SCGenKids(star): WList1Item_vslot5 1030:5ff6
    for (int k = 0; k < kStars[starIndex].count; ++k) {
        int tpl = kStars[starIndex].tpl[k];
        const PlanetTpl& T = kPlanetTpls[tpl];
        Planet p; p.hdr.v4 = w.allocId(2); p.hdr.v8 = starId;
        p.kind = (int16_t)tpl; p.pos = { 1, 1, 1 }; p.sC = (int16_t)T.kind; p.lE = T.l18;
        std::memcpy(p.blk12, T.s8, sizeof p.blk12);
        // FUN_1030_4628: count = rand(lo, hi); picks rand(site0, site0+nAvail-1) not already in list[0..i] (incl. the 0 at i)
        int count = ctx.rand(T.lo, T.hi);
        std::vector<int16_t> list(15, 0);
        for (int i = 0; i < count && i < 15; ++i) {
            int v;
            for (;;) {
                v = ctx.rand(T.site0, T.site0 + T.nAvail - 1);
                bool dup = false; for (int j = 0; j <= i; ++j) if (list[j] == v) dup = true;
                if (!dup) break;
            }
            list[i] = (int16_t)v;
        }
        for (int i = 0; i < count; ++i) p.siteIds.push_back(list[i]);
        char nm[96]; std::snprintf(nm, sizeof nm, "%s %d", star->name.c_str(), k + 1); p.name = nm;
        p.v14 = 0; p.v16 = 0; p.v18 = 10000; p.v1a = 0;
        w.planets.push_back(p);
        star = findStar(w, starId);
        star->list0c.push_back(p.hdr.v4);
    }
    w.turnCounter = 0;
}

int currentPlanetTemplate(const World& w) {
    for (auto& p : w.planets) if (p.hdr.v4 == w.game.planetId) return p.kind;
    return w.planets.size() == 1 ? w.planets.front().kind : 0;
}

void selectPlanet(SimContext& ctx, int slot, const std::function<bool(int, int&, int&)>& siteSize) {
    World& w = ctx.w;
    int32_t planetId = 0x02000000 | slot;
    w.game.planetId = planetId;                                         // sub2F+0x16
    if (StarSystem* s = findStar(w, w.game.starId)) pruneOthers(w.planets, planetId, &s->list0c);
    else pruneOthers(w.planets, planetId, nullptr);
    Planet* p = findPlanet(w, planetId); if (!p) return;
    int lo = 0, hi = 0; bool known = depositRange(p->sC, lo, hi);
    int geo = w.game.satDeployed[1];                                    // 0x84 Geological Probe deployed
    int pct = 60;
    if (w.game.difficulty <= 2) { if (geo > 0) pct = 90; }
    else pct = geo == 1 ? 68 : geo == 2 ? 75 : geo == 3 ? 83 : geo >= 4 ? 90 : 60;
    std::vector<int16_t> sites = p->siteIds;
    for (int16_t idx : sites) {                                         // Planet vslot5 1030:3058
        LandingSite s; s.hdr.v4 = w.allocId(3); s.hdr.v8 = planetId;
        s.siteIndex = idx;
        p = findPlanet(w, planetId);
        s.s2 = ++p->v14;                                                // +2 = ++planet+0x14
        char nm[32]; std::snprintf(nm, sizeof nm, "Site %d", s.s2); s.name = nm;
        int sw = 0, sh = 0; siteSize(idx, sw, sh);
        s.pos = { (int16_t)sw, (int16_t)sh, 1 };
        // Site_GetData deposits
        int n = known ? ctx.rand(lo, hi) : 15;
        int hidden = n * 10 / 100, knownN = pct * n / 100;
        std::vector<Triple> all;
        for (int i = 0; i < knownN + hidden; ++i) {
            Triple t;
            for (;;) {
                t.a = (int16_t)ctx.rand(0, std::max(0, sw - 1)); t.b = (int16_t)ctx.rand(0, std::max(0, sh - 1)); t.c = 0;
                bool dup = false; for (auto& o : all) if (o.a == t.a && o.b == t.b) dup = true;
                if (!dup) break;
            }
            all.push_back(t);
        }
        s.entries.assign(all.begin(), all.begin() + knownN);
        s.hidden.assign(all.begin() + knownN, all.end());
        w.landingSites.push_back(s);
        p = findPlanet(w, planetId);
        p->list0c.push_back(s.hdr.v4);
    }
    w.turnCounter = 0;
}

// ---- the landing ---------------------------------------------------------------------------------------------------
static LandingSite* findSite(World& w, int32_t id) { for (auto& s : w.landingSites) if (s.hdr.v4 == id) return &s; return nullptr; }

int canPlaceSeed(SimContext& ctx, int32_t siteId, int a, int b, int (*natural)(int, int, int)) {
    LandingSite* s = findSite(ctx.w, siteId); if (!s) return ACT_NOT_HERE;
    if (!(a > 2 && b > 2 && a < s->pos.a - 1 && b < s->pos.b - 1)) return ACT_BORDER;
    for (int da = -1; da <= 1; ++da) for (int db = -1; db <= 1; ++db) {
        int t = terrainAt(ctx, a + da, b + db, 0, natural);
        if (t == 0 || t == 4) return ACT_BAD_TERRAIN;
    }
    return ACT_OK;
}

Colony newColony(World& w, int32_t siteId, int32_t owner, int difficulty) {   // Colony_ctor_2 1038:3222
    Colony c; c.hdr.v4 = w.allocId(4); c.hdr.v8 = siteId;
    c.v18 = 600; c.v1a = 600; c.v24 = 50; c.colonyId = owner; c.v208 = 1;
    std::memset(&c.sub, 0, sizeof c.sub);
    int16_t* div = reinterpret_cast<int16_t*>(c.sub.b); int16_t* chance = reinterpret_cast<int16_t*>(c.sub.c);
    if (difficulty < 2) { int16_t d[6] = { 0, 1, 1, 1, 1, 4 }, ch[6] = { 0, 50, 10, 10, 10, 75 }; std::memcpy(div, d, 12); std::memcpy(chance, ch, 12); }
    else { int16_t d[6] = { 0, 1, 2, 2, 1, 6 }, ch[6] = { 0, 100, 100, 100, 100, 100 }; std::memcpy(div, d, 12); std::memcpy(chance, ch, 12); }
    c.sub.s1a8 = 5; c.sub.l1aa = 0; c.sub.l170 = 0; c.sub.s1ae = 16;
    char nm[16]; std::snprintf(nm, sizeof nm, "%5lu", (unsigned long)(c.hdr.v4 & 0xffffff)); c.name = nm;
    return c;
}

// FUN_1010_a0a0: trip losses on the cargo list; landers and colonists: half goes to the rebels' share list
static void tripLosses(GameState& g) {
    int c = g.difficulty <= 2 ? 4 : 2;
    for (auto& r : g.cargo) {
        if (r.code == 0x3e || r.code == 0x41 || r.code == 0x80) {
            int half = r.count / 2; r.count -= half;
            g.rebelShare.push_back({ r.code, (int16_t)(half ? half : 1) });
        } else if (r.code == 0x12) { if (r.count > 2) r.count -= r.count / c; }
        else if (r.code == 0x83) { if (r.count > 1) r.count -= r.count / c; }
        else r.count -= r.count / c;
    }
}

bool placeSeed(SimContext& ctx, int32_t siteId, int a, int b, int (*natural)(int, int, int)) {
    World& w = ctx.w;
    if (canPlaceSeed(ctx, siteId, a, b, natural) != ACT_OK) return false;
    w.game.siteId = siteId;
    // FUN_1030_8d08 (from the site's creation, FUN_1028_ed2c -> FUN_1030_6222(.., 1, ..)): every known deposit of the site gets a cell and a
    // Beacon tile (type 0x10), the entry's +4 short cleared (the RoboMiner job later marks the deposit taken). Done here for the chosen site.
    if (LandingSite* ls = findSite(w, siteId)) {
        std::vector<Triple> ents = ls->entries;
        for (auto& e : ents) internalPutBldg(ctx, siteId, 0, 16, e.a, e.b, 0, false, natural);
        ctx.ix.build(w);
        if (LandingSite* ls2 = findSite(w, siteId)) for (auto& e : ls2->entries) e.c = 0;
    }
    // FUN_1028_9624: colony 0x04000001 owned by ColonyTech 0x08000001
    w.colonies.push_back(newColony(w, siteId, 0x08000001, w.game.difficulty));
    int32_t colId = w.colonies.back().hdr.v4;
    w.game.playerColonyId = colId;
    w.game.colonyPos.push_back({ (int16_t)a, (int16_t)b, 0 }); w.game.posCap = 5;
    ctx.ix.build(w);
    int32_t tileId = internalPutBldg(ctx, siteId, colId, 10, a, b, 0, false, natural);
    if (Tile* t = ctx.ix.tile(tileId)) { t->buildProgress = 0; }
    if (MapCell* m = ctx.ix.cell(ctx.ix.tile(tileId)->hdr.v8)) { Colony* c = ctx.ix.colony(colId); if (c) c->v10 = m->hdr.v4; }
    // Tile_Seed_vslot6(arg 0, 1028:2e84): news kind 8 (value 0, count 1 -> movie cmd 0x82: windows 0x37 170.flc + 0x38 180.flc), newspaper 3 and 4,
    // SCSelect(site) (prunes the other sites), FUN_1010_9766
    ctx.post37(8, 0, 0, 1, 0);
    ctx.post2B(3, colId); ctx.post2B(4, colId);
    w.landingSites.erase(std::remove_if(w.landingSites.begin(), w.landingSites.end(), [&](const LandingSite& s) { return s.hdr.v4 != siteId; }), w.landingSites.end());
    for (auto& p : w.planets) for (auto& c : p.list0c) if (c && c != siteId) c = 0;
    w.game.countdownOn = 1;
    tripLosses(w.game);
    w.game.aboard = (int16_t)(w.game.cargoCount(0x80) * 50);
    // FUN_1028_9600 -> FUN_1020_b872: the rebels' Seed at a random spot (SCInternalPutBldg2, owner 0x08000002)
    LandingSite* s = findSite(w, siteId);
    int W = s ? s->pos.a : 300, H = s ? s->pos.b : 150;
    for (int tries = 0; tries < 2000; ++tries) {
        int y = ctx.rand(10, H - 10), x = ctx.rand(10, W - 10);                 // FUN_1020_b872: the row is drawn first
        // FUN_1020_b482: farther than 100 (|da| + |db|, FUN_1030_bcde) from every colony's seed cell on this site, else try again
        bool near = false;
        for (auto& c : w.colonies) if (MapCell* sc = ctx.ix.cell(c.v10)) if (sc->hdr.v8 == siteId && std::abs(x - sc->pos.a) + std::abs(y - sc->pos.b) <= 100) near = true;
        if (near) continue;
        if (canPlaceSeed(ctx, siteId, x, y, natural) != ACT_OK) continue;
        w.colonies.push_back(newColony(w, siteId, 0x08000002, w.game.difficulty));
        int32_t rebelId = w.colonies.back().hdr.v4;
        ctx.ix.build(w);
        int32_t rt = internalPutBldg(ctx, siteId, rebelId, 10, x, y, 0, false, natural);
        if (Tile* t = ctx.ix.tile(rt)) { t->buildProgress = 0; if (MapCell* m = ctx.ix.cell(t->hdr.v8)) if (Colony* c = ctx.ix.colony(rebelId)) c->v10 = m->hdr.v4; }
        w.game.colonyPos.push_back({ (int16_t)x, (int16_t)y, 0 });
        break;
    }
    ctx.ix.build(w);
    return true;
}

static void cellAdd(MapCell& m, int res, int32_t v) {
    for (auto& e : m.m22.e) if (e.first == res) { e.second += v; return; }
    m.m22.insert((int16_t)res, v);
}

void seedCompleted(SimContext& ctx, Tile& seed) {
    World& w = ctx.w;
    w.newspaper.aiButtons[4] = 1;                                       // Tile_Seed_stepConstruct: FUN_1010_089e(1, 5) (Evacuation)
    MapCell* m = ctx.ix.cell(seed.hdr.v8); if (!m) return;
    int32_t site = m->hdr.v8, colId = m->tileRef2a;
    int a = m->pos.a, b = m->pos.b;
    struct P { int type, a, b, c; };
    std::vector<P> puts = { { 13, a - 1, b - 1, 0 }, { 12, a + 1, b + 1, 0 }, { 14, a - 1, b + 1, 0 }, { 11, a + 1, b - 1, 0 },
                            { 122, a, b - 1, 0 }, { 122, a + 1, b, 0 }, { 122, a, b + 1, 0 }, { 122, a - 1, b, 0 } };
    Colony* col = ctx.ix.colony(colId);
    bool rebel = col && col->colonyId == 0x08000002;
    if (rebel) {                                                        // FUN_1020_a89e
        puts.push_back({ 122, a + 2, b, 0 }); puts.push_back({ 71, a, b - 2, 0 }); puts.push_back({ 106, a, b - 2, 1 }); puts.push_back({ 127, a + 1, b - 2, 1 });
        static const int corner[4][2] = { { -2, -2 }, { 2, -2 }, { 2, 2 }, { -2, 2 } }; int k = 0;
        for (auto& r : w.game.rebelShare) if (r.code == 0x3e || r.code == 0x41) for (int i = 0; i < r.count && k < 4; ++i, ++k)
            puts.push_back({ r.code, a + corner[k][0], b + corner[k][1], 0 });
        w.game.rebelShare.clear();
    }
    int32_t seedId = seed.hdr.v4;
    for (auto& p : puts) {
        internalPutBldg(ctx, site, colId, p.type, p.a, p.b, p.c, false, ctx.naturalTerrain);
        // FUN_1020_a89e calls FUN_1020_ad90 after both the rebel UGCore and UGXPipe.
        // It reveals the same 3x3 of natural rock as a player's digger (FUN_1028_ccd0).
        if (rebel && p.c > 0) revealAround(ctx, site, colId, p.a, p.b, p.c, ctx.naturalTerrain);
    }
    ctx.ix.build(w);
    // Colony+0x10 = the SeedCommand cell; units and resources there (FUN_1028_3246)
    MapCell* cmd = nullptr; for (auto& c : w.mapCells) if (c.pos.a == a + 1 && c.pos.b == b - 1 && c.pos.c == 0) cmd = &c;
    col = ctx.ix.colony(colId);
    if (cmd && col) {
        col->v10 = cmd->hdr.v4;
        int32_t cmdId = cmd->hdr.v4;
        for (int type : { 1, 2, 3, 5 }) { ListSixItem u; u.hdr.v4 = w.allocId(6); u.hdr.v8 = cmdId; u.typeId = (int16_t)type; w.listSix.push_back(u); ctx.ix.cell(cmdId)->list1e.push_back(u.hdr.v4); col->blkB[type]++; }
        if (!w.game.trucking) for (int i = 0; i < 4; ++i) { ListSixItem u; u.hdr.v4 = w.allocId(6); u.hdr.v8 = cmdId; u.typeId = 4; w.listSix.push_back(u); MapCell* cc = ctx.ix.cell(cmdId); cc->list1e.push_back(u.hdr.v4); cc->v34++; col->blkB[4]++; }
        MapCell* cc = ctx.ix.cell(cmdId);
        for (int r = 17; r <= 20; ++r) cellAdd(*cc, r, 200);
        cellAdd(*cc, 21, 20); cellAdd(*cc, 22, 20);
        for (int r = 23; r <= 25; ++r) cellAdd(*cc, r, 200);
        for (int r = 26; r <= 28; ++r) cellAdd(*cc, r, 20);
    }
    (void)seedId;
    ctx.ix.build(w);
    if (!rebel) ctx.events.push_back("The Seed Factory has deployed the colony base.");
}

void seedCommandCompleted(SimContext& ctx, Tile& cmd) {
    GameState& g = ctx.w.game;
    MapCell* m = ctx.ix.cell(cmd.hdr.v8); Colony* col = m ? ctx.ix.colony(m->tileRef2a) : nullptr;
    if (!col || col->colonyId != 0x08000001) return;
    if (!g.landersMoved) {                                              // FUN_1010_9794
        g.landersMoved = 1;
        for (auto it = g.cargo.begin(); it != g.cargo.end();) {
            if (it->code == 0x3e || it->code == 0x41) { g.placeable.push_back(*it); it = g.cargo.erase(it); } else ++it;
        }
    }
    int fuel = 3 * g.cargoCount(0x82);
    if (g.difficulty < 3 && fuel < 50) fuel = 50;
    if (cmd.extra.size() < 3) cmd.extra.resize(3, 0);
    cmd.extra[2] = (int16_t)fuel;
}

int placeLander(SimContext& ctx, Colony& col, int typeId, int a, int b, int level, int (*natural)(int, int, int)) {
    GameState& g = ctx.w.game;
    if (g.placeableCount(typeId) <= 0) return ACT_NO_ROBOT;
    if (level != 0) return ACT_BAD_TERRAIN;
    // within 5 cells of the Seed (the colony's first position)
    if (!g.colonyPos.empty() && (std::abs(g.colonyPos[0].a - a) > 5 || std::abs(g.colonyPos[0].b - b) > 5)) return 1717;
    int t = terrainAt(ctx, a, b, 0, natural);
    if (t == 0 || t == 4) return ACT_BAD_TERRAIN;
    internalPutBldg(ctx, ctx.w.game.siteId, col.hdr.v4, typeId, a, b, 0, false, natural);
    for (auto it = g.placeable.begin(); it != g.placeable.end(); ++it) if (it->code == typeId) { if (--it->count <= 0) g.placeable.erase(it); break; }   // FUN_1010_988c
    if (g.placeable.empty()) g.landersUsedUp = 1;
    if (typeId == 62) ctx.post37(9, 0, 0, 1, 0);                        // Tile_ColonistLander_vslot6 (1020:ce32, not for the rebels): news kind 9 -> movie cmd 0x7f (window 0x39 140.flc)
    rebelMirror(ctx, typeId);                                         // ship-supplied Solar Receivers / Tokamaks also use SCPutBldg in the original
    return ACT_OK;
}

void landerCompleted(SimContext& ctx, Tile& t) {
    GameState& g = ctx.w.game;
    MapCell* m = ctx.ix.cell(t.hdr.v8); Colony* col = m ? ctx.ix.colony(m->tileRef2a) : nullptr; if (!col) return;
    bool player = col->colonyId == 0x08000001;
    if (t.typeId == 62) {                                               // FUN_1020_cefc / cf6c
        int n = player ? std::min<int>(50, g.aboard) : 50;
        if (player) g.aboard = (int16_t)(g.aboard - n);
        int32_t* ages = reinterpret_cast<int32_t*>(col->sub.a);
        ages[19] += n - 4 * (n / 5); ages[29] += n / 5; ages[39] += n / 5; ages[49] += n / 5; ages[59] += n / 5;
        col->v1fe = 1;
        if (player) ctx.post2B(5, col->hdr.v4);
    } else if (t.typeId == 65 && player) {                              // FUN_1020_cac2
        int d = g.difficulty;
        for (auto it = g.cargo.begin(); it != g.cargo.end();) {
            if (it->code == 18 || it->code == 19) {
                if (d == 3) it->count -= it->count / 2; else if (d == 4) it->count -= it->count * 3 / 4;
                g.placeable.push_back(*it); it = g.cargo.erase(it);
            } else if (it->code == 0x81) {
                int loss = d <= 2 ? it->count / 4 : d == 3 ? it->count / 2 : it->count * 3 / 4;
                cellAdd(*m, R_Food, it->count - loss); it = g.cargo.erase(it);
            } else ++it;
        }
    }
}

} // namespace opsim
