// opsim/aimanager.cpp - SCAiInput (1030:e0d4, priority 10999): the player's research-unlocked "AI Manager" builders
// (subsystem 0x40, catalog/ai_map.md). Each enabled record builds the next type set of its track (DS:0x58be) in its
// colony as soon as the previous placement is finished, placing tubes and bulldozer jobs on the way.
#include "sim.h"
#include "actions.h"
#include "typesets.h"
#include <cstdlib>
#include <memory>

namespace opsim {
namespace {

// DS:0x58be: per track {A list (ColonyTech+0x154 set), B list}
struct Track { std::vector<int> a, b; };
const Track kTracks[15] = {
    {},
    { {39}, {39, 21, 10} },                 // 1 Agricultural Center
    { {21}, {21, 10, 39, 58} },             // 2 Communications Complex
    { {41}, {41, 21, 10, 39} },             // 3 Power Center
    { {5}, {5, 11, 21, 10} },               // 4 Surface Industrial Park
    { {6, 6, 28, 23}, {6, 11, 21, 10} },    // 5 Underground Industrial Park
    { {17}, {17, 21, 21, 39} },             // 6 Surface Research Park
    { {18, 28, 18, 18}, {18, 38, 38, 54} }, // 7 Underground Research Park
    { {10}, {10, 21, 24, 21} },             // 8 Recycling Center
    { {1}, {1, 21, 39, 24} },               // 9 Smelting Complex
    { {3, 4, 3, 3}, {3, 21, 24, 11} },      // 10 Storage Complex
    { {29}, {29, 21, 39, 24} },             // 11 Terraforming Complex
    { {55, 54, 38, 23}, {55, 26, 18, 26} }, // 12 Resort Area
    { {14, 14, 14, 55}, {14, 26, 26, 26} }, // 13 Bedroom Community
    { {23, 6}, {23, 26, 14, 18} },          // 14 Shopping Mall
};

MapCell* cellAt(SimContext& ctx, int a, int b, int level) {
    for (auto& m : ctx.w.mapCells) if (m.pos.a == a && m.pos.b == b && m.pos.c == level) return &m;
    return nullptr;
}
bool inBounds(SimContext& ctx, Colony& col, int a, int b) {           // FUN_1030_addc
    for (auto& s : ctx.w.landingSites) if (s.hdr.v4 == col.hdr.v8) return a > 1 && b > 1 && a < s.pos.a - 1 && b < s.pos.b - 1;
    return a > 1 && b > 1;
}
int tileType(SimContext& ctx, MapCell* m) { Tile* t = m ? ctx.ix.tile(m->v16) : nullptr; return t ? t->bldType : 0; }
bool isDozedTile(SimContext& ctx, int a, int b, int l) { int t = tileType(ctx, cellAt(ctx, a, b, l)); return t == 5 || t == 9; }        // FUN_1030_acbe
bool isTubeConnected(SimContext& ctx, int a, int b, int l) { MapCell* m = cellAt(ctx, a, b, l); return m && typeSetContains(tileType(ctx, m), TS_TubeConnected); }   // ad22
bool isRawBuildable(SimContext& ctx, int a, int b, int l) {          // FUN_1030_ad86: no cell, natural 1/2/3 or 7/8
    if (cellAt(ctx, a, b, l)) return false;
    int n = ctx.naturalTerrain ? ctx.naturalTerrain(a, b, l) : (l > 0 ? 7 : 1);
    return n == 1 || n == 2 || n == 3 || n == 7 || n == 8;
}
bool dozersFree(Colony& c) { return c.blkB[1] > c.blkC[1]; }         // FUN_1038_53ba(colony, 1)
const int N4[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
std::vector<std::pair<int, int>> pipeEnds(int type) {                 // XPipe: all four; LPipe: +-b; RPipe: +-a
    if (type == 0x7a || type == 0x7f) return { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
    if (type == 0x7b || type == 0x7e) return { { 0, -1 }, { 0, 1 } };
    return { { -1, 0 }, { 1, 0 } };
}
std::vector<MapCell*> colonyCells(SimContext& ctx, Colony& c, int set) {   // FUN_1038_4e78 (Colony+0xc order)
    std::vector<MapCell*> v;
    for (auto& r : c.refs0c) if (MapCell* m = ctx.ix.cell(r.first)) { int t = tileType(ctx, m); if (set < 0 || typeSetContains(t, set)) v.push_back(m); }
    return v;
}
// pipe-end search (FUN_1030_aa18 / a57e): the first neighbour at an open pipe end that passes `test`
template <class F> bool atPipeEnd(SimContext& ctx, Colony& col, int level, Triple& p, F test) {
    for (MapCell* m : colonyCells(ctx, col, level == 0 ? TS_Pipes : TS_UGPipes)) {
        if (!inBounds(ctx, col, m->pos.a, m->pos.b)) continue;
        for (auto& d : pipeEnds(tileType(ctx, m))) { int a = m->pos.a + d.first, b = m->pos.b + d.second;
            if (test(a, b, m->pos.c)) { p = { (int16_t)a, (int16_t)b, m->pos.c }; return true; } }
    }
    return false;
}

void put(SimContext& ctx, Colony& col, int type, const Triple& p) {   // SCInternalPutBldg(site, colony, pos, type, 0, 0)
    int32_t tileId = internalPutBldg(ctx, col.hdr.v8, col.hdr.v4, type, p.a, p.b, p.c, false, ctx.naturalTerrain);
    Tile* t = ctx.ix.tile(tileId);
    ctx.aiBuilder(col.hdr.v4).lastCell = t ? t->hdr.v8 : 0;
    if (p.c > 0) revealAround(ctx, col.hdr.v8, col.hdr.v4, p.a, p.b, p.c, ctx.naturalTerrain);   // FUN_1030_a044
}

// FUN_1030_a278: returns true with *p = where to build; otherwise may have placed a tube or a bulldozer job
bool findSite(SimContext& ctx, Colony& col, Triple& p) {
    int level = p.c;
    if (atPipeEnd(ctx, col, level, p, [&](int a, int b, int l) { return isDozedTile(ctx, a, b, l); })) return true;   // a39a
    int t = 0;
    bool found = false;
    for (MapCell* m : colonyCells(ctx, col, -1)) {                     // a3ae: a dozed cell of the colony next to a tube
        int tt = tileType(ctx, m); if (tt != 5 && tt != 9) continue;
        if (m->pos.c != level || !inBounds(ctx, col, m->pos.a, m->pos.b)) continue;
        for (auto& d : N4) if (isTubeConnected(ctx, m->pos.a + d[0], m->pos.b + d[1], m->pos.c)) { p = m->pos; found = true; break; }
        if (found) break;
    }
    if (found) t = level < 1 ? 0x7a : 0x7f;
    else {
        bool raw = dozersFree(col) && atPipeEnd(ctx, col, level, p, [&](int a, int b, int l) { return isRawBuildable(ctx, a, b, l); });   // a57e
        if (!raw && dozersFree(col)) {                                  // a844
            for (MapCell* m : colonyCells(ctx, col, TS_TubeConnected)) {
                if (m->pos.c != level || !inBounds(ctx, col, m->pos.a, m->pos.b)) continue;
                for (auto& d : N4) { int a = m->pos.a + d[0], b = m->pos.b + d[1]; if (isRawBuildable(ctx, a, b, m->pos.c)) { p = { (int16_t)a, (int16_t)b, m->pos.c }; raw = true; break; } }
                if (raw) break;
            }
        }
        if (!raw) return false;
        t = level < 1 ? 0x73 : 0x77;
    }
    put(ctx, col, t, p);
    return false;                                                      // the step is retried when ready again
}

int firstAvailable(SimContext& ctx, int set) {                        // FUN_1008_c646
    for (int t = 0; t < 138; ++t) if (typeSetContains(t, set) && ctx.w.game.buildable[t]) return t;
    return 0;
}
bool ready(SimContext& ctx, Colony& col) {                            // FUN_1030_9ef2
    auto& b = ctx.aiBuilder(col.hdr.v4);
    if (b.lastCell) {
        MapCell* m = ctx.ix.cell(b.lastCell); Tile* t = m ? ctx.ix.tile(m->v16) : nullptr;
        if (t && t->bldType != 5 && t->bldType != 9 && t->state < 5) return false;
        b.lastCell = 0; b.lastType = 0;
    }
    return true;
}
bool build(SimContext& ctx, Colony& col, int set) {                   // FUN_1030_9f40 / 9f7a
    int type = firstAvailable(ctx, set);
    ctx.aiBuilder(col.hdr.v4).lastType = type;
    Triple p; p.c = typeSetContains(type, TS_AllUnderground) ? 1 : 0;
    if (!findSite(ctx, col, p)) return false;
    put(ctx, col, type, p);
    return true;
}

struct SCAiInput : SimTask {
    SCAiInput() : SimTask(10999, "SCAiInput") {}
    void run(SimContext& ctx) override {
        ColonyTech* tech = nullptr; for (auto& t : ctx.w.sites) if (t.hdr.v4 == 0x8000001) tech = &t;
        if (!tech || !tech->blk116[(0x152 - 0x116) / 2]) return;       // FUN_1008_b820
        bool shortLists = tech->blk116[(0x154 - 0x116) / 2] != 0;
        if (ctx.w.turnCounter % 100 == 0 && !ctx.w.game.aiBuilders.empty()) aiManagerAdd(ctx.w);   // FUN_1028_767e (SCEvent)
        for (auto& rec : ctx.w.game.aiBuilders) {
            if (!rec.on || rec.track < 1 || rec.track > 14) continue;
            Colony* col = ctx.ix.colony(rec.colonyId); if (!col) continue;
            if (!ready(ctx, *col)) continue;
            const std::vector<int>& list = shortLists ? kTracks[rec.track].a : kTracks[rec.track].b;
            if (list.empty()) continue;
            if (rec.step < 0 || rec.step >= (int)list.size()) rec.step = 0;
            if (build(ctx, *col, list[rec.step])) { if (++rec.step >= (int)list.size()) rec.step = 0; }
            ctx.ix.build(ctx.w);
        }
    }
};
} // namespace

std::unique_ptr<SimTask> makeAiInputTask() { return std::make_unique<SCAiInput>(); }

// FUN_1008_b69c: the first five managers ("AI Name #1..#5", off) when research effect 0x1e fires; FUN_1008_b78a adds one
void aiManagersCreate(World& w) {
    if (!w.game.aiBuilders.empty()) return;
    for (int i = 1; i <= 5; ++i) { GameState::AiBuilder b; b.name = "AI Name #" + std::to_string(i); w.game.aiBuilders.push_back(b); }
    w.game.s40_22 = 5;
}
void aiManagerAdd(World& w) {
    GameState::AiBuilder b; b.name = "AI Name #" + std::to_string(++w.game.s40_22); w.game.aiBuilders.push_back(b);
}

} // namespace opsim
