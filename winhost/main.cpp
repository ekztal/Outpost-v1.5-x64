// winhost/main.cpp - native Win32 (x64) host for the rebuilt Outpost simulation.
//
// The frame, the original screens and windows (title / Program Control, the New Game screens, the movie and story
// screens, the main screen and its panes, reports and dialogs), the original asset tables (opgfx::ResLib, search
// path = opimage= in OUTPOST.INI) and the ported simulation. The game is the original's UI; there is no rebuild menu
// or diagnostic view (pass 80 removed the F12 simulation-host view, the Debug - Resources window and the
// rebuild-only shortcut keys). In-game keys are the original OPACCEL table: arrows / Shift+arrows scroll, Alt+0..4
// level, F1 help, F5 Run Multiple Turns, Ctrl+T Run a Turn, Alt+X Exit, Alt+M minimise, Ctrl+F8..F12 the cheats.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <functional>
#include <tuple>
#include <memory>
#include <string>
#include <vector>

#include "opsim/datafile.h"
#include "opsim/savefile.h"
#include "opsim/sim.h"
#include "opsim/typesets.h"
#include "opsim/world.h"
#include "opsim/actions.h"
#include "opsim/newgame.h"
#include "opsim/savewriter.h"
#include "reports.h"
#include "media.h"
#include "listview.h"
#include "gamemsg.h"
#include "dlgscale.h"
#include "theme.h"
#include "helpview.h"
#include "news.h"
#include "opsim/research.h"
#include <shlobj.h>
#include <shellapi.h>
#include "opgfx/dib.h"
#include "opgfx/reslib.h"

using namespace opsim;

namespace {

constexpr int kTileW = 107, kTileH = 46, kHalfW = 53, kHalfH = 23;

struct Game {
    std::string gameDir, savePath, status;
    BldgTables tables;
    std::unique_ptr<World> world;
    SaveFile source;                     // the file the game was loaded from (format + verbatim sections for saving)
    std::unique_ptr<WorldIndex> index;
    std::unique_ptr<SimContext> ctx;
    std::vector<std::unique_ptr<SimTask>> tasks;
    std::unique_ptr<opgfx::ResLib> lib;
    std::vector<std::string> log;
    int planetType = 1, level = 0;
    bool haveArt = false;
    int shownEnd = 0;                    // last SCEndSim result announced
    bool gameOver = false;               // DAT_1050_4fe8: the player's colony is gone (SCEndSim 1028:6ff6) - Run a Turn refused
} G;

// ---- 8-bit back buffer (DIB section with a 256-colour table) --------------------------------------------------
opgfx::Rgb gBasePal[256], gGamePal[256];   // the game palette (VRPAL.BMP / TILE1.BMP) as loaded at start-up, and that plus the planet's ground colours (refreshWorldView): what every screen but the ship configuration paints with
struct BackBuffer {
    HDC dc = nullptr; HBITMAP bmp = nullptr, old = nullptr; uint8_t* bits = nullptr; int w = 0, h = 0, stride = 0;
    opgfx::Rgb pal[256];
    void create(HDC ref, int W, int H) {
        destroy(); w = W; h = H; stride = (W + 3) & ~3;
        struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
        bi.h.biSize = sizeof(BITMAPINFOHEADER); bi.h.biWidth = W; bi.h.biHeight = -H; bi.h.biPlanes = 1; bi.h.biBitCount = 8;
        bi.h.biClrUsed = 256;
        for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = pal[i].r; bi.c[i].rgbGreen = pal[i].g; bi.c[i].rgbBlue = pal[i].b; }
        dc = CreateCompatibleDC(ref);
        bmp = CreateDIBSection(ref, (BITMAPINFO*)&bi, DIB_RGB_COLORS, (void**)&bits, nullptr, 0);
        old = (HBITMAP)SelectObject(dc, bmp);
    }
    void setPalette(const opgfx::Rgb* p) {
        std::copy(p, p + 256, pal);
        if (!dc) return;
        RGBQUAD q[256]; for (int i = 0; i < 256; ++i) { q[i].rgbRed = pal[i].r; q[i].rgbGreen = pal[i].g; q[i].rgbBlue = pal[i].b; q[i].rgbReserved = 0; }
        SetDIBColorTable(dc, 0, 256, q);
    }
    void destroy() { if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); } dc = nullptr; bits = nullptr; }
    void clear(uint8_t c) { for (int y = 0; y < h; ++y) memset(bits + (size_t)y * stride, c, w); }
    void put(const opgfx::Surface& s, int dx, int dy, int key = 0xff) {
        for (int j = 0; j < s.h; ++j) { int y = dy + j; if (y < 0 || y >= h) continue;
            for (int i = 0; i < s.w; ++i) { int x = dx + i; if (x < 0 || x >= w) continue; uint8_t v = s.at(i, j); if ((int)v != key) bits[(size_t)y * stride + x] = v; } }
    }
    void diamond(int cx, int cy, uint8_t fill, uint8_t edge) {      // placeholder tile when the CD artwork is absent
        for (int j = -kHalfH; j <= kHalfH; ++j) {
            int half = kHalfW * (kHalfH - std::abs(j)) / kHalfH, y = cy + j; if (y < 0 || y >= h) continue;
            for (int i = -half; i <= half; ++i) { int x = cx + i; if (x < 0 || x >= w) continue; bits[(size_t)y * stride + x] = (i == -half || i == half) ? edge : fill; }
        }
    }
} BB;

// A fixed fallback palette: 16 greys, then hue ramps, used until a real game palette (vrpal.bmp) is available.
void defaultPalette(opgfx::Rgb* p) {
    for (int i = 0; i < 256; ++i) {
        int band = i / 16, k = i % 16; int v = 40 + k * 13;
        static const double hue[16][3] = { {1,1,1},{1,0,0},{0,1,0},{0,0,1},{1,1,0},{0,1,1},{1,0,1},{1,.5,0},{.6,.4,.2},{.5,.5,1},{.3,.8,.3},{.8,.3,.3},{.9,.8,.6},{.4,.4,.4},{.2,.6,.9},{1,1,1} };
        p[i].r = (uint8_t)std::min(255.0, v * (double)hue[band][0]); p[i].g = (uint8_t)std::min(255.0, v * (double)hue[band][1]); p[i].b = (uint8_t)std::min(255.0, v * (double)hue[band][2]);
    }
    p[0] = { 0, 0, 0 }; p[255] = { 255, 0, 255 };
}

std::string dirOf(const std::string& p) { size_t s = p.find_last_of("\\/"); return s == std::string::npos ? "." : p.substr(0, s); }
std::string exeDir() { char b[MAX_PATH]; GetModuleFileNameA(nullptr, b, MAX_PATH); return dirOf(b); }

void indexCells();
void msPruneSitePanes();
int naturalTerrainCb(int a, int b, int level);
int gActiveSite = 0;                 // the landing site shown (sub 0x2f +0x20); the Planet window picks it before the landing
HWND gFrame = nullptr, gMap = nullptr;
void msTurnDone(); void syncReports();
std::string resString(int id);
void drawPicture(HDC dc, const opgfx::Surface& s, int x, int y);
void centreOn(HWND w, HWND owner);
int gTool = 0;                       // 0 = inspect, -1 = bulldoze, -2 = RoboMiner, >0 = building type id to place
// Tile_vslot5: the type whose sprite is drawn (the frame while building, the rubble when destroyed; Tile_LMono_x3_vslot5
// 1028:1c22: a monorail track 22 / 23 with a train on it (+0x20, state 5/6) draws as 25 / 26)
int tileDrawType(const Tile& t) {
    if (t.monoTrain && (t.state == 5 || t.state == 6)) { if (t.bldType == 0x16) return 0x19; if (t.bldType == 0x17) return 0x1a; }
    return t.state == 4 ? t.type2 : t.state == 7 ? t.type3 : t.bldType;
}
// WinHelp(hwnd, outhlp.hlp (ResLibr asset 0x1f8), cmd, data): the rebuild's own viewer (winhost/helpview.cpp)
void winHelp(HWND owner, unsigned cmd, unsigned long data) {
    std::string hp = G.lib ? G.lib->findFile("outhlp.hlp") : std::string();
    if (hp.empty()) { MessageBoxA(owner, "OUTHLP.HLP was not found.", "Outpost", MB_OK | MB_ICONEXCLAMATION); return; }
    helpview::show(owner, hp, cmd, data);
}
// DS:0x42d2: the help context of each building type (TILEMENU 119; 0 = no help, the item is greyed)
int buildingHelpId(int type) {
    static const std::map<int, int> ids = { {10,15},{11,5},{12,15},{13,15},{14,15},{15,18},{16,11},{17,10},{18,17},{19,22},{20,22},{21,22},{22,55},{23,55},{24,55},{25,55},{26,55},
        {27,3},{28,3},{29,3},{30,8},{31,8},{32,8},{34,19},{35,19},{36,19},{37,6},{38,6},{39,6},{40,9},{41,9},{42,4},{43,4},{44,12},{45,21},{46,21},{47,7},{48,7},{49,13},{50,13},
        {51,11},{52,11},{53,16},{54,16},{55,5},{56,14},{57,14},{58,23},{59,23},{60,20},{61,20},{63,55},{64,55},{76,55},{77,55},{78,55},{79,34},{80,34},{81,34},{82,32},{83,32},
        {84,36},{85,36},{86,36},{87,25},{88,25},{89,25},{90,31},{91,28},{92,28},{93,27},{94,27},{95,27},{96,30},{97,30},{98,35},{99,35},{100,18},{101,33},{102,24},{103,24},
        {104,29},{105,29},{108,13},{109,13},{110,26},{122,58},{123,58},{124,58},{125,58},{126,58},{127,58} };
    auto it = ids.find(type); return it == ids.end() ? 0 : it->second;
}
void addLog(const std::string& s) { G.log.push_back(s); if (G.log.size() > 200) G.log.erase(G.log.begin()); }

std::map<std::pair<int,int>, opgfx::Surface> gSpriteCache;
void adoptWorld(std::unique_ptr<World> w, const SaveFile& sv, const std::string& save);
void refreshWorldView();
bool loadGame(const std::string& save) {
    G.gameOver = false; G.shownEnd = 0;
    std::string err;
    if (G.tables.names.empty() && !loadBldgTables(G.gameDir, G.tables, &err)) { G.status = "Cannot read BLDGBLD/BLDGOPS.DAT in " + G.gameDir + ": " + err; return false; }
    SaveFile sv; if (!sv.open(save, &err)) { G.status = "Cannot open " + save + ": " + err; return false; }
    uint32_t sessionRng = G.ctx ? G.ctx->rngState : (uint32_t)GetTickCount();
    auto w = std::make_unique<World>(); if (!w->load(sv, sessionRng)) { G.status = "Save not fully understood:\n" + w->log; return false; }
    adoptWorld(std::move(w), sv, save);
    G.ctx->post2B(0x1b, 0x4000001);                                   // FUN_1008_1414 (Load Game): the newspaper gets story 0x1b (once; a save already carrying it is unchanged)
    addLog("Loaded " + save);
    G.status.clear();
    return true;
}

// Make `w` the running game (a loaded save, or a world built by New Game with source = freshSaveLayout())
void adoptWorld(std::unique_ptr<World> w, const SaveFile& sv, const std::string& save) {
    closeAllTileReports();
    G.source = sv;
    G.world = std::move(w); G.index = std::make_unique<WorldIndex>(); G.index->build(*G.world);
    opsim::repairRobotReservations(*G.world, *G.index);      // rebuild only (pass 75): heal blkC of saves made before the AI-manager doze-job reservation fix
    G.ctx = std::make_unique<SimContext>(SimContext{ *G.world, *G.index, G.tables, sv.version });
    G.ctx->naturalTerrain = naturalTerrainCb;
    G.ctx->trade.strings = [](int id) { return resString(id); };
    if (G.world->game.difficulty) G.ctx->difficulty = G.world->game.difficulty;
    G.tasks = makeStandardTasks(); G.savePath = save; G.level = 0;
    refreshWorldView();
}

// The view of the current world: planet template (terrain sheet + palette range), landing site, centred on the
// player's colony (or the middle of the site when nobody has landed yet)
void refreshWorldView() {
    G.planetType = 1;
    if (int tpl = currentPlanetTemplate(*G.world)) G.planetType = tpl;
    else for (auto& p : G.world->planets) if (p.kind >= 1 && p.kind <= 10) { G.planetType = p.kind; break; }
    if (G.lib) G.lib->setPlanetTemplate(G.planetType);
    indexCells();
    // Planet colours: the terrain sheets share the game palette except indices 198..245, which carry the planet's own
    // ground colours (TILE1-3 never use them), so the back buffer takes that range from the planet's terrain sheet.
    if (G.lib && G.haveArt && G.planetType >= 0 && G.planetType < 11 && opgfx::kTerrainSheetByPlanetType[G.planetType])
        if (const opgfx::Surface* ts = G.lib->file(opgfx::kTerrainSheetByPlanetType[G.planetType])) {
            opgfx::Rgb pal[256]; std::copy(gBasePal, gBasePal + 256, pal);   // from the game palette, not from whatever the last screen left in the back buffer (the ship screen's)
            for (int i = 198; i <= 245; ++i) pal[i] = ts->pal[i];
            std::copy(pal, pal + 256, gGamePal);
            BB.setPalette(pal);
        }
    gSpriteCache.clear();
}

bool gNewsOnce[5] = {};   // Sub37 +0x416.. once-only news kinds (not saved)
void playScreenChain(HWND hwnd, int windowId);

std::string playerName() {   // Settings +0x6c, from OUTPOST.INI playerName= (the original's default text is "Enter Name")
    char b[128]; GetPrivateProfileStringA("general", "playerName", "", b, sizeof b, (G.gameDir + "\\OUTPOST.INI").c_str());
    return b[0] && lstrcmpiA(b, "Enter Name") ? b : "Commander";
}

// Dialog kind 0x14 (C_1040_237e): one unread story per opening, taken off the pending list (FUN_1010_0538).
void readNewspaper(HWND hwnd) {
    if (!G.world) return;
    auto& pend = G.world->newspaper.pending;
    if (pend.empty()) { MessageBoxA(hwnd, "There is no news.", "Outpost", MB_OK); return; }
    auto item = pend.front(); pend.erase(pend.begin());
    if (pend.empty()) G.world->newspaper.aiButtons[5] = 0;               // FUN_1010_0538: no more stories -> News Briefs off
    Colony* c = G.index->colony(item.second);
    news::showNewspaper(hwnd, *G.lib, item.first, playerName(), c ? c->name : std::string());
}

// Dialog 459 "Editor Interview Requested" (dialog kind 0x13): the five answers are picture buttons 0x1cd..0x1d1 in front
// of the labels; FUN_1008_eb74 stores the answer (SCMorale applies it next turn) and returns the editor's voice clip.
HWND addImageButton(HWND d, int id, int x, int y, int normal = 0xff, int pressed = 0x100, int disabled = 0x101, bool fireOnDown = true);
// The original's dialog manager (FUN_1038_af40): every dialog kind is a modeless window (DialogWindow_create: CreateDialog, 1040:78e2) that
// stays open while the player works elsewhere; opening a kind that is already open just focuses it (FUN_1038_b72e: SetFocus +
// BringWindowToTop). Only the message windows (C_1040_8ddc) run modally. Dialogs close with DestroyWindow; the frame's message loop gives
// every open dialog IsDialogMessage (theme::dialogMessage).
std::map<int, HWND> gKinds;
HWND openKind(int kind, int tmpl, DLGPROC proc, LPARAM lp = 0, HWND owner = nullptr) {
    auto it = gKinds.find(kind);
    if (it != gKinds.end() && IsWindow(it->second)) { SetFocus(it->second); BringWindowToTop(it->second); return it->second; }
    HWND d = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(tmpl), owner ? owner : gFrame, proc, lp);
    if (d) { gKinds[kind] = d; ShowWindow(d, SW_SHOW); BringWindowToTop(d); }
    return d;
}
// kind 3 "Name" (C_1038_eb32, 4025): the new name is applied when OK is pressed (the original stores it through sub 0x30 and posts cmd 0xfb)
struct RenameReq { std::string text; std::function<void(const std::string&)> apply; };
INT_PTR CALLBACK RenameProc(HWND d, UINT m, WPARAM w, LPARAM l);
void openRename(HWND owner, const std::string& current, std::function<void(const std::string&)> apply) { openKind(3, 4025, RenameProc, (LPARAM) new RenameReq{ current, std::move(apply) }, owner); }
void applyInterviewAnswer(int ans);
static INT_PTR CALLBACK InterviewProc(HWND d, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        for (int i = 0; i < 5; ++i) addImageButton(d, 0x1cd + i, 30, 35 + 13 * i);   // C_1038_cc9a_create 1038:cb5c: ImageButtons 0xff/0x100/0x101 (isDlg 0)
        SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(d);
        return TRUE; }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id >= 0x1cd && id <= 0x1d1) { DestroyWindow(d); applyInterviewAnswer(id - 0x1cd + 1); return TRUE; }
        if (id == IDCANCEL) { DestroyWindow(d); applyInterviewAnswer(1); return TRUE; }   // [port] closing counts as "No Comment"
        break; }
    }
    return FALSE;
}
static void editorInterview() { openKind(0x13, 459, InterviewProc); }
void applyInterviewAnswer(int ans) {                                   // FUN_1008_eb74 on the answer button
    if (ans < 1 || ans > 5) ans = 1;
    int voice = opsim::editorInterviewAnswer(*G.world, ans, rand());
    if (voice) media::playVoice(voice);
    static const char* what[6] = { "", "No Comment", "Make an Appointment", "Consent to Interview", "Interview Immediately", "Generic Press Release" };
    addLog(std::string("Editor interview: ") + what[ans]);
}
// Bulldozing a building asks first (strings 1512 / 1403, MB_YESNO | MB_ICONQUESTION as the original's 0x20024)
static bool confirmDoze() { return MessageBoxA(gFrame, resString(1512).c_str(), resString(1403).c_str(), MB_YESNO | MB_ICONQUESTION | MB_TASKMODAL) == IDYES; }

// cmd 0xfc = MainScreen_ShowNextNews (1020:55b0): each queued subsystem-0x37 item as an "Update" window, then its movie when movies are on
void showNews() {
    if (!G.ctx) return;
    auto items = std::move(G.ctx->news); G.ctx->news.clear();
    for (auto& it : items) {
        Colony* c = G.index->colony(it.colonyId);
        if (c && c->colonyId == 0x8000002) continue;
        news::NewsItem ni = news::newsItem(it.kind, it.count, c ? c->name : std::string(), gNewsOnce);
        if (!ni.show) continue;
        if (it.kind == 0x14) G.world->newspaper.aiButtons[9] = 1;     // FUN_1008_a1f0: the launch is ready -> Launch Order (FUN_1010_089e(1, 10))
        if (!ni.text.empty()) news::showUpdate(gFrame, *G.lib, ni.text, ni.picture);                            // owned by the game window
        if (ni.command && media::moviesOn()) for (int k = 0; k < opgfx::kFrameCommandCount; ++k) if (opgfx::kFrameCommands[k].command == ni.command) { playScreenChain(GetActiveWindow(), opgfx::kFrameCommands[k].windowId); break; }
        if (it.kind == 6) {                                            // MainScreen_ShowNextNews step 4: everyone is dead -> Settings +0x20 (movies) = 1, PostMessage cmd 0xb0
            media::setMovies(true);                                    // = movie window 0x25 (C_1018_6c66 ctor 0x250000 / 0xee00e9: movie asset 233 = 400.flc),
            playScreenChain(gFrame, 0x25);                             // whose end posts its next command 0xee: quit the game
            PostMessageA(gFrame, WM_COMMAND, 0xee, 0); break;
        }
        if (it.kind == 0x15) {                                         // step 4: the Launch Order was given -> movies on, PostMessage cmd 0x97 = window 0x4a
            media::setMovies(true);                                    // (290.flc + sound 500) -> 0x98 window 0x4b (292.flc) -> 0x99 window 0x4c (294.flc) -> 0xee: the
            playScreenChain(gFrame, 0x4a);                             // colony ship leaves and the game ends
            PostMessageA(gFrame, WM_COMMAND, 0xee, 0); break;
        }
    }
}
void endTurn(int n) {
    // Run a Turn (cmd 0x68 -> FUN_1030_838e) and the Turns dialog's WM_USER 0x400 (-> FUN_1030_83ba): the N turns run back to back
    // (FUN_1028_e242(0) between them does nothing visible), the map is refreshed once at the end (e242(1) -> colony manager vslot 1(5)),
    // then cmd 0xfc shows the news of the whole run: subsystem 0x37 merges its items by kind (Object_dtor_5), so one "Update" per kind.
    if (!G.ctx) return;
    HCURSOR prev = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    for (int i = 0; i < n; ++i) {
        runTurn(*G.ctx, G.tasks); for (auto& e : G.ctx->events) addLog("Turn " + std::to_string(G.world->turnCounter) + ": " + e); G.ctx->events.clear();
        indexCells();                                                // the turn may have added or removed cells and tiles
        int st = G.ctx->endState;
        if (st != G.shownEnd && (st == 1 || st == 3)) { G.shownEnd = st; break; }   // announced by the news items (kinds 6 / 0x14); stop a multi-turn run
    }
    if (gMap) { msTurnDone(); UpdateWindow(gMap); }
    syncReports(); refreshTileReports(); lv::refreshMasters();   // (the masters are non-original: a turn can finish a topic or change a product)
    SetCursor(prev);
    showNews();
    if (G.ctx->endState == 2) G.gameOver = true;                       // DAT_1050_4fe8
    static size_t lastUnread = 0; size_t unread = G.world->newspaper.pending.size();
    if (unread && unread != lastUnread) addLog("The newspaper has " + std::to_string(unread) + " unread stor" + (unread == 1 ? "y" : "ies") + " (Reports > Newspaper).");
    lastUnread = unread;
    if (G.world->game.interviewRequested) { G.world->game.interviewRequested = false; editorInterview(); }   // WM_COMMAND 0x106 -> window 8
}

const opgfx::Surface* spriteFor(int typeId, bool terrain) {
    auto key = std::make_pair(typeId, terrain ? 1 : 0);
    auto it = gSpriteCache.find(key); if (it != gSpriteCache.end()) return it->second.w ? &it->second : nullptr;
    opgfx::Surface s = terrain ? G.lib->terrainTile(G.planetType, typeId) : G.lib->buildingSprite(G.planetType, typeId);
    auto& slot = gSpriteCache[key]; slot = std::move(s); return slot.w ? &slot : nullptr;
}

// Tile animation (C_1008_8e9a map sprites): a type with kTileAnim[type].first != 0 shows frame `shown` over its composite at kTileFrameOffset[type].
// The sprite ctor (1008:87cc) draws the first frame and picks tpf = Random(2, 5); every 115 ms tick (painter notification 2 -> C_1020_9204_vslot1,
// only with Tile Animations on and only for sprites of type > 9) FUN_1008_8b20 does: old = counter++; if (old % tpf == 0) { counter = 1; shown = cur;
// step(cur) } where step is FUN_1008_ae26: mode 2 ping-pongs first..last, modes 3 / 4 never step, anything else wraps.
struct TileAnimState { int type = 0, shown = 0, cur = 0, dir = 0, counter = 1, tpf = 3; RECT rect = {}; bool drawn = false; };
std::map<std::tuple<int,int,int>, TileAnimState> gTileAnim;   // by view cell (a, b, level)
static int gAnimsFlag = -1;
bool animsOn() {                                                // Settings +0x1e "Tile Animations" (OUTPOST.INI [general] anims=)
    if (gAnimsFlag < 0) { char b[16]; std::string ini = G.gameDir + "\\OUTPOST.INI"; GetPrivateProfileStringA("general", "anims", "on", b, sizeof b, ini.c_str()); gAnimsFlag = lstrcmpiA(b, "off") != 0; }
    return gAnimsFlag != 0;
}
static void stepTileFrame(TileAnimState& s) {                   // FUN_1008_ae26 on the sprite's image key
    const opgfx::TileAnim& a = opgfx::kTileAnim[s.type];
    if (a.mode == 2) {
        if (s.dir == 1) { if (--s.cur < a.first) { s.cur = a.first + 1; s.dir = 0; } }
        else { if (++s.cur > a.last) { s.cur = a.last - 1; s.dir = 1; } }
    } else if (a.mode != 3 && a.mode != 4) { if (++s.cur > a.last) s.cur = a.first; }
}
static bool tileAnimated(int type) { return type > 9 && type < opgfx::kTileAnimCount && opgfx::kTileAnim[type].first != 0; }
// draw the current frame of the tile at view cell key, whose composite was just put with its top-left at (left, top)
static void drawTileFrame(const std::tuple<int,int,int>& key, int type, int left, int top) {
    if (!tileAnimated(type)) return;
    TileAnimState& s = gTileAnim[key];
    if (s.type != type) { s = TileAnimState(); s.type = type; s.shown = s.cur = opgfx::kTileAnim[type].first; s.tpf = G.ctx ? G.ctx->rand(2, 5) : 3; }   // sprite ctor: FUN_1008_add2 resets the key to the first frame, then Random(2, 5)
    const opgfx::Surface* f = G.lib->tileFrame(s.shown); if (!f) return;
    int fx = left + opgfx::kTileFrameOffset[type].x, fy = top + opgfx::kTileFrameOffset[type].y;
    BB.put(*f, fx, fy);
    s.rect = { fx, fy, fx + f->w, fy + f->h }; s.drawn = true;
}
static void tickTileAnims(HWND h) {                             // the 115 ms timer: FUN_1008_8b20 for every drawn animated sprite
    if (!animsOn()) return;
    for (auto& kv : gTileAnim) { TileAnimState& s = kv.second; if (!s.drawn) continue;
        int old = s.counter++;
        if (old % s.tpf == 0) { s.counter = 1; s.shown = s.cur; stepTileFrame(s); InvalidateRect(h, &s.rect, FALSE); } }
}

std::map<std::tuple<int,int,int>, MapCell*> gCellAt;     // (a, b, level) -> saved cell
int gSiteIndex = 1;

void indexCells() {
    gCellAt.clear(); if (!G.world) return;
    for (auto& m : G.world->mapCells) gCellAt[{m.pos.a, m.pos.b, m.pos.c}] = &m;
    if (gActiveSite >= (int)G.world->landingSites.size()) gActiveSite = 0;
    if (!G.world->landingSites.empty()) { auto& s = G.world->landingSites[gActiveSite]; gSiteIndex = s.siteIndex; }
}

// Generic single-choice list dialog built in memory (used where the original has a tree/list picker).
struct ListPick { const char* title; std::vector<std::string> items; int result = -1; };
INT_PTR CALLBACK ListPickProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    static ListPick* P;
    switch (m) {
    case WM_INITDIALOG: { P = (ListPick*)l; SetWindowTextA(d, P->title); HWND lb = GetDlgItem(d, 100);
        for (auto& s : P->items) SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)s.c_str()); SendMessageA(lb, LB_SETCURSEL, 0, 0); return TRUE; }
    case WM_COMMAND:
        if (LOWORD(w) == IDOK || (LOWORD(w) == 100 && HIWORD(w) == LBN_DBLCLK)) { P->result = (int)SendDlgItemMessageA(d, 100, LB_GETCURSEL, 0, 0); EndDialog(d, 1); return TRUE; }
        if (LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
    }
    return FALSE;
}
int pickFromList(HWND owner, const char* title, const std::vector<std::string>& items) {
    // DLGTEMPLATE: listbox (id 100) + OK + Cancel, MS Sans Serif 8
    std::vector<WORD> t; auto dw = [&](DWORD v) { t.push_back(LOWORD(v)); t.push_back(HIWORD(v)); };
    auto str = [&](const wchar_t* s) { while (*s) t.push_back(*s++); t.push_back(0); };
    auto align = [&]() { if (t.size() % 2) t.push_back(0); };
    dw(DS_MODALFRAME | DS_SETFONT | DS_CENTER | WS_POPUP | WS_CAPTION); dw(0); t.push_back(3); t.push_back(0); t.push_back(0); t.push_back(200); t.push_back(180);
    t.push_back(0); t.push_back(0); str(L"Choose"); t.push_back(8); str(L"MS Sans Serif");
    auto item = [&](DWORD style, short x, short y, short cx, short cy, WORD id, WORD cls, const wchar_t* text) {
        align(); dw(style | WS_CHILD | WS_VISIBLE); dw(0); t.push_back(x); t.push_back(y); t.push_back(cx); t.push_back(cy); t.push_back(id);
        t.push_back(0xffff); t.push_back(cls); str(text); t.push_back(0); };
    item(WS_BORDER | WS_VSCROLL | LBS_NOTIFY | WS_TABSTOP, 6, 6, 188, 146, 100, 0x0083, L"");
    item(BS_DEFPUSHBUTTON | WS_TABSTOP, 40, 158, 50, 14, IDOK, 0x0080, L"OK");
    item(BS_PUSHBUTTON | WS_TABSTOP, 110, 158, 50, 14, IDCANCEL, 0x0080, L"Cancel");
    ListPick p{ title, items };
    DialogBoxIndirectParamA(GetModuleHandleA(nullptr), (LPCDLGTEMPLATEA)t.data(), owner, ListPickProc, (LPARAM)&p);
    return p.result;
}

// Lab: choose the research topic (Tile+0x20). Topics are offered when their tree parent is researched.
void labDialog(HWND hwnd, Tile& t, Colony& col) {
    ColonyTech* tech = nullptr; for (auto& s : G.world->sites) if (s.hdr.v4 == col.colonyId) tech = &s;   // FUN_1038_3fb0 (owner)
    if (!tech) return;
    bool hot = typeSetContains(t.bldType, TS_HotLabs);
    std::vector<std::string> names; std::vector<int> ids;
    names.push_back("(none)"); ids.push_back(kTopicNone);
    for (int i = 0; i < kTechCount; ++i) {
        if (hot ? !isHotLabTopic(i) : !isUGLabTopic(i)) continue;
        if (tech->tech[i] == 0) continue;                                   // already researched (or a category node)
        int p = kResearchParent[i]; if (p >= 0 && tech->tech[p] != 0) continue;
        if (kResearchTopics[i].cost == 0) continue;
        char b[128]; snprintf(b, sizeof b, "%s  (%d points%s)", kResearchTopics[i].name, tech->tech[i] > 0 ? tech->tech[i] : kResearchTopics[i].cost, tech->tech[i] > 0 ? " left" : "");
        names.push_back(b); ids.push_back(i);
    }
    int k = pickFromList(hwnd, hot ? "Hot Lab research" : "Laboratory research", names);
    if (k < 0) return;
    opsim::labSetTopic(*G.world, t, ids[k]);
    addLog(std::string(typeDisplayName(t.bldType)) + ": researching " + (ids[k] == kTopicNone ? "nothing" : kResearchTopics[ids[k]].name));
}

// 4001 Factory Summary (C_1040_4e18): product combo 6000; Fact/SeedFact choose products, UG factories luxury goods.
struct FactoryCtx { Tile* t; int kind; };
INT_PTR CALLBACK FactoryProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    static FactoryCtx* F;
    switch (m) {
    case WM_INITDIALOG: {
        F = (FactoryCtx*)l;
        HWND cb = GetDlgItem(d, 6000); int last = F->kind == 6 ? 20 : 16, cur = F->kind == 6 ? F->t->rt_a6 : F->t->rt_a8;
        for (int i = 1; i <= last; ++i) SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)productName(F->kind, i));
        SendMessageA(cb, CB_SETCURSEL, cur >= 1 && cur <= last ? cur - 1 : last - 1, 0);
        SetDlgItemTextA(d, 6008, typeDisplayName(F->t->bldType));
        char b[64]; snprintf(b, sizeof b, "%d per %d turns", F->t->rt_aa, F->t->rt_ac); SetDlgItemTextA(d, 6002, b);
        SetDlgItemTextA(d, 6003, (F->t->w1a & 1) ? "Staffed" : "No life support");
        SetDlgItemTextA(d, 6004, F->t->state == 5 ? "Operational" : "Idle");
        SetDlgItemTextA(d, 6009, "Normal"); SetDlgItemTextA(d, 6010, (F->t->w1a & 2) ? "OK" : "No power");
        RECT r, o; GetWindowRect(d, &r); GetWindowRect(opOwner(d), &o);
        SetWindowPos(d, nullptr, o.left + ((o.right - o.left) - (r.right - r.left)) / 2, o.top + ((o.bottom - o.top) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        return TRUE; }
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) { int sel = (int)SendDlgItemMessageA(d, 6000, CB_GETCURSEL, 0, 0); if (sel >= 0) setFactoryProduction(*F->t, F->kind, sel + 1); EndDialog(d, 1); return TRUE; }
        if (LOWORD(w) == IDCANCEL) { EndDialog(d, 0); return TRUE; }
    }
    return FALSE;
}
void factoryDialog(HWND hwnd, Tile& t) {
    FactoryCtx fc{ &t, (t.bldType == 91 || t.bldType == 92) ? 7 : 6 };
    if (DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4001), hwnd, FactoryProc, (LPARAM)&fc) == 1)
        addLog(std::string(typeDisplayName(t.bldType)) + ": producing " + productName(fc.kind, fc.kind == 6 ? t.rt_a6 : t.rt_a8));
}

std::string savesDir() {
    char docs[MAX_PATH] = {}; SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, docs);
    std::string d = std::string(docs) + "\\Outpost Saves"; CreateDirectoryA(d.c_str(), nullptr); return d;
}

void saveDialog(HWND hwnd) {
    if (!G.world) return;
    char file[MAX_PATH] = "MYCOLONY.OPS"; std::string dir = savesDir();
    OPENFILENAMEA of = { sizeof of }; of.hwndOwner = hwnd; of.lpstrFilter = "Outpost saved games (*.OPS)\0*.OPS\0";
    of.lpstrFile = file; of.nMaxFile = MAX_PATH; of.lpstrInitialDir = dir.c_str(); of.lpstrDefExt = "OPS"; of.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameA(&of)) return;
    std::string err;
    if (saveWorld(*G.world, G.source, file, &err, G.ctx->preserveHiddenDeposits)) addLog(std::string("Saved ") + file); else addLog("Save failed: " + err);
}

void openDialog(HWND hwnd) {
    char file[MAX_PATH] = {};
    OPENFILENAMEA of = { sizeof of }; of.hwndOwner = hwnd; of.lpstrFilter = "Outpost saved games (*.OPS)\0*.OPS\0All files\0*.*\0";
    of.lpstrFile = file; of.nMaxFile = MAX_PATH; of.lpstrInitialDir = G.gameDir.c_str(); of.Flags = OFN_FILEMUSTEXIST;
    if (GetOpenFileNameA(&of)) { G.gameDir = dirOf(file); G.tables = BldgTables(); loadGame(file); }
}

void frameCommand(int cmd);

int naturalTerrainCb(int a, int b, int level) { int t = G.lib->siteTerrain(gSiteIndex, a, b, level); return t ? t : (level > 0 ? 7 : 1); }

// the current colony (sub 0x2f +0x24, saved in section 02): set by clicking a player cell (FUN_1010_ecc6) and by founding
// a colony (FUN_1010_ed22); the first player colony when unset
Colony* playerColony() {
    if (!G.world) return nullptr;
    if (G.index) if (Colony* c = G.index->colony(G.world->game.playerColonyId)) if (c->hdr.v4 == G.world->game.playerColonyId && c->colonyId == 0x8000001) return c;
    for (auto& c : G.world->colonies) if (c.colonyId == 0x8000001) return &c;
    return G.world->colonies.empty() ? nullptr : &G.world->colonies[0];
}

// Dialog kind 4 "Select Dig Direction" (C_1038_ca6c, template 4024, modal via FUN_1020_de32): radios 4012..4016 ->
// mode 1..5, Self-Destruct 4046 -> mode 6 (voice 0xac add32.wav). Returns 0 when cancelled.
int gDigGround = 0;
INT_PTR CALLBACK DigDirProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG:
        centreOn(d, gFrame);
        EnableWindow(GetDlgItem(d, 4046), TRUE);
        if (gDigGround == 4) for (int id = 4012; id <= 4016; ++id) EnableWindow(GetDlgItem(d, id), FALSE);   // surface rock: self-destruct only
        else CheckRadioButton(d, 4012, 4016, 4012);
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: for (int id = 4012; id <= 4016; ++id) if (IsDlgButtonChecked(d, id)) { EndDialog(d, id - 4011); return TRUE; } EndDialog(d, 0); return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        case 4046: media::playVoice(0xac); EndDialog(d, 6); return TRUE;
        }
    }
    return FALSE;
}
int chooseDigMode(int ground) { gDigGround = ground; return (int)DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4024), gFrame, DigDirProc, 0); }

void applyToolAt(int a, int b, int command = 0);

// Result of the last applyToolAt: the original's DAT_1050_0310 message (0 = done)
int gLastToolResult = 0; std::string gLastToolMessage;
void applyToolAt(int a, int b, int command) {
    gLastToolResult = 0; gLastToolMessage.clear();
    if (gTool == 10 && G.world && G.world->game.generated && G.world->game.playerColonyId == 0) {   // the Seed Factory landing
        int32_t site = G.world->landingSites.empty() ? 0 : G.world->landingSites[std::min<size_t>(gActiveSite, G.world->landingSites.size() - 1)].hdr.v4;
        int r = canPlaceSeed(*G.ctx, site, a, b, naturalTerrainCb);
        if (r != ACT_OK || G.level != 0) { char msg[200]; snprintf(msg, sizeof msg, actionMessage(r ? r : ACT_BAD_TERRAIN), 0); gLastToolResult = r ? r : ACT_BAD_TERRAIN; gLastToolMessage = msg; MessageBoxA(gFrame, msg, "Outpost", MB_OK | MB_ICONEXCLAMATION); return; }
        placeSeed(*G.ctx, site, a, b, naturalTerrainCb); gActiveSite = 0; msPruneSitePanes();
        G.index->build(*G.world); indexCells(); gTool = 0;
        addLog("Seed Factory landed at " + std::to_string(a) + "," + std::to_string(b) + ". Run turns to deploy the colony base.");
        return;
    }
    Colony* col = playerColony(); if (!col) return;
    if (gTool == 62 || gTool == 65 || gTool == 18 || gTool == 19) {   // landers / ship buildings from the placeable list
        int r = placeLander(*G.ctx, *col, gTool, a, b, G.level, naturalTerrainCb);
        char msg[200]; snprintf(msg, sizeof msg, r == 1717 ? "Landers must be placed within 5 spaces of the Seed Factory." : actionMessage(r), 0);
        gLastToolResult = r; if (r) gLastToolMessage = msg;
        addLog(std::string(typeDisplayName(gTool)) + " at " + std::to_string(a) + "," + std::to_string(b) + ": " + (r == ACT_OK ? std::string("landing") : std::string(msg)));
        G.index->build(*G.world); indexCells(); return;
    }
    if (gTool > 9 && (typeSetContains(gTool, TS_Police) || typeSetContains(gTool, TS_UGPolice))) {   // Tile_Cops_x4_wndProc 1020:d460: ask Benevolent / Hostile once the placement itself is valid
        ActionCheck chk = canPlaceBuilding(*G.ctx, *col, gTool, a, b, G.level, naturalTerrainCb);
        if (chk.result == ACT_OK) command = policePlacementMode(gFrame);
    }
    ActionCheck r = gTool == -1 ? bulldoze(*G.ctx, *col, a, b, G.level, naturalTerrainCb, confirmDoze)
                  : gTool == -2 ? roboMine(*G.ctx, *col, a, b, G.level, naturalTerrainCb)
                  : gTool == -3 ? roboDig(*G.ctx, *col, a, b, G.level, naturalTerrainCb, chooseDigMode)
                                : placeBuilding(*G.ctx, *col, gTool, a, b, G.level, naturalTerrainCb, command);
    char msg[200]; snprintf(msg, sizeof msg, actionMessage(r.result), r.extra);
    gLastToolResult = r.result; if (r.result) gLastToolMessage = msg;
    std::string what = gTool == -1 ? "Bulldoze" : gTool == -2 ? "RoboMiner" : gTool == -3 ? "RoboDigger" : typeDisplayName(gTool);
    addLog(what + " at " + std::to_string(a) + "," + std::to_string(b) + ": " + (r.result == ACT_OK ? std::string("ordered") : std::string(msg)));
    indexCells();
}

// Play a chain of movie screens the way the frame does it: each movie screen (C_1018_6c66) posts its "next" command
// when it ends, and the frame (FUN_1008_0c60) maps that command to the next screen. Stops at the first screen that is
// not a movie (story slides and menus are not reproduced yet). Window 11 starts mars.mid first (FUN_1008_15d4).
void playScreenChain(HWND hwnd, int windowId) {
    media::beginMovieOverlay(hwnd);                                   // one black movie window for the whole chain (no flicker through to the game between videos)
    for (int guard = 0; guard < 32; ++guard) {
        const opgfx::MovieScreen* ms = media::movieScreen(windowId); if (!ms) break;
        if (windowId == 11) media::playAsset(467);
        if (!media::playMovie(hwnd, ms->movie, ms->sound)) break;
        int next = 0; for (int i = 0; i < opgfx::kFrameCommandCount; ++i) if (opgfx::kFrameCommands[i].command == ms->nextCommand) next = opgfx::kFrameCommands[i].windowId;
        if (!next) break;
        windowId = next;
    }
    media::endMovieOverlay();
}

// ======================= Window 8, the original main screen (catalog/main_screen_map.md) =======================
// One 640x480 layout centred in the map window: the corridor backdrop (1020:9364), a 6x6 isometric view around the
// active site view's centre (layer 3), the scroll arrows + NORTH (layer 1), the Turn button with its counter (layer 2),
// the A.I. button (layer 4) and the level picture; floating Planet / Tile Properties / Site windows.
struct MainScreen {
    int cx = 3, cy = 3;                   // view centre on the site (SiteView +0x30/+0x32)
    int turnFrame = 0; bool turnAnim = false; bool counterShown = true;
    int placeType = 0;                    // window 8 +0x10c; mouse mode 2 while non-zero
    HWND planet = nullptr, tiles = nullptr, site = nullptr, list = nullptr;
    struct SitePane {
        HWND window = nullptr;
        int32_t siteId = 0;              // bind by id: landing prunes/reorders the site's vector
        int cx = 3, cy = 3, level = 0;
        bool elevation = false;
    } sitePanes[4];                     // FUN_1018_17f0 / DS:3962: four independent view slots
    std::vector<int> items; int item = 0;
    int planetFrame = 0; int planetMode = 4;   // sub 0x2d +0x24 / +0x6a (4 = rotate backwards, 2 = stopped)
    bool siteElev = false;
    HCURSOR placeCursor = nullptr;
    bool routePick = false; HCURSOR goHereCursor = nullptr;   // mode 3: truck-route pick (+0xf2 = cursor 415 "GO HERE")
    bool siteChosen = false;              // landing stage only: a landing-site marker of the Planet window has been clicked (a site is attached to the main view)
} MS;
POINT msOff(HWND h) { RECT r; GetClientRect(h, &r); return { std::max(0L, (r.right - 640) / 2), std::max(0L, (r.bottom - 480) / 2) }; }
LandingSite* msSite() { return G.world && !G.world->landingSites.empty() ? &G.world->landingSites[std::min<size_t>(gActiveSite, G.world->landingSites.size() - 1)] : nullptr; }
// MainScreenPainter (ctor 1020:62e0) creates layers 1..3 (arrows + NORTH, Turn button + counter, level picture + map) switched OFF; only layer 4 (the
// A.I. button) is on, and the backdrop is painted only once a site is attached to the main view. Before the landing the player clicks a landing-site
// marker on the Planet window (1020:1294 -> notify 2): that attaches the site (layers 2 / 3 / 1 on, notifications 4..7) and sends cmd 0xf0, which creates the
// Tile Properties window. A game that already has a colony has its site attached from the start (load-game centring FUN_1018_179e).
bool msLandingPick() { return G.world && G.world->game.generated && G.world->game.playerColonyId == 0 && !MS.siteChosen; }
bool msSiteAttached() { return msSite() && !msLandingPick(); }
int msMaxLevel() { LandingSite* s = msSite(); return s ? std::clamp<int>(s->v1c, 0, 4) : 0; }
void msClamp() {                                                       // FUN_1018_0b1e
    LandingSite* s = msSite(); int w = s ? s->pos.a : 300, h = s ? s->pos.b : 150;
    MS.cx = std::clamp(MS.cx, 3, std::max(3, w - 3)); MS.cy = std::clamp(MS.cy, 3, std::max(3, h - 3));
}
void msCentreOnColony() {                                              // FUN_1018_179e: load-game centring
    if (!G.world) return;
    Colony* c = nullptr; for (auto& col : G.world->colonies) if (col.colonyId == 0x8000001) { c = &col; break; }
    MapCell* m = c ? G.index->cell(c->v10) : nullptr;
    if (m) { MS.cx = m->pos.a; MS.cy = m->pos.b; }
    else if (LandingSite* s = msSite()) { MS.cx = s->pos.a / 2; MS.cy = s->pos.b / 2; }
    msClamp();
}
void msRefreshPanes();
void msCreatePanes();
bool msOpenSitePane(int siteIndex);
void msActivateSitePane(HWND pane);
MainScreen::SitePane* msSitePane(HWND window) {
    for (auto& pane : MS.sitePanes) if (pane.window == window && window) return &pane;
    return nullptr;
}
LandingSite* msSiteById(int32_t id) {
    if (G.world) for (auto& site : G.world->landingSites) if (site.hdr.v4 == id) return &site;
    return nullptr;
}
// the type to draw for a cell of the view (Tile_vslot5 for tiles; natural ground otherwise, UG codes 7/8/9 -> 6/7/8)
int msCellType(int a, int b, int level, int* state = nullptr, MapCell** cellOut = nullptr) {
    auto it = gCellAt.find({ a, b, level });
    if (it != gCellAt.end()) {
        MapCell* m = it->second; Tile* t = G.index->tile(m->v16); if (cellOut) *cellOut = m;
        if (state) *state = t ? t->state : 0;
        if (!t) { int g = m->v14; return level > 0 ? (g == 6 ? 9 : g == 7 ? 6 : g == 8 ? 7 : g == 9 ? 8 : g) : g; }
        return tileDrawType(*t);
    }
    int n = G.lib->siteTerrain(gSiteIndex, a, b, level); if (!n) n = level > 0 ? 7 : 1;
    return level > 0 ? (n == 7 ? 6 : n == 8 ? 7 : 8) : n;
}
const opgfx::Surface* msImage(int id) {                                // ResLibr images, cached
    static std::map<int, opgfx::Surface> cache;
    auto it = cache.find(id); if (it != cache.end()) return it->second.w ? &it->second : nullptr;
    auto& slot = cache[id]; slot = G.lib->image(id); return slot.w ? &slot : nullptr;
}
void msHline(int x0, int x1, int y, uint8_t c) { if (y < 0 || y >= BB.h) return; for (int x = std::max(0, x0); x <= std::min(BB.w - 1, x1); ++x) BB.bits[(size_t)y * BB.stride + x] = c; }
void msVline(int x, int y0, int y1, uint8_t c) { if (x < 0 || x >= BB.w) return; for (int y = std::max(0, y0); y <= std::min(BB.h - 1, y1); ++y) BB.bits[(size_t)y * BB.stride + x] = c; }
void msFill(int y0, int y1, uint8_t c) { for (int y = std::max(0, y0); y <= std::min(BB.h - 1, y1); ++y) memset(BB.bits + (size_t)y * BB.stride, c, BB.w); }
// sprite position of view cell (i, j): x = (i-j)*53 + 267, y = (i+j)*23 + 185 (+ 47 - h), hit box (x+32, y+10)-(x+82, y+35)
void msCellPos(POINT off, int i, int j, int& x, int& yb) { x = (i - j) * 53 + 267 + off.x; yb = (i + j) * 23 + 185 + off.y; }
const RECT kArrowRect[4] = { { 433, 224, 433 + 58, 224 + 28 }, { 114, 378, 114 + 58, 378 + 28 }, { 147, 222, 147 + 58, 222 + 28 }, { 474, 375, 474 + 58, 375 + 28 } };
const RECT kTurnRect = { 540, 405, 540 + 65, 405 + 36 }, kAiRect = { 1, 405, 1 + 70, 405 + 70 };

// backdrop 1020:9364 (the corridor painter base C_1020_96c8, shared by the main screen and the Ship Configuration screen): bands + mirrored
// horizontal lines, black centre band, four pairs of posts
void msBackdrop(const POINT& off) {
    static const int Y[20] = { 9, 44, 73, 94, 111, 124, 135, 144, 152, 159, 320, 326, 334, 343, 354, 367, 384, 405, 434, 470 };
    static const uint8_t pen[10] = { 0x21, 0x21, 0x21, 0x21, 0x1f, 0x1d, 0x1c, 0x1b, 0x1b, 0x1b }, band[10] = { 0x4f, 0x4f, 0x4e, 0x4d, 0x4c, 0x4c, 0x4b, 0x4b, 0x4a, 0x4a };
    static const uint8_t postPen[4] = { 0x41, 0x3f, 0x3c, 0x3a }; static const int postX[8] = { 25, 83, 122, 148, 494, 519, 558, 615 }, postIdx[4] = { 2, 4, 6, 8 };
    BB.clear(band[0]);
    msFill(off.y + 160, off.y + 320, 0);
    for (int i = 0; i < 9; ++i) { msFill(off.y + Y[i] + 1, off.y + Y[i + 1] - 1, band[i + 1]); msFill(off.y + Y[18 - i] + 1, off.y + Y[19 - i] - 1, band[i + 1]); }
    for (int i = 9; i >= 0; --i) { msHline(0, BB.w - 1, off.y + Y[i], pen[i]); msHline(0, BB.w - 1, off.y + Y[19 - i], pen[i]); }
    for (int i = 0; i < 4; ++i) { msVline(off.x + postX[i], off.y + Y[postIdx[i]], off.y + Y[19 - postIdx[i]], postPen[i]); msVline(off.x + postX[7 - i], off.y + Y[postIdx[i]], off.y + Y[19 - postIdx[i]], postPen[i]); }
}
// ---- Ship Configuration screen (win 3, C_1018_ebd0): its painter C_1020_01cc (FUN_1018_ec74, paint 1020:0000) draws the corridor backdrop,
// then the ship 650.bmp (image 4, 330 x 440) at the 640x480 origin + (305, 8) (= 640 - 330 - 5, 8; measured on Kyle's capture of the original),
// then the pods of sub 0x28's table DS:0x0ed4 - six slots of {flag, count, 20 x {dx, dy, image}}: a slot with flag 0 draws the entries
// 0..count (the 3rd and 4th Colonist Lander (slot 0) / Cargo Lander (slot 3) add a pod each), a slot with flag 1 draws the entry [count]
// only (slot 1: the satellites, entry = total / 2 + 1 capped at 5, at 4 with a Geological Probe aboard; slot 2: Communications
// Satellites, count / 2 + 1 capped at 5; slot 4: a Geological Probe; slot 5: three or more). C_1038_99a2_m2a32 (1010:2a32) is the report's
// update per changed item, which ends in Subsystem_Notify(0xc) = a repaint. ----
struct PodEntry { int dx, dy, img; };
struct PodSlot { bool single; int count; std::vector<PodEntry> e; };
PodSlot gPods[6] = {
    { false, 2, { {0,0,0}, {0,0,0}, {0,0,0}, {81,155,86}, {126,155,87} } },
    { true, 0, { {0,0,0}, {168,245,88}, {106,245,89}, {106,245,90}, {63,245,91}, {63,245,92} } },
    { true, 0, { {0,0,0}, {162,276,94}, {89,276,95}, {89,276,96}, {89,276,97}, {89,276,98} } },
    { false, 2, { {0,0,0}, {0,0,0}, {0,0,0}, {69,309,100}, {69,309,101} } },
    { true, 0, { {0,0,0}, {122,245,93} } },
    { true, 0, { {0,0,0}, {146,279,99} } },
};
int gSatAboard[4] = { 0, 0, 0, 0 };                                    // sub 0x28 +0x20 / +0x22 / +0x24 / +0x26 (Solar, -, Weather, Orbital Observer)
void shipCompose(int k, int n) {                                       // C_1038_99a2_m2a32: report item k (table DS:0x5a70 order) now counts n
    int slot;
    switch (k) {
    case 3: slot = 0; break;                                           // Colonist Lander
    case 4: slot = 3; break;                                           // Cargo Lander
    case 7: gSatAboard[0] = n; slot = 1; break;                        // Solar Satellite
    case 10: gSatAboard[2] = n; slot = 1; break;                       // Weather Satellite
    case 13: gSatAboard[3] = n; slot = 1; break;                       // Orbital Observer
    case 9: gPods[4].count = n >= 1; gPods[5].count = n >= 3; slot = 1; break;   // Geological Probe (DS:0x10c6 / 0x1142), then the satellites' cap
    case 12: slot = 2; break;                                          // Communications Satellite
    default: return;
    }
    if (slot == 1 || slot == 2) {
        if (slot == 1) n = gSatAboard[0] + gSatAboard[1] + gSatAboard[2] + gSatAboard[3];
        if (n) { n = n / 2 + 1; if (n > 5) n = 5; if (slot == 1 && gPods[4].count && n > 4) n = 4; }
    }
    gPods[slot].count = n;
    if (gFrame) {                                                      // Subsystem_Notify(0xc): only the ship picture changes
        POINT off = msOff(gFrame);                                     // 650.bmp at the 640x480 origin + (305, 8), 330 x 440 - every pod image lies inside it
        RECT r = { off.x + 305, off.y + 8, off.x + 305 + 330, off.y + 8 + 440 };
        InvalidateRect(gFrame, &r, FALSE);
    }
}
void shipRender(HWND h) {
    POINT off = msOff(h); msBackdrop(off);
    const opgfx::Surface* ship = msImage(4); if (!ship) return;
    int sx = off.x + 305, sy = off.y + 8;
    BB.put(*ship, sx, sy, -1);
    for (const PodSlot& p : gPods) {
        if (!p.single) { for (int i = 0; i <= p.count && i < (int)p.e.size(); ++i) if (p.e[i].img) if (auto* im = msImage(p.e[i].img)) BB.put(*im, sx + p.e[i].dx, sy + p.e[i].dy); }
        else if (p.count > 0 && p.count < (int)p.e.size() && p.e[p.count].img) if (auto* im = msImage(p.e[p.count].img)) BB.put(*im, sx + p.e[p.count].dx, sy + p.e[p.count].dy);
    }
}
void msRender(HWND h) {
    POINT off = msOff(h);
    if (!G.world || !msSiteAttached()) { BB.clear(0); if (auto* ai = msImage(424)) BB.put(*ai, off.x + 1, off.y + 405); return; }   // layer 4 only, no backdrop
    msBackdrop(off);
    // C_1020_67c2_load (1020:650c) paints the visible layers in index order, so the arrows + NORTH (1) and the Turn button (2) go under the map (3)
    // layer 1: arrows and NORTH
    static const int arrowImg[4] = { 108, 104, 102, 106 };
    for (int k = 0; k < 4; ++k) if (auto* a = msImage(arrowImg[k])) BB.put(*a, off.x + kArrowRect[k].left, off.y + kArrowRect[k].top);
    if (auto* n = msImage(461)) BB.put(*n, off.x + 509, off.y + 253);
    // layer 2: the Turn button (earth + moon frames 143..152) and the turn counter
    if (auto* t = msImage(143 + std::clamp(MS.turnFrame, 0, 9))) BB.put(*t, off.x + 540, off.y + 405);
    // layer 3: level picture and the 6x6 view, back to front
    for (auto& kv : gTileAnim) kv.second.drawn = false;
    if (auto* lv = msImage(462 + std::clamp(G.level, 0, 4))) BB.put(*lv, off.x + 5, off.y + 265);
    int x0 = MS.cx - 3, y0 = MS.cy - 3;
    for (int sum = 0; sum <= 10; ++sum) for (int i = 0; i < 6; ++i) { int j = sum - i; if (j < 0 || j > 5) continue;
        if (G.level > 0 && !gCellAt.count({ x0 + i, y0 + j, G.level })) continue;   // FUN_1030_62e4: underground, a position without a cell has no sprite
        int st = 0; int type = msCellType(x0 + i, y0 + j, G.level, &st);
        int x, yb; msCellPos(off, i, j, x, yb);
        const opgfx::Surface* spr = (type >= 1 && type <= 9) ? spriteFor(type, true) : spriteFor(type, false);
        if (spr) { BB.put(*spr, x, yb + 47 - spr->h); drawTileFrame({ x0 + i, y0 + j, G.level }, type, x, yb + 47 - spr->h); } else BB.diamond(x + 53, yb + 23, 0x48, 0x0f);
    }
    // layer 4: the A.I. button
    if (auto* ai = msImage(424)) BB.put(*ai, off.x + 1, off.y + 405);
}
void msPaint(HWND h, HDC dc) {
    msRender(h);
    BitBlt(dc, 0, 0, BB.w, BB.h, BB.dc, 0, 0, SRCCOPY);
    if (G.world && msSiteAttached()) {                               // turn counter "%03ld" in PALETTEINDEX(0x25) at (556, 438)
        POINT off = msOff(h); char b[16]; snprintf(b, sizeof b, "%03ld", (long)G.world->turnCounter);
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(BB.pal[0x25].r, BB.pal[0x25].g, BB.pal[0x25].b));
        HFONT f = CreateFontA(-14, 0, 0, 0, FW_BOLD, 0, 0, 0, ANSI_CHARSET, 0, 0, NONANTIALIASED_QUALITY, 0, "Arial"); HFONT of = (HFONT)SelectObject(dc, f);
        TextOutA(dc, off.x + 556, off.y + 438, b, (int)strlen(b)); SelectObject(dc, of); DeleteObject(f);
    }
}
// MainScreen_HitTestTile: the view cell under (x, y), or false
bool msHitCell(HWND h, int x, int y, int& a, int& b) {
    if (!msSiteAttached()) return false;
    POINT off = msOff(h);
    for (int i = 0; i < 6; ++i) for (int j = 0; j < 6; ++j) { int sx, yb; msCellPos(off, i, j, sx, yb);
        if (G.level > 0 && !gCellAt.count({ MS.cx - 3 + i, MS.cy - 3 + j, G.level })) continue;   // no sprite there underground
        int dx = std::abs(x - (sx + 53)), dy = std::abs(y - (yb + 24));            // the cell's floor diamond: 107 x 46, drawn with its bottom at yb + 47 (msRender), so centred at (+53, +24)
        if (dx * 23 + dy * 53 <= 53 * 23) { a = MS.cx - 3 + i; b = MS.cy - 3 + j; return true; } }
    return false;
}
// MainScreen_HitTestTile (1020:5856): the sprite under the point - the drawn picture, not the floor diamond: a building rises above its
// floor tile. The cells are tested front to back (the reverse of the paint order), the first sprite with a visible pixel there wins.
bool msHitSprite(HWND h, int x, int y, int& a, int& b) {
    if (!msSiteAttached()) return false;
    POINT off = msOff(h);
    for (int sum = 10; sum >= 0; --sum) for (int i = 5; i >= 0; --i) { int j = sum - i; if (j < 0 || j > 5) continue;
        if (G.level > 0 && !gCellAt.count({ MS.cx - 3 + i, MS.cy - 3 + j, G.level })) continue;
        int sx, yb; msCellPos(off, i, j, sx, yb);
        int type = msCellType(MS.cx - 3 + i, MS.cy - 3 + j, G.level);
        const opgfx::Surface* spr = (type >= 1 && type <= 9) ? spriteFor(type, true) : spriteFor(type, false);
        if (spr) { int px = x - sx, py = y - (yb + 47 - spr->h);
            if (px >= 0 && py >= 0 && px < spr->w && py < spr->h && spr->at(px, py) != 0xff) { a = MS.cx - 3 + i; b = MS.cy - 3 + j; return true; } }
        else { int dx = std::abs(x - (sx + 53)), dy = std::abs(y - (yb + 24)); if (dx * 23 + dy * 53 <= 53 * 23) { a = MS.cx - 3 + i; b = MS.cy - 3 + j; return true; } } }   // no picture: the floor diamond
    return false;
}
void msSetLevel(int n);
// After the view is rebuilt (site view notifications 4..7 -> C_1020_67c2_addListener 1020:65cc): if it holds no sprite (FUN_1018_255e == 0,
// i.e. an underground level with no cell in the 6x6 window - FUN_1030_62e4 returns nothing) the frame gets cmd 0x69: back to the surface.
bool msViewEmpty() {
    if (G.level == 0 || !G.world) return false;
    for (int i = 0; i < 6; ++i) for (int j = 0; j < 6; ++j) if (gCellAt.count({ MS.cx - 3 + i, MS.cy - 3 + j, G.level })) return false;
    return true;
}
void msCheckView() { if (msViewEmpty()) msSetLevel(0); }
void msScroll(int dx, int dy) { MS.cx += dx; MS.cy += dy; msClamp(); msCheckView(); InvalidateRect(gMap, nullptr, FALSE); if (MS.site) InvalidateRect(MS.site, nullptr, FALSE); }
static HWND gRoutingDlg = nullptr;                                     // the open Routing (Transit Information) window
// the Routing window's pass-through (see routingPassThrough): mouse input on the map's scroll arrows and in the Site window
bool msRouteNavInput(HWND hwnd, const MSG& m, bool) {
    bool mouse = m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST; if (!mouse || !msSiteAttached()) return false;
    if (msSitePane(hwnd)) return true;
    if (hwnd != gMap) return false;
    POINT off = msOff(gMap); POINT p = { (short)LOWORD(m.lParam) - off.x, (short)HIWORD(m.lParam) - off.y };
    for (int k = 0; k < 4; ++k) if (PtInRect(&kArrowRect[k], p)) return true;
    return false;
}
void msSetLevel(int n) {                                               // MainScreen_SetLevel
    if (n < 0 || n > msMaxLevel()) return;
    G.level = n; MS.placeType = 0; msRefreshPanes(); InvalidateRect(gMap, nullptr, FALSE);
    msCheckView();
}
// the build list of the Tile Properties window (FUN_1030_82f0): what the colony can place on this level
void msFillList();
void msBuildItems() {
    int prev = !MS.items.empty() && MS.item >= 0 && MS.item < (int)MS.items.size() ? MS.items[MS.item] : 0;   // the building the picker was on
    MS.items.clear(); if (!G.world) return;
    GameState& g = G.world->game;
    bool ug = G.level > 0;
    if (g.generated && g.playerColonyId == 0) { MS.items.push_back(10); }    // FUN_1028_d078: no colony yet - the Seed lander
    else MS.items = opsim::buildOptions(*G.ctx, playerColony(), ug ? 1 : 0);   // FUN_1030_8e3c: robot jobs, Command, landers; buildings only
                                                                                // once a Dozed cell touches a tube; affordable ones only
    { auto it = prev ? std::find(MS.items.begin(), MS.items.end(), prev) : MS.items.end(); if (it != MS.items.end()) MS.item = (int)(it - MS.items.begin()); }   // stay on the same building when it is still offered
    if (MS.item >= (int)MS.items.size()) MS.item = 0;
    msFillList();                                                       // an open list shows the new items too
}
// placement click (MainScreen_PlacementClick): one shot
void msPlace(int a, int b) {
    int t = MS.placeType; MS.placeType = 0; SetCursor(LoadCursor(nullptr, IDC_ARROW)); ReleaseCapture();
    gTool = t == 115 || t == 119 ? -1 : t == 116 || t == 120 ? -3 : t == 117 ? -2 : t;
    applyToolAt(a, b);
    gTool = 0;
    if (gLastToolResult && !gLastToolMessage.empty() && gLastToolResult != ACT_NO_ROBOT) {   // a robot job with no robot left is silently ignored, as the original (placement subsystem sub 5 +0xa == 0); the list is rebuilt below
        int v = gLastToolResult >= 0x6a7 && gLastToolResult <= 0x6b1 ? gLastToolResult - 0x608 : gLastToolResult == 0x6b8 ? 0xa5 : gLastToolResult == 0x6b4 ? 0xab : 0;
        if (v) media::playVoice(v);
        MessageBoxA(gFrame, gLastToolMessage.c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION);
    }
    msBuildItems(); msRefreshPanes(); InvalidateRect(gMap, nullptr, FALSE);
}
// the list / tree windows (winhost/listview.cpp): topic pickers and masters
void setupListViews() {
    lv::Host h; h.frame = gFrame;
    h.origin = []() { POINT o = msOff(gMap ? gMap : gFrame); ClientToScreen(gMap ? gMap : gFrame, &o); return o; };
    h.image = [](int id) { return G.lib->image(id); };
    h.pal = [](int i) { return RGB(BB.pal[i & 255].r, BB.pal[i & 255].g, BB.pal[i & 255].b); };
    h.str = [](int id) { return resString(id); };
    auto tech = []() -> ColonyTech* { if (!G.world) return nullptr; for (auto& s : G.world->sites) if (s.hdr.v4 == 0x8000001) return &s; return nullptr; };
    h.techState = [tech](int t) { ColonyTech* c = tech(); if (!c || t < 0 || t >= kTechCount) return 0; int v = c->tech[t]; return v < 0 ? v : std::max<int>(v, c->turns[t]); };   // ColonyTech_TopicState
    h.topicName = [](int t) { return std::string(t >= 0 && t < kTechCount && kResearchTopics[t].name ? kResearchTopics[t].name : ""); };
    h.labTopic = [](int32_t cell) { MapCell* m = G.index->cell(cell); Tile* t = m ? G.index->tile(m->v16) : nullptr; return t && !t->extra.empty() ? (int)t->extra[0] : 0; };
    h.setTopic = [](int32_t cell, int topic) {
        MapCell* m = G.index->cell(cell); Tile* t = m ? G.index->tile(m->v16) : nullptr; if (!t) return;
        opsim::labSetTopic(*G.world, *t, topic); refreshTileReports(); lv::refreshMasters();   // non-original: an open Master shows the new topic at once
        addLog(std::string(typeDisplayName(t->bldType)) + ": researching " + (topic == kTopicNone ? "nothing" : topic == kTopicPause ? "(paused)" : kResearchTopics[topic].name));
    };
    h.discoveryFlag = [tech](int i) { ColonyTech* c = tech(); return c && i >= 0 && i < 67 && c->blk116[i] != 0; };
    h.isQueued = [tech](int t) { ColonyTech* c = tech(); if (!c) return false; for (auto q : c->aiTopics) if (q == t) return true; return false; };   // ColonyTech_IsQueued
    h.queueAdd = [tech](int t) { ColonyTech* c = tech(); if (!c || t == kTopicNone || t == 1) return; for (auto& q : c->aiTopics) if (q == 0) { q = (int16_t)t; return; } };   // ColonyTech_QueueAdd
    h.discoveries = [](int32_t) { ReportContext rc; rc.world = G.world.get(); rc.ix = G.index.get(); rc.tables = &G.tables; rc.colony = playerColony(); showReport(gFrame, 4038, rc); };
    h.masterRows = [](bool labs) {                                    // MasterList_CollectRows (Sub33 / Sub34 RowFilter)
        std::vector<lv::MasterRow> rows;
        for (auto& c : G.world->colonies) {
            if (c.colonyId == 0x8000002) continue;
            for (auto& ref : c.refs0c) {
                MapCell* m = G.index->cell(ref.first); Tile* t = m ? G.index->tile(m->v16) : nullptr; if (!t) continue;
                bool ok = labs ? (typeSetContains(t->bldType, TS_HotLabs) || typeSetContains(t->bldType, TS_UGLabs))
                               : (typeSetContains(t->bldType, TS_Factories) || typeSetContains(t->bldType, TS_UGFactories));
                if (!ok) continue;
                lv::MasterRow r; r.colony = c.name; r.cell = m->hdr.v4;
                char b[96]; snprintf(b, sizeof b, "%s #%lu", typeDisplayName(t->bldType), (unsigned long)(t->hdr.v4 & 0xffffff)); r.name = b;   // FormatField 6008
                if (labs) { int tp = t->extra.empty() ? 0 : t->extra[0]; r.col2 = (tp <= 0 || tp == kTopicNone || tp == kTopicPause || tp >= kTechCount || !kResearchTopics[tp].name) ? "None" : kResearchTopics[tp].name; }   // 6026
                else r.col2 = typeSetContains(t->bldType, TS_UGFactories) ? productName(7, t->rt_a8) : productName(6, t->rt_a6);   // FUN_1010_ada6
                rows.push_back(r);
            }
        }
        return rows;
    };
    h.openBuildingReport = [](int32_t cell) { if (MapCell* m = G.index->cell(cell)) openTileReport(m, false); };
    lv::setHost(h);
}
void syncReports() {                                                  // the report manager's view of the game
    ReportContext rc; rc.world = G.world.get(); rc.ix = G.index.get(); rc.tables = &G.tables; rc.colony = playerColony();
    TileReportHost host; host.owner = gFrame;
    host.productChosen = [](Tile& t, int p) {                          // FUN_1010_ae92 kind 6: a Seed Factory set to Dozer / Digger / Miner / Truck after turn 50
        if (G.ctx && t.bldType == 14 && G.world->turnCounter > 50 && p >= 1 && p <= 4) G.ctx->post37(0xb, 0, 0, 1, 0);   // -> news kind 0xb (once): movies 190..194.flc
        lv::refreshMasters(); };                                       // non-original: an open Factory Master shows the new product
    host.origin = []() { POINT o = msOff(gMap ? gMap : gFrame); ClientToScreen(gMap ? gMap : gFrame, &o); return o; };
    host.storageRoom = [](const Tile& t) -> long {                     // 6179 Remaining: Storage FUN_1028_45e2 = 1000 - the cell's positive entries (478a); Warehouse FUN_1028_62c8 = 100 - the shelf's MU (67d4) while operational, else 0
        if (typeSetContains(t.bldType, TS_Storage)) { long used = 0; if (MapCell* m = G.index->cellOf(t)) for (auto& e : m->m22.e) if (e.first > 0) used += e.second; return 1000 - used; }
        if (t.state != 5) return 0; long used = 0; for (auto& it : t.items) if (it.size() > 4) used += it[4]; return used < 100 ? 100 - used : 0; };
    host.researchTopic = [](HWND, Tile& t) { if (MapCell* m = G.index->cellOf(t)) lv::openTopicPicker(m->pos.c == 0, m->hdr.v4); };   // level 0 -> Hot Lab picker (0x14), else UG (9)
    host.master = [](bool labs) { lv::openMaster(labs); };
    host.drawAsset = [](HDC dc, int id, int x, int y) { static std::map<int, opgfx::Surface> cache; auto it = cache.find(id); if (it == cache.end()) it = cache.emplace(id, G.lib->image(id)).first;
        if (!it->second.w) return false; drawPicture(dc, it->second, x, y); return true; };
    host.assetSize = [](int id) { opgfx::Surface s = G.lib->image(id); return SIZE{ s.w, s.h }; };
    host.pal = [](int i) { return RGB(BB.pal[i & 255].r, BB.pal[i & 255].g, BB.pal[i & 255].b); };
    setTileReportContext(rc, host);
    setupListViews();
}
// Dialog kind 9 "Change Level" (C_1038_e264, 4034): Down 6151 (checked) -> cmd 0x12f, Up 6150 -> 0x130
INT_PTR CALLBACK ChangeLevelProc(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) { centreOn(d, gFrame); CheckRadioButton(d, 6150, 6151, 6151); return TRUE; }
    if (m == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        int cmd = LOWORD(w) == IDOK ? (IsDlgButtonChecked(d, 6151) ? 0x12f : IsDlgButtonChecked(d, 6150) ? 0x130 : 0) : 0;
        DestroyWindow(d); if (cmd) SendMessageA(gFrame, WM_COMMAND, cmd, 0); return TRUE; }
    return FALSE;
}
void changeLevelDialog() { openKind(9, 4034, ChangeLevelProc); }
void msOpenBuilding(HWND h, MapCell* m, bool shift = false) {          // left click on a building: Reports_OpenForTile, else the level tiles
    Tile* t = m ? G.index->tile(m->v16) : nullptr; if (!t) return;
    syncReports();
    if (t->bldType != 71 && t->bldType != 106 && openTileReport(m, shift)) return;
    if (t->bldType == 71) {                                                                               // MainScreen_LevelTileClick 1020:5d56
        if (G.level == 0) { if (msMaxLevel() >= 1) msSetLevel(1); } else if (msMaxLevel() > G.level) changeLevelDialog(); return; }
    if (t->bldType == 106) { if (msMaxLevel() > G.level) changeLevelDialog(); else msSetLevel(G.level - 1); return; }
    (void)h;
}

// ---- floating panes: class "OutpostPane" (the original's VrMode/VrMode2 child views) ----
enum PaneKind { PANE_PLANET = 1, PANE_TILES = 2, PANE_SITE = 3 };
void paneBlit(HDC dc, const opgfx::Surface& s, int x, int y) { drawPicture(dc, s, x, y); }
// overlay `over` onto a copy of `base` (0xff transparent); when the two pictures carry different palettes the overlay's
// colours are mapped to the nearest entry of the base palette (the original realizes one palette for the whole view)
opgfx::Surface msCompose(const opgfx::Surface& base, const opgfx::Surface* over, int ox, int oy) {
    opgfx::Surface r = base; if (!over) return r;
    uint8_t lut[256]; bool same = !over->hasPal || !base.hasPal || memcmp(over->pal, base.pal, sizeof base.pal) == 0;
    for (int c = 0; c < 256; ++c) {
        if (same) { lut[c] = (uint8_t)c; continue; }
        int best = 0, bd = 1 << 30; const opgfx::Rgb& o = over->pal[c];
        for (int k = 0; k < 255; ++k) { const opgfx::Rgb& b = base.pal[k]; int d = (o.r - b.r) * (o.r - b.r) + (o.g - b.g) * (o.g - b.g) + (o.b - b.b) * (o.b - b.b); if (d < bd) { bd = d; best = k; } }
        lut[c] = (uint8_t)best;
    }
    for (int j = 0; j < over->h; ++j) for (int i = 0; i < over->w; ++i) { int x = ox + i, y = oy + j; if (x < 0 || y < 0 || x >= r.w || y >= r.h) continue; uint8_t v = over->at(i, j); if (v != 0xff) r.at(x, y) = lut[v]; }
    return r;
}
// FUN_1010_41d6: the rectangle of each landing site (index into world landingSites) on planet frame f, relative to the
// frame's origin (5,3); latitude band |lat|/5 (max 12), longitude step lon/22 + f, visible for steps 1..7 (2..7 on kind 9)
std::vector<std::pair<int, RECT>> msPlanetSiteRects(int f) {
    static const int T[13][16] = {
        {75,69,53,30,2,-26,-50,-67,-74,-71,-56,-34,-6,21,47,65},{74,68,53,29,2,-25,-49,-66,-73,-70,-56,-34,-6,21,46,64},{74,68,53,29,2,-25,-49,-66,-73,-70,-56,-34,-6,21,46,64},
        {73,67,52,29,2,-25,-49,-65,-72,-69,-55,-33,-6,21,45,63},{72,66,51,29,2,-24,-48,-64,-71,-68,-54,-33,-6,20,45,62},{70,64,50,28,2,-24,-47,-63,-69,-66,-53,-32,-6,20,43,61},
        {68,63,48,27,2,-23,-45,-61,-67,-64,-51,-31,-6,19,42,59},{66,61,47,26,2,-22,-44,-59,-65,-62,-50,-30,-6,19,41,57},{63,58,45,25,1,-21,-42,-56,-62,-59,-47,-28,-5,18,39,55},
        {60,55,43,24,1,-20,-40,-54,-59,-56,-45,-27,-5,17,37,52},{55,50,39,22,1,-19,-37,-49,-54,-52,-41,-25,-5,15,34,48},{50,46,35,20,1,-17,-33,-45,-49,-47,-37,-22,-4,14,31,43},
        {45,41,32,18,1,-15,-30,-40,-44,-42,-34,-20,-4,12,28,39} };
    std::vector<std::pair<int, RECT>> v; if (!G.world) return v;
    bool kind9 = false; for (auto& p : G.world->planets) if (p.hdr.v4 == G.world->game.planetId || G.world->planets.size() == 1) kind9 = p.sC == 9;
    for (size_t i = 0; i < G.world->landingSites.size(); ++i) {
        const opgfx::SiteMap* sm = nullptr; for (int k = 0; k < opgfx::kSiteMapCount; ++k) if (opgfx::kSiteMaps[k].site == G.world->landingSites[i].siteIndex) sm = &opgfx::kSiteMaps[k];
        if (!sm) continue;
        int lat = sm->p2, lon = sm->p1;
        int band = std::abs(lat) / 5; if (band > 12) { band = 12; lat = lat < 0 ? -60 : 60; }
        int rem = std::abs(lat) % 5; if (lat < 0) lat += rem > 2 ? rem - 5 : rem; else lat += rem < 3 ? -rem : 5 - rem;
        int step = (lon / 22 + f) % 16;
        if (step > (kind9 ? 1 : 0) && step < 8) { RECT r = { T[band][step] + 0x49, lat + 0x49, T[band][step] + 0x4e, lat + 0x4e }; v.push_back({ (int)i, r }); }
    }
    return v;
}

// Planet window client (157x172): plntrotb.bmp (417), the current frame of the planet (261+i) at (5,3), buttons at y 155
void paintPlanetPane(HDC dc) {
    const opgfx::Surface* bg = msImage(417); if (!bg) return;
    opgfx::Surface frame = G.lib->image(261 + (MS.planetFrame & 15));
    opgfx::Surface pic = msCompose(*bg, frame.w ? &frame : nullptr, 5, 3);
    // landing-site markers (FUN_1010_41d6 / 47d0): hollow 5x5 rectangles at the site's latitude / longitude for this frame
    pic.pal[0xfd] = { 0xfb, 0xd7, 0x77 };
    for (auto& r : msPlanetSiteRects(MS.planetFrame)) {
        for (int x = r.second.left; x <= r.second.right; ++x) for (int y : { (int)r.second.top, (int)r.second.bottom }) if (x + 5 >= 0 && x + 5 < pic.w && y + 3 >= 0 && y + 3 < pic.h) pic.at(x + 5, y + 3) = 0xfd;
        for (int y = r.second.top; y <= r.second.bottom; ++y) for (int x : { (int)r.second.left, (int)r.second.right }) if (x + 5 >= 0 && x + 5 < pic.w && y + 3 >= 0 && y + 3 < pic.h) pic.at(x + 5, y + 3) = 0xfd;
    }
    static const int btn[3][2] = { { 116, 31 }, { 118, 49 }, { 120, 119 } };
    for (auto& b : btn) if (auto* im = msImage(b[0])) pic = msCompose(pic, im, b[1], 155);
    paneBlit(dc, pic, 0, 0);
}
// Tile Properties client (132x125): 1tile.bmp (110), the item at (12,53), buttons 3000 (5), 3002 (35), 3001 (117) at y 105
void paintTilesPane(HDC dc) {
    const opgfx::Surface* bg = msImage(110); if (!bg) return;
    opgfx::Surface pic = *bg;
    std::copy(BB.pal, BB.pal + 256, pic.pal); pic.hasPal = true;      // the view's realized palette (game colours + the planet's ground)
    if (!MS.items.empty()) { int t = MS.items[MS.item]; const opgfx::Surface* spr = t <= 9 ? spriteFor(t, true) : spriteFor(t, false);
        if (spr) { opgfx::Surface sp = *spr; sp.hasPal = false; pic = msCompose(pic, &sp, 12, 53 + 47 - sp.h);
            if (tileAnimated(t)) if (const opgfx::Surface* f = G.lib->tileFrame(opgfx::kTileAnim[t].first)) { opgfx::Surface fr = *f; fr.hasPal = false; pic = msCompose(pic, &fr, 12 + opgfx::kTileFrameOffset[t].x, 53 + 47 - sp.h + opgfx::kTileFrameOffset[t].y); } } }   // FUN_1010_866c hands the picker a copy of the composite for the animated types; the first frame goes on it
    if (auto* im = msImage(124)) pic = msCompose(pic, im, 5, 105);
    if (auto* im = msImage(432)) pic = msCompose(pic, im, 35, 105);
    if (auto* im = msImage(126)) pic = msCompose(pic, im, 117, 105);
    paneBlit(dc, pic, 0, 0);
}
// Site window client (the 300x150 site picture): markers (FUN_1020_320e) and the green 6x6 view rectangle
void paintSitePane(HDC dc, HWND window) {
    auto* view = msSitePane(window); if (!view) return;
    LandingSite* s = msSiteById(view->siteId); if (!s) return;
    bool active = window == MS.site;
    int cx = active ? MS.cx : view->cx, cy = active ? MS.cy : view->cy;
    const opgfx::SiteMap* sm = nullptr; for (int i = 0; i < opgfx::kSiteMapCount; ++i) if (opgfx::kSiteMaps[i].site == s->siteIndex) sm = &opgfx::kSiteMaps[i];
    const opgfx::Surface* p = sm ? G.lib->file((active ? MS.siteElev : view->elevation) ? sm->terrain : sm->picture) : nullptr; if (!p) return;
    opgfx::Surface pic = *p;
    auto dot = [&](int x, int y, uint8_t c, int shape) {
        static const int tri[][2] = { {0,-2},{-1,-1},{0,-1},{1,-1},{-2,0},{-1,0},{0,0},{1,0},{2,0},{-3,1},{-2,1},{-1,1},{0,1},{1,1},{2,1},{3,1} };
        static const int dia[][2] = { {0,-2},{-1,-1},{0,-1},{1,-1},{-2,0},{-1,0},{0,0},{1,0},{2,0},{-1,1},{0,1},{1,1},{0,2} };
        static const int sq[][2] = { {-1,-1},{0,-1},{1,-1},{-1,0},{0,0},{1,0},{-1,1},{0,1},{1,1} };
        auto put = [&](int dx, int dy) { int X = x + dx, Y = y + dy; if (X >= 0 && Y >= 0 && X < pic.w && Y < pic.h) pic.at(X, Y) = c; };
        if (shape == 0) for (auto& d : tri) put(d[0], d[1]); else if (shape == 1) for (auto& d : dia) put(d[0], d[1]); else for (auto& d : sq) put(d[0], d[1]);
    };
    // FUN_1020_30be / 320e: the site's deposits (0xf9 diamond); one marker per colony at its seed / Command cell (FUN_1018_0dc6: the
    // player's colonies 0xfe square, the others 0xfc triangle - only once diplomatic relations with them are open, FUN_1008_dfa6);
    // the colonies' ActiveMines (FUN_1018_10c4, 0xfb diamond) and the ones in state 9 (FUN_1018_1346, 0xff diamond)
    for (auto& e : s->entries) dot(e.a, e.b, 0xf9, 1);
    bool observer = G.world->game.satDeployed[5] > 0;                 // Site window +0xa8 (ctor 1018:..): an Orbital Observer deployed (sub 9 code 0x88)
    for (auto& c : G.world->colonies) {
        MapCell* sc = G.index->cell(c.v10); if (!sc || sc->hdr.v8 != s->hdr.v4) continue;
        if (c.colonyId == 0x8000001) dot(sc->pos.a, sc->pos.b, 0xfe, 2);
        else if (observer || opsim::diploIsOpenByIds(*G.world, c.hdr.v4, 0x4000001)) dot(sc->pos.a, sc->pos.b, 0xfc, 0);
    }
    for (auto& c : G.world->colonies) for (auto& ref : c.refs0c) if (MapCell* m = G.index->cell(ref.first)) if (m->hdr.v8 == s->hdr.v4) if (Tile* t = G.index->tile(m->v16))
        if (typeSetContains(t->bldType, TS_ActiveMines)) dot(m->pos.a, m->pos.b, t->state == 9 ? 0xff : 0xfb, 1);
    // the view rectangle in pure green: put an exact green into a spare palette slot
    pic.pal[0xfd] = { 0, 255, 0 };
    for (int x = cx - 3; x <= cx + 3; ++x) { if (x >= 0 && x < pic.w) { if (cy - 3 >= 0) pic.at(x, cy - 3) = 0xfd; if (cy + 3 < pic.h) pic.at(x, cy + 3) = 0xfd; } }
    for (int y = cy - 3; y <= cy + 3; ++y) { if (y >= 0 && y < pic.h) { if (cx - 3 >= 0) pic.at(cx - 3, y) = 0xfd; if (cx + 3 < pic.w) pic.at(cx + 3, y) = 0xfd; } }
    paneBlit(dc, pic, 0, 0);
}
void msToggleList(HWND pane) {                                         // FUN_1020_6e98: the sorted list box 0x1797
    if (MS.list) { DestroyWindow(MS.list); MS.list = nullptr; return; }
    RECT r; GetClientRect(pane, &r);
    MS.list = CreateWindowA("LISTBOX", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER | LBS_NOTIFY | LBS_SORT | LBS_NOINTEGRALHEIGHT, 0, 0, r.right, r.bottom - 25, pane, (HMENU)0x1797, GetModuleHandleA(nullptr), nullptr);
    SendMessageA(MS.list, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), FALSE);
    msFillList(); SetFocus(MS.list);
}
void msFillList() {                                                    // the list box 0x1797 holds the current items (sorted), the selection follows MS.item
    if (!MS.list || !IsWindow(MS.list)) return;
    SendMessageA(MS.list, WM_SETREDRAW, FALSE, 0); SendMessageA(MS.list, LB_RESETCONTENT, 0, 0);
    int sel = -1;
    for (size_t i = 0; i < MS.items.size(); ++i) { int k = (int)SendMessageA(MS.list, LB_ADDSTRING, 0, (LPARAM)typeDisplayName(MS.items[i])); SendMessageA(MS.list, LB_SETITEMDATA, k, (LPARAM)i); }
    int n = (int)SendMessageA(MS.list, LB_GETCOUNT, 0, 0);
    for (int k = 0; k < n; ++k) if ((int)SendMessageA(MS.list, LB_GETITEMDATA, k, 0) == MS.item) { sel = k; break; }
    SendMessageA(MS.list, LB_SETCURSEL, sel, 0); SendMessageA(MS.list, WM_SETREDRAW, TRUE, 0); InvalidateRect(MS.list, nullptr, TRUE);
}
void msBeginPlacement() {                                              // MainScreen_BeginPlacement
    if (MS.items.empty()) return;
    MS.placeType = MS.items[MS.item];
    if (!MS.placeCursor) MS.placeCursor = LoadCursorA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(414));
    SetCursor(MS.placeCursor ? MS.placeCursor : LoadCursor(nullptr, IDC_CROSS)); SetCapture(gMap);
}
void msUpdateTilesCaption() { if (MS.tiles) SetWindowTextA(MS.tiles, MS.items.empty() ? resString(0x5a1).c_str() : typeDisplayName(MS.items[MS.item])); }
LRESULT CALLBACK PaneProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int kind = (int)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_SETFOCUS:
    case WM_NCLBUTTONDOWN:
        if (kind == PANE_SITE) msActivateSitePane(h);
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (IsIconic(h)) { RECT r; GetClientRect(h, &r); FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH)); }
        else if (kind == PANE_PLANET) paintPlanetPane(dc); else if (kind == PANE_TILES) paintTilesPane(dc); else if (kind == PANE_SITE) paintSitePane(dc, h);
        EndPaint(h, &ps); return 0; }
    case WM_TIMER: if (kind == PANE_PLANET && (MS.planetMode == 0 || MS.planetMode == 4)) { MS.planetFrame = (MS.planetFrame + (MS.planetMode == 0 ? 1 : 15)) & 15; RECT r = { 0, 0, 157, 154 }; InvalidateRect(h, &r, FALSE); } return 0;
    case WM_LBUTTONDOWN: {
        int x = (short)LOWORD(l), y = (short)HIWORD(l);
        if (kind == PANE_PLANET && y < 154 && G.world && G.world->game.playerColonyId == 0 && G.world->game.generated) {   // 1020:1294: pick a landing site
            for (auto& r : msPlanetSiteRects(MS.planetFrame)) { RECT rr = r.second; OffsetRect(&rr, 5, 3); InflateRect(&rr, 2, 2); POINT pt = { x, y };
                if (PtInRect(&rr, pt)) { if (msOpenSitePane(r.first)) msCreatePanes(); return 0; } }
        }
        if (kind == PANE_PLANET && y >= 155 && y < 170) {               // PlanetView_Button 1..3
            if (x >= 31 && x < 40) { MS.planetFrame = (MS.planetFrame + 1) & 15; MS.planetMode = 1; }
            else if (x >= 49 && x < 110) MS.planetMode = 2;
            else if (x >= 119 && x < 128) { MS.planetFrame = (MS.planetFrame + 15) & 15; MS.planetMode = 3; }
            InvalidateRect(h, nullptr, FALSE); return 0;
        }
        if (kind == PANE_TILES) {
            if (y >= 105 && y < 120) {
                if (x >= 5 && x < 13) { if (MS.list) { DestroyWindow(MS.list); MS.list = nullptr; } if (!MS.items.empty()) MS.item = (MS.item + (int)MS.items.size() - 1) % (int)MS.items.size(); }
                else if (x >= 117 && x < 125) { if (MS.list) { DestroyWindow(MS.list); MS.list = nullptr; } if (!MS.items.empty()) MS.item = (MS.item + 1) % (int)MS.items.size(); }
                else if (x >= 35 && x < 95) msToggleList(h);
                msUpdateTilesCaption(); InvalidateRect(h, nullptr, FALSE); return 0;
            }
            if (x >= 1 && x < 133 && y >= 1 && y < 100) { msBeginPlacement(); return 0; }   // cmd 0xef
            return 0;
        }
        if (kind == PANE_SITE) { msActivateSitePane(h); MS.cx = x; MS.cy = y; msClamp(); msCheckView();   // a view with no cell on this level drops back to the surface (as the arrows do)
            InvalidateRect(h, nullptr, FALSE); InvalidateRect(gMap, nullptr, FALSE); SetFocus(gMap); return 0; }
        return 0; }
    case WM_COMMAND:
        if (LOWORD(w) == 0x1797 && HIWORD(w) == LBN_DBLCLK) {
            int k = (int)SendMessageA(MS.list, LB_GETCURSEL, 0, 0); if (k >= 0) MS.item = (int)SendMessageA(MS.list, LB_GETITEMDATA, k, 0);
            DestroyWindow(MS.list); MS.list = nullptr; msUpdateTilesCaption(); InvalidateRect(h, nullptr, FALSE); msBeginPlacement(); return 0;
        }
        if (LOWORD(w) == 0x75 && kind == PANE_SITE) { msActivateSitePane(h); MS.siteElev = !MS.siteElev; InvalidateRect(h, nullptr, FALSE); return 0; }   // 117 Toggle elevation map
        if (LOWORD(w) == 302 && kind == PANE_SITE) { SendMessageA(h, WM_CLOSE, 0, 0); return 0; }
        if (LOWORD(w) == 0x12a) { PostMessageA(h, WM_SYSCOMMAND, 0xf012, 0); return 0; }                                        // 298 Move
        if (LOWORD(w) == 300) { ShowWindow(h, SW_MINIMIZE); return 0; }
        if (LOWORD(w) == 0x6f) { winHelp(h, 1, kind == PANE_PLANET ? 0x28 : kind == PANE_SITE ? 0x2a : 0x29); return 0; }   // the panes' Help: Planet Display / Site Map / Tile Picker
        break;
    case WM_CTLCOLORLISTBOX: if (LRESULT r = (LRESULT)theme::ctlColor(m, (HDC)w, (HWND)l)) return r; break;   // the Tile Picker list
    case WM_RBUTTONUP: {                                               // Shared_vslot24_1020_7ad2: the pane's own popup menu
        if (kind == PANE_SITE) msActivateSitePane(h);
        const char* menu = kind == PANE_PLANET ? "PCPOPMENU" : kind == PANE_TILES ? "TPPOPMENU" : "SCPOPMENU";
        HMENU mm = LoadMenuA(GetModuleHandleA(nullptr), menu); if (!mm) return 0;
        if (kind == PANE_SITE) EnableMenuItem(mm, 302, MF_BYCOMMAND | MF_ENABLED);
        POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; ClientToScreen(h, &pt);
        TrackPopupMenu(GetSubMenu(mm, 0), TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr); DestroyMenu(mm); return 0; }
    case WM_CLOSE:
        if (kind == PANE_SITE) {
            bool active = MS.site == h; DestroyWindow(h);
            if (active) for (auto& pane : MS.sitePanes) if (pane.window) { msActivateSitePane(pane.window); break; }
            return 0;
        }
        break;
    case WM_DESTROY:
        if (auto* pane = msSitePane(h)) { *pane = {}; if (MS.site == h) MS.site = nullptr; }
        if (kind == PANE_TILES) { MS.tiles = nullptr; MS.list = nullptr; }
        if (kind == PANE_PLANET) MS.planet = nullptr;
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
HWND msCreatePane(HWND parent, int kind, const char* title, const char* icon, int x, int y, int cw, int ch) {
    static bool reg = false; HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!reg) { WNDCLASSA wc = {}; wc.lpfnWndProc = PaneProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = "OutpostPane"; wc.style = CS_DBLCLKS; RegisterClassA(&wc); reg = true; }
    DWORD style = WS_CHILD | WS_CLIPSIBLINGS | WS_CAPTION | WS_VISIBLE;      // +0xac = 0x44c00000: no minimise box (Minimize is menu item 300)
    RECT r = { 0, 0, cw, ch }; AdjustWindowRect(&r, style, FALSE);
    POINT off = msOff(parent);
    HWND h = CreateWindowExA(0, "OutpostPane", title, style, off.x + x, off.y + y, r.right - r.left, r.bottom - r.top, parent, nullptr, inst, nullptr);
    SetWindowLongPtrA(h, GWLP_USERDATA, kind); theme::window(h);
    if (HICON ic = LoadIconA(inst, icon)) SendMessageA(h, WM_SETICON, ICON_BIG, (LPARAM)ic);
    return h;
}
// A Site subsystem owns its own centre/level/elevation and reactivates rather than duplicating its child window.
void msActivateSitePane(HWND window) {
    auto* pane = msSitePane(window); if (!pane || !msSiteById(pane->siteId)) return;
    SetWindowPos(window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (MS.site == window) return;
    if (auto* previous = msSitePane(MS.site)) {
        previous->cx = MS.cx; previous->cy = MS.cy; previous->level = G.level; previous->elevation = MS.siteElev;
    }
    for (size_t i = 0; i < G.world->landingSites.size(); ++i) if (G.world->landingSites[i].hdr.v4 == pane->siteId) gActiveSite = (int)i;
    MS.site = window; MS.siteChosen = true;
    MS.cx = pane->cx; MS.cy = pane->cy; MS.siteElev = pane->elevation; G.level = pane->level;
    MS.placeType = 0; if (GetCapture() == gMap) ReleaseCapture();
    indexCells(); msClamp(); msCheckView(); msRefreshPanes();
    InvalidateRect(gMap, nullptr, FALSE);
}
bool msOpenSitePane(int siteIndex) {
    if (!G.world || siteIndex < 0 || siteIndex >= (int)G.world->landingSites.size()) return false;
    LandingSite& site = G.world->landingSites[siteIndex];
    for (auto& pane : MS.sitePanes) if (pane.window && pane.siteId == site.hdr.v4) {
        msActivateSitePane(pane.window); ShowWindow(pane.window, SW_RESTORE);
        SetWindowPos(pane.window, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetFocus(pane.window); return true;
    }
    int slot = 0; while (slot < 4 && MS.sitePanes[slot].window) ++slot;
    if (slot == 4) { MessageBoxA(gFrame, resString(1605).c_str(), resString(1603).c_str(), MB_OK | MB_ICONEXCLAMATION); return false; }
    auto& pane = MS.sitePanes[slot]; pane = {}; pane.siteId = site.hdr.v4;
    bool attached = msSiteAttached() && siteIndex == gActiveSite;
    pane.cx = attached ? MS.cx : site.pos.a / 2; pane.cy = attached ? MS.cy : site.pos.b / 2;
    pane.level = attached ? G.level : 0;
    const opgfx::SiteMap* sm = nullptr;
    for (int i = 0; i < opgfx::kSiteMapCount; ++i) if (opgfx::kSiteMaps[i].site == site.siteIndex) sm = &opgfx::kSiteMaps[i];
    const opgfx::Surface* picture = sm ? G.lib->file(sm->picture) : nullptr;
    int cascade = slot * GetSystemMetrics(SM_CYCAPTION);
    pane.window = msCreatePane(gMap, PANE_SITE, site.name.c_str(), "SITEICON", 326 + cascade, 9 + cascade,
                               picture ? picture->w : 300, picture ? picture->h : 150);
    if (!pane.window) { pane = {}; return false; }
    msActivateSitePane(pane.window); SetFocus(pane.window);
    G.world->newspaper.aiButtons[3] = G.world->newspaper.aiButtons[2] = 1;
    return true;
}
void msPruneSitePanes() {
    for (auto& pane : MS.sitePanes) if (pane.window && !msSiteById(pane.siteId)) DestroyWindow(pane.window);
}
void msCreatePanes() {
    if (!gMap || !G.world) return;
    if (!MS.planet) { std::string n = currentPlanetTemplate(*G.world) ? std::string() : std::string();
        for (auto& p : G.world->planets) if (p.hdr.v4 == G.world->game.planetId || G.world->planets.size() == 1) n = p.name;
        MS.planet = msCreatePane(gMap, PANE_PLANET, n.c_str(), "PLNTICON", 8, 9, 157, 172); SetTimer(MS.planet, 1, 500, nullptr); }
    if (!MS.tiles && msSiteAttached()) { msBuildItems(); MS.tiles = msCreatePane(gMap, PANE_TILES, "", "TILEICON", 181, 9, 132, 125); msUpdateTilesCaption(); }
    if (!MS.site && msSiteAttached()) msOpenSitePane(gActiveSite);
}
void msDestroyPanes() {
    MS.site = nullptr;
    for (auto& pane : MS.sitePanes) if (pane.window) DestroyWindow(pane.window);
    for (HWND* h : { &MS.planet, &MS.tiles }) if (*h) { DestroyWindow(*h); *h = nullptr; }
    MS.list = nullptr;
}
// cmd 0xfb (rename done): the Planet window takes the planet's name (FUN_1010_4788), the Site window the site's (FUN_1018_181c)
void msUpdatePaneTitles() {
    if (!G.world) return;
    if (MS.planet) { std::string n; for (auto& p : G.world->planets) if (p.hdr.v4 == G.world->game.planetId || G.world->planets.size() == 1) n = p.name;
        char cur[128] = {}; GetWindowTextA(MS.planet, cur, sizeof cur); if (n != cur) SetWindowTextA(MS.planet, n.c_str()); }
    for (auto& pane : MS.sitePanes) if (pane.window) if (LandingSite* site = msSiteById(pane.siteId)) {
        char cur[128] = {}; GetWindowTextA(pane.window, cur, sizeof cur); if (site->name != cur) SetWindowTextA(pane.window, site->name.c_str());
    }
}
void msRefreshPanes() {
    msBuildItems(); msUpdateTilesCaption(); msUpdatePaneTitles();
    for (HWND h : { MS.planet, MS.tiles }) if (h) InvalidateRect(h, nullptr, FALSE);
    for (auto& pane : MS.sitePanes) if (pane.window) InvalidateRect(pane.window, nullptr, FALSE);
}
void msTurnDone() { MS.turnAnim = true; MS.turnFrame = 0; SetTimer(gMap, 7, 115, nullptr); msRefreshPanes(); msCheckView(); }

// ---- Transit (the tile popup's Transit submenu): Transfer Assets (dialog 6208, kind 0x25), Routing = "Transit
// Information" (6213, kind 0x26, C_1040_d8c4) and Assign Trucks (6220, kind 0x27, C_1038_8c2e). Add Leg ends the
// Routing dialog, puts the map in the "Go Here" pick mode (MainScreen_TruckRoutePick 1020:5de8) and reopens it after
// the click with the picked cell appended (FUN_1040_d20c). The route is edited on a working copy; OK stores it in the
// cell (FUN_1018_5742 -> FUN_1030_6d80).
static std::string transitName(const Tile& t) { char b[96]; snprintf(b, sizeof b, "%s #%lu", typeDisplayName(t.bldType), (unsigned long)(t.hdr.v4 & 0xffffff)); return b; }   // Rpt_BuildingName (as tilereports.cpp)
static int32_t gTransitCellId = 0;
static std::vector<int32_t> gRouteWork; static bool gRouteWorkSet = false;
static std::string cellBuildingName(int32_t cellId) { MapCell* m = G.index->cell(cellId); Tile* t = m ? G.index->tile(m->v16) : nullptr; return t ? transitName(*t) : std::string(); }
static void dlgTop(HWND d) { SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(d); }
static int gAssignN = 0, gAssignAvail = 0;
static INT_PTR CALLBACK AssignTrucksProc(HWND d, UINT msg, WPARAM wp, LPARAM) {
    MapCell* m = G.index ? G.index->cell(gTransitCellId) : nullptr;
    switch (msg) {
    case WM_INITDIALOG: {
        if (!m) { EndDialog(d, 0); return TRUE; }
        Colony* c = G.index->colonyOf(*m);
        SetDlgItemTextA(d, 6214, cellBuildingName(gTransitCellId).c_str());
        gAssignN = m->v32; gAssignAvail = c ? opsim::idleTrucks(*G.ctx, *c) : 0;                     // FUN_1038_8b58
        SetDlgItemInt(d, 6221, gAssignN, TRUE); SetDlgItemInt(d, 6223, gAssignAvail, TRUE); dlgTop(d);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 6222:                                                                                       // vslot21: up = assign one more
            if (HIWORD(wp) == 1 && gAssignAvail > 0) { gAssignN++; gAssignAvail--; }
            else if (HIWORD(wp) == 2 && gAssignN > 0) { gAssignN--; gAssignAvail++; }
            SetDlgItemInt(d, 6221, gAssignN, TRUE); SetDlgItemInt(d, 6223, gAssignAvail, TRUE); return TRUE;
        case IDOK:
            if (m) if (Colony* c = G.index->colonyOf(*m)) { opsim::assignTrucks(*G.ctx, *c, *m, gAssignN); addLog(cellBuildingName(gTransitCellId) + ": " + std::to_string(gAssignN) + " truck(s) assigned"); }
            EndDialog(d, 1); return TRUE;
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        case 6209: SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}
static void openAssignTrucks(int32_t cellId) { gTransitCellId = cellId; DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(6220), gFrame, AssignTrucksProc, 0); }
static void routeFill(HWND d) {                                                                      // FUN_1040_d79c
    SendDlgItemMessageA(d, 6215, LB_RESETCONTENT, 0, 0);
    for (int32_t id : gRouteWork) if (id) { std::string n = cellBuildingName(id); if (!n.empty()) SendDlgItemMessageA(d, 6215, LB_ADDSTRING, 0, (LPARAM)n.c_str()); }
}
static INT_PTR CALLBACK RoutingProc(HWND d, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        MapCell* m = G.index->cell(gTransitCellId); if (!m) { EndDialog(d, 0); return TRUE; }
        gRoutingDlg = d;
        if (!gRouteWorkSet) { gRouteWork = m->list36; gRouteWorkSet = true; }                       // FUN_1018_5732: a copy of the cell's route
        SetDlgItemTextA(d, 6214, cellBuildingName(gTransitCellId).c_str());
        routeFill(d); dlgTop(d);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 6216: gRouteWork.clear(); routeFill(d); return TRUE;                                     // Delete Route (FUN_1010_9172)
        case 6217: if (!gRouteWork.empty()) { gRouteWork.pop_back(); routeFill(d); } return TRUE;    // Delete Leg (FUN_1010_91cc: the last one)
        case 6218: EndDialog(d, 100); return TRUE;                                                     // Add Leg: pick on the map (cmd 0x203)
        case 6219: openAssignTrucks(gTransitCellId); return TRUE;                                      // Trucks
        case IDOK: {
            if (MapCell* m = G.index->cell(gTransitCellId)) {
                bool any = false; for (int32_t id : gRouteWork) if (id) any = true;                    // FUN_1018_5742: an empty route is removed
                if (any) m->list36 = gRouteWork; else m->list36.clear();
                addLog(cellBuildingName(gTransitCellId) + ": truck route with " + std::to_string(m->list36.size()) + " leg(s)");
            }
            gRouteWorkSet = false; EndDialog(d, 1); return TRUE; }
        case IDCANCEL: gRouteWorkSet = false; EndDialog(d, 0); return TRUE;
        case 6209: SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}
// While the Routing window is up the player can still move the view to find the leg's destination: the map's four
// scroll arrows, the arrow keys / Alt+level keys on the map, and clicks in the Site window (Kyle, pass 65; the
// original's Transit Information window is not modal to the map). Clicks on buildings still wait for Add Leg.
bool msRouteNavInput(HWND hwnd, const MSG& m, bool pick);
static bool routingPassThrough(HWND modal, const MSG& m) { return modal == gRoutingDlg && msRouteNavInput(m.hwnd, m, false); }
static void openRouting(int32_t cellId) {
    gTransitCellId = cellId;
    static bool hooked = false; if (!hooked) { opSetModalPassThrough(routingPassThrough); hooked = true; }
    INT_PTR r = DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(6213), gFrame, RoutingProc, 0); gRoutingDlg = nullptr;
    if (r == 100) {   // Add Leg
        if (!MS.goHereCursor) MS.goHereCursor = LoadCursorA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(415));
        MS.routePick = true; SetCursor(MS.goHereCursor ? MS.goHereCursor : LoadCursor(nullptr, IDC_CROSS));   // no mouse capture: the Site window and the scroll arrows stay usable while picking
    }
}
// MainScreen_TruckRoutePick: the next click names the leg's destination (a building or road), anything else adds nothing
static void routePickDone(int32_t cellId) {
    MS.routePick = false; SetCursor(LoadCursor(nullptr, IDC_ARROW));
    if (cellId) gRouteWork.push_back(cellId);
    openRouting(gTransitCellId);
}
static std::vector<opsim::CellAsset> gAssets; static int gMoveN = 0, gMoveMax = 0;
static std::string assetName(const opsim::CellAsset& a) { return a.kind == 1 ? resourceName(a.id) : a.kind == 5 ? productName(6, a.id) : productName(7, a.id); }
static INT_PTR CALLBACK TransferProc(HWND d, UINT msg, WPARAM wp, LPARAM) {
    MapCell* m = G.index ? G.index->cell(gTransitCellId) : nullptr;
    auto showSel = [&]() {                                                                             // FUN_1040_ce76
        int k = (int)SendDlgItemMessageA(d, 6210, LB_GETCURSEL, 0, 0);
        gMoveMax = (k >= 0 && k < (int)gAssets.size()) ? gAssets[k].qty : 0; gMoveN = 0;
        SetDlgItemInt(d, 401, gMoveMax, TRUE); SetDlgItemInt(d, 398, gMoveN, TRUE);
    };
    switch (msg) {
    case WM_INITDIALOG: {                                                                              // FUN_1040_cf1c
        if (!m) { EndDialog(d, 0); return TRUE; }
        SetDlgItemTextA(d, 6214, cellBuildingName(gTransitCellId).c_str());
        gAssets = opsim::cellAssets(*G.ctx, *m);
        for (auto& a : gAssets) SendDlgItemMessageA(d, 6210, LB_ADDSTRING, 0, (LPARAM)assetName(a).c_str());
        if (gAssets.empty()) { SendDlgItemMessageA(d, 6210, LB_ADDSTRING, 0, (LPARAM)resString(1098).c_str()); EnableWindow(GetDlgItem(d, IDOK), FALSE); }
        SendDlgItemMessageA(d, 6210, LB_SETCURSEL, 0, 0); showSel(); dlgTop(d);
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case 6210: if (HIWORD(wp) == LBN_SELCHANGE) showSel(); return TRUE;
        case 399:                                                                                        // vslot21
            if (HIWORD(wp) == 1 && gMoveN < gMoveMax) gMoveN++; else if (HIWORD(wp) == 2 && gMoveN > 0) gMoveN--;
            SetDlgItemInt(d, 398, gMoveN, TRUE); return TRUE;
        case IDOK: {
            int k = (int)SendDlgItemMessageA(d, 6210, LB_GETCURSEL, 0, 0);
            if (m && gMoveN > 0 && k >= 0 && k < (int)gAssets.size()) {
                opsim::transferAssets(*G.ctx, *m, gAssets[k], gMoveN);
                addLog(cellBuildingName(gTransitCellId) + ": " + std::to_string(gMoveN) + " " + assetName(gAssets[k]) + " to move");
                EndDialog(d, 1);
            } else EndDialog(d, 0);
            return TRUE; }
        case IDCANCEL: EndDialog(d, 0); return TRUE;
        case 6209: SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return TRUE;
        }
        break;
    }
    return FALSE;
}
// C_1040_d07c_vslot30: after a transfer, offer to set up the route (2028 / 2029) or, without parked trucks, the trucks (2030)
static void openTransfer(int32_t cellId) {
    gTransitCellId = cellId;
    if (DialogBoxParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(6208), gFrame, TransferProc, 0) != 1) return;
    MapCell* m = G.index->cell(cellId); if (!m) return;
    if (MessageBoxA(gFrame, resString(m->list36.empty() ? 2029 : 2028).c_str(), resString(1403).c_str(), MB_YESNO | MB_ICONEXCLAMATION) == IDYES) { openRouting(cellId); return; }
    m = G.index->cell(cellId);
    if (m && m->v34 < 1 && MessageBoxA(gFrame, resString(2030).c_str(), resString(1403).c_str(), MB_YESNO | MB_ICONEXCLAMATION) == IDYES) openAssignTrucks(cellId);
}

LRESULT MainScreenProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, bool& handled) {
    handled = true;
    switch (msg) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps); msPaint(hwnd, dc); EndPaint(hwnd, &ps); return 0; }
    case WM_TIMER:
        if (wp == 7) { if (++MS.turnFrame > 9) { MS.turnFrame = 0; KillTimer(hwnd, 7); MS.turnAnim = false; } POINT o = msOff(hwnd); RECT r = { o.x + 540, o.y + 405, o.x + 640, o.y + 480 }; InvalidateRect(hwnd, &r, FALSE); return 0; }
        if (wp == 8) { if (G.world && msSiteAttached()) tickTileAnims(hwnd); return 0; }
        break;
    case WM_SETCURSOR: if (MS.routePick && LOWORD(lp) == HTCLIENT) { SetCursor(MS.goHereCursor ? MS.goHereCursor : LoadCursor(nullptr, IDC_CROSS)); return TRUE; }
        if (MS.placeType && LOWORD(lp) == HTCLIENT) { SetCursor(MS.placeCursor ? MS.placeCursor : LoadCursor(nullptr, IDC_CROSS)); return TRUE; } break;
    case WM_LBUTTONDOWN: {
        if (!gRoutingDlg) SetFocus(hwnd);                                     // a scroll-arrow click let through by the Routing window keeps its focus
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp); POINT off = msOff(hwnd); POINT p = { x - off.x, y - off.y };
        int a, b;
        if (MS.routePick) {                                                       // MainScreen_TruckRoutePick
            bool shiftP = (wp & MK_SHIFT) != 0;                                   // the scroll arrows still move the view while picking
            for (int k = 0; k < 4 && msSiteAttached(); ++k) if (PtInRect(&kArrowRect[k], p)) { int d = shiftP ? 5 : 1;
                if (k == 0) msScroll(0, -d); else if (k == 1) msScroll(0, d); else if (k == 2) msScroll(-d, 0); else msScroll(d, 0); return 0; }
            int32_t id = 0; MapCell* pm = nullptr;
            if (msHitSprite(hwnd, x, y, a, b) && msCellType(a, b, G.level, nullptr, &pm) > 9 && pm) id = pm->hdr.v4;
            routePickDone(id); return 0;
        }
        if (MS.placeType) { if (msHitCell(hwnd, x, y, a, b)) msPlace(a, b); else { MS.placeType = 0; ReleaseCapture(); } return 0; }
        if (!G.world) return 0;
        if (PtInRect(&kTurnRect, p) && msSiteAttached()) { PostMessageA(gFrame, WM_COMMAND, 0x68, 0); return 0; }          // Run a Turn (layer 2)
        if (PtInRect(&kAiRect, p)) { if (media::soundOn()) media::playVoice(0x86); PostMessageA(gFrame, WM_COMMAND, 0xf6, 0); return 0; }
        bool shift = (wp & MK_SHIFT) != 0;
        for (int k = 0; k < 4 && msSiteAttached(); ++k) if (PtInRect(&kArrowRect[k], p)) { int d = shift ? 5 : 1;
            if (k == 0) msScroll(0, -d); else if (k == 1) msScroll(0, d); else if (k == 2) msScroll(-d, 0); else msScroll(d, 0); return 0; }
        if (msHitSprite(hwnd, x, y, a, b)) { auto it = gCellAt.find({ a, b, G.level });
            if (it != gCellAt.end()) if (Colony* c = G.index->colonyOf(*it->second)) if (c->colonyId == 0x8000001 && G.world->game.playerColonyId != c->hdr.v4) { G.world->game.playerColonyId = c->hdr.v4; msRefreshPanes(); }   // FUN_1010_ecc6
            if (it != gCellAt.end() && G.index->tile(it->second->v16) && G.index->tile(it->second->v16)->bldType > 9) msOpenBuilding(hwnd, it->second, shift); InvalidateRect(hwnd, nullptr, FALSE); }
        return 0; }
    case WM_RBUTTONDOWN: {
        int x = (short)LOWORD(lp), y = (short)HIWORD(lp); POINT off = msOff(hwnd); POINT p = { x - off.x, y - off.y };
        if (MS.placeType) { MS.placeType = 0; ReleaseCapture(); SetCursor(LoadCursor(nullptr, IDC_ARROW)); return 0; }
        if (MS.routePick) { routePickDone(0); return 0; }                         // mode 3 cancelled: FUN_1018_57e6(sub47, 0)
        POINT sp = { x, y }; ClientToScreen(hwnd, &sp);
        if (PtInRect(&kTurnRect, p) && msSiteAttached()) { PostMessageA(gFrame, WM_COMMAND, 0x131, 0); return 0; }
        int a, b; MapCell* m = nullptr;
        if (G.world && msHitSprite(hwnd, x, y, a, b) && msCellType(a, b, G.level, nullptr, &m) > 9 && m) {   // TILEMENU
            Tile* t = G.index->tile(m->v16);
            HMENU mm = LoadMenuA(GetModuleHandleA(nullptr), "TILEMENU"); HMENU sub = GetSubMenu(mm, 0);
            ModifyMenuA(sub, 118, MF_BYCOMMAND | MF_STRING, 118, typeDisplayName(t ? t->bldType : 0));
            if (t && t->state == 4) media::playVoice(0xc9);
            if (!buildingHelpId(t ? t->bldType : 0)) { media::playVoice(200); EnableMenuItem(sub, 119, MF_BYCOMMAND | MF_GRAYED); }   // vslot19 / RButtonNormal
            Colony* pc = playerColony();                                             // vslot19 1020:44ec: Transit items for a player building
            if (t && pc && m->tileRef2a == pc->hdr.v4) {
                if (typeSetContains(t->bldType, 63)) EnableMenuItem(sub, 513, MF_BYCOMMAND | MF_ENABLED);
                if (!m->list36.empty()) EnableMenuItem(sub, 514, MF_BYCOMMAND | MF_ENABLED);
                if (opsim::cellHasAssets(*G.ctx, *m)) EnableMenuItem(sub, 512, MF_BYCOMMAND | MF_ENABLED);
            }
            if (t && typeSetContains(t->bldType, 0x20)) AppendMenuA(sub, MF_STRING, 0x13c, resString(1867).c_str());   // vslot19: "Move Colonists"
            int32_t cellId = m->hdr.v4;
            int cmd = TrackPopupMenu(sub, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD, sp.x, sp.y, 0, hwnd, nullptr);
            DestroyMenu(mm);
            if (cmd == 118) msOpenBuilding(hwnd, m); else if (cmd == 119) { if (int id = buildingHelpId(t ? t->bldType : 0)) winHelp(gFrame, 1, id); }
            else if (cmd == 512) openTransfer(cellId); else if (cmd == 513) { gRouteWorkSet = false; openRouting(cellId); } else if (cmd == 514) openAssignTrucks(cellId);
            else if (cmd == 0x13c) PostMessageA(gFrame, WM_COMMAND, 0x13c, 0);
            return 0;
        }
        HMENU mm = LoadMenuA(GetModuleHandleA(nullptr), "OPPOPMENU"); HMENU sub = GetSubMenu(mm, 0);   // the frame popup
        for (int id : { 101, 102, 104, 305 }) EnableMenuItem(sub, id, MF_BYCOMMAND | (G.world && playerColony() ? MF_ENABLED : MF_GRAYED));
        EnableMenuItem(sub, 112, MF_BYCOMMAND | MF_ENABLED);
        for (int lv = 0; lv <= 4; ++lv) { EnableMenuItem(sub, 105 + lv, MF_BYCOMMAND | (lv <= msMaxLevel() ? MF_ENABLED : MF_GRAYED)); CheckMenuItem(sub, 105 + lv, MF_BYCOMMAND | (lv == G.level ? MF_CHECKED : MF_UNCHECKED)); }
        int cmd = TrackPopupMenu(sub, TPM_LEFTALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD, sp.x, sp.y, 0, hwnd, nullptr);
        DestroyMenu(mm);
        if (cmd >= 105 && cmd <= 109) msSetLevel(cmd - 105);
        else if (cmd) PostMessageA(gFrame, WM_COMMAND, cmd, 0);
        return 0; }
    case WM_KEYDOWN: {                                                 // OPACCEL (the original's accelerator table)
        bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0; int d = shift ? 5 : 1;
        switch (wp) {
        case VK_LEFT: msScroll(-d, 0); return 0; case VK_RIGHT: msScroll(d, 0); return 0;
        case VK_UP: msScroll(0, -d); return 0; case VK_DOWN: msScroll(0, d); return 0;
        case 'T': if (ctrl) PostMessageA(gFrame, WM_COMMAND, 0x68, 0); return 0;            // Ctrl+T: Run a Turn
        case VK_F5: frameCommand(0x131); return 0;                                        // F5: Run Multiple Turns
        case VK_F1: SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return 0;                  // F1: Help
        case VK_F8: if (ctrl) media::playAsset(476); return 0;                            // OPACCEL cheats below
        case VK_F9: if (ctrl) PostMessageA(gFrame, WM_COMMAND, 0x104, 0); return 0;
        case VK_F10: if (ctrl) PostMessageA(gFrame, WM_COMMAND, 0x103, 0); return 0;
        case VK_F11: if (ctrl) PostMessageA(gFrame, WM_COMMAND, 0x102, 0); return 0;
        case VK_F12: if (ctrl) { PostMessageA(gFrame, WM_COMMAND, 0x101, 0); return 0; }
        case VK_ESCAPE: MS.placeType = 0; ReleaseCapture(); return 0;
        }
        break; }
    }
    handled = false; return 0;
}

LRESULT CALLBACK MapProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != WM_SIZE && msg != WM_ERASEBKGND && msg != WM_COMMAND && msg != WM_CREATE && msg != WM_DESTROY) {
        bool handled; LRESULT r = MainScreenProc(hwnd, msg, wp, lp, handled); if (handled) return r;
        if (msg == WM_KEYDOWN || msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MOUSEMOVE || msg == WM_RBUTTONUP || msg == WM_LBUTTONDBLCLK || msg == WM_SYSKEYDOWN) return DefWindowProcA(hwnd, msg, wp, lp);
    }
    switch (msg) {
    case WM_SIZE: { HDC dc = GetDC(hwnd); BB.create(dc, std::max(1, (int)LOWORD(lp)), std::max(1, (int)HIWORD(lp))); ReleaseDC(hwnd, dc);
        InvalidateRect(hwnd, nullptr, FALSE); return 0; }
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

// =================================================================================================================
// The frame (C_1008_389e) and its screens. FUN_1008_15d4 builds screens by window id; FUN_1008_0c60 dispatches the
// frame's commands (catalog/ui_map.md). Ported so far: window 1 (title + Program Control), the movie screens, the
// story slides 0x26..0x34, window 8 (the original main screen) and the New Game screens 3..7, 9, 10.

// Story slides (C_1018_c8bc subclasses): text string ids, picture asset, voice, display time, next command.
struct Slide { int window, textA, textB, image, voice, ms, next; };
const Slide kSlides[] = {
    {0x26, 1842, 0, 241, 0x8d, 8000, 0x9a},   {0x27, 1843, 0, 242, 0x8e, 7000, 0xa0},  {0x28, 1844, 0, 243, 0x8f, 13000, 0xa6},
    {0x29, 1845, 0, 244, 0x90, 14000, 0xa1},  {0x2a, 1846, 1847, 245, 0x92, 26000, 0xbf}, {0x2b, 1848, 0, 246, 0x93, 9000, 0x93},
    {0x2c, 1849, 0, 247, 0x94, 13000, 0x94},  {0x2d, 1850, 0, 248, 0x96, 9000, 0xc2},  {0x2e, 1851, 0, 249, 0x97, 11000, 0xc5},
    {0x2f, 1852, 0, 250, 0x98, 10000, 0xa3},  {0x30, 1853, 1854, 251, 0x99, 25000, 0xa8}, {0x31, 1855, 1856, 252, 0x9b, 23000, 0xa9},
    {0x32, 1857, 0, 253, 0x9c, 10000, 0x7c},  {0x33, 0, 0, 254, 0, 10000, 0xc9},        {0x34, 0, 0, 254, 0x80, 10000, 0xcf} };

struct FrameState {
    int screen = 0;                    // exclusive screen: 1 title, 8 game, 0x26..0x34 slide, 0 none (black)
    const Slide* slide = nullptr; std::string slideText; opgfx::Surface picture;
    HWND programControl = nullptr;     // dialog kind 6 (4028)
    bool turnRun = false;              // sim+8: a turn has been run (exit then plays the farewell movie 0x5e)
    // window 6 (A.I. introduction, ctor FUN_1018_5840): the A.I. face (subsystem 0x27: aimult frames, assets 448..459,
    // 80 ms timer, centred 50 px above the middle of the 640x480 area) and dialog kinds 10..13 one after another
    std::vector<opgfx::Surface> aiFace; int aiFrame = 0, aiStep = 0; HWND aiDialog = nullptr;
    // what the New Game dialogs collect (Settings / DAT_1050_13ae / Settings+0x82)
    struct NewGame { std::string player, ai; int difficulty = 1; bool trucking = true; } newGame;
} F;

std::string resString(int id) { char b[2048]; int n = LoadStringA(GetModuleHandleA(nullptr), id, b, sizeof b); return n > 0 ? std::string(b, n) : std::string(); }

void drawPicture(HDC dc, const opgfx::Surface& s, int x, int y) {
    if (!s.w) return;
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
    bi.h.biSize = sizeof bi.h; bi.h.biWidth = s.w; bi.h.biHeight = -s.h; bi.h.biPlanes = 1; bi.h.biBitCount = 8; bi.h.biClrUsed = 256;
    for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = s.pal[i].r; bi.c[i].rgbGreen = s.pal[i].g; bi.c[i].rgbBlue = s.pal[i].b; }
    int stride = (s.w + 3) & ~3; std::vector<uint8_t> rows((size_t)stride * s.h);
    for (int r = 0; r < s.h; ++r) memcpy(&rows[(size_t)r * stride], &s.px[(size_t)r * s.w], s.w);
    StretchDIBits(dc, x, y, s.w, s.h, 0, 0, s.w, s.h, rows.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS, SRCCOPY);
}

void centreOn(HWND w, HWND owner) {
    RECT r, o; GetWindowRect(w, &r);
    if (owner && opParentFor(owner) == owner) { GetClientRect(owner, &o); POINT p = { 0, 0 }; ClientToScreen(owner, &p); OffsetRect(&o, p.x, p.y); }   // on the frame: its client area (the in-frame windows live there)
    else GetWindowRect(owner, &o);
    SetWindowPos(w, nullptr, o.left + ((o.right - o.left) - (r.right - r.left)) / 2, o.top + ((o.bottom - o.top) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}

// Dialog kind 2 "Preferences" (C_1040_1c48, template 4027): the switches live in OUTPOST.INI [general] like the original.
INT_PTR CALLBACK PrefsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    std::string ini = G.gameDir + "\\OUTPOST.INI";
    auto flag = [&](const char* k) { char b[16]; GetPrivateProfileStringA("general", k, "on", b, sizeof b, ini.c_str()); return lstrcmpiA(b, "off") != 0; };
    switch (m) {
    case WM_INITDIALOG:
        centreOn(d, opOwner(d) ? opOwner(d) : gFrame);
        CheckDlgButton(d, 4059, flag("anims")); CheckDlgButton(d, 4060, media::moviesOn()); CheckDlgButton(d, 4061, media::musicOn()); CheckDlgButton(d, 4062, media::soundOn());
        if (G.world && G.world->game.difficulty != 0) {               // C_1040_1c48_create: "Difficulty is <level>" (4064) and "Trucking is <mode>" (4063) once a game is on
            int dl = G.world->game.difficulty; int ds = dl == 2 ? 1569 : dl == 3 ? 1570 : dl == 4 ? 1571 : 1568;
            SetDlgItemTextA(d, 4064, (resString(1572) + resString(ds)).c_str());
            SetDlgItemTextA(d, 4063, (resString(1573) + resString(G.world->game.trucking == 0 ? 1575 : 1574)).c_str());
        }
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == 6193) { CheckDlgButton(d, 4059, 1); CheckDlgButton(d, 4060, 1); CheckDlgButton(d, 4061, 1); CheckDlgButton(d, 4062, 1); return TRUE; }   // Defaults
        if (LOWORD(w) == IDOK) {
            WritePrivateProfileStringA("general", "anims", IsDlgButtonChecked(d, 4059) ? "on" : "off", ini.c_str());
            gAnimsFlag = IsDlgButtonChecked(d, 4059) ? 1 : 0;
            media::setMovies(IsDlgButtonChecked(d, 4060)); media::setMusic(IsDlgButtonChecked(d, 4061)); media::setSound(IsDlgButtonChecked(d, 4062));
            DestroyWindow(d); return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { DestroyWindow(d); return TRUE; }
    }
    return FALSE;
}
INT_PTR CALLBACK AboutProc(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) { centreOn(d, gFrame); return TRUE; }
    if (m == WM_COMMAND && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) { DestroyWindow(d); return TRUE; }
    return FALSE;
}

// Dialog kind 6 "Program Control" (C_1040_0b90, template 4028, onCommand 1040:07dc)
INT_PTR CALLBACK ProgramControlProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: {                                          // create 1040:0766: FUN_1040_826c(this, y = top + 0x8c, x = left + 0xb9) - pascal order, y first -
        RECT r; GetClientRect(gFrame, &r); POINT o = { (r.right - 640) / 2 + 0xb9, (r.bottom - 480) / 2 + 0x8c }; ClientToScreen(gFrame, &o);   // so (185, 140) in the 640x480 area
        SetWindowPos(d, nullptr, o.x, o.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER); return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 115: {                                                   // New Game: Mission Brief (1999 / 2000+2001), YESNO
            std::string text = resString(2000) + resString(2001);
            if (MessageBoxA(d, text.c_str(), resString(1999).c_str(), MB_YESNO | MB_ICONEXCLAMATION) == IDYES) {
                DestroyWindow(d); F.programControl = nullptr; PostMessageA(gFrame, WM_COMMAND, 0xcb, 0);
            }
            return TRUE; }
        case 116:                                                     // Introduction: Intro Alert (1878/1879)
            if (MessageBoxA(d, resString(1879).c_str(), resString(1878).c_str(), MB_YESNO | MB_ICONEXCLAMATION) == IDYES) {
                DestroyWindow(d); F.programControl = nullptr; PostMessageA(gFrame, WM_COMMAND, 0x7a, 0);
            }
            return TRUE;
        case 100: PostMessageA(gFrame, WM_COMMAND, 100, 0); return TRUE;                  // Load Game
        case 110: openKind(2, 4027, PrefsProc, 0, d); return TRUE;
        case 238: case IDCANCEL: DestroyWindow(d); F.programControl = nullptr; PostMessageA(gFrame, WM_COMMAND, 0xee, 0); return TRUE;
        }
    }
    return FALSE;
}

// Dialog kinds 10..13 (templates 4039..4042, C_1038_a428 / a62e / a832 / ab16): each plays voice fem1..fem4 when
// created and posts 0x105 to window 6 when OK is pressed.
INT_PTR CALLBACK AiDialogProc(HWND d, UINT m, WPARAM w, LPARAM) {
    std::string ini = G.gameDir + "\\OUTPOST.INI";
    switch (m) {
    case WM_INITDIALOG: {
        RECT r; GetClientRect(gFrame, &r); RECT dr; GetWindowRect(d, &dr);
        POINT o = { (r.right - (dr.right - dr.left)) / 2, (r.bottom - 480) / 2 + 300 }; ClientToScreen(gFrame, &o);
        SetWindowPos(d, nullptr, o.x, o.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
        media::playVoice(F.aiStep + 1);
        if (F.aiStep == 1) { SendDlgItemMessageA(d, 276, EM_LIMITTEXT, 79, 0); SetDlgItemTextA(d, 276, F.newGame.player.c_str()); }   // the originals read 0x50 bytes (GetWindowText, 1038:a788 / a6xx), no EM_LIMITTEXT
        if (F.aiStep == 2) { SendDlgItemMessageA(d, 277, EM_LIMITTEXT, 79, 0); SetDlgItemTextA(d, 277, F.newGame.ai.c_str()); }
        if (F.aiStep == 1 || F.aiStep == 2) { HWND e = GetDlgItem(d, F.aiStep == 1 ? 276 : 277); SendMessageA(e, EM_SETSEL, 0, -1); SetFocus(e); return FALSE; }
        if (F.aiStep == 3) { CheckRadioButton(d, 278, 281, 278 + std::clamp(F.newGame.difficulty, 1, 4) - 1); CheckDlgButton(d, 282, F.newGame.trucking); EnableWindow(GetDlgItem(d, 282), F.newGame.difficulty != 1); }
        return TRUE; }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (F.aiStep == 3 && id >= 278 && id <= 281) {               // onCommand 1038:a8f8: Beginner forces trucking on
            if (id == 278) CheckDlgButton(d, 282, 1);
            EnableWindow(GetDlgItem(d, 282), id != 278); return TRUE;
        }
        if (id != IDOK) return FALSE;
        char b[0x50] = {};
        if (F.aiStep == 1) { GetDlgItemTextA(d, 276, b, sizeof b); if (!b[0]) return TRUE; F.newGame.player = b; WritePrivateProfileStringA("general", "playerName", b, ini.c_str()); }
        if (F.aiStep == 2) { GetDlgItemTextA(d, 277, b, sizeof b); if (!b[0]) return TRUE; F.newGame.ai = b; WritePrivateProfileStringA("general", "aiName", b, ini.c_str()); }
        if (F.aiStep == 3) {
            for (int k = 0; k < 4; ++k) if (IsDlgButtonChecked(d, 278 + k)) F.newGame.difficulty = k + 1;
            F.newGame.trucking = F.newGame.difficulty == 1 || IsDlgButtonChecked(d, 282);
        }
        DestroyWindow(d); F.aiDialog = nullptr;
        PostMessageA(gFrame, WM_COMMAND, 0x105, 0);
        return TRUE; }
    }
    return FALSE;
}

void openAiDialog() {
    static const int tmpl[4] = { 4039, 4040, 4041, 4042 };
    F.aiDialog = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(tmpl[F.aiStep]), gFrame, AiDialogProc, 0);
    ShowWindow(F.aiDialog, SW_SHOW);
}

// Dialog kind 7 "Turns" (C_1040_4466, template 4023, modeless): edit 4021 = N; Run (destroy 1040:42b2) parses it,
// refuses a negative number (restores the last one and selects it), stores it (subsystem 0x29 +0x76) and posts
// WM_USER 0x400 (lParam N) to the frame, with Run disabled while the turns run.
long gLastTurns = 1;
HWND gTurnsDlg = nullptr;
INT_PTR CALLBACK TurnsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG:                                               // the last count (OUTPOST.INI turns=, sub 0x29 +0x76)
        { static bool fromIni = false; if (!fromIni) { fromIni = true; gLastTurns = GetPrivateProfileIntA("general", "turns", 1, (G.gameDir + "\\OUTPOST.INI").c_str()); } }
        SetDlgItemTextA(d, 4021, std::to_string(gLastTurns).c_str()); centreOn(d, gFrame);
        SetWindowLongA(d, GWL_STYLE, GetWindowLongA(d, GWL_STYLE) | WS_SYSMENU);   // the original's window shows a close box (Kyle's capture; the theme paints it for WS_SYSMENU)
        SetWindowPos(d, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == IDCANCEL) { DestroyWindow(d); gTurnsDlg = nullptr; return TRUE; }
        if (LOWORD(w) == IDOK) {
            char b[32] = {}; GetDlgItemTextA(d, 4021, b, sizeof b); long n = atol(b);
            if (n < 0) { SetDlgItemTextA(d, 4021, std::to_string(gLastTurns).c_str()); SetFocus(GetDlgItem(d, 4021)); SendDlgItemMessageA(d, 4021, EM_SETSEL, 0, -1); return TRUE; }
            EnableWindow(GetDlgItem(d, IDOK), FALSE);
            gLastTurns = n; WritePrivateProfileStringA("general", "turns", std::to_string(n).c_str(), (G.gameDir + "\\OUTPOST.INI").c_str());
            SendMessageA(gFrame, WM_USER, 0, n);
            if (!IsWindow(d)) return TRUE;                            // the run may have ended the game
            EnableWindow(GetDlgItem(d, IDOK), TRUE);
            // the original posts 0x400 and keeps the focus in its window; when the modal news / Update windows of the
            // run close, Windows 3.1 gives the focus back to it. Here the frame hands the focus to the map after every
            // modal window, so put it back into the count (selected, ready for the next number) ourselves.
            SetFocus(GetDlgItem(d, 4021)); SendDlgItemMessageA(d, 4021, EM_SETSEL, 0, -1);
            return TRUE;
        }
        return FALSE;
    case WM_CLOSE: DestroyWindow(d); gTurnsDlg = nullptr; return TRUE;
    }
    return FALSE;
}

// ================================ New Game screens (catalog/newgame_map.md, ui_map.md §2.2) ================================
HWND gNgDlg = nullptr;                           // the dialog of the current New Game screen (modeless, like the original's)
void placeNgDialog(HWND d, int dx, int dy) {     // position inside the centred 640x480 area
    RECT r; GetClientRect(gFrame, &r); POINT o = { (r.right - 640) / 2 + dx, (r.bottom - 480) / 2 + dy };
    ClientToScreen(gFrame, &o); SetWindowPos(d, nullptr, o.x, o.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
}
// The original places these windows in screen coordinates (sub 0x48 +10 / +0xc = HORZRES / VERTRES; FUN_1040_826c(this, -1, -1)
// centres on the screen); the rebuild's frame client area stands in for the screen.
bool frameScreen(int& w, int& h) { RECT r; if (!gFrame || !GetClientRect(gFrame, &r) || r.right < 1 || r.bottom < 1) return false; w = r.right; h = r.bottom; return true; }
void outerSize(HWND d, int& w, int& h) { RECT r; GetWindowRect(d, &r); w = r.right - r.left; h = r.bottom - r.top; }
void placeInFrame(HWND d, int x, int y, int cx = 0, int cy = 0) {   // (x, y) in the frame's client coordinates; cx / cy 0 = keep the size
    POINT o = { x, y }; ClientToScreen(gFrame, &o);
    SetWindowPos(d, nullptr, o.x, o.y, cx, cy, SWP_NOZORDER | (cx || cy ? 0 : SWP_NOSIZE));
}
void centreOnScreen(HWND d) { int sw, sh, w, h; if (!frameScreen(sw, sh)) return; outerSize(d, w, h); placeInFrame(d, (sw - w) / 2, (sh - h) / 2); }
void closeStarDisplay();
void closeNgDialog() { if (gNgDlg) { DestroyWindow(gNgDlg); gNgDlg = nullptr; } closeStarDisplay(); }
// ImageButton_ctor (1008:3bd6) at a dialog-unit position (MapDialogRect, then the template rescale of dlgscale.cpp): the original's runtime
// picture buttons - treebutn.bmp 0xff normal / 0x100 pressed / 0x101 disabled (19 x 19), or the launch sheet 0x102 / 0x103 / 0x104.
HWND addImageButton(HWND d, int id, int x, int y, int normal, int pressed, int disabled, bool fireOnDown) {
    double sx, sy; opDialogScale(sx, sy); RECT r = { x, y, x, y }; MapDialogRect(d, &r);
    return lv::imageButton(d, id, (int)std::lround(r.left * sx), (int)std::lround(r.top * sy), normal, pressed, disabled, fireOnDown);
}
HWND addDlgButton(HWND d, int id, const char* text, int x, int y, int w, int h) {   // runtime buttons (dialog units)
    RECT r = { x, y, x + w, y + h }; MapDialogRect(d, &r);
    HWND b = CreateWindowA("OPButton", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, r.left, r.top, r.right - r.left, r.bottom - r.top, d, (HMENU)(INT_PTR)id, GetModuleHandleA(nullptr), nullptr);
    SendMessageA(b, WM_SETFONT, SendMessageA(d, WM_GETFONT, 0, 0), TRUE);
    return b;
}
const char* starNameForControl(int ctl) { int i = starForControl(ctl); return i ? kStars[i].name : ""; }


// ---- Star Display (child C_1020_3d08, painter C_1020_408a, model subsystem 6; catalog/stars_planetfacts_map.md A).
// intdem5a.bmp (image 154) with the 21 stars as white dots on a fake 3-D carousel: X from the cosine table at 1048:0x3c20
// (row = ring by height, column = 10-degree angle), Y = the rounded height; 0xf4 / 0xf5 turn it by 10 degrees; a click
// selects a star (red 10x10 frame), shown in the info panel (dialog 4032) under the window.
static const int16_t kStarXT[21][36] = {
{115,113,108,99,87,73,57,38,19,0,-20,-39,-58,-74,-88,-99,-108,-113,-114,-113,-107,-99,-87,-72,-56,-38,-18,1,21,40,58,75,89,100,108,113},
{114,112,107,98,87,73,56,38,19,0,-20,-39,-57,-73,-87,-99,-107,-112,-113,-112,-106,-98,-86,-72,-55,-37,-18,1,21,40,58,74,88,99,107,112},
{114,112,107,98,87,73,56,38,19,0,-20,-39,-57,-73,-87,-99,-107,-112,-113,-112,-106,-98,-86,-72,-55,-37,-18,1,21,40,58,74,88,99,107,112},
{114,112,107,98,87,73,56,38,19,0,-20,-39,-57,-73,-87,-99,-107,-112,-113,-112,-106,-98,-86,-72,-55,-37,-18,1,21,40,58,74,88,99,107,112},
{113,111,106,97,86,72,56,38,19,0,-20,-39,-57,-73,-87,-98,-106,-111,-112,-111,-105,-97,-85,-71,-55,-37,-18,1,21,40,57,73,87,98,106,111},
{112,110,105,96,85,71,55,37,19,0,-19,-38,-56,-72,-86,-97,-105,-110,-111,-110,-104,-96,-85,-71,-54,-37,-18,1,20,39,57,73,86,97,105,110},
{111,109,104,96,84,71,55,37,18,0,-19,-38,-56,-71,-85,-96,-104,-109,-110,-109,-103,-95,-84,-70,-54,-36,-17,1,20,39,56,72,86,96,104,109},
{109,107,102,94,83,69,54,36,18,0,-19,-37,-55,-70,-83,-94,-102,-107,-108,-107,-102,-93,-82,-69,-53,-36,-17,1,20,38,55,71,84,95,103,107},
{107,105,100,92,81,68,53,36,18,0,-19,-37,-54,-69,-82,-93,-100,-105,-106,-105,-100,-92,-81,-67,-52,-35,-17,1,19,37,54,69,82,93,101,105},
{105,103,98,90,80,67,52,35,17,0,-18,-36,-53,-67,-80,-91,-98,-103,-104,-103,-98,-90,-79,-66,-51,-34,-16,1,19,37,53,68,81,91,99,103},
{103,101,96,89,78,66,51,34,17,0,-18,-35,-51,-66,-79,-89,-97,-101,-102,-101,-96,-88,-78,-65,-50,-34,-16,1,19,36,52,67,79,89,97,101},
{100,98,93,86,76,64,49,33,16,0,-17,-34,-50,-64,-77,-86,-94,-98,-99,-98,-93,-86,-75,-63,-49,-33,-16,1,18,35,51,65,77,87,94,98},
{98,96,92,84,74,62,48,33,16,0,-17,-33,-49,-63,-75,-85,-92,-96,-97,-96,-91,-84,-74,-62,-48,-32,-15,1,18,34,50,64,76,85,92,96},
{94,92,88,81,71,60,46,31,15,0,-16,-32,-47,-60,-72,-81,-88,-92,-93,-92,-88,-80,-71,-59,-46,-31,-15,1,17,33,48,61,72,82,88,92},
{91,89,85,78,69,58,45,30,15,0,-16,-31,-45,-58,-70,-79,-85,-89,-90,-89,-85,-78,-69,-57,-44,-30,-14,1,16,32,46,59,70,79,85,89},
{87,85,81,75,66,55,43,29,14,0,-15,-30,-43,-56,-67,-75,-81,-85,-86,-85,-81,-74,-66,-55,-42,-28,-14,1,16,30,44,56,67,76,82,85},
{82,80,77,70,62,52,40,27,13,0,-14,-28,-41,-53,-63,-71,-77,-80,-81,-80,-76,-70,-62,-52,-40,-27,-13,1,15,29,41,53,63,71,77,80},
{77,75,72,66,58,49,38,26,13,0,-13,-26,-38,-49,-59,-66,-72,-75,-76,-75,-72,-66,-58,-48,-37,-25,-12,0,14,27,39,50,59,67,72,76},
{71,69,66,61,54,45,35,24,12,0,-12,-24,-35,-45,-54,-61,-66,-70,-70,-69,-66,-61,-53,-45,-34,-23,-11,0,13,25,36,46,55,62,67,70},
{64,63,60,55,48,41,31,21,10,0,-11,-22,-32,-41,-49,-55,-60,-63,-63,-62,-59,-55,-48,-40,-31,-21,-10,0,11,22,32,41,49,55,60,63},
{56,55,52,48,42,35,27,18,9,0,-9,-19,-28,-36,-43,-48,-52,-55,-55,-55,-52,-48,-42,-35,-27,-18,-9,0,10,19,28,36,43,48,52,55},};
static const int16_t kStarRadius[36] = { 2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,1,1,1,1,1,1,1,1,1,1,1,1,2,2,2 };   // DS:0x3966
// DS:0x3c18 by display index (= world star index - 1): control id and the info texts (+2 spectral, +0xa mass, +0xe distance, +0x12 travel, +0x16 habitable)
struct StarFacts { int ctl; const char *spec, *mass, *dist, *travel, *hab; };
static const StarFacts kStarFacts[21] = {
    {0x1b2,"G8","0.82","11.7","60.91","0.036"}, {0x1a2,"K1","0.88","4.2","24.17","0.057"}, {0x1a1,"G4","1.08","4.2","24.17","0.054"},
    {0x1a5,"K2","0.80","10.8","56.5","0.033"}, {0x1ab,"F9","0.90","17.3","88.35","0.057"}, {0x1a7,"F9","0.94","18.0","91.78","0.057"},
    {0x1b0,"G9","0.82","18.2","92.76","0.036"}, {0x1ad,"K2","0.77","18.2","92.76","0.023"}, {0x1ac,"K1","0.76","18.2","92.76","0.020"},
    {0x1a8,"K2","0.76","18.6","94.72","0.020"}, {0x1a6,"G5","0.91","20.9","105.99","0.057"}, {0x1a4,"G1","1.23","21.3","107.95","0.037"},
    {0x1a9,"K3","0.74","21.4","108.44","0.011"}, {0x1a3,"M4","0.15","6.0","32.5","0.000"}, {0x1b3,"M6","0.1","7.5","40.33","0.000"},
    {0x1b1,"A1","2.3","8.6","45.00","0.000"}, {0x1af,"M6","0.13","10.1","53.07","0.000"}, {0x1ae,"F5","1.8","11.4","59.44","0.000"},
    {0x1aa,"M3","0.25","13.0","67.28","0.000"}, {0x1a0,"A7","2","16.0","81.98","0.000"}, {0x1b4,"G7","0.98","19.2","97.66","0.057"} };
struct StarDispRec { int angle = 0, row = 0, x = 0, y = 0, radius = 1, flags = 0; };
struct StarMap { bool built = false; StarDispRec r[21]; int sel = -1, entries = 0; HWND wnd = nullptr, info = nullptr; int pressed = 0; } gStarMap;
static void starsProject() {                                                       // Sub06_projectStars 1018:1ce8
    for (int k = 0; k < 21; ++k) {
        const StarRec& s = kStars[k + 1]; StarDispRec& r = gStarMap.r[k];
        int a = s.a, b = s.b, c = s.c;
        int angle = a / 10, m = b % 10; if (m) b = m <= 5 ? b - m : b + 10 - m;
        int row = std::abs(c) / 5;
        if (row > 20) { row = 20; c = (c / std::abs(c)) * 100; }
        m = std::abs(c) % 5;
        if (m) { if (c >= 0) c = m > 2 ? c + 5 - m : c - m; else c = m > 2 ? c + m - 5 : c + m; }
        if (kStarXT[row][0] > b) for (int rr = row; rr <= 20; ++rr) if (kStarXT[rr][0] <= b) { row = rr; break; }
        r.angle = angle; r.row = row; r.x = kStarXT[row][angle]; r.y = c; r.radius = kStarRadius[angle]; r.flags = 0;
    }
}
static void starsInfo();
static void starsSelect(int k) {                                                   // Sub06_selectRec 1018:1eda
    if (k < 0 || k > 20) return;
    if (gStarMap.sel >= 0) gStarMap.r[gStarMap.sel].flags = 2;
    gStarMap.sel = k; gStarMap.r[k].flags = 1;
    if (gStarMap.wnd) { RECT ir = { 14, 8, 278, 272 }; InvalidateRect(gStarMap.wnd, &ir, FALSE); }
    starsInfo();
}
static void starsSelectCtl(int ctl) { for (int k = 0; k < 21; ++k) if (kStarFacts[k].ctl == ctl) { starsSelect(k); return; } }   // Sub06_selectByControl
static void starsRotate(int dir) {                                                 // Sub06_rotate 1018:1b02
    for (auto& r : gStarMap.r) { r.angle += dir * 2 - 1; if (r.angle > 35) r.angle = 0; if (r.angle < 0) r.angle = 35; r.x = kStarXT[r.row][r.angle]; r.radius = kStarRadius[r.angle]; }
    if (gStarMap.wnd) { RECT ir = { 14, 8, 278, 272 }; InvalidateRect(gStarMap.wnd, &ir, FALSE); }
}
// StarDisplay_updateInfoPanel (1020:36f6): "Star: <name>"; the habitable probability only on the destination screen
// (sub6+0x4a != 0) for a probe target
static void starsInfo() {
    HWND d = gStarMap.info; int k = gStarMap.sel; if (!d || k < 0) return;
    std::string cap = "Star: "; cap += kStars[k + 1].name; SetWindowTextA(d, cap.c_str());
    const StarFacts& f = kStarFacts[k];
    SetDlgItemTextA(d, 271, f.spec); SetDlgItemTextA(d, 272, f.mass); SetDlgItemTextA(d, 275, f.dist); SetDlgItemTextA(d, 274, f.travel);
    bool probed = false; if (G.world) for (int c : G.world->game.probeTargets) if (c == f.ctl) probed = true;
    SetDlgItemTextA(d, 273, gStarMap.entries != 0 && probed ? f.hab : resString(1497).c_str());
    if (gNgDlg && GetDlgItem(gNgDlg, f.ctl)) SetFocus(GetDlgItem(gNgDlg, f.ctl));
}
static INT_PTR CALLBACK StarInfoProc(HWND, UINT m, WPARAM, LPARAM) { return m == WM_INITDIALOG; }
static LRESULT CALLBACK StarDisplayProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {                                                               // StarField_paint 1020:3fa0
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        drawPicture(dc, G.lib->image(154), 0, 0);
        HGDIOBJ ob = SelectObject(dc, GetStockObject(WHITE_BRUSH)), op = SelectObject(dc, GetStockObject(WHITE_PEN));
        for (auto& r : gStarMap.r) {
            int cx = 153 + r.x, cy = 136 + r.y, R = r.radius;
            Ellipse(dc, cx - R, cy - R, cx + R, cy + R);
            if (r.flags & 1) {
                SelectObject(dc, GetStockObject(NULL_BRUSH)); HPEN pen = CreatePen(PS_SOLID, 1, RGB(255, 0, 0)); SelectObject(dc, pen);   // PALETTEINDEX(0xf9)
                Rectangle(dc, cx - 5, cy - 5, cx + 5, cy + 5);
                SelectObject(dc, GetStockObject(WHITE_BRUSH)); SelectObject(dc, GetStockObject(WHITE_PEN)); DeleteObject(pen);
            }
        }
        SelectObject(dc, ob); SelectObject(dc, op);
        drawPicture(dc, G.lib->image(gStarMap.pressed == 0xf4 ? 429 : 428), 0, 241);   // FUN_1008_3bd6 image buttons (sttgbutn.bmp)
        drawPicture(dc, G.lib->image(gStarMap.pressed == 0xf5 ? 431 : 430), 245, 241);
        EndPaint(h, &ps); return 0; }
    case WM_LBUTTONDOWN: {
        POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
        RECT b1 = { 0, 241, 48, 290 }, b2 = { 245, 241, 295, 290 };
        if (PtInRect(&b1, p) || PtInRect(&b2, p)) { gStarMap.pressed = PtInRect(&b1, p) ? 0xf4 : 0xf5; SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0; }
        for (int k = 0; k < 21; ++k) {                                             // Sub06_hitTest: 12x12, first hit wins
            RECT r = { 153 + gStarMap.r[k].x - 6, 136 + gStarMap.r[k].y - 6, 153 + gStarMap.r[k].x + 6, 136 + gStarMap.r[k].y + 6 };
            if (PtInRect(&r, p)) { starsSelect(k); break; }
        }
        return 0; }
    case WM_LBUTTONUP:
        if (gStarMap.pressed) {
            int cmd = gStarMap.pressed; gStarMap.pressed = 0; ReleaseCapture();
            POINT p = { (short)LOWORD(l), (short)HIWORD(l) }; RECT b = cmd == 0xf4 ? RECT{ 0, 241, 48, 290 } : RECT{ 245, 241, 295, 290 };
            if (PtInRect(&b, p)) starsRotate(cmd == 0xf4 ? 0 : 1);
            InvalidateRect(h, nullptr, FALSE);
        }
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
// C_1020_3d08 create (1020:38aa): window at the screen origin + (20, 20), client = the bitmap; the info panel 3 px below
void openStarDisplay() {
    static bool reg = false; HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!reg) { WNDCLASSA wc = {}; wc.lpfnWndProc = StarDisplayProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = "OutpostStarDisplay"; RegisterClassA(&wc); reg = true; }
    if (!gStarMap.built) { starsProject(); gStarMap.built = true; }                // Sub06_buildStarRecs: records persist from win 5 to win 4
    else { if (gStarMap.sel >= 0) gStarMap.r[gStarMap.sel].flags = 0; gStarMap.sel = -1; gStarMap.entries++; }
    DWORD style = WS_CHILD | WS_CAPTION | WS_CLIPSIBLINGS | WS_VISIBLE;
    RECT r = { 0, 0, 295, 290 }; AdjustWindowRect(&r, style, FALSE);
    POINT o = msOff(gFrame);
    gStarMap.wnd = CreateWindowExA(0, "OutpostStarDisplay", resString(1513).c_str(), style, o.x + 20, o.y + 20, r.right - r.left, r.bottom - r.top, gFrame, nullptr, inst, nullptr);
    theme::window(gStarMap.wnd);
    gStarMap.info = CreateDialogParamA(inst, MAKEINTRESOURCEA(4032), gFrame, StarInfoProc, 0);
    RECT wr; GetWindowRect(gStarMap.wnd, &wr);
    SetWindowPos(gStarMap.info, HWND_TOP, wr.left, wr.bottom + 3, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
}
void closeStarDisplay() {
    if (gStarMap.info) { DestroyWindow(gStarMap.info); gStarMap.info = nullptr; }
    if (gStarMap.wnd) { DestroyWindow(gStarMap.wnd); gStarMap.wnd = nullptr; }
}
// the selection dialogs sit to the right of the Star Display (FUN_1040_826c: x = right + 3, y = top - 2)
void placeBesideStars(HWND d) { if (!gStarMap.wnd) return; RECT wr; GetWindowRect(gStarMap.wnd, &wr); SetWindowPos(d, nullptr, wr.right + 3, wr.top - 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER); }

// Dialog kind 5 "Star Selection" (C_1040_2956, 4029): pick up to 4 interstellar probe targets; Launch -> cmd 0xc8
bool gStarShort = false;                                               // C_1040_2956 +0x94: no probe left (the count 4018 then turns red)
INT_PTR CALLBACK StarSelProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    GameState& g = G.world->game;
    auto left = [&]() { int n = 0; for (int id = 0x1a0; id <= 0x1b4; ++id) if (IsDlgButtonChecked(d, id)) n++; return g.probesLeft - n; };
    switch (m) {
    case WM_INITDIALOG: gStarShort = false; placeBesideStars(d); SetDlgItemInt(d, 4018, g.probesLeft, TRUE); gNgDlg = d; EnableWindow(GetDlgItem(d, 4017), FALSE); starsSelectCtl(0x1a0); return TRUE;   // kind 5 create (1040:2490): Launch off, selects Alpha Aquilae
    case WM_CTLCOLORSTATIC:                                           // 1040:27cc: the "Probes Available" count is red once no probe is left
        if ((HWND)l != GetDlgItem(d, 4018) || !gStarShort) return FALSE;
        { HDC dc = (HDC)w; INT_PTR br = theme::ctlColor(WM_CTLCOLORSTATIC, dc, (HWND)l);
          if (!br) { SetBkColor(dc, GetSysColor(COLOR_BTNFACE)); br = (INT_PTR)GetSysColorBrush(COLOR_BTNFACE); }
          SetTextColor(dc, RGB(255, 0, 0));                             // GDI::SETTEXTCOLOR(hdc, 0x0000ff) at 1040:285d
          return br; }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id >= 0x1a0 && id <= 0x1b4) {                            // C_1040_2956_onCommand (1040:2512)
            int l = left();
            gStarShort = l < 1;                                       // checked: 0x92 -= 1, 0x94 = 1 once it is below 1; unchecked: 0x94 = 0 once it is above 0
            if (!IsDlgButtonChecked(d, id)) { if (l == g.probesLeft) EnableWindow(GetDlgItem(d, 4017), FALSE); }   // unchecked: Launch off again once nothing is selected
            else { EnableWindow(GetDlgItem(d, 4017), TRUE); if (HIWORD(w) == BN_CLICKED) starsSelectCtl(id); }       // checked: Launch on, the star display follows
            if (l >= 0 && l <= g.probesLeft) SetDlgItemInt(d, 4018, l, TRUE);                                       // the label stops at 0: it is not rewritten while more stars than probes are ticked
            return TRUE; }
        if (id != 4017) return FALSE;
        int l = left();
        if (l < 0) { MessageBoxA(d, resString(1404).c_str(), "Outpost", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
        if (l > 0) { media::playVoice(0xc2); if (MessageBoxA(d, resString(1405).c_str(), "Outpost", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return TRUE; }
        g.probeTargets.clear(); for (int c = 0x1a0; c <= 0x1b4; ++c) if (IsDlgButtonChecked(d, c)) g.probeTargets.push_back(c);
        g.probesLeft = l;
        closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xc8, 0); return TRUE; }
    }
    return FALSE;
}

// Report type 8 "Ship Configuration Setup" (C_1038_99a2, 4010; table DS:0x5a70): spins change counts within min..max
// while weight (4009) and funds (4008) last; Launch stores the cargo list (sub 8) and satellites (sub 9), cmd 0xed -> 0xc6
struct ShipItem { int code, min, max; };
const ShipItem kShipItems[15] = { {128,2,4}, {129,1,20}, {130,1,20}, {62,2,4}, {65,2,4}, {10,2,2}, {19,1,2}, {131,0,10}, {18,0,20},
                                  {132,0,4}, {133,0,4}, {134,0,2}, {135,0,10}, {136,0,4}, {137,0,4} };
const int kShipWeight = 150, kShipFunds = 300;   // starting budget: the report's FormatField defaults (reports_map.md 3.15, confirmed)
int gShipWeight = 0, gShipFunds = 0;
INT_PTR CALLBACK ShipProc(HWND d, UINT m, WPARAM w, LPARAM) {
    auto weight = [&](int k) { return (int)GetDlgItemInt(d, 5000 + 4 * k, nullptr, FALSE); };
    auto cost = [&](int k) { return (int)GetDlgItemInt(d, 5001 + 4 * k, nullptr, FALSE); };
    auto count = [&](int k) { return (int)GetDlgItemInt(d, 5002 + 4 * k, nullptr, FALSE); };
    switch (m) {
    case WM_INITDIALOG:
        placeNgDialog(d, 10, 10);                                    // Shared_vslot2_1040_b230 (1040:b230), called first by C_1038_99a2_create: view origin + (10 + SM_CYCAPTION * k), k = 0 for the first report window
        gShipWeight = kShipWeight; gShipFunds = kShipFunds;
        for (int k = 0; k < 15; ++k) { SetDlgItemInt(d, 5002 + 4 * k, kShipItems[k].min, FALSE); gShipWeight -= weight(k) * kShipItems[k].min; gShipFunds -= cost(k) * kShipItems[k].min; }
        for (int k = 0; k < 15; ++k) shipCompose(k, kShipItems[k].min);                                 // the ship picture for the initial counts
        SetDlgItemInt(d, 4009, gShipWeight, TRUE); SetDlgItemInt(d, 4008, gShipFunds, TRUE);
        media::playVoice(0x95);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id >= 5003 && id <= 5059 && (id - 5003) % 4 == 0) {   // C_1038_99a2_vslot21
            int k = (id - 5003) / 4, dir = HIWORD(w) == 1 ? 1 : -1, v = count(k) + dir;
            if (v < kShipItems[k].min || v > kShipItems[k].max) return TRUE;
            int dw = weight(k) * dir, df = cost(k) * dir;
            if (gShipWeight - dw < 0 || gShipFunds - df < 0) return TRUE;   // FUN_1038_9820
            gShipWeight -= dw; gShipFunds -= df;
            SetDlgItemInt(d, 5002 + 4 * k, v, FALSE); SetDlgItemInt(d, 4009, gShipWeight, TRUE); SetDlgItemInt(d, 4008, gShipFunds, TRUE);
            shipCompose(k, v);                                                                             // C_1038_99a2_m2a32
            return TRUE;
        }
        if (id != IDOK) return FALSE;
        if (gShipFunds > 0 && MessageBoxA(d, resString(0x5da).c_str(), resString(0x5db).c_str(), MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return TRUE;
        GameState& g = G.world->game; g.cargo.clear();
        for (int k = 0; k < 15; ++k) {                                // C_1038_99a2_vslot30
            int n = count(k), code = kShipItems[k].code; if (!n) continue;
            if (code < 0x83) g.cargo.push_back({ (int16_t)code, (int16_t)n });
            else { int i = code - 0x83; g.satCount[i] = (int16_t)n; g.satDeployed[i] = (int16_t)(code == 0x89 ? n : 0); }
        }
        closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xc6, 0); return TRUE; }
    }
    return FALSE;
}

// Dialog kind 8 "Destination Selection" (C_1038_bd70, 4031): Launch the checked star, or AI Select (table DS:0x5b84 by
// difficulty, confirm str 1521); FUN_1038_bc30 = SCSelect(star) + one turn; post 0xce
void launchToStar(int starIndex) {
    selectStar(*G.ctx, starIndex); G.index->build(*G.world);
    closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xce, 0);
}
INT_PTR CALLBACK DestProc(HWND d, UINT m, WPARAM w, LPARAM) {
    GameState& g = G.world->game;
    switch (m) {
    case WM_INITDIALOG:
        placeBesideStars(d); gNgDlg = d;
        if (!g.probeTargets.empty()) for (int c = 0x1a0; c <= 0x1b4; ++c)
            if (std::find(g.probeTargets.begin(), g.probeTargets.end(), c) == g.probeTargets.end()) EnableWindow(GetDlgItem(d, c), FALSE);
        if (!g.probeTargets.empty()) starsSelectCtl(g.probeTargets.front());       // kind 8 create: the first probe target
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id >= 0x1a0 && id <= 0x1b4) { for (int c = 0x1a0; c <= 0x1b4; ++c) CheckDlgButton(d, c, c == id ? BST_CHECKED : BST_UNCHECKED); starsSelectCtl(id); return TRUE; }   // BS_3STATE: one at a time
        if (id == 4017) { for (int c = 0x1a0; c <= 0x1b4; ++c) if (IsDlgButtonChecked(d, c) == BST_CHECKED) { launchToStar(starForControl(c)); return TRUE; } return TRUE; }
        if (id == 4030) {
            static const char* const easy[] = { "Alpha Centauri B", "Delta Pavonis", "Sigma Draconis", "Tau Ceti" };
            static const char* const mid[] = { "Alpha Centauri A", "Beta Hydri", "82 Eridani", "Eta Cassiopeiae A", "70 Ophiuchi A" };
            static const char* const hard[] = { "Epsilon Eridani", "HR 8832", "36 Ophiuchi A", "36 Ophiuchi B" };
            int dif = g.difficulty <= 2 ? 2 : g.difficulty;
            const char* const* list = dif == 2 ? easy : dif == 3 ? mid : hard; int n = dif == 3 ? 5 : 4;
            const char* pick = list[G.ctx->rand(0, n - 1)];
            int star = 0; for (int i = 1; i <= 21; ++i) if (!strcmp(kStars[i].name, pick)) star = i;
            std::string q = resString(1521); char b[256]; snprintf(b, sizeof b, "%s %s!", q.c_str(), pick);   // wsprintf(DS:0x5bc0 "%s %s!", str 1521, name)
            if (MessageBoxA(d, b, resString(0x57b).c_str(), MB_OKCANCEL | MB_ICONQUESTION) == IDOK && star) launchToStar(star);
            return TRUE;
        }
        return FALSE; }
    }
    return FALSE;
}

// Dialog kind 0x15 "Interstellar Launch System" (C_1038_d6ea, 318; onCommand 1038:d400). Seven image buttons (table DS:0x5c0c, images
// 0x102 up / 0x103 down / 0x104 disabled) form two chains, each step enabling the next, playing its sound and setting its status
// label (0x13f..0x143) to "Go" / "Launch" / "Standby" (strings 1607 / 1608 / 1609):
//   Interstellar Probe 0x14a -> Pressurize Fuel 0x145 -> Launch Probe 0x146       (label 0x140; "Ready for launch" label 0x144)
//   Starship 0x14b -> Pressurize Fuel 0x147 -> Reactor to Full Power 0x148 -> Launch Starship 0x149
// Launching the last probe disables 0x14a and sets label 0x144 to "None" (string 1329), as create does when no probe is aboard.
INT_PTR CALLBACK LaunchProc(HWND d, UINT m, WPARAM w, LPARAM) {
    GameState& g = G.world->game;
    auto probes = [&]() { return g.satCount[3] - g.satDeployed[3]; };            // FUN_1010_659a(sub9, 0x86)
    auto enable = [&](int id, bool on) { EnableWindow(GetDlgItem(d, id), on); };
    auto status = [&](int ctl, int str) { SetDlgItemTextA(d, ctl, resString(str).c_str()); };
    switch (m) {
    case WM_INITDIALOG: {
        centreOnScreen(d);                                                   // FUN_1040_826c(this, -1, -1) at 1038:d2a2
        static const struct { int id, x, y; bool on; } kBtns[] = {          // DS:0x5c0c: dialog units, enabled at the start
            { 0x14a, 5, 14, true }, { 0x14b, 5, 27, true }, { 0x145, 5, 61, false }, { 0x146, 5, 74, false },
            { 0x147, 5, 103, false }, { 0x148, 5, 116, false }, { 0x149, 5, 129, false } };
        for (auto& b : kBtns) {
            RECT r = { b.x, b.y, b.x + 1, b.y + 1 }; MapDialogRect(d, &r);
            lv::imageButton(d, b.id, r.left, r.top, 0x102, 0x103, 0x104);
            if (!b.on) enable(b.id, false);
        }
        if (probes() == 0) { enable(0x14a, false); status(0x144, 1329); }
        media::playVoice(0x9a);
        return TRUE; }
    case WM_COMMAND: {
        int ctl = 0, str = 0;                                                // the status label set at the end (local_6)
        switch (LOWORD(w)) {
        case 0x145: enable(0x146, true); ctl = 0x13f; str = 1607; media::playAsset(0x1f1); break;
        case 0x146:
            ctl = 0x140; str = 1608; media::playVoice(0xc4); g.satDeployed[3]++;   // FUN_1010_6604(sub9, 0x86)
            enable(0x145, false); status(0x13f, 1609); enable(0x146, false);
            if (probes() == 0) { enable(0x14a, false); status(0x144, 1329); }
            if (media::moviesOn()) PostMessageA(gFrame, WM_COMMAND, 0xaf, 0);
            break;
        case 0x147: enable(0x148, true); ctl = 0x141; str = 1607; media::playAsset(0x1f5); break;
        case 0x148: enable(0x149, true); ctl = 0x142; str = 1607; media::playAsset(0x1f2); break;
        case 0x149: closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xb8, 0); return TRUE;
        case 0x14a: enable(0x145, true); ctl = 0x140; str = 1609; break;
        case 0x14b: enable(0x147, true); break;
        default: return FALSE;
        }
        if (ctl) status(ctl, str);
        return TRUE; }
    }
    return FALSE;
}

// Window 7 (C_1020_270c / C_1020_1e7a, template 4045): the star (img 0x1b4) and its planets (img 0x1b5 + template - 1,
// 0x1bf unknown); click a planet, Select: landable (kind < 10) -> 0xde, else str 1578. Blind (no ULBI/interstellar probe
// data): only the star and one unknown planet.
struct PlanetSlot { RECT r; int slot; int tpl; int img; };
std::vector<PlanetSlot> gPlanetSlots; int gPlanetSel = 0; bool gBlind = false;
void updatePlanetInfo();
// The system row both "Star System" windows paint above their facts (C_1020_2518 1020:2020 for window 7, C_1018_66c0
// 1018:623e for the Orbital Launch planet data): star then planets, x from 20 advancing by width + 20 (+5 after the
// star), each centred in a 100-pixel band (1020:2286 / 1018:642e); rulers at y 5 and 95 from the first body's left to
// the last one's right with a tick at each centre (1020:229c / 1018:6444); an up-pointing triangle under the selected
// planet at (centre, 87), vertices DS:0x4248 (0,-5) (-5,0) (5,0) (1020:239c / 1018:6544). Pen and brush: palette 0x25,
// or red (0xff) in window 7 when the selected planet cannot be landed on (FUN_1010_4df0).
std::vector<PlanetSlot> systemRow(bool blind) {
    std::vector<PlanetSlot> row; int x = 20;
    auto add = [&](int slot, int tpl, int img) {
        opgfx::Surface pic = G.lib->image(img); int w = pic.w, h = pic.h; int y = (100 - h) / 2;
        row.push_back({ { x, y, x + w, y + h }, slot, tpl, img }); x += w + 20 + (row.size() == 1 ? 5 : 0);
    };
    add(0, 0, 0x1b4);
    int n = (int)G.world->planets.size(); if (blind) n = std::min(n, 1);
    for (int i = 0; i < n; ++i) { auto& p = G.world->planets[i]; add((int)(p.hdr.v4 & 0xffffff), p.kind, blind ? 0x1bf : 0x1b5 + p.kind - 1); }
    return row;
}
void paintSystemRow(HDC dc, const std::vector<PlanetSlot>& row, int sel, COLORREF marker) {
    if (row.empty()) return;
    COLORREF face = theme::colour(COLOR_BTNFACE);
    for (auto& b : row) {
        opgfx::Surface pic = G.lib->image(b.img); if (!pic.w) continue;
        pic.pal[0xff] = opgfx::Rgb{ (uint8_t)GetRValue(face), (uint8_t)GetGValue(face), (uint8_t)GetBValue(face) };   // key: the window (white in Windows 3.1)
        drawPicture(dc, pic, b.r.left, b.r.top);
    }
    COLORREF c = RGB(BB.pal[0x25].r, BB.pal[0x25].g, BB.pal[0x25].b);
    HPEN pen = CreatePen(PS_SOLID, 1, c); HGDIOBJ op = SelectObject(dc, pen);
    for (int y : { 5, 95 }) {
        MoveToEx(dc, row.front().r.left, y, nullptr); LineTo(dc, row.back().r.right, y);
        for (auto& b : row) { int mx = (b.r.right - b.r.left) / 2 + b.r.left; MoveToEx(dc, mx, y, nullptr); LineTo(dc, mx, y == 5 ? 10 : 90); }
    }
    for (auto& b : row) if (b.slot && b.slot == sel) {
        HPEN mp = CreatePen(PS_SOLID, 1, marker); HBRUSH mb = CreateSolidBrush(marker);
        HGDIOBJ op2 = SelectObject(dc, mp), ob = SelectObject(dc, mb);
        int mx = (b.r.right - b.r.left) / 2 + b.r.left; POINT tri[3] = { { mx, 87 - 5 }, { mx - 5, 87 }, { mx + 5, 87 } };
        Polygon(dc, tri, 3);
        SelectObject(dc, op2); SelectObject(dc, ob); DeleteObject(mp); DeleteObject(mb);
    }
    SelectObject(dc, op); DeleteObject(pen);
}
bool planetLandable(int slot) { for (auto& p : G.world->planets) if ((int)(p.hdr.v4 & 0xffffff) == slot) return p.sC < 10; return false; }
// Star System windows (MainGameWindow_create 1020:179c = window 7, WindowBase2_create 1018:5e9a = the Orbital Launch planet data): sub 0x39's
// rectangle is max(316, system row width) wide (ctor 1010:4a8a sets 0x13c; Sub39_init 1010:4c3e raises it to 20 + 5 + sum(20 + body width), the
// end of the row systemRow lays out) and SM_CYCAPTION + client height tall. Window 7 is centred on the screen and its Select button and
// message (373) are centred in the widened window; the planet data sits right of the centre line (x = screenW / 2 + 3); y is centred in both.
void placeStarSystemWindow(HWND d, const std::vector<PlanetSlot>& row, bool window7) {
    int sw, sh; if (!frameScreen(sw, sh)) return;
    int cx = std::max(316, row.empty() ? 0 : (int)row.back().r.right + 20);
    RECT cr; GetClientRect(d, &cr); int h = GetSystemMetrics(SM_CYCAPTION) + cr.bottom;
    int ow, oh; outerSize(d, ow, oh);
    placeInFrame(d, window7 ? (sw - cx) / 2 : sw / 2 + 3, (sh - h) / 2, cx, oh);
    if (!window7) return;
    GetClientRect(d, &cr);
    for (int id : { (int)IDOK, 373 }) if (HWND c = GetDlgItem(d, id)) {      // MOVEWINDOW(child, (width - w) / 2, y, w, h)
        RECT r; GetWindowRect(c, &r); POINT p = { r.left, r.top }; ScreenToClient(d, &p);
        SetWindowPos(c, nullptr, (cr.right - (r.right - r.left)) / 2, p.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    }
}
INT_PTR CALLBACK PlanetSelProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_INITDIALOG: placeStarSystemWindow(d, gPlanetSlots, true); return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(d, &ps);
        bool ok = gPlanetSel > 0 && planetLandable(gPlanetSel);
        paintSystemRow(dc, gPlanetSlots, gPlanetSel, ok || gBlind ? RGB(BB.pal[0x25].r, BB.pal[0x25].g, BB.pal[0x25].b) : RGB(255, 0, 0));
        EndPaint(d, &ps); return TRUE; }
    case WM_LBUTTONDOWN: {                                            // MainGameWindow_vslot17 1020:1bd4 / FUN_1010_4e08
        POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; int hit = -1;
        for (size_t i = 0; i < gPlanetSlots.size(); ++i) if (PtInRect(&gPlanetSlots[i].r, pt)) { hit = (int)i; break; }
        if (hit < 0) return TRUE;
        bool warn = hit == 0;                                         // the star
        if (hit > 0) {
            gPlanetSel = gPlanetSlots[hit].slot; updatePlanetInfo(); EnableWindow(GetDlgItem(d, IDOK), TRUE);
            if (!gBlind && !planetLandable(gPlanetSel)) { warn = true; if (gPlanetSlots.size() > 2) EnableWindow(GetDlgItem(d, IDOK), FALSE); }
            InvalidateRect(d, nullptr, TRUE);
        }
        if (warn) MessageBoxA(d, resString(1578).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION);
        return TRUE; }
    case WM_COMMAND:
        if (LOWORD(w) != IDOK) return FALSE;
        if (gPlanetSel < 1) return TRUE;
        for (auto& p : G.world->planets) if ((p.hdr.v4 & 0xffffff) == gPlanetSel) {
            if (p.sC >= 10) { if (gBlind) { closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xee, 0); return TRUE; }
                              MessageBoxA(d, resString(1578).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            G.world->game.planetSlot = gPlanetSel;
            closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0xde, 0); return TRUE;
        }
        return TRUE;
    }
    return FALSE;
}
// Sub39_loadPlanetFacts (1010:4e9e): the nine fact strings of a planet template come verbatim from RCDATA 333..342
// (DS:0x1384 template -> resource, DS:0x139a field -> controls 437..445)
void fillPlanetFacts(HWND d, int tpl) {
    static const int kRes[11] = { 0, 333, 334, 338, 335, 336, 337, 339, 340, 341, 342 };
    if (tpl < 1 || tpl > 10) return;
    HINSTANCE inst = GetModuleHandleA(nullptr);
    HRSRC r = FindResourceA(inst, MAKEINTRESOURCEA(kRes[tpl]), (LPCSTR)RT_RCDATA); if (!r) return;
    const char* p = (const char*)LockResource(LoadResource(inst, r)); DWORD n = SizeofResource(inst, r); if (!p) return;
    const char* end = p + n;
    for (int i = 0; i < 9 && p < end; ++i) { std::string t(p, strnlen(p, end - p)); SetDlgItemTextA(d, 437 + i, t.c_str()); p += t.size() + 1; }
}
std::string starSystemName() { return G.world->starSystems.empty() ? std::string() : G.world->starSystems[0].name; }
// win 7 (MainGameWindow_create 1020:179c, PlanetSel_fillFacts 1020:2488): the facts need an interstellar probe; otherwise
// static 373 covers them with 1837 (blind), the template's ULBI text, or 1839 (no terrestrial planet: the game is over)
bool gPlanetFacts = false;
// The ULBI / no-planets message (control 373) is laid over the fact rows; sibling statics have no WS_CLIPSIBLINGS, so on
// current Windows the rows paint over it. Hide the controls it covers while it is up (the original's intended look).
void coverWithStatic(HWND dlg, HWND st, bool show) {
    if (!st) return;
    RECT sr; GetWindowRect(st, &sr);
    for (HWND c = GetWindow(dlg, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (c == st || GetDlgCtrlID(c) == IDOK) continue;
        RECT cr, x; GetWindowRect(c, &cr); if (IntersectRect(&x, &sr, &cr)) ShowWindow(c, show ? SW_HIDE : SW_SHOW);
    }
    ShowWindow(st, show ? SW_SHOW : SW_HIDE);
}
void updatePlanetInfo() {
    if (!gNgDlg) return;
    GameState& g = G.world->game;
    SetWindowTextA(gNgDlg, ("Star System: " + starSystemName()).c_str());   // strcat of the star's name
    int tpl = 0; bool landable = true;
    for (auto& p : G.world->planets) if ((p.hdr.v4 & 0xffffff) == gPlanetSel) { tpl = p.kind; landable = p.sC < 10; }
    bool none = gPlanetSlots.size() <= 1 || (gPlanetSlots.size() < 3 && gPlanetSel > 0 && !landable);   // FUN_1020_1da8 (+0x96)
    gPlanetFacts = g.satDeployed[3] > 0 && !none;
    HWND st = GetDlgItem(gNgDlg, 373);
    if (!gPlanetFacts) {
        static std::string ulbi; if (ulbi.empty() && st) { char b[512]; GetWindowTextA(st, b, sizeof b); ulbi = b; }
        if (none) { SetWindowTextA(st, resString(1839).c_str()); SetDlgItemTextA(gNgDlg, IDOK, resString(1022).c_str()); }
        else if (gBlind) { SetWindowTextA(st, resString(1837).c_str()); SetDlgItemTextA(gNgDlg, IDOK, resString(1838).c_str()); }
        else SetWindowTextA(st, ulbi.c_str());
        coverWithStatic(gNgDlg, st, true);
    } else {
        coverWithStatic(gNgDlg, st, false);
        fillPlanetFacts(gNgDlg, tpl);
    }
}
void layoutPlanets() {                                                 // sub39 defaults: slot 1 (the first planet) selected
    GameState& g = G.world->game;
    gBlind = g.satDeployed[6] == 0 && g.satDeployed[3] == 0;
    gPlanetSlots = systemRow(gBlind);
    gPlanetSel = gPlanetSlots.size() > 1 ? gPlanetSlots[1].slot : 0;
}

// Dialog kind 0x16 "Orbital Launch System" (C_1040_067c, 358; rows DS:0x5c60) + kind 0x17 planet data (4048)
HWND gPlanetData = nullptr;
void planetDataUpdate() {
    if (!gPlanetData) return;
    for (auto& p : G.world->planets) if ((p.hdr.v4 & 0xffffff) == G.world->game.planetSlot) {
        SetWindowTextA(gPlanetData, ("Star System: " + starSystemName()).c_str());
        fillPlanetFacts(gPlanetData, p.kind);                       // OrbitalPlanetView_fillFacts 1018:6630: always
        if (G.world->game.satDeployed[1] > 0) {                      // PlanetData_setGeoProbeInfo 1018:6086: "%d" of the deposit-range midpoint / max depth
            int lo, hi; depositRange(p.sC, lo, hi); SetDlgItemInt(gPlanetData, 446, lo + (hi - lo) / 2, TRUE);
            SetDlgItemInt(gPlanetData, 447, maxDigDepth(p.sC), TRUE);
        }
    }
}
// C_1018_66c0 paint (1018:623e): the same system row as window 7 (see systemRow), marker always palette 0x25
void paintPlanetDataSystem(HWND, HDC dc) {
    if (!G.world) return;
    paintSystemRow(dc, systemRow(false), G.world->game.planetSlot, RGB(BB.pal[0x25].r, BB.pal[0x25].g, BB.pal[0x25].b));
}
INT_PTR CALLBACK PlanetDataProc(HWND d, UINT m, WPARAM, LPARAM) {
    if (m == WM_INITDIALOG) { placeStarSystemWindow(d, systemRow(false), false); return TRUE; }
    if (m == WM_PAINT) { PAINTSTRUCT ps; HDC dc = BeginPaint(d, &ps); paintPlanetDataSystem(d, dc); EndPaint(d, &ps); return TRUE; }
    return FALSE;
}
// Orbital Launch System (C_1040_067c): eight ImageButtons (isDlg 1, images 0x102 normal / 0x103 pressed / 0x104 disabled) from the table
// DS:0x5c60 {x, y, id, satellite code, status label, "Ready to Launch" string 0x646, movie cmd} - 0x167..0x16a the satellites (codes
// 0x83 Solar, 0x85 Weather, 0x87 Communication, 0x88 Orbital Observer), 0x16b Deploy, 0x16c the probe (0x84), 0x16d Launch Probe,
// 0x16e Launch Seed Factory (code 10). FUN_1040_0558(row): enabled when count - deployed (FUN_1010_659a) is not 0 or the code is 10, the
// row's status label = string 1609 "Standby" / 1329 "None"; a selection (onCommand 1040:0170) disables the other three satellites
// (FUN_1040_060e), enables Deploy and sets the row's label to string 1606 "Ready to Launch".
struct SatRow { int x, y, id, code, status, movie; };
const SatRow kSatRows[8] = { { 7, 20, 0x167, 0x83, 367, 0xba }, { 7, 35, 0x168, 0x85, 368, 0xab }, { 7, 50, 0x169, 0x87, 369, 0xb9 }, { 7, 65, 0x16a, 0x88, 370, 0xb6 },
                             { 44, 82, 0x16b, 0, 0, 0 }, { 7, 115, 0x16c, 0x84, 371, 0xbc }, { 43, 133, 0x16d, 0, 0, 0 }, { 7, 156, 0x16e, 10, 372, 0x7e } };
int gSatRow = 8, gProbeRow = 8;                                      // +0x92 / +0x94: the selected rows (8 = none)
int satLeft(int code) { GameState& g = G.world->game; int i = code - 0x83; return i >= 0 && i < 6 ? g.satCount[i] - g.satDeployed[i] : 0; }   // FUN_1010_659a
void orbitalRow(HWND d, int row) {                                     // FUN_1040_0558
    const SatRow& r = kSatRows[row]; bool ok = satLeft(r.code) != 0 || r.code == 10;
    EnableWindow(GetDlgItem(d, r.id), ok);
    if (r.status) SetDlgItemTextA(d, r.status, resString(ok ? 1609 : 1329).c_str());
}
INT_PTR CALLBACK OrbitalProc(HWND d, UINT m, WPARAM w, LPARAM) {
    GameState& g = G.world->game;
    switch (m) {
    case WM_INITDIALOG:
        { int sw, sh, ow, oh; if (frameScreen(sw, sh)) { outerSize(d, ow, oh); placeInFrame(d, std::max(0, sw / 2 - ow - 3), (sh - oh) / 2); } }   // C_1040_067c_create 1040:0000: centred, then x = screenW / 2 - width - 3
        for (int i = 0; i < 8; ++i) { addImageButton(d, kSatRows[i].id, kSatRows[i].x, kSatRows[i].y, 0x102, 0x103, 0x104, false); orbitalRow(d, i); }
        gSatRow = gProbeRow = 8;
        gPlanetData = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4048), gFrame, PlanetDataProc, 0);
        ShowWindow(gPlanetData, SW_SHOW); planetDataUpdate();
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w); int movie = 0;
        if (id >= 0x167 && id <= 0x16a) {                             // select a satellite: the other three disabled, Deploy enabled
            for (int k = 0; k < 4; ++k) if (kSatRows[k].id != id) EnableWindow(GetDlgItem(d, kSatRows[k].id), FALSE);
            EnableWindow(GetDlgItem(d, 0x16b), TRUE); gSatRow = id - 0x167;
            SetDlgItemTextA(d, kSatRows[gSatRow].status, resString(1606).c_str()); return TRUE;
        }
        if (id == 0x16b) {                                            // deploy: sound 0x1de (not for the Orbital Observer row), FUN_1010_6604, rows 0..3 re-evaluated
            EnableWindow(GetDlgItem(d, 0x16b), FALSE);
            if (gSatRow != 3) media::playAsset(0x1de);
            if (gSatRow != 8) { const SatRow& r = kSatRows[gSatRow]; movie = r.movie; if (satLeft(r.code) > 0) g.satDeployed[r.code - 0x83]++; gSatRow = 8; }
            for (int k = 0; k < 4; ++k) orbitalRow(d, k);
            if (movie && media::moviesOn()) PostMessageA(gFrame, WM_COMMAND, movie, 0);
            return TRUE;
        }
        if (id == 0x16c) {                                            // the probe: Launch Probe enabled
            EnableWindow(GetDlgItem(d, 0x16d), TRUE); gProbeRow = 5; SetDlgItemTextA(d, 371, resString(1606).c_str()); return TRUE;
        }
        if (id == 0x16d) {                                            // launch the geological probe: sound, deploy, the planet data window updated
            EnableWindow(GetDlgItem(d, 0x16d), FALSE); media::playAsset(0x1de);
            if (gProbeRow != 8) { movie = kSatRows[5].movie; if (satLeft(0x84) > 0) g.satDeployed[1]++; gProbeRow = 8; }
            orbitalRow(d, 5); planetDataUpdate();
            if (movie && media::moviesOn()) PostMessageA(gFrame, WM_COMMAND, movie, 0);
            return TRUE;
        }
        if (id == 0x16e) {                                            // Launch Seed Factory: SCSelect(planet) + one turn, cmd 0x7e
            selectPlanet(*G.ctx, g.planetSlot, [](int idx, int& sw, int& sh) {
                for (int i = 0; i < opgfx::kSiteMapCount; ++i) if (opgfx::kSiteMaps[i].site == idx) if (const opgfx::Surface* sp = G.lib->file(opgfx::kSiteMaps[i].picture)) { sw = sp->w; sh = sp->h; return true; }
                sw = 300; sh = 150; return false; });
            G.index->build(*G.world);
            if (gPlanetData) { DestroyWindow(gPlanetData); gPlanetData = nullptr; }
            closeNgDialog(); PostMessageA(gFrame, WM_COMMAND, 0x7e, 0); return TRUE;
        }
        return FALSE; }
    }
    return FALSE;
}

// cmd 0xcb (FUN_1008_087e): a new simulator and World, then window 6
void startNewGame() {
    G.gameOver = false; G.shownEnd = 0;
    std::string err;
    if (G.tables.names.empty() && !loadBldgTables(G.gameDir, G.tables, &err)) { MessageBoxA(gFrame, err.c_str(), "Outpost", MB_OK | MB_ICONSTOP); return; }
    auto w = std::make_unique<World>(); newWorld(*w);
    w->loadRngState = G.ctx ? G.ctx->rngState : (uint32_t)GetTickCount(); // same session stream, seeded before generation
    adoptWorld(std::move(w), freshSaveLayout(), std::string());
    F.turnRun = false;
}

// Dialog kind 0x12 "AI Interface" (C_1038_e0d4, template 283; runtime buttons 0x11c..0x127, onCommand 1038:da68) and
// kind 0x1c "Master Reports" (451: 0x1c4 executive, 0x1c5 laboratories, 0x1c6 factories)
INT_PTR CALLBACK MasterReportsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame); addImageButton(d, 0x1c4, 6, 9); addImageButton(d, 0x1c5, 6, 22); addImageButton(d, 0x1c6, 6, 35); return TRUE;   // C_1038_e62e_create: ImageButtons 0xff/0x100/0x101
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == IDOK || id == IDCANCEL) { DestroyWindow(d); return TRUE; }
        if ((id == 0x1c4 || id == 0x1c5 || id == 0x1c6) && G.world) {
            ReportContext rc; rc.world = G.world.get(); rc.ix = G.index.get(); rc.tables = &G.tables; rc.colony = playerColony();
            if (id == 0x1c4) { syncReports(); int32_t key = 0; if (rc.colony) for (auto& r : rc.colony->refs0c) if (MapCell* m = G.index->cell(r.first)) if (Tile* t = G.index->tile(m->v16)) if (typeSetContains(t->bldType, TS_CommandCenters)) { key = m->hdr.v4; break; }
                if (key) openColonyReport(1, key); return TRUE; }
            syncReports(); lv::openMaster(id == 0x1c5); return TRUE; }   // 0x1c5 -> 0xe Laboratory Master, 0x1c6 -> 0xd Factory Master
        return FALSE; }
    }
    return FALSE;
}
// ---- Diplomacy / Trade (catalog/diplomacy_trade_map.md 3): kinds 0x1e (374), 0x1f (380), 0x20 (384), 0x21 (389),
// 0x22 (402). The original opens the next dialog and closes the current one; here each returns a code to dipChain.
static void dlgCaptionAi(HWND d) {                                     // caption = wsprintf(GetWindowText(), AI name)
    char fmt[128], b[256]; GetWindowTextA(d, fmt, sizeof fmt); snprintf(b, sizeof b, fmt, G.world->game.aiName.c_str()); SetWindowTextA(d, b);
}
static std::string dlgText(HWND d, int id) { char b[128] = ""; GetDlgItemTextA(d, id, b, sizeof b); return b; }
static void dipFillCombo(HWND d, int id, const std::vector<int32_t>& ids, bool none, const std::string& sel) {   // DlgDiplomacy_FillCombo 1038:c374
    HWND cb = GetDlgItem(d, id); SendMessageA(cb, CB_RESETCONTENT, 0, 0);
    for (int32_t cid : ids) if (Colony* c = G.index->colony(cid)) SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)c->name.c_str());
    std::string n = resString(0x531); if (none) SendMessageA(cb, CB_ADDSTRING, 0, (LPARAM)n.c_str());
    SendMessageA(cb, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)(none ? n : sel).c_str());
}
static void dipDropResize(HWND cb) {                                   // CBN_DROPDOWN: grow the drop list to show every entry
    int n = std::max(1, (int)SendMessageA(cb, CB_GETCOUNT, 0, 0)), ih = (int)SendMessageA(cb, CB_GETITEMHEIGHT, 0, 0), eh = (int)SendMessageA(cb, CB_GETITEMHEIGHT, (WPARAM)-1, 0);
    RECT r; GetWindowRect(cb, &r); SetWindowPos(cb, nullptr, 0, 0, r.right - r.left, eh + 8 + ih * n, SWP_NOMOVE | SWP_NOZORDER);
}
static std::string gDipOwn, gDipOther;                                 // Diplo_SetPendingPair (copied, see spec 3.1)
static void dipStatus(HWND d, int ownId, int otherId, bool trade) {    // DlgDiplomacy_UpdateStatus 1038:c294 / DlgTrade_UpdateStatus 1040:32a8
    std::string own = dlgText(d, ownId), other = dlgText(d, otherId);
    SetDlgItemTextA(d, 388, resString(opsim::diploStatusText(*G.world, other, own)).c_str());
    if (trade) EnableWindow(GetDlgItem(d, 385), opsim::tradeCanTrade(*G.world, other, own));
    else { int mask = opsim::diploButtonMask(*G.world, other, own); EnableWindow(GetDlgItem(d, 376), (mask & 1) != 0); EnableWindow(GetDlgItem(d, 375), (mask & 2) != 0); }
}
static void dipClose(HWND d, int next = 0);
static INT_PTR CALLBACK DiplomacyProc(HWND d, UINT m, WPARAM w, LPARAM l) {   // kind 0x1e, C_1038_c436
    switch (m) {
    case WM_INITDIALOG: { centreOn(d, gFrame); dlgCaptionAi(d); Colony* c = playerColony();
        dipFillCombo(d, 377, opsim::diploColonyList1(*G.world), false, c ? c->name : ""); dipFillCombo(d, 378, opsim::diploColonyList2(*G.world), true, "");
        dipStatus(d, 377, 378, false); return TRUE; }
    case WM_COMMAND: {
        int id = LOWORD(w); std::string own = dlgText(d, 377), other = dlgText(d, 378);   // DlgDiplomacy_ReadCombos
        if ((id == 377 || id == 378) && HIWORD(w) == CBN_SELCHANGE) { dipStatus(d, 377, 378, false); return TRUE; }
        if ((id == 377 || id == 378) && HIWORD(w) == CBN_DROPDOWN) { dipDropResize((HWND)l); return TRUE; }
        if (id == 375) { opsim::diploBreak(*G.ctx, other, own); char b[512]; snprintf(b, sizeof b, resString(1105).c_str(), other.c_str());
            MessageBoxA(d, b, "Outpost", MB_OK | MB_ICONEXCLAMATION); dipClose(d); return TRUE; }
        if (id == 376) { if (!opsim::diploCanOpen(*G.ctx, other, own)) { MessageBoxA(d, resString(1104).c_str(), "Outpost", MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            gDipOwn = own; gDipOther = other; dipClose(d, 0x1f); return TRUE; }
        if (id == IDCANCEL || id == IDOK) { dipClose(d); return TRUE; }
        return FALSE; }
    }
    return FALSE;
}
static INT_PTR CALLBACK InitiateContactProc(HWND d, UINT m, WPARAM w, LPARAM) {   // kind 0x1f, C_1038_c74c
    switch (m) {
    case WM_INITDIALOG: { centreOn(d, gFrame); dlgCaptionAi(d); char b[512]; snprintf(b, sizeof b, resString(2006).c_str(), gDipOther.c_str(), gDipOwn.c_str()); SetDlgItemTextA(d, 383, b); return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 381: MessageBoxA(d, resString(1107).c_str(), gDipOther.c_str(), MB_OK); dipClose(d); return TRUE;
        case 382: MessageBoxA(d, resString(1108).c_str(), gDipOther.c_str(), MB_OK); opsim::diploOpen(*G.ctx, gDipOther, gDipOwn); addLog(gDipOwn + ": trade agreement with " + gDipOther); dipClose(d); return TRUE;
        case IDCANCEL: case IDOK: dipClose(d); return TRUE;
        }
    }
    return FALSE;
}
static INT_PTR CALLBACK TradeProc(HWND d, UINT m, WPARAM w, LPARAM l) {   // kind 0x20, C_1040_3436
    switch (m) {
    case WM_INITDIALOG: { centreOn(d, gFrame); dlgCaptionAi(d); Colony* c = playerColony();
        dipFillCombo(d, 386, opsim::diploColonyList1(*G.world), false, c ? c->name : ""); dipFillCombo(d, 387, opsim::diploColonyList2(*G.world), true, "");
        dipStatus(d, 386, 387, true); return TRUE; }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if ((id == 386 || id == 387) && HIWORD(w) == CBN_SELCHANGE) { dipStatus(d, 386, 387, true); return TRUE; }
        if ((id == 386 || id == 387) && HIWORD(w) == CBN_DROPDOWN) { dipDropResize((HWND)l); return TRUE; }
        if (id == 385) { std::string own = dlgText(d, 386), other = dlgText(d, 387); opsim::tradeSetColonies(*G.ctx, other, own);
            dipClose(d, opsim::tradeSameOwner(*G.ctx) ? 0x25 : 0x21); return TRUE; }
        if (id == IDCANCEL || id == IDOK) { dipClose(d); return TRUE; }
        return FALSE; }
    }
    return FALSE;
}
struct TradeSessionState { int category = 0x188; int32_t offer = 0, avail = 0; int picture = 5; } gTS;
static void tsFill(HWND d) {                                           // DlgTradeSession_FillList
    SendDlgItemMessageA(d, 400, LB_RESETCONTENT, 0, 0);
    for (auto& it : opsim::tradeCategoryList(*G.ctx, gTS.category)) SendDlgItemMessageA(d, 400, LB_ADDSTRING, 0, (LPARAM)it.name.c_str());
}
static void tsSel(HWND d) {                                            // DlgTradeSession_OnSelChange 1040:3e08
    int sel = (int)SendDlgItemMessageA(d, 400, LB_GETCURSEL, 0, 0);
    gTS.offer = 0; gTS.avail = opsim::tradeItemQty(*G.ctx, sel, gTS.category);
    SetDlgItemInt(d, 398, 0, TRUE); SetDlgItemInt(d, 401, gTS.avail, TRUE); EnableWindow(GetDlgItem(d, 390), FALSE);
    gTS.picture = 5 + (gTS.category - 0x188); RECT r = { 5, 0x78, 0x69, 0xdc }; InvalidateRect(d, &r, TRUE);
}
static INT_PTR CALLBACK TradeSessionProc(HWND d, UINT m, WPARAM w, LPARAM) {   // kind 0x21, C_1040_3ffc
    switch (m) {
    case WM_INITDIALOG: { centreOn(d, gFrame); dlgCaptionAi(d); char b[512];
        snprintf(b, sizeof b, resString(2007).c_str(), G.ctx->trade.own.c_str(), G.ctx->trade.other.c_str()); SetDlgItemTextA(d, 391, b);
        gTS = TradeSessionState(); CheckRadioButton(d, 392, 397, 392); tsFill(d); tsSel(d); return TRUE; }
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(d, &ps); drawPicture(dc, G.lib->image(gTS.picture), 5, 0x78); EndPaint(d, &ps); return TRUE; }   // vslot24 1040:3d5e
    case WM_COMMAND: {
        int id = LOWORD(w);
        if (id == 392 || id == 395 || id == 396) { gTS.category = 0x188 + (id - 392); tsFill(d); tsSel(d); return TRUE; }
        if (id == 400 && HIWORD(w) == LBN_SELCHANGE) { tsSel(d); return TRUE; }
        if (id == 399) {                                               // vslot21: spin
            if (HIWORD(w) == 1) { if (gTS.offer < gTS.avail) gTS.offer++; } else if (gTS.offer > 0) gTS.offer--;
            SetDlgItemInt(d, 398, gTS.offer, TRUE); EnableWindow(GetDlgItem(d, 390), gTS.offer > 0); return TRUE; }
        if (id == 390) { int sel = (int)SendDlgItemMessageA(d, 400, LB_GETCURSEL, 0, 0); opsim::tradeSetOffer(*G.ctx, (int32_t)GetDlgItemInt(d, 398, nullptr, TRUE), sel, gTS.category); dipClose(d, 0x22); return TRUE; }
        if (id == IDCANCEL || id == IDOK) { dipClose(d); return TRUE; }
        return FALSE; }
    }
    return FALSE;
}
static INT_PTR CALLBACK TradeCounterProc(HWND d, UINT m, WPARAM w, LPARAM) {   // kind 0x22, DlgTradeCounter 1040:34a2
    switch (m) {
    case WM_INITDIALOG: { centreOn(d, gFrame); dlgCaptionAi(d); EnableWindow(GetDlgItem(d, 403), TRUE); char b[512]; std::string t;
        snprintf(b, sizeof b, resString(1099).c_str(), G.ctx->trade.own.c_str()); SetDlgItemTextA(d, 405, b);
        SetDlgItemTextA(d, 406, opsim::tradeOfferText(*G.ctx, t) ? t.c_str() : resString(0x424).c_str());
        SetDlgItemTextA(d, 407, resString(0x443).c_str());
        snprintf(b, sizeof b, resString(1100).c_str(), G.ctx->trade.other.c_str()); SetDlgItemTextA(d, 408, b);
        if (opsim::tradeMakeCounterOffer(*G.ctx, t)) SetDlgItemTextA(d, 409, t.c_str());
        else { SetDlgItemTextA(d, 409, resString(1101).c_str()); SetDlgItemTextA(d, 410, resString(1102).c_str()); EnableWindow(GetDlgItem(d, 403), FALSE); }
        return TRUE; }
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 403: MessageBoxA(d, resString(1103).c_str(), G.world->game.aiName.c_str(), MB_OK); opsim::tradeAccept(*G.ctx); addLog(G.ctx->trade.own + ": trade with " + G.ctx->trade.other + " accepted"); dipClose(d); return TRUE;
        case 404: dipClose(d, 0x21); return TRUE;
        case IDCANCEL: case IDOK: dipClose(d); return TRUE;
        }
    }
    return FALSE;
}
static void dipChain(HWND, int kind) {                                 // FUN_1038_af40 for the diplomacy / trade family: modeless, one window per kind
    msRefreshPanes();
    if (!kind) return;
    int tmpl = kind == 0x1e ? 374 : kind == 0x1f ? 380 : kind == 0x20 ? 384 : kind == 0x21 ? 389 : kind == 0x22 ? 402 : 0;
    DLGPROC p = kind == 0x1e ? DiplomacyProc : kind == 0x1f ? InitiateContactProc : kind == 0x20 ? TradeProc : kind == 0x21 ? TradeSessionProc : kind == 0x22 ? TradeCounterProc : nullptr;
    if (kind == 0x25) { if (Colony* c = G.index->colony(opsim::colonyIdByName(*G.world, G.ctx->trade.own))) openTransfer(c->v10); return; }   // same owner: Transfer Assets
    if (p) openKind(kind, tmpl, p);
}
static void dipClose(HWND d, int next) { DestroyWindow(d); dipChain(gFrame, next); }   // the original posts IDCANCEL to itself after opening the next kind
// ---- kind 0x1d Feature Naming (C_1038_ee6e, template 455): planet 0x1c8, landing site 0x1c9, colony 0x1ca -> kind 3 Rename
static INT_PTR CALLBACK FeatureNamingProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame); addImageButton(d, 0x1c8, 2, 7); addImageButton(d, 0x1c9, 2, 21); addImageButton(d, 0x1ca, 2, 34); return TRUE;   // DS:0xe8a; C_1038_ee6e_create: ImageButtons 0xff/0x100/0x101
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case 0x1c8: for (auto& p : G.world->planets) if (p.hdr.v4 == G.world->game.planetId) { int32_t id = p.hdr.v4;
                openRename(d, p.name, [id](const std::string& n) { for (auto& q : G.world->planets) if (q.hdr.v4 == id) { q.name = n; addLog("Planet renamed " + n); } msRefreshPanes(); }); }
            return TRUE;
        case 0x1c9: for (auto& s : G.world->landingSites) if (s.hdr.v4 == G.world->game.siteId) { int32_t id = s.hdr.v4;
                openRename(d, s.name, [id](const std::string& n) { for (auto& q : G.world->landingSites) if (q.hdr.v4 == id) { q.name = n; addLog("Site renamed " + n); } msRefreshPanes(); }); }
            return TRUE;
        case 0x1ca: if (Colony* c = playerColony()) openRename(d, c->name, [](const std::string& n) { if (Colony* q = playerColony()) { q->name = n; addLog("Colony renamed " + n); } msRefreshPanes(); });
            return TRUE;
        case IDOK: case IDCANCEL: DestroyWindow(d); return TRUE;
        }
    }
    return FALSE;
}
// ---- kind 0x2a Build in Rebel Colony (C_1038_90c8, template 6234)
static void rebelFill(HWND d) {                                        // DlgBuildRebel_Fill 1038:8f74
    SendDlgItemMessageA(d, 6235, LB_RESETCONTENT, 0, 0);
    if (opsim::rebelBuildBusy(*G.world)) { SendDlgItemMessageA(d, 6235, LB_ADDSTRING, 0, (LPARAM)resString(1106).c_str()); EnableWindow(GetDlgItem(d, IDOK), FALSE); return; }
    for (int t : opsim::rebelBuildList(*G.world)) { int k = (int)SendDlgItemMessageA(d, 6235, LB_ADDSTRING, 0, (LPARAM)typeDisplayName(t)); SendDlgItemMessageA(d, 6235, LB_SETITEMDATA, k, t); }
    EnableWindow(GetDlgItem(d, IDOK), TRUE);
}
static INT_PTR CALLBACK BuildRebelProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame); rebelFill(d); return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: { int k = (int)SendDlgItemMessageA(d, 6235, LB_GETCURSEL, 0, 0);
            if (k >= 0 && !opsim::rebelBuildBusy(*G.world)) { int t = (int)SendDlgItemMessageA(d, 6235, LB_GETITEMDATA, k, 0); opsim::rebelBuild(*G.ctx, t); addLog(std::string("Sneaking a ") + typeDisplayName(t) + " into the rebel colony"); }
            DestroyWindow(d); msRefreshPanes(); return TRUE; }
        case IDCANCEL: DestroyWindow(d); return TRUE;
        case 6209: { std::string a; for (int i = 2051; i <= 2056; ++i) a += resString(i); MessageBoxA(d, a.c_str(), "Outpost", MB_OK);   // DlgBuildRebel_Help 1038:8dda
            MessageBoxA(d, (resString(2057) + resString(2058)).c_str(), "Outpost", MB_OK); return TRUE; }
        }
    }
    return FALSE;
}
INT_PTR CALLBACK MacroProc(HWND d, UINT m, WPARAM w, LPARAM);
INT_PTR CALLBACK AiInterfaceProc(HWND d, UINT m, WPARAM w, LPARAM) {
    static const int ids[10] = { 0x11c, 0x11d, 0x11e, 0x120, 0x121, 0x122, 0x123, 0x125, 0x126, 0x127 };
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame);
        if (G.world && !G.world->game.aiName.empty()) SetWindowTextA(d, G.world->game.aiName.c_str());   // the window is titled with the AI's name (Kyle)
        // C_1038_e0d4_create (1038:d8ae): one ImageButton (FUN_1008_3bd6, isDlg 0) per DS:0xe22 table entry at its dialog-unit position, images
        // 0xff normal / 0x100 pressed / 0x101 disabled (treebutn.bmp 19 x 19), then OPButton_Enable(entry flag) = EnableWindow
        for (int i = 0; i < 10; ++i) EnableWindow(addImageButton(d, ids[i], 3, 9 + 13 * i), G.world && G.world->newspaper.aiButtons[i] != 0);
        return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w);
        switch (id) {
        case IDOK: case IDCANCEL: DestroyWindow(d); return TRUE;
        case 0x120: openKind(0x1c, 451, MasterReportsProc, 0, d); return TRUE;
        case 0x121: media::playVoice(0x15); MessageBoxA(d, resString(1772).c_str(), resString(1588).c_str(), MB_OK); return TRUE;   // caption string 0x634 "AI Help"
        case 0x122: readNewspaper(d); return TRUE;
        case 0x123: openKind(0x28, 6224, MacroProc, 0, d); return TRUE;
        case 0x125: media::playAsset(475); media::playVoice(0x48); MessageBoxA(d, resString(1836).c_str(), resString(1588).c_str(), MB_OK); return TRUE;   // str 0x72c, caption 0x634
        case 0x126: media::playVoice(0xcb); winHelp(d, 3, 0); return TRUE;
        case 0x127: {
            std::string q = resString(1830) + "\n" + resString(1831);
            if (MessageBoxA(d, q.c_str(), resString(1588).c_str(), MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {                                      // FUN_1038_dcb0: caption 0x634 "AI Help"
                media::playVoice(0x4a); MessageBoxA(d, resString(1832).c_str(), resString(1588).c_str(), MB_OK);
                G.ctx->post37(0x15, 0, 0, 1, 0); showNews();                                 // FUN_1038_dcb0: news kind 0x15 (the launch movies), cmd 0xfc
            } else { media::playVoice(0x4b); MessageBoxA(d, resString(1833).c_str(), resString(1588).c_str(), MB_OK); }
            return TRUE; }
        case 0x11c:                                                                    // Diplomacy (kind 0x1e): FUN_1038_df86 - only from turn 100 (FUN_1010_041a: turn counter < 100 -> message)
            if (!G.world || G.world->turnCounter < 100) { MessageBoxA(d, resString(2005).c_str(), G.world ? G.world->game.aiName.c_str() : "", MB_OK); return TRUE; }   // str 0x7d5, caption = the AI's name
            dipChain(d, 0x1e); return TRUE;
        case 0x11d: dipChain(d, 0x20); return TRUE;                                    // Trade (kind 0x20)
        case 0x11e: openKind(0x1d, 455, FeatureNamingProc, 0, d); return TRUE;   // Feature Naming (kind 0x1d)
        }
        return FALSE; }
    }
    return FALSE;
}
// Dialog kind 0x29 "Assign AI Managers" (C_1038_8876, 6227): managers 6228, the player's colonies 6229, tracks 6230
// (string 0x6d8 + track; Terraforming Complex only with ColonyTech +0x136), status 6231 (1076 idle / 1077 assigned);
// OK assigns (FUN_1008_b544), DeAssign 6232 (FUN_1008_b146), Rename 6233 (kind 3).
void assignFill(HWND d) {
    GameState& g = G.world->game;
    SendDlgItemMessageA(d, 6228, LB_RESETCONTENT, 0, 0); SendDlgItemMessageA(d, 6229, LB_RESETCONTENT, 0, 0); SendDlgItemMessageA(d, 6230, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < g.aiBuilders.size(); ++i) { int k = (int)SendDlgItemMessageA(d, 6228, LB_ADDSTRING, 0, (LPARAM)g.aiBuilders[i].name.c_str()); SendDlgItemMessageA(d, 6228, LB_SETITEMDATA, k, (LPARAM)i); }
    for (auto& c : G.world->colonies) if (c.colonyId == 0x8000001) { int k = (int)SendDlgItemMessageA(d, 6229, LB_ADDSTRING, 0, (LPARAM)c.name.c_str()); SendDlgItemMessageA(d, 6229, LB_SETITEMDATA, k, (LPARAM)c.hdr.v4); }
    bool terra = false; for (auto& t : G.world->sites) if (t.hdr.v4 == 0x8000001) terra = t.blk116[(0x136 - 0x116) / 2] != 0;
    for (int tr = 1; tr <= 14; ++tr) { if (tr == 11 && !terra) continue; std::string n = resString(0x6d8 + tr); int k = (int)SendDlgItemMessageA(d, 6230, LB_ADDSTRING, 0, (LPARAM)n.c_str()); SendDlgItemMessageA(d, 6230, LB_SETITEMDATA, k, tr); }
}
GameState::AiBuilder* assignSel(HWND d) {
    int k = (int)SendDlgItemMessageA(d, 6228, LB_GETCURSEL, 0, 0); if (k < 0) return nullptr;
    size_t i = (size_t)SendDlgItemMessageA(d, 6228, LB_GETITEMDATA, k, 0); return i < G.world->game.aiBuilders.size() ? &G.world->game.aiBuilders[i] : nullptr;
}
void assignStatus(HWND d) {
    GameState::AiBuilder* b = assignSel(d);
    SetDlgItemTextA(d, 6231, b ? resString(b->on ? 1077 : 1076).c_str() : "");
    EnableWindow(GetDlgItem(d, 6232), b && b->on); EnableWindow(GetDlgItem(d, 6233), b != nullptr);
    bool ok = b && SendDlgItemMessageA(d, 6229, LB_GETCURSEL, 0, 0) >= 0 && SendDlgItemMessageA(d, 6230, LB_GETCURSEL, 0, 0) >= 0;
    EnableWindow(GetDlgItem(d, IDOK), ok);
}
INT_PTR CALLBACK RenameProc(HWND d, UINT m, WPARAM w, LPARAM l) {     // dialog kind 3 "Name" (4025)
    RenameReq* q = (RenameReq*)GetWindowLongPtrA(d, DWLP_USER);
    switch (m) {
    case WM_INITDIALOG: q = (RenameReq*)l; SetWindowLongPtrA(d, DWLP_USER, l); centreOn(d, opOwner(d));
        for (HWND c = GetWindow(d, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) { char cls[16]; GetClassNameA(c, cls, sizeof cls); if (!lstrcmpiA(cls, "Edit")) { SendMessageA(c, EM_LIMITTEXT, 79, 0); SetWindowTextA(c, q->text.c_str()); } }   // C_1038_eb32: no EM_LIMITTEXT; OK reads WM_GETTEXT into 0x50 bytes (79 characters)
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w) == IDOK) { std::string t; for (HWND c = GetWindow(d, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) { char cls[16]; GetClassNameA(c, cls, sizeof cls); if (!lstrcmpiA(cls, "Edit")) { char b[0x50]; GetWindowTextA(c, b, sizeof b); t = b; } }
            std::function<void(const std::string&)> apply = q ? q->apply : nullptr; DestroyWindow(d); if (!t.empty() && apply) apply(t); return TRUE; }
        if (LOWORD(w) == IDCANCEL) { DestroyWindow(d); return TRUE; }
        return FALSE;
    case WM_NCDESTROY: delete q; SetWindowLongPtrA(d, DWLP_USER, 0); return FALSE;
    }
    return FALSE;
}
INT_PTR CALLBACK AssignAiProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame); assignFill(d); assignStatus(d); return TRUE;
    case WM_COMMAND: {
        int id = LOWORD(w);
        if ((id == 6228 || id == 6229 || id == 6230) && HIWORD(w) == LBN_SELCHANGE) {
            if (id == 6228) if (GameState::AiBuilder* b = assignSel(d)) {     // show the manager's current assignment
                for (int k = 0, n = (int)SendDlgItemMessageA(d, 6229, LB_GETCOUNT, 0, 0); k < n; ++k) if ((int32_t)SendDlgItemMessageA(d, 6229, LB_GETITEMDATA, k, 0) == b->colonyId) SendDlgItemMessageA(d, 6229, LB_SETCURSEL, k, 0);
                for (int k = 0, n = (int)SendDlgItemMessageA(d, 6230, LB_GETCOUNT, 0, 0); k < n; ++k) if ((int)SendDlgItemMessageA(d, 6230, LB_GETITEMDATA, k, 0) == b->track) SendDlgItemMessageA(d, 6230, LB_SETCURSEL, k, 0);
            }
            assignStatus(d); return TRUE;
        }
        if (id == IDOK) { if (GameState::AiBuilder* b = assignSel(d)) {
                int kc = (int)SendDlgItemMessageA(d, 6229, LB_GETCURSEL, 0, 0), kt = (int)SendDlgItemMessageA(d, 6230, LB_GETCURSEL, 0, 0);
                if (kc >= 0 && kt >= 0) { b->on = 1; b->colonyId = (int32_t)SendDlgItemMessageA(d, 6229, LB_GETITEMDATA, kc, 0); b->track = (int16_t)SendDlgItemMessageA(d, 6230, LB_GETITEMDATA, kt, 0);
                    for (auto& e : G.ctx->aiBuilders) if (e.first == b->colonyId) e.second = {}; } }
            DestroyWindow(d); return TRUE; }
        if (id == IDCANCEL) { DestroyWindow(d); return TRUE; }
        if (id == 6232) { if (GameState::AiBuilder* b = assignSel(d)) { for (auto& e : G.ctx->aiBuilders) if (e.first == b->colonyId) e.second = {}; b->on = 0; b->colonyId = 0; b->track = 0; b->step = 0; } assignStatus(d); return TRUE; }
        if (id == 6233) { if (GameState::AiBuilder* b = assignSel(d)) { size_t bi = (size_t)(b - &G.world->game.aiBuilders[0]);
                openRename(d, b->name, [d, bi](const std::string& n) { if (!IsWindow(d) || bi >= G.world->game.aiBuilders.size()) return;
                    G.world->game.aiBuilders[bi].name = n; int k = (int)SendDlgItemMessageA(d, 6228, LB_GETCURSEL, 0, 0); assignFill(d); SendDlgItemMessageA(d, 6228, LB_SETCURSEL, k, 0); assignStatus(d); }); }
            return TRUE; }
        if (id == 6209) { SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return TRUE; }
        return FALSE; }
    }
    return FALSE;
}
// Dialog kind 0x28 "Macromanagement Functions" (C_1040_67ba, 6224): 0x1851 Build in Rebel Colony (kind 0x2a),
// 0x1852 Assign AI (kind 0x29), 0x1841 help
INT_PTR CALLBACK MacroProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: centreOn(d, gFrame); addImageButton(d, 0x1851, 4, 9); addImageButton(d, 0x1852, 4, 22); addImageButton(d, 0x1841, 4, 35);   // C_1040_67ba_create: ImageButtons 0xff/0x100/0x101
        if (G.world) { G.world->newspaper.macroButtons[0] = opsim::rebelBuildEnabled(*G.world) ? 1 : 0;   // Sub2B_MacroBtn 1010:0946
            for (int i = 0; i < 3; ++i) EnableWindow(GetDlgItem(d, i == 0 ? 0x1851 : i == 1 ? 0x1852 : 0x1841), G.world->newspaper.macroButtons[i] != 0); }
        return TRUE;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case IDOK: case IDCANCEL: DestroyWindow(d); return TRUE;
        case 0x1852: DestroyWindow(d); openKind(0x29, 6227, AssignAiProc); return TRUE;   // both close this dialog (ui_map 0x28)
        case 0x1851: DestroyWindow(d); openKind(0x2a, 6234, BuildRebelProc); return TRUE;
        case 0x1841: SendMessageA(gFrame, WM_COMMAND, 0x6f, 0); return TRUE;
        }
    }
    return FALSE;
}

// Dialog kind 0x1a "Move Colonists" (C_1040_17b0, 4049; sub 0x46): count 4050, From 6206, To 6207 ("Colony" + name, + "None")
static int gMoveQty = 0;                                                // sub 0x46 +0xa: the last count
static std::string moveName(const Colony& c) { return resString(0x5eb) + " " + c.name; }   // FUN_1010_5286
INT_PTR CALLBACK MoveColonistsProc(HWND d, UINT m, WPARAM w, LPARAM) {
    switch (m) {
    case WM_INITDIALOG: {
        centreOn(d, gFrame); SetDlgItemInt(d, 4050, gMoveQty, TRUE); SendDlgItemMessageA(d, 4050, EM_SETSEL, 0, -1); SetFocus(GetDlgItem(d, 4050));
        std::string none = resString(0x531);
        for (int id : { 6207, 6206 }) {                                // FUN_1040_1696: colonies not owned by the rebels
            SendDlgItemMessageA(d, id, CB_RESETCONTENT, 0, 0);
            for (auto& c : G.world->colonies) if (c.colonyId != 0x8000002) SendDlgItemMessageA(d, id, CB_ADDSTRING, 0, (LPARAM)moveName(c).c_str());
            SendDlgItemMessageA(d, id, CB_ADDSTRING, 0, (LPARAM)none.c_str()); SendDlgItemMessageA(d, id, CB_SELECTSTRING, (WPARAM)-1, (LPARAM)none.c_str());
        }
        return FALSE; }
    case WM_COMMAND: {
        int id = LOWORD(w);
        if ((id == 6206 || id == 6207) && HIWORD(w) == CBN_DROPDOWN) { HWND cb = (HWND)GetDlgItem(d, id); int n = std::max(1, (int)SendMessageA(cb, CB_GETCOUNT, 0, 0));
            RECT r; GetWindowRect(cb, &r); SetWindowPos(cb, nullptr, 0, 0, r.right - r.left, (int)SendMessageA(cb, CB_GETITEMHEIGHT, (WPARAM)-1, 0) + 8 + n * (int)SendMessageA(cb, CB_GETITEMHEIGHT, 0, 0), SWP_NOMOVE | SWP_NOZORDER); return TRUE; }
        if (id == IDCANCEL) { DestroyWindow(d); return TRUE; }
        if (id != IDOK) return FALSE;
        int qty = (int)GetDlgItemInt(d, 4050, nullptr, TRUE);           // destroy 1040:13b2
        char a[96] = "", b[96] = ""; GetDlgItemTextA(d, 6206, a, sizeof a); GetDlgItemTextA(d, 6207, b, sizeof b);
        std::string none = resString(0x531), from = a, to = b;
        if (from != none && from != to && to != none) {
            Colony *cf = nullptr, *ct = nullptr; for (auto& c : G.world->colonies) { if (moveName(c) == from) cf = &c; if (moveName(c) == to) ct = &c; }
            if (!cf || !opsim::moveColonistsAllowed(*cf, qty)) { MessageBoxA(d, resString(2002).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION); return TRUE; }
            gMoveQty = qty; if (ct) { opsim::moveColonists(*G.ctx, cf->hdr.v4, ct->hdr.v4, qty); addLog(std::to_string(qty) + " colonists moving from " + cf->name + " to " + ct->name); }
        } else MessageBoxA(d, resString(1877).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION);
        DestroyWindow(d); return TRUE; }
    }
    return FALSE;
}
// Dialog kind 0xe (C_1038_e92e, 4043): force morale 6183/6184, education 6202/6203, crime 6204/6205 -> SCForceMorale
INT_PTR CALLBACK ForceMoraleProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    static int32_t colony = 0;
    if (m == WM_INITDIALOG) { colony = (int32_t)l; centreOn(d, gFrame); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) {
        int morale = IsDlgButtonChecked(d, 6183) ? 1 : IsDlgButtonChecked(d, 6184) ? 2 : 0;   // +0xc / +0xe are read but not used
        opsim::cheatForceMorale(*G.ctx, colony, morale); DestroyWindow(d); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) { DestroyWindow(d); return TRUE; }
    return FALSE;
}
// Dialog kind 0xf (C_1038_cf00, 4044): Solar Flare 1, Meteor 2, Earthquake 3, Volcano 4, Sandstorm 6, Electrical Storm 7
INT_PTR CALLBACK DisasterProc(HWND d, UINT m, WPARAM w, LPARAM) {
    if (m == WM_INITDIALOG) { centreOn(d, gFrame); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDOK) {
        static const int ids[6][2] = { { 6190, 1 }, { 6191, 2 }, { 6185, 3 }, { 6186, 4 }, { 6188, 6 }, { 6189, 7 } };
        int k = 0; for (auto& e : ids) if (IsDlgButtonChecked(d, e[0])) { k = e[1]; break; }
        if (k) opsim::cheatDisaster(*G.ctx, k); DestroyWindow(d); return TRUE; }
    if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) { DestroyWindow(d); return TRUE; }
    return FALSE;
}
void aiInterface() { openKind(0x12, 283, AiInterfaceProc); }

void showMap(bool on) {
    if (on && !gMap) {
        RECT r; GetClientRect(gFrame, &r);
        gMap = CreateWindowA("OutpostMap", "", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, r.right, r.bottom, gFrame, nullptr, GetModuleHandleA(nullptr), nullptr);
        SetWindowPos(gMap, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // under the in-frame dialogs that may already exist
        SetTimer(gMap, 8, 115, nullptr);                             // painter notification 2 (FUN_1008_9262 timer 0x73): tile animations
        msCentreOnColony(); msCreatePanes();
        SetFocus(gMap);
    } else if (on && gMap) { msCentreOnColony(); msDestroyPanes(); msCreatePanes(); InvalidateRect(gMap, nullptr, FALSE); SetFocus(gMap); }
    else if (!on && gMap) {
        msDestroyPanes();
        DestroyWindow(gMap); gMap = nullptr;
    }
}

// FUN_1008_2dcc: replace the exclusive screen
void openScreen(int id) {
    if (id != 3) BB.setPalette(gGamePal);      // only the Ship Configuration screen paints with the ship picture's palette (the main screen then adds the planet's ground colours)
    if (F.programControl) { DestroyWindow(F.programControl); F.programControl = nullptr; }
    KillTimer(gFrame, 1);
    F.slide = nullptr; F.picture = opgfx::Surface();
    if (F.aiDialog) { DestroyWindow(F.aiDialog); F.aiDialog = nullptr; }
    KillTimer(gFrame, 2); F.aiFace.clear();
    F.screen = id;
    if (id == 8) { MS.siteChosen = false; showMap(true); }
    else showMap(false);
    if (id == 1) {                                                    // C_1020_0b0e: 0wscinit.mid, 1020.bmp, then Program Control
        media::playAsset(468);
        F.picture = G.lib->image(153);
        InvalidateRect(gFrame, nullptr, TRUE); UpdateWindow(gFrame);
        F.programControl = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4028), gFrame, ProgramControlProc, 0);
        ShowWindow(F.programControl, SW_SHOW);
    }
    struct NgScreen { int id, background, voice, dialog; DLGPROC proc; };
    static const NgScreen kNg[] = {
        { 5, 0, 0x91, 4029, StarSelProc },          // win 5 C_1020_7780: sub 0x25 backdrop; the Star Display child draws intdem5a.bmp; add5.wav, kind 5
        { 3, 4, 0, 4010, ShipProc },                // win 3 C_1018_ebd0: sub 0x28 (650.bmp), report 8 (plays add9.wav itself)
        { 4, 0, 0x7a, 4031, DestProc },             // win 4 C_1018_e44e: sub 0x26 backdrop + Star Display, fem122.wav, kind 8
        { 9, 0, 0, 318, LaunchProc },               // win 9 C_1018_e790: sub 0x0a (palette only), kind 0x15
        { 7, 435, 0, 4045, PlanetSelProc },         // win 7 C_1020_270c: sub 0x2a (229.bmp)
        { 10, 435, 0, 358, OrbitalProc },           // win 10 C_1018_6880: sub 0x0b, kind 0x16 (+ 0x17)
    };
    closeNgDialog(); if (gPlanetData) { DestroyWindow(gPlanetData); gPlanetData = nullptr; }
    for (auto& ng : kNg) if (ng.id == id && G.world) {
        F.picture = G.lib->image(ng.background);
        if (id == 7) { gPlanetSel = 0; layoutPlanets(); }
        InvalidateRect(gFrame, nullptr, TRUE); UpdateWindow(gFrame);
        if (ng.voice) media::playVoice(ng.voice);
        if (id == 4 || id == 5) openStarDisplay();                     // paint (once): the "Star Display" child, then the selection dialog
        gNgDlg = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(ng.dialog), gFrame, ng.proc, 0);
        ShowWindow(gNgDlg, SW_SHOW); SetWindowPos(gNgDlg, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(gNgDlg);
        if (id == 7) { updatePlanetInfo(); if (gPlanetFacts) media::playVoice(0x9d); }
        return;
    }
    if (id == 8 && G.world && G.world->game.generated) { refreshWorldView(); indexCells(); if (G.world->colonies.empty()) gTool = 10; }
    if (id == 6) {                                                    // A.I. introduction
        char b[64];
        GetPrivateProfileStringA("general", "playerName", "", b, sizeof b, (G.gameDir + "\\OUTPOST.INI").c_str()); F.newGame.player = lstrcmpiA(b, "Enter Name") ? b : "";
        GetPrivateProfileStringA("general", "aiName", "", b, sizeof b, (G.gameDir + "\\OUTPOST.INI").c_str()); F.newGame.ai = lstrcmpiA(b, "Enter Name") ? b : "";
        for (int k = 0; k < 12; ++k) {                                // sprite blit, 0xff transparent over the black frame
            opgfx::Surface f = G.lib->image(448 + k); if (!f.w) continue;
            for (auto& p : f.px) if (p == 0xff) p = 0;
            f.pal[0] = opgfx::Rgb{0, 0, 0};
            F.aiFace.push_back(std::move(f));
        }
        F.aiFrame = 0; F.aiStep = 0;
        if (!F.aiFace.empty()) SetTimer(gFrame, 2, 80, nullptr);
        InvalidateRect(gFrame, nullptr, TRUE); UpdateWindow(gFrame);
        openAiDialog();
        return;
    }
    for (auto& sl : kSlides) if (sl.window == id) {
        F.slide = &sl; F.picture = G.lib->image(sl.image);
        F.slideText = sl.textA ? resString(sl.textA) + (sl.textB ? resString(sl.textB) : std::string()) : std::string();
        if (!media::moviesOn()) { PostMessageA(gFrame, WM_COMMAND, sl.next, 0); return; }   // paint 1018:c578: sequences off -> next at once
        if (sl.voice) media::playVoice(sl.voice);
        if (id == 0x33) media::playAsset(499);                         // C_1018_d3d2's own paint: m59_12
        media::playAsset(467);                                         // mars.mid unless music is already playing
        SetTimer(gFrame, 1, (UINT)sl.ms, nullptr);
    }
    InvalidateRect(gFrame, nullptr, TRUE);
}

// A movie screen: shown over everything (FUN_1008_2c4e), then its next command and 0x79 (close overlay)
void playMovieScreen(const opgfx::MovieScreen& ms) {
    if (ms.windowId == 11) media::playAsset(467);
    bool played = media::playMovie(gFrame, ms.movie, ms.sound);
    (void)played;
    if (ms.nextCommand) PostMessageA(gFrame, WM_COMMAND, ms.nextCommand, 0);
}

void exitGame() { DestroyWindow(gFrame); }

// FUN_1008_0c60
void frameCommand(int cmd) {
    switch (cmd) {
    case 100: {                                                       // Load Game (FUN_1008_07d8 + 2e9a)
        char file[MAX_PATH] = {};
        OPENFILENAMEA of = { sizeof of }; of.hwndOwner = gFrame; of.lpstrFilter = "Outpost saved games (*.ops)\0*.ops\0All files\0*.*\0";
        std::string title = resString(1869); of.lpstrTitle = title.empty() ? nullptr : title.c_str();
        std::string dir = savesDir(); of.lpstrInitialDir = G.gameDir.c_str(); (void)dir;
        of.lpstrFile = file; of.nMaxFile = MAX_PATH; of.Flags = OFN_FILEMUSTEXIST;
        if (!GetOpenFileNameA(&of)) return;                          // (the original re-enables the menu buttons: cmd 0x13d)
        G.tables = BldgTables();
        if (!loadGame(file)) { MessageBoxA(gFrame, G.status.c_str(), resString(1403).c_str(), MB_OK | MB_ICONSTOP); return; }
        F.turnRun = false; openScreen(8);
        return; }
    case 0x65: case 0x66: saveDialog(gFrame); return;                // Save / Save As (FUN_1008_3018 / 30cc)
    case 0x67:                                                        // Exit (FUN_1008_2b54)
        if (MessageBoxA(gFrame, resString(1522).c_str(), resString(1403).c_str(), MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
        if (F.turnRun) { PostMessageA(gFrame, WM_COMMAND, 0xb4, 0); return; }   // farewell movie 0x5e, which then sends 0xee
        exitGame(); return;
    case 0xee: exitGame(); return;
    case 0x68:                                                        // Run a Turn
        if (!G.ctx) return;
        if (G.gameOver) { MessageBoxA(gFrame, "You may not run a turn. The game is over!", resString(0x57b).c_str(), MB_OK | MB_ICONSTOP); return; }   // FUN_1008_0c60: DAT_1050_4fe8 (DS:0x172)
        endTurn(1); F.turnRun = true;
        { std::string t = resString(1500) + std::to_string(G.world->turnCounter); SetWindowTextA(gFrame, t.c_str()); }
        if (gMap) InvalidateRect(gMap, nullptr, FALSE);
        return;
    case 0x6e: openKind(2, 4027, PrefsProc); return;
    case 0x6f: winHelp(gFrame, 3, 0); return;                         // FUN_1008_0c60: WinHelp(HELP_INDEX)
    case 0x70: openKind(4026, 4026, AboutProc); return;
    case 0x71: WinExec(("notepad \"" + G.gameDir + "\\read.me\"").c_str(), SW_SHOWNORMAL); return;    // DS:0x162 "notepad read.me"
    case 0x131:                                                       // Run Multiple Turns (menu 305) -> dialog kind 7
        if (!G.ctx) return;
        if (!gTurnsDlg) gTurnsDlg = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4023), gFrame, TurnsProc, 0);
        ShowWindow(gTurnsDlg, SW_SHOW); SetFocus(GetDlgItem(gTurnsDlg, 4021)); return;
    case 0x79: return;                                                // close overlay: our movies are modal
    case 0xcb: startNewGame(); openScreen(6); return;                  // FUN_1008_087e, then window 6
    case 0x105:                                                       // window 6 onCommand 1018:58e2: next A.I. dialog, then 0xca
        if (F.screen != 6) return;
        if (++F.aiStep >= 4) {
            if (G.world) { GameState& g = G.world->game; g.playerName = F.newGame.player; g.aiName = F.newGame.ai;
                           g.difficulty = (int16_t)F.newGame.difficulty; g.trucking = F.newGame.trucking ? 1 : 0; G.ctx->difficulty = g.difficulty; }
            PostMessageA(gFrame, WM_COMMAND, 0xca, 0); return;
        }
        openAiDialog(); return;
    case 0x69: case 0x6a: case 0x6b: case 0x6c: case 0x6d: if (gMap) msSetLevel(cmd - 0x69); return;
    case 0x12f: if (gMap) msSetLevel(G.level + 1); return;
    case 0x130: if (gMap) msSetLevel(G.level - 1); return;
    case 0xf6: aiInterface(); return;                                 // dialog kind 0x12
    case 0x7f01: addLog("dig mode " + std::to_string(chooseDigMode(1))); return;   // testing aid (OUTPOST_PLAY_SCREEN=0x7f01): the dig direction dialog
    case 0x13c: if (G.world && gMap) openKind(0x1a, 4049, MoveColonistsProc); return;   // kind 0x1a
    case 0x101: case 0x103: {                                         // cheats: kind 0xe force morale / kind 0xf disaster
        Colony* c = playerColony(); if (!G.world || !c) { MessageBoxA(gFrame, resString(0x730).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION); return; }
        if (cmd == 0x101) openKind(0xe, 4043, ForceMoraleProc, (LPARAM)c->hdr.v4);
        else openKind(0xf, 4044, DisasterProc);
        return; }
    case 0x102: if (G.world && MessageBoxA(gFrame, resString(1579).c_str(), resString(1403).c_str(), MB_OKCANCEL | MB_ICONEXCLAMATION) == IDOK) { opsim::cheatFillResources(*G.ctx); addLog("Unlimited resources"); } return;
    case 0x104: {
        if (!G.world) return; Colony* r = G.index->colony(0x4000002);
        if (!r) { MessageBoxA(gFrame, resString(0x731).c_str(), resString(1403).c_str(), MB_OK | MB_ICONEXCLAMATION); return; }
        if (MessageBoxA(gFrame, resString(1580).c_str(), resString(1403).c_str(), MB_OKCANCEL | MB_ICONEXCLAMATION) == IDOK) { opsim::cheatKillRebels(*G.ctx); media::playAsset(486); }
        return; }
    case 0x100: media::playAsset(476); return;                        // cheers
    case 300: ShowWindow(gFrame, SW_MINIMIZE); return;
    case 0x12e: PostMessageA(gFrame, WM_COMMAND, 0x67, 0); return;
    }
    for (int i = 0; i < opgfx::kFrameCommandCount; ++i) {
        const opgfx::FrameCommand& fc = opgfx::kFrameCommands[i];
        if (fc.command != cmd) continue;
        if (const opgfx::MovieScreen* ms = media::movieScreen(fc.windowId)) { if (fc.exclusive) { F.screen = 0; showMap(false); InvalidateRect(gFrame, nullptr, TRUE); } playMovieScreen(*ms); return; }
        if (fc.windowId >= 1 && fc.windowId <= 10 && fc.windowId != 2 || (fc.windowId >= 0x26 && fc.windowId <= 0x34)) { openScreen(fc.windowId); return; }
        MessageBoxA(gFrame, ("Screen " + std::to_string(fc.windowId) + " (part of starting a new game) is not ported yet.").c_str(), "Outpost rebuild", MB_OK | MB_ICONINFORMATION);
        openScreen(1); return;
    }
    if (gMap) SendMessageA(gMap, WM_COMMAND, cmd, 0);                // default: the screen's own onCommand
}

// The game's popups (dialogs, the star display) are placed relative to the centred 640x480 area. When the frame is
// moved, maximised or resized, carry them along with that area (Win16 dialogs were placed once; on a desktop where the
// frame is freely resized they would otherwise be left behind) and repaint the backdrop.
void followGameArea(HWND frame) {
    static POINT last = { LONG_MIN, LONG_MIN };
    if (IsIconic(frame)) return;
    RECT r; GetClientRect(frame, &r); POINT o = { (r.right - 640) / 2, (r.bottom - 480) / 2 }; ClientToScreen(frame, &o);
    if (last.x != LONG_MIN && (o.x != last.x || o.y != last.y)) {
        int dx = o.x - last.x, dy = o.y - last.y;
        std::vector<HWND> owned;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND w, LPARAM l) -> BOOL {
            HWND own = GetWindow(w, GW_OWNER);                      // the frame, or a game dialog that the frame owns (a message box opened from it)
            if (own && (own == gFrame || GetWindow(own, GW_OWNER) == gFrame) && IsWindowVisible(w)) {
                char cls[64]; GetClassNameA(w, cls, sizeof cls);
                if (!strcmp(cls, "#32770") || !strcmp(cls, "OutpostStarDisplay")) reinterpret_cast<std::vector<HWND>*>(l)->push_back(w);
            }
            return TRUE; }, (LPARAM)&owned);
        for (HWND w : owned) { RECT wr; GetWindowRect(w, &wr); SetWindowPos(w, nullptr, wr.left + dx, wr.top + dy, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
    }
    last = o;
}
LRESULT CALLBACK FrameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (media::handleMessage(msg, wp, lp)) return 0;
    switch (msg) {
    case WM_MOVE: followGameArea(hwnd); return 0;
    case WM_SIZE: if (gMap) MoveWindow(gMap, 0, 0, LOWORD(lp), HIWORD(lp), TRUE); else InvalidateRect(hwnd, nullptr, TRUE);
        followGameArea(hwnd); return 0;
    case WM_SETFOCUS: if (gMap) SetFocus(gMap); return 0;             // keys go to the map view while a game is shown
    case WM_ACTIVATE: if (LOWORD(wp) != WA_INACTIVE && gMap) SetFocus(gMap); break;
    case WM_USER:                                                     // 0x400 from the Turns dialog: run lParam turns
        if (G.ctx && lp > 0 && G.gameOver) { MessageBoxA(gFrame, "You may not run a turn. The game is over!", resString(0x57b).c_str(), MB_OK | MB_ICONSTOP); return 0; }   // C_1008_389e_vslot10
        if (G.ctx && lp > 0) {
            endTurn((int)lp); F.turnRun = true;
            std::string t = resString(1500) + std::to_string(G.world->turnCounter); SetWindowTextA(gFrame, t.c_str());
            if (gMap) InvalidateRect(gMap, nullptr, FALSE);
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(hwnd, &ps); RECT r; GetClientRect(hwnd, &r);
        bool blitted = false;
        if (F.screen == 3) {                                          // C_1020_01cc: backdrop + ship + pods, through the back buffer (the map window's until it exists)
            if (!BB.dc || BB.w != r.right || BB.h != r.bottom) BB.create(dc, std::max(1L, r.right), std::max(1L, r.bottom));
            if (const opgfx::Surface* ship = msImage(4)) if (ship->hasPal && memcmp(ship->pal, BB.pal, sizeof BB.pal)) BB.setPalette(ship->pal);   // the game palette (650.bmp carries it; the main screen sets its own later)
            shipRender(hwnd);
            int x = ps.rcPaint.left, y = ps.rcPaint.top, w = ps.rcPaint.right - x, h = ps.rcPaint.bottom - y;
            if (w > 0 && h > 0 && BB.dc) blitted = BitBlt(dc, x, y, w, h, BB.dc, x, y, SRCCOPY) != FALSE;   // BB holds the whole scene: copying it beats FillRect(BLACK) + copy, which showed a black frame on every spin click
        }
        if (!blitted) FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if ((F.screen == 1 || F.screen == 4 || F.screen == 5 || F.screen == 7 || F.screen == 9 || F.screen == 10) && F.picture.w)
            drawPicture(dc, F.picture, (r.right - F.picture.w) / 2, (r.bottom - F.picture.h) / 2);
        if (F.screen == 6 && !F.aiFace.empty()) { const opgfx::Surface& f = F.aiFace[F.aiFrame % F.aiFace.size()]; drawPicture(dc, f, (r.right - f.w) / 2, (r.bottom - f.h) / 2 - 50); }
        if (F.slide) {                                                // 640x480 area centred; picture centred, text below
            int ox = (r.right - 640) / 2, oy = (r.bottom - 480) / 2;
            int py = oy + (480 - F.picture.h) / 2 - (F.slideText.empty() ? 0 : 40);
            drawPicture(dc, F.picture, ox + (640 - F.picture.w) / 2, py);
            if (!F.slideText.empty()) {
                SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
                HFONT f = CreateFontA(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, ANSI_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Times New Roman");
                HFONT of = (HFONT)SelectObject(dc, f);
                RECT tr = { ox + 40, py + F.picture.h + 12, ox + 600, oy + 480 };
                DrawTextA(dc, F.slideText.c_str(), -1, &tr, DT_CENTER | DT_WORDBREAK);
                SelectObject(dc, of); DeleteObject(f);
            }
        }
        EndPaint(hwnd, &ps); return 0; }
    case WM_TIMER:
        if (wp == 2 && !F.aiFace.empty()) {
            const opgfx::Surface& f = F.aiFace[0]; RECT r; GetClientRect(hwnd, &r);
            RECT fr = { (r.right - f.w) / 2, (r.bottom - f.h) / 2 - 50, (r.right + f.w) / 2, (r.bottom + f.h) / 2 - 50 };
            F.aiFrame++; InvalidateRect(hwnd, &fr, FALSE); return 0;
        }
        if (wp == 1 && F.slide) { KillTimer(hwnd, 1); PostMessageA(hwnd, WM_COMMAND, F.slide->next, 0); } return 0;
    case WM_LBUTTONDOWN:
        if (F.screen == 7) return 0;                                  // the planets are picked in the Star System window
        [[fallthrough]];
    case WM_KEYDOWN:                                                  // a click or key advances a slide (1020:03b2..03fa)
        if (F.slide) { KillTimer(hwnd, 1); int next = F.slide->next; F.slide = nullptr; PostMessageA(hwnd, WM_COMMAND, next, 0); }
        return 0;
    case WM_RBUTTONDOWN: {                                           // OPPOPMENU (C_1008_389e_vslot24)
        if (F.slide) { KillTimer(hwnd, 1); int next = F.slide->next; F.slide = nullptr; PostMessageA(hwnd, WM_COMMAND, next, 0); return 0; }   // a right click advances a slide too (1020:03d6)
        HMENU m = LoadMenuA(GetModuleHandleA(nullptr), "OPPOPMENU"); if (!m) return 0;
        HMENU p = GetSubMenu(m, 0); POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) }; ClientToScreen(hwnd, &pt);
        TrackPopupMenu(p, TPM_LEFTALIGN | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr); DestroyMenu(m); return 0; }
    case WM_COMMAND: frameCommand(LOWORD(wp)); return 0;
    case WM_CLOSE: PostMessageA(hwnd, WM_COMMAND, 0x67, 0); return 0; // SC_CLOSE -> exit confirmation (FUN_1008_0a3c)
    case WM_DESTROY: media::stopAll(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR cmd, int show) {
    // Game folder: the folder of a save passed on the command line, else this executable's folder (place the
    // rebuilt Outpost.exe next to the original files), else C:\Outpost\OUTPOST.
    std::string arg = cmd ? cmd : ""; if (arg.size() >= 2 && arg.front() == '"') arg = arg.substr(1, arg.find('"', 1) - 1);
    G.gameDir = arg.empty() ? exeDir() : dirOf(arg);
    if (GetFileAttributesA((G.gameDir + "\\BLDGBLD.DAT").c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::string repo = exeDir() + "\\..\\..\\game\\OUTPOST";      // the exe run from rebuild\bin of a clone of the repository
        G.gameDir = GetFileAttributesA((repo + "\\BLDGBLD.DAT").c_str()) != INVALID_FILE_ATTRIBUTES ? repo : "C:\\Outpost\\OUTPOST";
    }
    auto dirs = opgfx::ResLib::dirsFromIni(G.gameDir + "\\OUTPOST.INI");
    dirs.push_back(G.gameDir); dirs.push_back(G.gameDir + "\\bitmaps");
    // The CD's \sierra\op folders copied beside the install (e.g. C:\Outpost\BITMAPS next to C:\Outpost\OUTPOST) are
    // used when the CD drive named in opimage= is not there.
    for (const char* sub : { "bitmaps", "videos", "music" }) { dirs.push_back(G.gameDir + "\\..\\" + sub); dirs.push_back(G.gameDir + "\\..\\sierra\\op\\" + sub); }
    dirs.push_back(G.gameDir + "\\..\\bitmaps-old");   // a backup of the original bitmaps, used when a file above cannot be loaded
    for (size_t i = 0, n = dirs.size(); i < n; ++i) {     // ... and the same backup beside each configured art folder (opimage= D:\sierra\op\bitmaps -> D:\sierra\op\bitmaps-old)
        std::string d = dirs[i]; while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
        if (d.size() > 4 && d.compare(d.size() - 4, 4, "-old") == 0) continue;
        dirs.push_back(d + "-old");
        std::string base = d.substr(d.find_last_of("\\/") == std::string::npos ? 0 : d.find_last_of("\\/") + 1); for (auto& c : base) c = (char)tolower((unsigned char)c);
        if (base == "bitmaps") dirs.push_back(dirOf(d) + "\\bitmaps-old");
    }
    G.lib = std::make_unique<opgfx::ResLib>(dirs);
    opgfx::Rgb pal[256]; defaultPalette(pal);
    if (const opgfx::Surface* vr = G.lib->file("vrpal.bmp")) { std::copy(vr->pal, vr->pal + 256, pal); G.haveArt = true; }
    else if (const opgfx::Surface* sh = G.lib->sheet(9)) { std::copy(sh->pal, sh->pal + 256, pal); G.haveArt = true; }
    std::string artProblem;
    if (!G.haveArt) {                                  // without TILE1.BMP (or VRPAL.BMP) the game would run on a placeholder palette: say so
        artProblem = "The game's artwork could not be loaded, so placeholder colours are used (garish backdrop, missing building pictures).\n\n"
                     "TILE1.BMP (the palette and building sheet) was not found as an 8-bit bitmap. A 24-bit re-saved copy cannot be used; "
                     "the original 8-bit one is needed, for example in a BITMAPS-old folder beside BITMAPS.\n\nLast error: " + G.lib->lastError + "\n\nSearched:";
        int shown = 0; for (auto& d : dirs) if (GetFileAttributesA(d.c_str()) != INVALID_FILE_ATTRIBUTES && shown++ < 8) artProblem += "\n  " + d;
        if (!shown) artProblem += "\n  (none of the folders exist)";
    }
    std::copy(pal, pal + 256, gBasePal); std::copy(pal, pal + 256, gGamePal);
    BB.setPalette(pal);
    registerOriginalControlClasses(inst);
    theme::setPalette([](int i) { return RGB(BB.pal[i & 255].r, BB.pal[i & 255].g, BB.pal[i & 255].b); });
    theme::install();                                                     // the original's colour scheme on the game's windows (theme.h)
    WNDCLASSA wc = {}; wc.lpfnWndProc = MapProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.style = CS_DBLCLKS; wc.lpszClassName = "OutpostMap"; RegisterClassA(&wc);
    WNDCLASSA fc = {}; fc.lpfnWndProc = FrameProc; fc.hInstance = inst; fc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    fc.hIcon = LoadIconA(inst, "OP"); if (!fc.hIcon) fc.hIcon = LoadIcon(nullptr, IDI_APPLICATION); fc.lpszClassName = "OutpostFrame"; RegisterClassA(&fc);
    // OUTPOST.INI rez= gives the window size the original used (800x600 by default)
    char rez[32]; GetPrivateProfileStringA("general", "rez", "800,600", rez, sizeof rez, (G.gameDir + "\\OUTPOST.INI").c_str());
    int cw = 800, ch = 600; sscanf(rez, "%d,%d", &cw, &ch); if (cw < 640) cw = 640; if (ch < 480) ch = 480;
    RECT wr = { 0, 0, cw, ch }; AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);        // no menu bar: the client area is exactly the original's screen
    gFrame = CreateWindowA("OutpostFrame", "Outpost", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, nullptr, nullptr, inst, nullptr);
    opSetFrame(gFrame);                                                // every game window is created inside it (dlgscale.h)
    gameMessageBoxFrame(gFrame);
    ShowWindow(gFrame, show); UpdateWindow(gFrame);
    if (!artProblem.empty()) MessageBoxA(gFrame, artProblem.c_str(), "Outpost rebuild", MB_OK | MB_ICONEXCLAMATION);
    media::init(gFrame, G.lib.get(), G.gameDir + "\\OUTPOST.INI");
    setupListViews();                                                  // lv::imageButton needs the host's images before any game exists (Interstellar Launch dialog)
    if (!arg.empty()) { if (loadGame(arg)) {
            if (getenv("OUTPOST_TEST_LANDING") && G.world->colonies.empty()) G.world->game.generated = true;   // testing aid: a landing / star-stage save
            if (const char* ps = getenv("OUTPOST_TEST_PLANET")) G.world->game.planetSlot = atoi(ps);               // testing aid: the chosen planet (Orbital Launch screen)
            if (getenv("OUTPOST_TEST_ULBI")) { auto& g = G.world->game; g.satCount[6] = g.satDeployed[6] = 1; g.satCount[3] = g.satDeployed[3] = 1; }   // testing aid: ULBI + interstellar probe deployed (not blind)
            const char* scr = getenv("OUTPOST_TEST_SCREEN"); openScreen(scr ? atoi(scr) : 8);
            if (const char* n = getenv("OUTPOST_TEST_TURNS")) for (int i = 0; i < atoi(n); ++i) PostMessageA(gFrame, WM_COMMAND, 0x68, 0);     // testing aid: run n turns
            if (const char* n = getenv("OUTPOST_TEST_MULTI")) PostMessageA(gFrame, WM_USER, 0, atoi(n));                                 // testing aid: the Turns dialog's n-turn run
            if (const char* n = getenv("OUTPOST_TEST_LEVEL")) PostMessageA(gFrame, WM_COMMAND, 0x69 + atoi(n), 0);                       // testing aid: Ctrl+n level change
            if (const char* t = getenv("OUTPOST_PLAY_SCREEN")) PostMessageA(gFrame, WM_COMMAND, (WPARAM)strtol(t, nullptr, 0), 0); }      // testing aid: a frame command after the load
        else openScreen(1); }      // a save given on the command line opens directly
    else if (const char* t = getenv("OUTPOST_PLAY_SCREEN")) PostMessageA(gFrame, WM_COMMAND, (WPARAM)strtol(t, nullptr, 0), 0);   // testing aid: a frame command
    else openScreen(1);                                                // the frame builds window 1 directly (1008:0af8)
    MSG m;
    while (GetMessageA(&m, nullptr, 0, 0) > 0) {
        // No window holds the keyboard focus (the focused window was just closed): Windows then posts the keys to the active window as
        // WM_SYSKEYDOWN / WM_SYSKEYUP / WM_SYSCHAR, which the map ignores. Give the focus back to the map and deliver them as ordinary keys.
        if (m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST && gMap && IsWindowVisible(gMap) && !GetFocus() && !IsIconic(gFrame)) {
            bool alt = (m.lParam & (1 << 29)) != 0;
            if (m.message >= WM_SYSKEYDOWN && m.message <= WM_SYSDEADCHAR && !alt) { m.message -= 4; }   // WM_SYSKEYDOWN 0x104 -> WM_KEYDOWN 0x100 ... WM_SYSCHAR 0x106 -> WM_CHAR 0x102
            if (!(m.message >= WM_SYSKEYDOWN && m.message <= WM_SYSDEADCHAR)) { SetFocus(gMap); m.hwnd = gMap; }
        }
        if (m.message == WM_SYSKEYDOWN && gMap && (m.lParam & (1 << 29)) && GetKeyState(VK_CONTROL) >= 0) {       // the original's accelerators are ALT keys (OPACCEL flags 0x11; the popup menu says "Surface Alt-0", "Exit Alt-X")
            int lv = m.wParam >= '0' && m.wParam <= '4' ? (int)(m.wParam - '0') : -1;
            if (lv >= 0) { PostMessageA(gFrame, WM_COMMAND, 0x69 + lv, 0); continue; }                                        // Alt-0..4: level (cmd 0x69..0x6d)
            if (m.wParam == 'X') { PostMessageA(gFrame, WM_COMMAND, 0x67, 0); continue; }                                      // Alt-X: Exit
            if (m.wParam == 'M') { PostMessageA(gFrame, WM_COMMAND, 0x12c, 0); continue; }                                     // Alt-M
        }
        if (F.programControl && IsDialogMessageA(F.programControl, &m)) continue;
        if (F.aiDialog && IsDialogMessageA(F.aiDialog, &m)) continue;
        if (gTurnsDlg && IsDialogMessageA(gTurnsDlg, &m)) continue;
        if (gNgDlg && IsDialogMessageA(gNgDlg, &m)) continue;
        if (theme::dialogMessage(&m)) continue;                       // every open modeless dialog (the original's dialog manager windows)
        TranslateMessage(&m); DispatchMessageA(&m);
    }
    return 0;
}
