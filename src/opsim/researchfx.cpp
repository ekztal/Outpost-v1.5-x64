// opsim/researchfx.cpp - what a finished research topic does (catalog/research_effects.md):
// FUN_1010_6cf8 topic -> effects (jump table 1010:7052; prerequisite checks FUN_1010_6ca2 against the player's
// ColonyTech 0x8000001) and FUN_1010_a69c effect handler (jump table 1010:aaf4): blk116[effect]++, building
// availability (sub 0x35 = GameState::buildable / products), tier chains FUN_1010_abd2, then news 0x3d + newspaper 6.
#include "sim.h"
#include <initializer_list>

namespace opsim {
namespace {

ColonyTech* playerTech(World& w) { for (auto& t : w.sites) if (t.hdr.v4 == 0x8000001) return &t; return nullptr; }
// FUN_1030_2242 == 0: points and turns both 0
bool researched(ColonyTech& t, int topic) { return topic >= 0 && topic < 131 && t.tech[topic] == 0 && t.turns[topic] == 0; }
bool allOf(ColonyTech& t, std::initializer_list<int> l) { for (int x : l) if (!researched(t, x)) return false; return true; }

// FUN_1010_abd2: the first available member is replaced by the next one (no-op if none or already the last)
void chain(GameState& g, std::initializer_list<int> l) {
    std::vector<int> v(l);
    for (size_t i = 0; i < v.size(); ++i) if (g.buildable[v[i]]) { if (i + 1 < v.size()) { g.buildable[v[i]] = 0; g.buildable[v[i + 1]] = 1; } return; }
}
void enable(GameState& g, int t) { g.buildable[t] = 1; }
void product(GameState& g, int p) { if (p >= 0 && p < 21) g.products[p] = 1; }

void applyEffect(SimContext& ctx, int e) {
    World& w = ctx.w; GameState& g = w.game; ColonyTech* tech = playerTech(w); if (!tech) return;
    auto blk = [&](int k) -> int16_t& { return tech->blk116[k]; };
    if (e == 1) {                                                      // Basic Research: every remaining topic > 25 shrinks by 5
        for (int t = 0; t < 131; ++t) { int v = (tech->tech[t] >= 0 && tech->turns[t] <= tech->tech[t]) ? tech->tech[t] : tech->turns[t];
            if (v > 25 && tech->tech[t] >= 0) tech->tech[t] = (int16_t)std::max(v - 5, 25); }
    } else {
        if (e < 67) blk(e)++;
        g.availDirty = true;
        switch (e) {
        case 0x0a: case 0x0c: chain(g, { 27, 28, 29 }); break;
        case 0x10: enable(g, 45); if (blk(0x25)) chain(g, { 45, 46 }); break;
        case 0x12: for (int t : { 22, 23, 24, 64, 63 }) enable(g, t); break;
        case 0x13: chain(g, { 53, 54 }); break;
        case 0x19: g.s148 = 0x34; break;
        case 0x1a: enable(g, 15); break;
        case 0x1c: enable(g, 17); break;
        case 0x1d: case 0x24: chain(g, { 30, 31, 32 }); chain(g, { 91, 92 }); break;
        case 0x1e: aiManagersCreate(w); break;
        case 0x22: product(g, 8); break;
        case 0x23: product(g, 12); break;
        case 0x25:
            chain(g, { 20, 21 }); chain(g, { 27, 28, 29 }); chain(g, { 30, 31, 32 }); chain(g, { 34, 35, 36 }); chain(g, { 37, 38, 39 });
            chain(g, { 40, 41 }); chain(g, { 42, 43 }); chain(g, { 45, 46 }); chain(g, { 47, 48 }); chain(g, { 49, 50 }); chain(g, { 53, 54 });
            chain(g, { 56, 57 }); chain(g, { 58, 59 }); chain(g, { 60, 61 }); chain(g, { 72, 73, 74 }); chain(g, { 79, 80, 81 }); chain(g, { 82, 83 });
            chain(g, { 84, 85, 86 }); chain(g, { 87, 88, 89 }); chain(g, { 91, 92 }); chain(g, { 93, 94, 95 }); chain(g, { 98, 99 }); chain(g, { 102, 103 });
            chain(g, { 104, 105 }); chain(g, { 108, 109 }); g.s148 = 0x34; break;
        case 0x29: chain(g, { 37, 38, 39 }); break;
        case 0x2a: product(g, 15); break;
        case 0x2b: enable(g, 110); break;
        case 0x30: chain(g, { 84, 85, 86 }); break;
        case 0x33: chain(g, { 49, 50 }); chain(g, { 108, 109 }); break;
        case 0x36: product(g, 19); break;
        case 0x37: enable(g, 44); break;
        case 0x38: enable(g, 40); if (blk(0x25)) chain(g, { 40, 41 }); break;
        case 0x39: product(g, 16); break;
        case 0x3a: product(g, 17); break;
        case 0x3b: product(g, 18); break;
        case 0x3c: chain(g, { 20, 21 }); chain(g, { 98, 99 }); break;
        case 0x3d: enable(g, 102); if (blk(0x25)) chain(g, { 102, 103 }); break;
        case 0x3e: chain(g, { 93, 94, 95 }); break;
        case 0x3f: chain(g, { 34, 35, 36 }); break;
        case 0x40: chain(g, { 87, 88, 89 }); break;
        case 0x41: chain(g, { 79, 80, 81 }); break;
        default: break;                                                // counters only
        }
    }
    int k = e == 0x0d ? 0x0f : e == 0x2a ? 0x2b : e == 0x37 ? 0x22 : 0;   // FUN_1008_ab12: extra news (movie only)
    if (k) ctx.post37(k, 0, 0, 1, 0);
    ctx.post37(0x3d, 0, 0, 1, 0);                                      // "You've made a bold new discovery."
    ctx.post2B(6, 0);                                                  // "Scientists Make Bold New Discovery"
    ctx.events.push_back("research effect " + std::to_string(e));
}
} // namespace

void researchCompleted(SimContext& ctx, int topic) {
    ColonyTech* t = playerTech(ctx.w); if (!t) return;
    auto fire = [&](int e) { applyEffect(ctx, e); };
    auto terra = [&]() { if (allOf(*t, { 129, 23, 24, 25, 33, 12, 117 })) fire(0x10); if (allOf(*t, { 23, 24, 25 })) fire(0x11); };
    auto space = [&]() { if (allOf(*t, { 29, 90 })) fire(0x12); if (allOf(*t, { 42, 44, 60, 61, 75, 83, 84, 85 })) fire(0x1a); };
    auto massDrv = [&]() { if (allOf(*t, { 90, 44 })) fire(0x1c); };
    auto nano = [&]() { if (allOf(*t, { 27, 31, 91, 120 }) && (researched(*t, 126) || researched(*t, 127))) fire(0x37); };
    switch (topic) {
    case 1: fire(1); break;
    case 4: fire(2); break; case 5: fire(3); break; case 6: fire(4); break; case 7: fire(5); break;
    case 9: fire(6); fire(0x38); break;
    case 10: fire(0x2d); break;
    case 11: fire(7); break;
    case 12: terra(); fire(9); fire(0xb); break;
    case 14: fire(0xc); fire(0xb); break;
    case 16: case 17: case 19: fire(0xd); break;
    case 18: fire(0xe); break;
    case 23: case 24: case 25: terra(); break;
    case 27: nano(); break;
    case 29: case 42: case 60: case 61: case 75: case 83: case 84: case 85: case 90: space(); massDrv(); break;
    case 30: fire(0x13); break;
    case 31: fire(0x3f); nano(); break;
    case 33: terra(); fire(0x14); break;
    case 34: fire(0x15); break;
    case 37: fire(0x16); break;
    case 38: fire(0x17); fire(0x13); break;
    case 39: fire(0x18); break;
    case 41: fire(0x19); break;
    case 43: fire(0x1b); break;
    case 44: space(); fire(0x1d); massDrv(); break;
    case 46: fire(0x38); break;
    case 47: case 54: if (allOf(*t, { 47, 54 })) fire(0x1e); break;
    case 48: fire(0x1f); break;
    case 49: fire(0x35); break;
    case 51: fire(0x21); break;
    case 52: fire(0x22); break;
    case 53: fire(0x23); fire(0x34); break;
    case 56: fire(0x24); fire(0x3d); break;
    case 57: fire(0x25); break;
    case 62: fire(0x26); fire(0x28); fire(0x27); break;
    case 64: fire(0x2a); break;
    case 65: fire(0x39); break;
    case 66: fire(0x3a); break;
    case 68: fire(0x36); break;
    case 69: fire(0x3b); break;
    case 73: fire(0x29); break;
    case 80: fire(0x2b); break;
    case 86: fire(0x3c); fire(0x3e); break;
    case 91: fire(0x38); nano(); break;
    case 93: fire(0x2f); fire(0x40); break;
    case 94: case 96: fire(0x2f); break;
    case 95: fire(0x34); fire(0x41); break;
    case 97: fire(0x30); break;
    case 99: fire(0x31); break;
    case 100: fire(0x24); break;
    case 101: case 102: case 107: case 108: case 109: case 110: case 111: fire(0x34); break;
    case 104: fire(0x32); break;
    case 105: fire(0x33); break;
    case 117: fire(8); fire(9); terra(); break;
    case 118: fire(0xa); fire(0xb); break;
    case 120: nano(); break;
    case 126: fire(0x2c); nano(); break;
    case 127: fire(0x42); nano(); break;
    case 128: fire(0x2d); break;
    case 129: terra(); break;
    default: break;
    }
}

} // namespace opsim
