// opsim/sim.h - the turn pipeline (SimTask objects, priority-ordered; see ARCHITECTURE_NOTES "Simulation")
#pragma once
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "world.h"
#include "datafile.h"
#include "diplomacy.h"
#include "rng.h"

namespace opsim {

// Object-id helpers: ids are longs with a type tag in the top byte
// (0x02 planet, 0x03 landing site, 0x04 colony, 0x05 map cell, 0x07 tile, 0x08 colony "player id").
struct WorldIndex {
    std::vector<MapCell*> cellById; std::vector<Tile*> tileById; std::vector<Colony*> colonyById; std::vector<ListSixItem*> unitById;
    void build(World& w);
    ListSixItem* unit(int32_t id) const;   // 0x06…: "units" (list 6) — counted per type into Colony.blkB by SCSetup
    MapCell* cell(int32_t id) const;  Tile* tile(int32_t id) const;  Colony* colony(int32_t id) const;
    MapCell* cellOf(const Tile& t) const { return cell(t.hdr.v8); }          // Tile.hdr.v8 = its MapCell id
    Colony*  colonyOf(const MapCell& c) const { return colony(c.tileRef2a); }  // MapCell.tileRef2a = colony id (0x04…)
};

struct SimContext {
    World& w; WorldIndex& ix; const BldgTables& tables; int version;
    int difficulty = 0;                 // Settings DAT_1050_13ae (1 = easiest/simplified economy … 4); 0 = unknown (use saved flags)
    uint32_t rngState = w.loadRngState; // continue after load constructors (WinMain seeds the original's session RNG)
    int rawRand() { return originalRawRand(rngState); }
    // FUN_1008_612e(lo, hi): rand() bucketed into (hi-lo+1) steps of 32767/(hi-lo+1)
    const char* curTask = "";           // the running SimTask (set by runTurn; for the rand trace)
    FILE* randLog = nullptr;            // when set, every rand(lo, hi) is logged (simsave: OUTPOST_RANDTRACE=1) - compare with scripts/orig16/randtrace.py
    std::function<void(const char*)> afterTask;
    bool holdTileErase = false;         // SCConstruct pass: a tile replaced now leaves its list slot (an ObjArray hole) instead of being erased
    bool firstMineTruck = false;        // DAT_1050_4fbc: the session's first completed ActiveMine already got its truck   // called by runTurn after every task / one-shot with its name (simsave: OUTPOST_TRACE_CELLS)
    int rand(int lo, int hi) {
        int raw = rawRand(); if (hi - lo + 1 <= 0) return lo;
        int v = originalRandBucket(raw, lo, hi);
        if (randLog) std::fprintf(randLog, "  %-16s rand(%d,%d) = %d\n", curTask, lo, hi, v);
        return v;
    }
    std::vector<std::string> events;    // readable log of what happened (for tools and the host's log)
    // The original's two notification queues, filled exactly as the simulation fills them:
    // subsystem 0x37 (Object_dtor_5, 1008:a0e4) = the end-of-turn news reader (FUN_1008_a1f0 turns each kind into a
    // string, picture and voice); entries merge by kind, adding count/value.
    struct News { int kind; int32_t colonyId; int16_t v208; int16_t count; int32_t value; };
    std::vector<News> news;
    void post37(int kind, int32_t colonyId, int16_t v208, int16_t count, int32_t value = 0) {
        for (auto& n : news) if (n.kind == kind) { n.count = (int16_t)(n.count + count); n.value += value; return; }
        news.push_back({ kind, colonyId, v208, count, value });
    }
    // subsystem 0x2b (Object_dtor_6, 1010:043a): queue a newspaper story (World::newspaper). 0xc and 0xd only the first
    // time ever, 0x12 never; an item already pending is not queued twice.
    void post2B(int id, int32_t colonyId) {
        auto& n = w.newspaper;
        if (id == 0xc) { if (n.firstBirth) return; n.firstBirth = 1; }
        else if (id == 0xd) { if (n.firstDeath) return; n.firstDeath = 1; }
        else if (id == 0x12) return;
        n.aiButtons[5] = 1;                                           // FUN_1010_089e(1, 6): News Briefs available
        for (auto& p : n.pending) if (p.first == id && p.second == colonyId) return;
        n.pending.push_back({ (int16_t)id, colonyId });
    }
    bool autoTruckMines = true;         // Settings+0x82: trucks haul ore from mines to smelters (SCMove)
    // DELIBERATE CHANGE from the original (Kyle, pass 62w): automatic trucking keeps hauling from a Mined-Out mine (state 9) until its cell is empty. The original
    // (FUN_1038_4d6e, the list FUN_1038_19a0 walks) names operational mines only, so the ore of a mine whose last shaft had died was stranded for good.
    // OUTPOST_ORIGINAL_RULES=1 in the environment restores the original rule - the comparisons against the original (scripts/orig16) need it.
    bool haulDeadMines = !originalRulesRequested();
    // Deliberate change 2 (Kyle, pass 63): the air-death counter (pop+0x1aa: 1, 2, 4, 8 ... a turn without a life-support
    // source, capped by the population) goes back to 0 when the colony's population reaches 0. The original keeps it
    // (FUN_1038_42cc only resets it when a source exists), so colonists moved into a colony that died out are hit by
    // twice the last toll on arrival.
    bool resetAirDeathsAtZero = !originalRulesRequested();
    // Keep undiscovered ore deposits in a rebuild save section so Explorers can resume after loading.
    bool preserveHiddenDeposits = !originalRulesRequested();
    struct Delivery { int32_t dueTurn; int32_t cellId; int16_t typeId; KeyedLongs goods; };
    // SCInternalPutBldg commands raised while the tile list is being walked (RoboMine completion); applied after the walk
    struct PendingPut { int32_t site, colony; int type, a, b, level; bool terrainOnly = false; int ctorArg = 0; };
    std::vector<PendingPut> pendingPuts, pendingReveals;
    int (*naturalTerrain)(int a, int b, int level) = nullptr;
    // AI manager builders (Colony+0x21a, FUN_1030_9ecc): runtime only, keyed by colony id: {cell of the last placement, type}
    struct AiBuilderState { int32_t lastCell = 0; int lastType = 0; };
    std::vector<std::pair<int32_t, AiBuilderState>> aiBuilders;
    AiBuilderState& aiBuilder(int32_t colonyId) { for (auto& e : aiBuilders) if (e.first == colonyId) return e.second; aiBuilders.push_back({ colonyId, {} }); return aiBuilders.back().second; }   // the host's terrain generator (cells not yet in the world)
    std::vector<std::pair<int32_t,int32_t>> pendingSewage;   // SCAddSpew tasks (priority 1000): (colony id, amount) -> first operational Spew
    // SCEndSim results (1028:6ff6): 1 = every living colony has died out (the original posts to the end-game subsystem),
    // 2 = the player colony record is gone (menus disabled, DAT_1050_4fe8), 3 = the launch is ready (all seven space
    // topics researched, a Mass Driver and a Space Port operational). The host decides how to present them.
    int endState = 0;
    // Subsystem 0x2f event schedule (ctor 1010:e9e4, not saved): turn for story events 1..8 (250, 350, 450, 450, 550,
    // 650, 115, 150, each moved by up to +-29 turns); only consulted at difficulty >= 3 (Sim_Rebel).
    int32_t eventTurns[9] = {}; bool eventTurnsSet = false;
    std::vector<Delivery> deliveries;   // "SCMoveBas_to_0x%08lx" tasks (priority 10000) queued for the next turn
    // diplomacy / trade runtime (subsystems 0x3b / 0x3c / RebelBuilder; diplomacy.cpp)
    std::vector<DiploTask> diploTasks; std::vector<TradeTask> tradeTasks; TradeModel trade; RebelSpiral rebelSpiral;
    // one-shot SimTasks queued by the UI (FUN_1030_835a): run once, in priority order with the standing tasks, by the next runTurn
    struct OneShot { int priority; std::string name; std::function<void(SimContext&)> run; };
    std::vector<OneShot> oneShots;
};

struct SimTask {
    int priority; std::string name;
    SimTask(int p, std::string n) : priority(p), name(std::move(n)) {}
    virtual ~SimTask() = default;
    virtual void run(SimContext& ctx) = 0;
};

// The 23 SC* tasks in original priority order (15999 first … 999 last). Unported ones are stubs.
std::vector<std::unique_ptr<SimTask>> makeStandardTasks();
std::unique_ptr<SimTask> makeAiInputTask();
void researchCompleted(SimContext& ctx, int topic);   // researchfx.cpp: FUN_1010_6cf8 -> a69c          // aimanager.cpp
void aiManagersCreate(World& w);                       // FUN_1008_b69c (research effect 0x1e)
void aiManagerAdd(World& w);                           // FUN_1008_b78a (every 100 turns while +0x152)
// Rebuild only (pass 75): before the AI-manager doze-job reservation was fixed (actions.cpp internalPutBldg) a
// save could hold blkC below the number of running robot jobs (or negative after their completions). Raise each
// colony's blkC to at least its running jobs (115/119 -> 1, 116/120 -> 2, 117 -> 3). A consistent save - the
// original's own, or one saved by this build - is unchanged, because every running job holds its reservation.
void repairRobotReservations(World& w, WorldIndex& ix);
// SCFillResources (menu command 0x102 after confirm 1579): every colony builds without paying (Colony+0x206 = 1)
void fillResources(SimContext& ctx);
void destroyTile(SimContext& ctx, Tile& t);
// Trucks (the tile popup's Transit menu): assets at a cell (FUN_1018_5292; kind 1 resource, 5 product, 6 luxury),
// Transfer Assets (FUN_1018_50ea -> the cell's pending list), idle trucks (FUN_1038_3aa6), Assign Trucks (8c2e vslot30).
// A route is MapCell::list36 (waypoint cell ids, edited by the Routing dialog).
struct CellAsset { int kind, id; int32_t qty; };
std::vector<CellAsset> cellAssets(SimContext& ctx, MapCell& m);
bool cellHasAssets(SimContext& ctx, MapCell& m);
void transferAssets(SimContext& ctx, MapCell& m, const CellAsset& a, int n);
int  idleTrucks(SimContext& ctx, Colony& c);
void assignTrucks(SimContext& ctx, Colony& c, MapCell& m, int n);
bool mineTruckGiven(SimContext& ctx);               // DAT_1050_4fbc: the first Mine already got its free truck (saved as extra[2] of every Beacon / Mine / Shaft tile)
void labSetTopic(World& w, Tile& lab, int topic);   // Lab_SetTopic 1010:a5ec
void monoStationCompleted(SimContext& ctx, Tile& station);   // a train if a MonoXFormer is next to it
void monoStationRemoved(World& w, int32_t cellId);           // the station's trains go with it              // Tile vslot9 (Tile_clearRec 1028:b514; Tokamak 1028:4cd6)
// FUN_1008_eb74(sub 0x2c, answer): the player's answer (1..5) to the editor interview (dialog 459, buttons 0x1cd..0x1d1)
// is stored for SCMorale; returns the voice clip id to play (DS:0xd04 table, rnd picks one of the row's clips).
int editorInterviewAnswer(World& w, int answer, int rnd);
// Move Colonists (dialog kind 0x1a, sub 0x46; task C_1028_8fb0, priority 1000): FUN_1010_5120 checks the adults
// (bands 3 + 4) of the source; the persons leave at once (Sim_PopLeaving_1: random ages in s1ae+1..75) and arrive
// with the next sim step.
bool moveColonistsAllowed(Colony& from, int32_t qty);
void moveColonists(SimContext& ctx, int32_t fromId, int32_t toId, int32_t qty);
// The original's cheat keys (win 8): Ctrl+F12 0x101 force morale (kind 0xe -> C_1028_8688 "SCForceMorale", priority
// 999: maximum = Colony_PushAttitude(1000), minimum = 0; the education and crime choices are ignored), Ctrl+F11 0x102
// SCFillResources (3999), Ctrl+F10 0x103 disaster (kind 0xf -> SCKillColony 3999: only the disaster's news item),
// Ctrl+F9 0x104 SCKillRebelColony (3999, does nothing in 1.51).
void cheatForceMorale(SimContext& ctx, int32_t colonyId, int morale);
void cheatFillResources(SimContext& ctx);
void cheatDisaster(SimContext& ctx, int disaster);
void cheatKillRebels(SimContext& ctx);

void runTurn(SimContext& ctx, std::vector<std::unique_ptr<SimTask>>& tasks, std::string* trace = nullptr);

// Colony helpers (FUN_1038_540a / 5694 / 52b8)
int32_t colonyAvailable(const Colony& c, int res);                 // stock - this turn's commitments, floored at 0
void    colonyAddStock(Colony& c, int res, int32_t amount);         // Colony_ApplyBuildingEntry
void    colonyPrelimAlloc(SimContext& ctx, Colony& c);              // end of a turn for one colony: totals from the cells (Colony_Setup), turn[] cleared and the next turn's costs reserved
void    colonyDeduct(SimContext& ctx, Colony& c, int res, int32_t amount);   // Colony_Deduct: also drains building inventories
int32_t colonyPopBand(Colony& c, int band);                        // FUN_1030_38f2
void    colonyPopTake(SimContext& ctx, Colony& c, int band, int32_t n, int32_t out[91]);   // Sim_PopLeaving_2
void    colonyPopAdd(Colony& c, const int32_t in[91]);              // FUN_1030_355c
void    colonyRemoveAsset(SimContext& ctx, Colony& c, int32_t qty, int id);   // Colony_RemoveAsset 1038:43cc
void    colonyGiveResource(SimContext& ctx, Colony& c, int32_t qty, int res); // FUN_1038_3cc0

} // namespace opsim
