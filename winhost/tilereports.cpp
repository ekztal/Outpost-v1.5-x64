// winhost/tilereports.cpp - the report windows opened by clicking a building (report manager, subsystem 0x32;
// catalog/reports_map.md): Reports_OpenForTile 1010:71d6 picks the type, one report per tile (Reports_FindOpen),
// modeless and cascaded (C_1040_b772 slot 2), refreshed with command 0xeb after every turn, closed when the tile
// is bulldozed. Field texts follow Reports_FormatField 1010:b038.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cmath>
#include "gamemsg.h"
#include "dlgscale.h"
#include "theme.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "reports.h"
#include "listview.h"
#include "opsim/typesets.h"
#include "opsim/research.h"
#include "opsim/actions.h"
#include "opsim/newgame.h"
#include "opsim/terraforming.h"

using namespace opsim;

namespace {

ReportContext R;                 // world / index / tables / current colony
TileReportHost H;
struct Open { HWND h; int32_t key; int type; };
std::vector<Open> gOpen;
int gCascade = 0;

enum { RT_EXEC = 1, RT_LAB = 4, RT_MINE = 5, RT_FACT = 6, RT_LUX = 7, RT_STRUCT = 0xc, RT_WARE = 0x10, RT_STORE = 0x11,
       RT_POP = 0x12, RT_POLICE = 0x15, RT_TERRA = 0x16, RT_BUILD = 0x17, RT_ROBO = 0x18 };

std::string str(int id) { char b[1024]; int n = LoadStringA(GetModuleHandleA(nullptr), id, b, sizeof b); return n > 0 ? std::string(b, n) : std::string(); }
void setText(HWND d, int id, const std::string& s) { SetDlgItemTextA(d, id, s.c_str()); }
std::string num(long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); return b; }

MapCell* cellOf(int32_t key) { return R.ix->cell(key); }
Tile* tileOf(int32_t key) { MapCell* m = cellOf(key); return m ? R.ix->tile(m->v16) : nullptr; }
const Colony* colonyOfCell(MapCell* m) { return m ? R.ix->colony(m->tileRef2a) : nullptr; }
int32_t inv(const MapCell* m, int r) { if (!m) return 0; for (auto& e : m->m22.e) if (e.first == r) return e.second; return 0; }
int32_t demand(const MapCell* m, int r) { if (!m) return 0; for (auto& e : m->m26.e) if (e.first == r) return e.second; return 0; }
// the building record shown in the needs grid (FUN_1010_dd5e): BLDGBLD while building, BLDGOPS otherwise
int32_t recValue(const Tile& t, int idx) { return t.state == 4 ? R.tables->build[t.typeId].cost[idx] : R.tables->ops[t.typeId].ops[idx]; }
bool in(int t, int set) { return typeSetContains(t, set); }
std::vector<MapCell*> colonyCells(const Colony& c, int set) {
    std::vector<MapCell*> v; for (auto& r : c.refs0c) if (MapCell* m = R.ix->cell(r.first)) if (Tile* t = R.ix->tile(m->v16)) if (set < 0 || in(t->bldType, set)) v.push_back(m); return v;
}
int countOp(const Colony& c, int set) { int n = 0; for (MapCell* m : colonyCells(c, set)) if (R.ix->tile(m->v16)->state == 5) n++; return n; }

// ---- Reports_FormatField helpers ----
std::string buildingName(const Tile& t) { char b[96]; snprintf(b, sizeof b, "%s #%lu", typeDisplayName(t.bldType), (unsigned long)(t.hdr.v4 & 0xffffff)); return b; }   // Rpt_BuildingName
std::string functional(const Tile& t) {                                // 6004
    switch (t.state) { case 1: case 2: case 4: return "Building"; case 3: case 5: return "Operational"; case 6: return "Idle"; case 7: return "Destroyed"; case 8: return "Partial"; case 9: return "Mined Out"; }
    return "N/A";
}
std::string staff(const Tile& t) {                                     // 6003
    int need = R.tables->ops[t.typeId].ops[R_People];
    char b[64];
    switch (t.state) {
    case 3: case 4: case 5: return "Full";
    case 6: snprintf(b, sizeof b, "None / Need: %d", need); return b;
    case 8: snprintf(b, sizeof b, "Half / Need: %d", need); return b;
    }
    return "None";
}
std::string resourceStatus(const Tile& t) {                            // 6010
    switch (t.state) { case 3: case 5: return "Stocked"; case 6: return "Missing"; case 8: return "Partial"; }
    return "N/A";
}
std::string breakdown(const Tile& t) { if (t.state != 5) return "N/A"; char b[32]; snprintf(b, sizeof b, "%u / %u", (unsigned)(uint16_t)t.rt_a4, (unsigned)100); return b; }   // 6009 (opsRec +0xa2/+0xa0: meaning unclear)
std::string labTopic(const Tile& t) {                                  // 6026 Rpt_LabTopicName
    int topic = t.extra.empty() ? 0 : t.extra[0];
    if (topic <= 0 || topic == kTopicNone || topic == kTopicPause || topic >= kTechCount || !kResearchTopics[topic].name) return "None";
    return kResearchTopics[topic].name;
}
const MapCell* surfaceCell(const MapCell* m) {                         // FUN_1010_e8f6 for a Mine Shaft (set 0x13): FUN_1028_121e, the surface tile of the column, and its cell
    if (!m || m->pos.c == 0) return m;
    for (auto& c : R.world->mapCells) if (c.pos.a == m->pos.a && c.pos.b == m->pos.b && c.pos.c == 0) return &c;
    return m;
}
int32_t oreTotal(const MapCell* m) { int32_t s = 0; if (m) for (auto& e : m->m22.e) s += e.second; return s; }   // FUN_1030_70f4 / FUN_1020_ba94: every entry of the cell's inventory
int32_t smelterStore(const Tile& t) { int32_t s = 0; for (auto& e : t.out.e) s += e.second; return s; }              // FUN_1030_70f4 for a smelter: its output map (Tile+0x28), the refined goods waiting for trucks
std::string productionValue(const Tile& t, const MapCell* m) {         // 6077 Rpt_ProductionValue (FUN_1010_e682)
    int T = t.bldType; char b[32];
    if (in(T, TS_Smelters)) return num(smelterStore(t));                // "Ore in Storage:" of a smelter = what it has refined (the cell's raw ore is consumed as it arrives)
    if (in(T, TS_ActiveMines) || in(T, TS_UGMines)) return num(oreTotal(surfaceCell(m)));   // FUN_1010_e682 -> e8f6 -> 70f4: a shaft shows its mine's ore
    if (in(T, TS_UGResidences)) { const Colony* c = colonyOfCell(const_cast<MapCell*>(m)); return num(c ? c->sub.s1a8 : 0); }
    if (in(T, TS_Factories) || in(T, TS_UGFactories)) { snprintf(b, sizeof b, "%u/%u", (unsigned)(uint16_t)t.rt_aa, (unsigned)(uint16_t)t.rt_ac); return b; }
    if (in(T, TS_FoodProducers)) return num(inv(m, R_Food));
    if (in(T, TS_PowerSourcesIncCommand) || in(T, TS_UGTokamaks)) return num(inv(m, R_Power));
    if (in(T, TS_Spew)) return num(inv(m, R_MPG));
    if (in(T, TS_RoboCommand)) { int n = 0; for (auto& s : t.robots) if (s.due) n++; return num(n); }
    return "N/A";
}
std::string functionText(const Tile& t) {                              // 6078 Rpt_FunctionText
    int T = t.bldType;
    if (in(T, TS_PowerSourcesIncCommand) || in(T, TS_UGTokamaks)) return "Power";
    if (in(T, TS_Spew)) return "MPG";
    if (in(T, TS_CommTowers)) return "Communications";
    if (in(T, TS_Chapels)) return "Gases";
    if (in(T, TS_UGUniversities)) return "Education";
    if (in(T, TS_UGCommercial)) return "Luxury Distribution";
    if (T == 82 || T == 83) return "Recreation";
    if (T == 102 || T == 103) return "Management";
    if (T == 45 || T == 46) return "Breatheable Atmosphere";
    if (in(T, TS_DirtFactories)) return "Emergency Response";
    if (in(T, TS_Police) || in(T, TS_UGPolice)) return "Protection";
    if (in(T, TS_Warehouses) || in(T, TS_Storage)) return "Storage";
    if (in(T, TS_RoboCommand)) return "Robot Control";
    if (T == 62 || T == 65 || T == 63) return "Transportation";
    if (T == 104 || T == 105) return "Medical";
    if (in(T, TS_Smelters)) return "Processing";
    if (in(T, TS_ActiveMines) || in(T, TS_UGMines)) return "Mining";
    if (in(T, TS_CommandCenters)) return "Control";
    if (in(T, TS_UGResidences)) return "People";
    if (in(T, TS_FoodProducers)) return "Food";
    if (in(T, TS_HotLabs) || in(T, TS_UGLabs)) return labTopic(t);
    if (in(T, TS_UGFactories)) return productName(7, t.rt_a8);
    if (in(T, TS_Factories)) return productName(6, t.rt_a6);
    if (T == 106) return "None";
    if (T == 33) return "Trade";
    if (T == 10) return "Self-Replication";
    if (T == 15) return "Vehicle Assembly/Launch";
    if (T == 17) return "Ore Launch System";
    if (T == 44) return "Nanotechnology";
    if (T == 64) return "Monorail Pwr";
    return "Not Implemented";
}

// ---- the resource grid (templates 4004/4022/4056/497): 20 (name, value) rows; highlighted rows are still missing
const int kGridName[20] = { 6040, 6041, 6042, 6043, 6044, 6045, 6046, 6047, 6048, 6049, 6050, 6051, 6052, 6053, 6054, 6055, 6056, 6080, 6081, 6082 };
const int kGridVal[20] = { 6083, 6084, 6085, 6086, 6087, 6088, 6089, 6090, 6091, 6092, 6093, 6094, 6095, 6096, 6097, 6098, 6099, 6100, 6101, 6102 };
struct Hi { HWND d; std::vector<int> ids; };
std::vector<Hi> gHighlight;
void setHighlights(HWND d, const std::vector<int>& ids) { for (auto& h : gHighlight) if (h.d == d) { h.ids = ids; return; } gHighlight.push_back({ d, ids }); }
bool highlighted(HWND d, int id) { for (auto& h : gHighlight) if (h.d == d) return std::find(h.ids.begin(), h.ids.end(), id) != h.ids.end(); return false; }
std::vector<std::pair<HWND, bool>> gGridRows;                         // ReportData +0x16 "more rows": the grid has at least one row
bool gridHasRows(HWND d) { for (auto& g : gGridRows) if (g.first == d) return g.second; return false; }
bool fillGrid(HWND d, const std::vector<std::pair<std::string, long>>& rows, const std::vector<bool>& hi) {
    bool found = false; for (auto& g : gGridRows) if (g.first == d) { g.second = !rows.empty(); found = true; } if (!found) gGridRows.push_back({ d, !rows.empty() });
    std::vector<int> hl;
    for (int i = 0; i < 20; ++i) {
        if (i < (int)rows.size()) { setText(d, kGridName[i], rows[i].first); setText(d, kGridVal[i], num(rows[i].second)); if (hi[i]) { hl.push_back(kGridName[i]); hl.push_back(kGridVal[i]); } }
        else { setText(d, kGridName[i], " "); setText(d, kGridVal[i], " "); }
    }
    setHighlights(d, hl);
    return !rows.empty();
}
bool needsGrid(HWND d, const Tile& t, const MapCell* m) {             // Structure / Construction / Robot Command needs
    std::vector<std::pair<std::string, long>> rows; std::vector<bool> hi;
    for (int idx = 1; idx < 37 && idx < kResourceCount; ++idx) {
        int32_t r = (t.state == 4 || t.state == 5 || t.state == 6 || t.state == 8) ? recValue(t, idx) : 0, dm = demand(m, idx);
        if (r) { rows.push_back({ resourceName(idx), r }); hi.push_back(dm != 0); }
        else if (dm) { rows.push_back({ resourceName(idx), dm }); hi.push_back(true); }
    }
    return fillGrid(d, rows, hi);
}

// ---- fill per report type ----
void fillExec(HWND d, int32_t key) {
    const Colony* c = R.colony; if (!c) return;
    char b[160]; snprintf(b, sizeof b, "%s %s %s", str(2003).c_str(), str(1515).c_str(), c->name.c_str()); SetWindowTextA(d, b);
    long inUse = 0, total = 0;
    for (MapCell* m : colonyCells(*c, -1)) { Tile* t = R.ix->tile(m->v16); if (t->state == 4 || t->state == 5) inUse += R.tables->ops[t->typeId].ops[R_Power];
        if (in(t->bldType, TS_PowerSourcesIncCommand)) total += inv(m, R_Power); }
    setText(d, 6011, num((long)colonyCells(*c, TS_PowerPlants).size())); setText(d, 6074, num(inUse)); setText(d, 6001, num(total)); setText(d, 6075, num(std::max(0L, total - inUse)));
    long pop = 0; { const int32_t* a = reinterpret_cast<const int32_t*>(c->sub.a); for (int i = 0; i < 91; ++i) pop += a[i]; }   // FUN_1030_38b8: the 91 age counts only - robot workers (Pop+0x170) are not people
    setText(d, 6181, num(pop));
    long res = (long)colonyCells(*c, TS_UGResidences).size(); setText(d, 6022, num(res));
    snprintf(b, sizeof b, "%u%%", res ? (unsigned)(pop * 100 / (25 * res)) : 0u); setText(d, 6023, b);
    {   // 6006 Atmosphere Status / 6005 Terraforming: the current planet's +0x1a / +0x16 (1010:b57e / b65a) - 0 None, Atmosphere 1 Breatheable (1615) 2 Unbreatheable (1425),
        // Terraforming 1 In Progress (1613) 2 Complete (1614); Planet_TerraformTick sets them when a TerraForm Facility is switched on
        const Planet* pl = nullptr; for (auto& p : R.world->planets) if (p.hdr.v4 == R.world->game.planetId) pl = &p;
        if (!pl && R.world->planets.size() == 1) pl = &R.world->planets.front();
        int atm = pl ? pl->v1a : 0, ter = pl ? pl->v16 : 0;
        setText(d, 6006, str(atm == 1 ? 1615 : atm == 2 ? 1425 : 1329)); setText(d, 6005, str(ter == 1 ? 1613 : ter == 2 ? 1614 : 1329)); }
    setText(d, 6007, str(countOp(*c, TS_Chapels) ? 1524 : 1329));   // CHAP capacity: Full when a Chapel is operational (1030:7ea0), else None
    long food = 0, foodStore = 0;
    for (MapCell* m : colonyCells(*c, TS_FoodProducers)) { Tile* t = R.ix->tile(m->v16); if (t->state == 5 && t->rt_a4 == 30) food += (uint16_t)t->rt_aa; foodStore += inv(m, R_Food); }
    setText(d, 6012, num((long)colonyCells(*c, 39).size())); setText(d, 6013, num(food)); setText(d, 6014, num(foodStore));
    setText(d, 6038, num(countOp(*c, TS_ActiveMines)));
    long smelted = 0; for (MapCell* m : colonyCells(*c, TS_Storage)) if (R.ix->tile(m->v16)->state == 5) for (auto& e : m->m22.e) if (e.second > 0) smelted += e.second;
    long raw = 0; for (MapCell* m : colonyCells(*c, TS_ActiveMines)) raw += oreTotal(m); for (MapCell* m : colonyCells(*c, TS_Smelters)) for (auto& e : R.ix->tile(m->v16)->out.e) raw += e.second;
    setText(d, 6015, num(smelted)); setText(d, 6076, num(raw));
    long lux = 0; for (MapCell* m : colonyCells(*c, TS_Warehouses)) for (auto& it : R.ix->tile(m->v16)->items) if (it.size() > 4 && it[2] != 0) lux += (uint16_t)it[3];   // Tile_StorageCapacity 1028:6302 via FUN_1030_6f5a: the QUANTITY of the records with a luxury good (+8), not the mass of every stored item
    setText(d, 6018, num((long)colonyCells(*c, TS_UGFactories).size())); setText(d, 6016, num(lux));
    setText(d, 6017, num(c->v18)); setText(d, 6019, num(c->v1a));
    (void)key;
}
void fillPop(HWND d) {
    const Colony* c = R.colony; if (!c) return;
    const int32_t* a = reinterpret_cast<const int32_t*>(c->sub.a);
    auto band = [&](int lo, int hi) { long s = 0; for (int i = std::max(0, lo); i <= hi && i < 91; ++i) s += a[i]; return s; };
    int kid = c->sub.s1ae;
    long infants = band(0, 3), students = band(4, kid), workers = band(kid + 1, 39), sci = band(40, 75), retired = band(76, 90);
    // Workforce = age groups 3 + 4 (+ robot workers); Unemployed = FUN_1038_540a(colony, People): stock - this turn's commitments (turn[]), never below 0
    long avail = c->stock[R_People] > c->turn[R_People] ? c->stock[R_People] - c->turn[R_People] : 0;
    setText(d, 6020, num(workers + sci + c->sub.l170)); setText(d, 6021, num(avail));
    setText(d, 6195, num(infants)); setText(d, 6194, num(students)); setText(d, 6196, num(workers)); setText(d, 6197, num(sci)); setText(d, 6198, num(retired)); setText(d, 6199, num(c->sub.l170));
}
void fillStruct(HWND d, int32_t key) {
    Tile* t = tileOf(key); MapCell* m = cellOf(key); if (!t) return;
    setText(d, 6008, buildingName(*t)); setText(d, 6079, typeDisplayName(t->bldType)); setText(d, 6004, functional(*t));
    bool lander = t->bldType == 62 || t->bldType == 65;
    setText(d, 6200, str(lander ? 1873 : 1875)); setText(d, 6003, lander ? (t->state == 5 ? "Full" : "None") : staff(*t));
    setText(d, 6078, functionText(*t));
    int T = t->bldType;
    setText(d, 6103, str(in(T, TS_Smelters) || in(T, TS_ActiveMines) || in(T, TS_UGMines) ? 1504 : in(T, TS_UGResidences) ? 1510 : in(T, TS_FoodProducers) ? 1872 : in(T, TS_Spew) ? 1874 : in(T, TS_RoboCommand) ? 1876 : 1505));
    setText(d, 6077, productionValue(*t, m));
    needsGrid(d, *t, m);
}
void fillBuild(HWND d, int32_t key) {
    Tile* t = tileOf(key); if (!t) return;
    setText(d, 6008, buildingName(*t)); setText(d, 6079, typeDisplayName(t->bldType)); setText(d, 6004, "Building"); setText(d, 6201, num(std::max<int>(0, t->buildProgress)));
    needsGrid(d, *t, cellOf(key));
}
void fillMine(HWND d, int32_t key) {
    Tile* t = tileOf(key); MapCell* m = cellOf(key); if (!t) return;
    const MapCell* surf = surfaceCell(m);
    setText(d, 6035, buildingName(*t)); setText(d, 6036, str(1612)); setText(d, 6037, num(oreTotal(surf))); setText(d, 6004, functional(*t)); setText(d, 6009, breakdown(*t));
    setText(d, 6152, num(m ? mineShaftCount(*R.world, *R.ix, *m, false) : 0));                       // 0x1808: FUN_1030_8030 -> FUN_1028_1106, the shafts dug (any state)
    char b[32]; snprintf(b, sizeof b, "%lu/%u", (unsigned long)(m ? 15u * mineShaftCount(*R.world, *R.ix, *m, true) : 0u), 1u); setText(d, 6153, b);   // 0x1809: sprintf("%lu/%u", FUN_1030_7fd6 = FUN_1028_1416 = 15 per working shaft, 1)
    const Colony* c = colonyOfCell(m); setText(d, 6038, num(c ? countOp(*c, TS_ActiveMines) : 0));
    std::vector<std::pair<std::string, long>> rows; std::vector<bool> hi;
    if (surf) for (int idx = 1; idx < 37 && idx < kResourceCount; ++idx) if (int32_t v = inv(surf, idx)) { rows.push_back({ resourceName(idx), v }); hi.push_back(false); }
    fillGrid(d, rows, hi);
}
void labUpdatePaint(HWND d, const Tile& t);
void fillLab(HWND d, int32_t key) {
    Tile* t = tileOf(key); if (!t) return;
    setText(d, 6025, buildingName(*t)); setText(d, 6026, labTopic(*t)); setText(d, 6003, staff(*t)); setText(d, 6004, functional(*t)); setText(d, 6009, breakdown(*t)); setText(d, 6010, resourceStatus(*t));
    EnableWindow(GetDlgItem(d, 6032), t->state != 4);
    labUpdatePaint(d, *t); InvalidateRect(d, nullptr, TRUE);
}
// ---- Laboratory Summary picture state (report +0x94 meter, +0x96 building asset, +0x98 topic asset, +0x9a topic)
struct LabPaint { HWND d; int topic = -1; int bld = 0; int pic = 0; int meter = 0; };
std::vector<LabPaint> gLabPaint;
LabPaint& labPaint(HWND d) { for (auto& p : gLabPaint) if (p.d == d) return p; gLabPaint.push_back({ d }); return gLabPaint.back(); }
int labTopicPicture(int t, int prev) {                                 // FUN_1040_5eaa (no case for 0x72/0x73/0x77/0x79: keep)
    struct R2 { int lo, hi, a; };
    static const R2 m[] = { {0,0,0},{0x70,0x71,0},{1,2,0x0d},{3,3,0x0e},{4,4,0x0f},{0x4b,0x4b,0x0f},{5,5,0x10},{6,6,0x11},{7,7,0x12},{8,8,0x13},
        {9,0xb,0x14},{0xc,0xc,0x18},{0xd,0xd,0x19},{0xe,0xe,0x17},{0x76,0x76,0x17},{0xf,0x11,0x1a},{0x12,0x12,0x1b},{0x13,0x13,0x1c},{0x14,0x14,0x1d},
        {0x15,0x19,0x1e},{0x1a,0x1a,0x1f},{0x1b,0x1b,0x20},{0x1c,0x1e,0x21},{0x1f,0x1f,0x22},{0x20,0x20,0x23},{0x21,0x21,0x24},{0x22,0x22,0x25},
        {0x23,0x2b,0x26},{0x2c,0x2c,0x27},{0x2d,0x2d,0x28},{0x2e,0x31,0x29},{0x32,0x35,0x2a},{0x4d,0x4d,0x2a},{0x36,0x36,0x2b},{0x37,0x39,0x2c},
        {0x3a,0x3a,0x2d},{0x3b,0x3c,0x2e},{0x3d,0x3d,0x2f},{0x3e,0x3e,0x30},{0x3f,0x3f,0x31},{0x40,0x40,0x32},{0x41,0x41,0x33},{0x42,0x42,0x34},
        {0x43,0x43,0x35},{0x44,0x44,0x36},{0x45,0x45,0x37},{0x46,0x46,0x38},{0x47,0x47,0x39},{0x48,0x4a,0x3a},{0x4c,0x4c,0x3b},{0x4e,0x4e,0x3c},
        {0x4f,0x50,0x3d},{0x51,0x55,0x3e},{0x56,0x5a,0x3f},{0x5b,0x5b,0x40},{0x5c,0x5e,0x41},{0x5f,0x61,0x42},{0x62,0x66,0x43},{0x67,0x68,0x44},
        {0x69,0x69,0x45},{0x6a,0x6a,0x46},{0x6b,0x6b,0x47},{0x6c,0x6c,0x48},{0x6d,0x6d,0x49},{0x6e,0x6e,0x4a},{0x6f,0x6f,0x4b},{0x74,0x74,0x15},
        {0x75,0x75,0x16},{0x78,0x78,0x4c},{0x7a,0x82,0x4c} };
    for (auto& r : m) if (t >= r.lo && t <= r.hi) return r.a;
    return prev;
}
int playerTopicState(int t) {                                          // Tech_GetState -> ColonyTech_TopicState (player 0x8000001)
    if (t < 0 || t >= kTechCount) return 0;
    for (auto& s : R.world->sites) if (s.hdr.v4 == 0x8000001) { int v = s.tech[t]; return v < 0 ? v : std::max<int>(v, s.turns[t]); }
    return 0;
}
void labUpdatePaint(HWND d, const Tile& t) {                           // create: 5d42 + 5eaa + 5dc4; 0xeb: 5cd6 -> 5eaa, 5dc4
    LabPaint& p = labPaint(d);
    switch (t.bldType) { case 40: p.bld = 0x54; break; case 41: p.bld = 0x55; break; case 93: p.bld = 0x51; break; case 94: p.bld = 0x52; break; case 95: p.bld = 0x53; break; default: break; }
    int topic = t.extra.empty() ? 0 : t.extra[0];
    if (topic != p.topic) { p.topic = topic; p.pic = labTopicPicture(topic, p.pic); p.meter = 0; }   // C_1040_6386_onCommand 0xeb: topic changed (5cd6) -> new picture, meter 0
    int st = playerTopicState(topic);                                  // FUN_1040_5dc4: the meter is only computed for a started topic (state >= 0)
    if (st == 0) p.meter = 0;
    else if (st > 0 && topic > 0 && topic < kTechCount) {
        int cost = kResearchTopics[topic].cost;
        if (cost) { int pc = (cost - st) * 100 / cost; p.meter = pc / 10 + (pc % 10 > 4 ? 1 : 0); }
    }
}
void labPaintWindow(HWND d) {                                          // C_1040_6386 vslot24 (1040:5a06)
    LabPaint& p = labPaint(d);
    PAINTSTRUCT ps; HDC dc = BeginPaint(d, &ps);
    int cap = GetSystemMetrics(SM_CYCAPTION);
    if (p.pic && H.drawAsset && !H.drawAsset(dc, p.pic, 0x1d7, 0x23 - cap)) H.drawAsset(dc, 0x4d, 0x1d7, 0x23 - cap);
    if (p.bld && H.drawAsset) H.drawAsset(dc, p.bld, 0xd, 0x23 - cap);
    SIZE s = H.assetSize ? H.assetSize(0x4f) : SIZE{ 0, 0 };
    HPEN pen = CreatePen(PS_SOLID, 0, H.pal ? H.pal(0x25) : RGB(0, 255, 0)); HGDIOBJ op = SelectObject(dc, pen);
    int y1 = 0xc1 - cap, y2 = 0xc5 + s.cy - cap, x2 = (int)s.cx * 10 + 0x85;
    MoveToEx(dc, 0x82, y1, nullptr); LineTo(dc, x2, y1); LineTo(dc, x2, y2); LineTo(dc, 0x82, y2); LineTo(dc, 0x82, y1);
    for (int i = 0; i < p.meter; ++i) if (H.drawAsset) H.drawAsset(dc, 0x4f, (int)s.cx * i + 0x84, 0xc4 - cap);
    SelectObject(dc, op); DeleteObject(pen);
    EndPaint(d, &ps);
}
void fillFactory(HWND d, int32_t key, int type) {
    Tile* t = tileOf(key); if (!t) return;
    setText(d, 6008, buildingName(*t)); setText(d, 6003, staff(*t)); setText(d, 6004, functional(*t)); setText(d, 6009, breakdown(*t)); setText(d, 6010, resourceStatus(*t));
    char b[32]; if (t->state == 5) snprintf(b, sizeof b, "%u/%u", (unsigned)(uint16_t)t->rt_aa, (unsigned)(uint16_t)t->rt_ac); else snprintf(b, sizeof b, "N/A"); setText(d, 6002, b);
    HWND cb = GetDlgItem(d, 6000); SendMessageA(cb, CB_RESETCONTENT, 0, 0);
    if (t->state == 5 || t->state == 6 || t->state == 8) {             // FUN_1010_debe
        std::vector<int> ids;
        if (type == RT_FACT) { int lo = 1, hi = 14; if (t->bldType == 14) hi = 4; if (t->bldType == 15) { lo = 15; hi = 19; }
            for (int p = lo; p <= hi; ++p) if (R.world->game.products[p]) ids.push_back(p); ids.push_back(20); }   // FUN_1010_e128: only the products sub 0x35 +0x11e flags (research / new game), then Pause (20)
        else { for (int p = 1; p <= 14; ++p) ids.push_back(p); ids.push_back(16); }
        int cur = type == RT_FACT ? t->rt_a6 : t->rt_a8;
        for (int p : ids) { int k = (int)SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)productName(type, p)); SendMessageA(cb, CB_SETITEMDATA, k, p); if (p == cur) SendMessageA(cb, CB_SETCURSEL, k, 0); }
        if (cur == 0) { int k = (int)SendMessageA(cb, CB_INSERTSTRING, 0, (LPARAM)productName(type, 0)); SendMessageA(cb, CB_SETITEMDATA, k, 0); SendMessageA(cb, CB_SETCURSEL, k, 0); }   // 1040:4a0a: no product yet -> "None" inserted first (CB_INSERTSTRING 0, FUN_1010_ada6)
    }
}
void fillWarehouse(HWND d, int32_t key, bool storage) {
    Tile* t = tileOf(key); MapCell* m = cellOf(key); if (!t) return;
    setText(d, 6149, buildingName(*t));
    long total = 0; int i = 0;
    if (!storage) for (auto& it : t->items) { if (it.size() < 5 || i >= 24) continue;
        std::string name = it[1] ? productName(6, it[1]) : it[2] ? productName(7, it[2]) : resourceName(it[0]);
        setText(d, 6154 + i, num(it[3])); setText(d, 6040 + i, name); setText(d, 6057 + i, num(it[4])); total += it[4]; ++i; }
    else if (m) for (auto& e : m->m22.e) { if (e.second <= 0 || i >= 24) continue; setText(d, 6154 + i, num(e.second)); setText(d, 6040 + i, resourceName(e.first)); setText(d, 6057 + i, num(e.second)); total += e.second; ++i; }
    for (; i < 24; ++i) { setText(d, 6154 + i, ""); setText(d, 6040 + i, ""); setText(d, 6057 + i, ""); }
    setText(d, 6178, num(total)); setText(d, 6179, H.storageRoom ? num(H.storageRoom(*t)) : std::string("N/A"));
}
void fillRobo(HWND d, int32_t key) {
    Tile* t = tileOf(key); MapCell* m = cellOf(key); if (!t) return;
    setText(d, 498, buildingName(*t)); setText(d, 6004, functional(*t)); setText(d, 6003, staff(*t));
    int n = 0; for (auto& s : t->robots) if (s.due) n++;
    setText(d, 501, num(n)); setText(d, 502, num(m ? (long)m->list1e.size() : 0));
    needsGrid(d, *t, m);
}
// Terraforming Control: five flags Tile+0x20.. (extra[0..4]) edited on a copy, written on OK
struct TerraState { int16_t f[5]; };
std::vector<std::pair<HWND, TerraState>> gTerra;
TerraState& terra(HWND d) { for (auto& e : gTerra) if (e.first == d) return e.second; gTerra.push_back({ d, {} }); return gTerra.back().second; }
void fillTerra(HWND d, int32_t key) {
    Tile* t = tileOf(key); const Colony* c = R.colony; if (!t) return;
    TerraState& s = terra(d);
    for (int i = 0; i < 5; ++i) { setText(d, 349 + i, str(s.f[i] ? 1610 : 1611)); if (i) EnableWindow(GetDlgItem(d, 344 + i), s.f[0] != 0); }
    const auto report = terraformingReport(*R.world, *R.ix, c);
    setText(d, 6005, str(report.status == 1 ? 1613 : report.status == 2 ? 1614 : 1329));
    setText(d, 355, num(report.active)); setText(d, 356, num(report.inactive)); setText(d, 357, num(report.turns));
}

int typeForTile(const Tile& t, bool shift) {                           // Reports_TypeForTile
    if (shift || t.state == 7) return RT_STRUCT;
    if (t.state == 4) return RT_BUILD;
    int T = t.bldType;
    if (in(T, TS_RoboCommand)) return RT_ROBO;
    if (in(T, TS_Chapels) || in(T, TS_CommandCenters) || T == 102 || T == 103) return RT_EXEC;
    if (in(T, TS_ActiveMines) || in(T, TS_UGMines)) return RT_MINE;
    if (in(T, TS_HotLabs) || in(T, TS_UGLabs)) return RT_LAB;
    if (in(T, TS_Factories)) return RT_FACT;
    if (in(T, TS_UGFactories)) return RT_LUX;
    if (in(T, TS_Warehouses)) return RT_WARE;
    if (in(T, TS_Storage)) return RT_STORE;
    if (in(T, TS_Police) || in(T, TS_UGPolice)) return RT_POLICE;
    if (in(T, 29)) return RT_TERRA;
    if (T >= 10 && T <= 127 && !in(T, TS_RobotBuilt) && T != 106) return RT_STRUCT;
    return 0;
}
int templateFor(int type) {
    switch (type) { case RT_EXEC: return 4002; case RT_LAB: return 4003; case RT_MINE: return 4004; case RT_FACT: case RT_LUX: return 4001; case RT_STRUCT: return 4022;
        case RT_WARE: return 4036; case RT_STORE: return 4033; case RT_POP: return 4037; case RT_POLICE: return 448; case RT_TERRA: return 343; case RT_BUILD: return 4056; case RT_ROBO: return 497; }
    return 0;
}
Open* findOpen(HWND d) { for (auto& o : gOpen) if (o.h == d) return &o; return nullptr; }

void refill(HWND d) {
    Open* o = findOpen(d); if (!o) return;
    if (o->key && !cellOf(o->key)) { DestroyWindow(d); return; }
    switch (o->type) {
    case RT_EXEC: fillExec(d, o->key); break; case RT_POP: fillPop(d); break; case RT_STRUCT: fillStruct(d, o->key); break; case RT_BUILD: fillBuild(d, o->key); break;
    case RT_MINE: fillMine(d, o->key); break; case RT_LAB: fillLab(d, o->key); break; case RT_FACT: case RT_LUX: fillFactory(d, o->key, o->type); break;
    case RT_WARE: fillWarehouse(d, o->key, false); break; case RT_STORE: fillWarehouse(d, o->key, true); break; case RT_ROBO: fillRobo(d, o->key); break;
    case RT_TERRA: fillTerra(d, o->key); break;
    case RT_POLICE: { Tile* t = tileOf(o->key); CheckRadioButton(d, 449, 450, t && !t->extra.empty() && t->extra[0] == 2 ? 449 : 450); break; }
    }
}
void openType(int type, int32_t key);
void apply(HWND d) {                                                   // slot 30 (OK)
    Open* o = findOpen(d); if (!o) return; Tile* t = tileOf(o->key); if (!t) return;
    if (o->type == RT_FACT || o->type == RT_LUX) {
        HWND cb = GetDlgItem(d, 6000); int k = (int)SendMessageA(cb, CB_GETCURSEL, 0, 0);
        if (k >= 0) { int p = (int)SendMessageA(cb, CB_GETITEMDATA, k, 0); setFactoryProduction(*t, o->type, p); if (o->type == RT_FACT && H.productChosen) H.productChosen(*t, p); }
    }
    if (o->type == RT_TERRA) { TerraState& s = terra(d); if (t->extra.size() < 5) t->extra.resize(5, 0); for (int i = 0; i < 5; ++i) t->extra[i] = s.f[i]; }
}
void policeClose(HWND d) {                                             // the mode is written whenever the dialog closes
    Open* o = findOpen(d); if (!o || o->type != RT_POLICE) return; Tile* t = tileOf(o->key); if (!t) return;
    if (t->extra.empty()) t->extra.resize(1, 0);
    t->extra[0] = (int16_t)(IsDlgButtonChecked(d, 449) ? 2 : 1);
}
void cascade(HWND d) {                                                 // C_1040_b772 slot 2
    POINT o = H.origin ? H.origin() : POINT{ 0, 0 };
    int off = 10 + GetSystemMetrics(SM_CYCAPTION) * gCascade; gCascade = (gCascade + 1) % 5;
    RECT r; GetWindowRect(d, &r); int w = r.right - r.left, h = r.bottom - r.top;
    int x = std::min<int>(o.x + off, o.x + 640 - w), y = std::min<int>(o.y + off, o.y + 480 - h);
    // the report is a child of the game window: keep it inside the frame's client area (screen coordinates - clamping to the screen's 0,0, as
    // the top-level window needed, puts it outside the frame when the game sits left of / above the primary monitor, and the frame clips it)
    if (HWND fr = opFrame()) { POINT fc = { 0, 0 }; ClientToScreen(fr, &fc); RECT cr; GetClientRect(fr, &cr);
        x = std::max<int>(fc.x, std::min<int>(x, fc.x + (int)cr.right - w)); y = std::max<int>(fc.y, std::min<int>(y, fc.y + (int)cr.bottom - h)); }
    else { x = std::max<int>(0, x); y = std::max<int>(0, y); }
    SetWindowPos(d, HWND_TOP, x, y, 0, 0, SWP_NOSIZE);
}
void showOpen(HWND d) {                                                // an already open report: bring it back into view
    if (!IsWindow(d)) return;
    ShowWindow(d, SW_SHOW); BringWindowToTop(d); SetFocus(d);
    if (HWND fr = opFrame()) { RECT wr, cr; GetWindowRect(d, &wr); GetClientRect(fr, &cr); POINT fc = { 0, 0 }; ClientToScreen(fr, &fc);
        int w = wr.right - wr.left, h = wr.bottom - wr.top, x = wr.left, y = wr.top;
        int nx = std::max<int>(fc.x, std::min<int>(x, fc.x + (int)cr.right - w)), ny = std::max<int>(fc.y, std::min<int>(y, fc.y + (int)cr.bottom - h));
        if (nx != x || ny != y) SetWindowPos(d, HWND_TOP, nx, ny, 0, 0, SWP_NOSIZE); }
}
void dropStale() { gOpen.erase(std::remove_if(gOpen.begin(), gOpen.end(), [](const Open& o) { return !IsWindow(o.h); }), gOpen.end()); }   // a closed window must never block the next click
INT_PTR CALLBACK ReportWndProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INITDIALOG: {
        Open* o = reinterpret_cast<Open*>(l); gOpen.push_back({ d, o->key, o->type });
        if (o->type == RT_TERRA) { Tile* t = tileOf(o->key); TerraState& s = terra(d); for (int i = 0; i < 5; ++i) s.f[i] = t && (int)t->extra.size() > i ? t->extra[i] : 0;
            static const int ys[5] = { 56, 74, 90, 106, 122 };
            double sx, sy; opDialogScale(sx, sy);
            for (int i = 0; i < 5; ++i) { RECT r = { 8, ys[i] - 1, 18, ys[i] + 9 }; MapDialogRect(d, &r); r.left = (LONG)std::lround(r.left * sx); r.right = (LONG)std::lround(r.right * sx); r.top = (LONG)std::lround(r.top * sy); r.bottom = (LONG)std::lround(r.bottom * sy);
                lv::imageButton(d, 344 + i, r.left, r.top, 0xff, 0x100, 0x101); } }   // C_1040_2e26_create 1040:2a64: ImageButtons 0xff/0x100/0x101 (isDlg 1)
        refill(d); cascade(d);
        // Reports_Open (1010:7300): for the Mining / Structure (Needs) / Construction reports, if Reports_BuildData set the "more rows" flag
        // (+0x16: the resource grid has a row) the window gets WM_COMMAND 0xf8, which enables the Resources>> button (6104, disabled in the template)
        if ((o->type == RT_MINE || o->type == RT_STRUCT || o->type == RT_BUILD) && gridHasRows(d)) EnableWindow(GetDlgItem(d, 6104), TRUE);
        return TRUE; }
    case WM_PAINT: { Open* o = findOpen(d); if (o && o->type == RT_LAB) { labPaintWindow(d); return TRUE; } return FALSE; }
    case WM_CTLCOLORSTATIC:
        if (highlighted(d, GetDlgCtrlID((HWND)l))) { SetTextColor((HDC)w, RGB(255, 0, 0)); SetBkColor((HDC)w, theme::colour(COLOR_BTNFACE)); return (INT_PTR)theme::brush(COLOR_BTNFACE); }
        return FALSE;
    case WM_COMMAND: {
        Open* o = findOpen(d); if (!o) return FALSE; int id = LOWORD(w);
        if (id == 6000 && HIWORD(w) == CBN_DROPDOWN) {                                  // the product combo's template height (12 DLU) holds no rows on Win32: grow the list on drop
            HWND cb = (HWND)l; int n = std::max(1, (int)SendMessageA(cb, CB_GETCOUNT, 0, 0)), ih = (int)SendMessageA(cb, CB_GETITEMHEIGHT, 0, 0), eh = (int)SendMessageA(cb, CB_GETITEMHEIGHT, (WPARAM)-1, 0);
            RECT r; GetWindowRect(cb, &r); SetWindowPos(cb, nullptr, 0, 0, r.right - r.left, eh + 8 + ih * n, SWP_NOMOVE | SWP_NOZORDER); return TRUE; }
        switch (id) {
        case IDOK: apply(d); policeClose(d); DestroyWindow(d); return TRUE;
        case IDCANCEL: policeClose(d); DestroyWindow(d); return TRUE;
        case 0xeb: refill(d); return TRUE;
        case 6192: openType(RT_STRUCT, o->key); return TRUE;                          // Needs
        case 6180: openType(RT_POP, o->key); return TRUE;                             // Details...
        case 6032: { Tile* t = tileOf(o->key); if (t && H.researchTopic) H.researchTopic(d, *t); return TRUE; }   // Research Topic (the picker refreshes this report with 0xeb)
        case 234: if (H.master) H.master(o->type == RT_LAB); return TRUE;          // slot 23: type 4 -> 0xe Laboratory Master, 6/7 -> 0xd Factory Master
        case 6104: case 6105: { RECT r; GetWindowRect(d, &r); SetWindowPos(d, nullptr, 0, 0, o->type == RT_MINE ? 617 : 567, std::max<long>(r.bottom - r.top, o->type == RT_MINE ? 246 : 237), SWP_NOMOVE | SWP_NOZORDER); EnableWindow(GetDlgItem(d, id), FALSE); return TRUE; }
        case 503: if (H.robotDetails) if (Tile* t = tileOf(o->key)) H.robotDetails(d, *t); return TRUE;
        case 500: { std::string s = str(2031) + str(2032) + str(2033) + str(2034); MessageBoxA(d, s.c_str(), str(1403).c_str(), MB_OK); return TRUE; }
        }
        if (o->type == RT_TERRA && id >= 344 && id <= 348) { TerraState& s = terra(d); int i = id - 344;
            s.f[i] = !s.f[i]; if (i == 0) for (int k = 1; k < 5; ++k) s.f[k] = 0; fillTerra(d, o->key); return TRUE; }
        return FALSE; }
    case WM_DESTROY:
        gOpen.erase(std::remove_if(gOpen.begin(), gOpen.end(), [&](const Open& o) { return o.h == d; }), gOpen.end());
        gHighlight.erase(std::remove_if(gHighlight.begin(), gHighlight.end(), [&](const Hi& h) { return h.d == d; }), gHighlight.end());
        gLabPaint.erase(std::remove_if(gLabPaint.begin(), gLabPaint.end(), [&](const LabPaint& p) { return p.d == d; }), gLabPaint.end());
        gTerra.erase(std::remove_if(gTerra.begin(), gTerra.end(), [&](const std::pair<HWND, TerraState>& e) { return e.first == d; }), gTerra.end());
        return FALSE;
    }
    return FALSE;
}
void openType(int type, int32_t key) {                                 // Reports_Open (single instance by template + key)
    int tmpl = templateFor(type); if (!tmpl) return;
    dropStale();
    for (auto& o : gOpen) if (o.key == key && templateFor(o.type) == tmpl) { showOpen(o.h); return; }
    Open arg{ nullptr, key, type };
    HWND d = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(tmpl), H.owner, ReportWndProc, (LPARAM)&arg);
    if (d) { ShowWindow(d, SW_SHOW); showOpen(d); }                     // visible, on top and inside the game window whatever the screen layout
}

// Robot Command Details (dialog kind 0x23, 499): the ten RoboCommand slots
const Tile* gRoboTile = nullptr;
INT_PTR CALLBACK RoboDetailsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) {
        RECT r, o; GetWindowRect(d, &r); GetWindowRect(opOwner(d), &o); SetWindowPos(d, nullptr, o.left + 20, o.top + 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        setText(d, 6008, buildingName(*gRoboTile)); int i = 0;
        for (auto& s : gRoboTile->robots) { if (!s.due) continue; setText(d, 466 + i, productName(6, s.type)); setText(d, 476 + i, num(std::max<long>(0, s.due - R.world->turnCounter))); setText(d, 486 + i, s.flag ? "Assigned" : ""); ++i; }
        if (i == 0) setText(d, 466, "None");
        for (; i < 10; ++i) { if (i) setText(d, 466 + i, ""); setText(d, 476 + i, ""); setText(d, 486 + i, ""); }
        return TRUE;
    }
    if (m == WM_COMMAND) {
        if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
        if (LOWORD(w) == 496) { std::string s = str(2035) + str(2036); MessageBoxA(d, s.c_str(), str(1403).c_str(), MB_OK); return TRUE; }
    }
    return FALSE;
}

} // namespace

// Dialog kind 0x11 variant "Police" while placing (Tile_Cops_x4_wndProc 1020:d460 -> FUN_1038_af40(..., 0x11);
// class C_1040_0e1c, create FUN_1040_0f0c 1040:0f0c, command FUN_1040_109c, close FUN_1040_1152): template 448 with no
// report data. The two radios are the whole dialog: Benevolent is checked and the placement mode starts at 2, every
// click writes the choice to the placement object at once (the close handler of the report is not reached), and any way
// of closing the dialog keeps the last choice. "Needs" is not shown - the original cuts the window just above it. The
// put stores the mode in Tile+0x20 (Bldg_SetCommand): Tile_Cops_x4_vslot18 (1020:d4ca) gives Benevolent +1 morale and
// Hostile -1 (0 with Police Science, tech 99), and the crime pass (FUN_1038_4760) adds a red light district's crime
// every other turn near a Benevolent station and never near a Hostile one.
HWND gPoliceOwner = nullptr;
int gPolicePlaceMode = 2;
INT_PTR CALLBACK PolicePlaceProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: {
        gPolicePlaceMode = 2; CheckRadioButton(d, 449, 450, 449);
        HWND needs = GetDlgItem(d, 6192);
        RECT dr, nr; GetWindowRect(d, &dr); GetWindowRect(needs, &nr);
        ShowWindow(needs, SW_HIDE); EnableWindow(needs, FALSE);
        int h = std::max<int>(24, nr.top - dr.top - 2);                 // FUN_1040_0f0c: the window ends just above the Needs button
        SetWindowPos(d, nullptr, 0, 0, dr.right - dr.left, h, SWP_NOMOVE | SWP_NOZORDER);
        POINT pt; GetCursorPos(&pt);                                    // centred on the cursor, clamped to the game window (the original clamps to the view)
        RECT wr; GetWindowRect(d, &wr); int w2 = wr.right - wr.left, h2 = wr.bottom - wr.top;
        HWND owner = gPoliceOwner && IsWindow(gPoliceOwner) ? gPoliceOwner : GetParent(d);
        POINT fo = { 0, 0 }; RECT fc = { 0, 0, 0, 0 }; GetClientRect(owner, &fc); ClientToScreen(owner, &fo);
        int x = std::clamp<int>(pt.x - w2 / 2, fo.x, std::max<int>(fo.x, fo.x + (int)fc.right - w2));
        int y = std::clamp<int>(pt.y - h2 / 2, fo.y, std::max<int>(fo.y, fo.y + (int)fc.bottom - h2));
        SetWindowPos(d, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 449: gPolicePlaceMode = 2; return TRUE;                    // 1040:109c: the mode is written to sub 0x3a +0xa on every click
        case 450: gPolicePlaceMode = 1; return TRUE;
        case IDOK: case IDCANCEL: EndDialog(d, gPolicePlaceMode); return TRUE;
        }
        return FALSE;
    case WM_CLOSE: EndDialog(d, gPolicePlaceMode); return TRUE;
    }
    return FALSE;
}
int policePlacementMode(HWND owner) { gPoliceOwner = owner; return (int)DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(448), owner, PolicePlaceProc, 0); }

void setTileReportContext(const ReportContext& rc, const TileReportHost& host) {
    R = rc; H = host;
    if (!H.robotDetails) H.robotDetails = [](HWND owner, opsim::Tile& t) { gRoboTile = &t; DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(499), owner, RoboDetailsProc, 0); };
}
bool openTileReport(opsim::MapCell* cell, bool shift) {
    if (!cell || !R.world) return false;
    Tile* t = R.ix->tile(cell->v16); if (!t) return false;
    const Colony* c = R.ix->colony(cell->tileRef2a);
    if (c && c->colonyId == 0x8000002) return false;                    // rebel buildings never open a report
    dropStale();
    for (auto& o : gOpen) if (o.key == cell->hdr.v4) {
        // A map click may just have selected a different colony. Refresh these
        // totals when raising the existing window, preserving its uncommitted switches.
        if (o.type == RT_TERRA) fillTerra(o.h, o.key);
        showOpen(o.h); return true;
    }
    int type = typeForTile(*t, shift); if (!type) return false;
    openType(type, cell->hdr.v4);
    return true;
}
void openColonyReport(int type, int32_t key) { openType(type, key); }
void refreshTileReports() { std::vector<HWND> hs; for (auto& o : gOpen) hs.push_back(o.h); for (HWND h : hs) if (IsWindow(h)) SendMessageA(h, WM_COMMAND, 0xeb, 0); }
void closeAllTileReports() { std::vector<HWND> hs; for (auto& o : gOpen) hs.push_back(o.h); for (HWND h : hs) if (IsWindow(h)) DestroyWindow(h); gOpen.clear(); }
void hideTileReports(bool hide) { for (auto& o : gOpen) ShowWindow(o.h, hide ? SW_HIDE : SW_SHOW); }
