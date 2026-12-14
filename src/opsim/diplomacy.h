// opsim/diplomacy.h - diplomacy (subsystem 0x3b), trade (0x3c) and Build in Rebel Colony (0x3f); catalog/diplomacy_trade_map.md.
// All look-ups go by colony name, as in the original (the dialogs pass combo-box texts).
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace opsim {

struct SimContext; struct World; struct Colony;

// ---- trade items (TradeItem classes 4a92 resource / 4a9a building / 4a9e mine / 4a8e people / 4a96 asset / 4a8a colony)
enum TradeKind { TK_RESOURCE = 1, TK_BUILDING = 2, TK_MINE = 3, TK_PEOPLE = 4, TK_ASSET = 5, TK_COLONY = 7 };
struct TradeItem {
    int kind = 0; int32_t qty = 0;
    int32_t id = 0;              // +0xe: resource index / asset id / people group (2..4) / tile id / colony id
    int type = 0;                // +0x12 building type (kind 2)
    std::string name; int strId = 0;   // the item's text; strId != 0: a string resource instead (people, empty placeholders)
    int32_t ages[91] = {};       // kind 4 after TakeFromSource: the persons that left (+0x10)
};

// subsystem 0x3c runtime (not saved)
struct TradeModel {
    std::string own, other;                       // +0x126 / +0x12a
    std::vector<TradeItem> lists[6]; bool built[6] = {};   // categories 0x188..0x18d
    int category = 0x188, index = 0; int32_t qty = 0;      // +0x12e / +0x130 / +0x132
    TradeItem counter; bool hasCounter = false;   // +0x136
    int count = 0, max = 0; int32_t lastTurn = 0; int mood = 0;   // +0x13a / +0x13c / +0x13e / +0x142
    bool init = false;
    std::function<std::string(int)> strings;      // the host's string table (item names given as string ids)
};
struct DiploTask { int32_t due; int flag; int32_t own, other; };            // TaskDiplo (1030:e4ea, priority 10999)
struct TradeTask { int32_t own, other; TradeItem mine, theirs; };           // TaskTrade (1038:309a, priority 10999)
struct RebelSpiral { int dir[2] = { 0, 0 }, r[2] = { 1, 1 }; bool chapChecked = false; }; // DS:4e6a/4e6e direction, 4e68/4e6c radius, 4e78 CHAP check (runtime only)

// ---- diplomacy (sub 0x3b)
int32_t colonyIdByName(const World& w, const std::string& name);           // Diplo_ColonyIdByName 1008:e852
std::vector<int32_t> diploColonyList1(const World& w);                     // colonies not owned by the rebels ("Diplomacy for")
std::vector<int32_t> diploColonyList2(const World& w);                     // every colony ("Relations with")
int  diploStatusText(const World& w, const std::string& other, const std::string& own);   // string id 0x443..0x446
int  diploButtonMask(const World& w, const std::string& other, const std::string& own);   // 1 = Open, 2 = Break
bool diploIsOpenByIds(const World& w, int32_t a, int32_t b);
void diploSetOpenByIds(SimContext& ctx, int32_t a, int32_t b);
void diploBreak(SimContext& ctx, const std::string& other, const std::string& own);       // Diplo_SetStateByNames(2)
bool diploCanOpen(SimContext& ctx, const std::string& other, const std::string& own);     // rolls for a broken relation
void diploOpen(SimContext& ctx, const std::string& other, const std::string& own);        // Diplo_OpenPending
void diploTurnTick(SimContext& ctx);                                       // Diplo_TickBroken_stub (burns rand)
void runDiploTasks(SimContext& ctx);                                       // due TaskDiplo / TaskTrade runs (priority 10999)

// ---- trade (sub 0x3c)
bool tradeCanTrade(const World& w, const std::string& other, const std::string& own);   // Trade_CanTrade 1018:39d8
void tradeSetColonies(SimContext& ctx, const std::string& other, const std::string& own);
bool tradeSameOwner(SimContext& ctx);
const std::vector<TradeItem>& tradeCategoryList(SimContext& ctx, int category);
void tradeSetOffer(SimContext& ctx, int32_t qty, int index, int category);
int32_t tradeItemQty(SimContext& ctx, int index, int category);           // Trade_ItemQtyAt (-1 if > 0xffff)
bool tradeOfferText(SimContext& ctx, std::string& out);                  // "%ld %s" (false: "ERROR:unknown!!" 0x424)
bool tradeMakeCounterOffer(SimContext& ctx, std::string& out);           // false: too many offers
void tradeAccept(SimContext& ctx);
void tradeTurnTick(SimContext& ctx);                                       // Trade_MoodStep

// ---- Build in Rebel Colony (sub 0x3f)
bool rebelBuildEnabled(const World& w);                                    // Sub2B_MacroBtn 1010:0946 (button 0x1851)
bool rebelBuildBusy(const World& w);
std::vector<int> rebelBuildList(const World& w);                           // TypeSet 68 types the player may build
void rebelBuild(SimContext& ctx, int type);                                // RebelBuild_Build: SneakBuild + busy until turn + build time
void rebelSneakBuild(SimContext& ctx, int type);
// FUN_1028_9600 -> FUN_1020_a80e / b0aa / abc0: player placements trigger difficulty-dependent construction.
// Tables DS:44b4 / 47f0 / 4b2c are populated by startup initializer 1020:96d4; see rebel_responses.inc.
void rebelMirror(SimContext& ctx, int type);
void rebelTurn152(SimContext& ctx);                                    // the base-origin XPipe and a Smelter when none exists

} // namespace opsim
