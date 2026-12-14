// winhost/reports.h - original report dialogs filled from the rebuilt simulation
#pragma once
#include <windows.h>
#include <functional>
#include "opsim/datafile.h"
#include "opsim/sim.h"
#include "opsim/world.h"

struct ReportContext {
    opsim::World* world = nullptr;
    opsim::WorldIndex* ix = nullptr;
    const opsim::BldgTables* tables = nullptr;
    const opsim::Colony* colony = nullptr;
};

void registerOriginalControlClasses(HINSTANCE inst);
int showReport(HWND owner, int dialogId, ReportContext& ctx);

// Building reports (report manager, subsystem 0x32; tilereports.cpp)
struct TileReportHost {
    HWND owner = nullptr;                                          // the frame (reports are modeless owned popups)
    std::function<POINT()> origin;                                 // screen origin of the 640x480 view (cascade base)
    std::function<void(HWND, opsim::Tile&)> researchTopic;         // 6032 "Research Topic:" (topic picker)
    std::function<void(HWND, opsim::Tile&)> robotDetails;          // 503 Details (dialog kind 0x23)
    std::function<long(const opsim::Tile&)> storageRoom;           // 6179 Remaining
    std::function<void(bool labs)> master;                          // 234 Master (types 0xe / 0xd)
    std::function<void(opsim::Tile&, int)> productChosen;          // a factory product was set from the report (FUN_1010_ae92 kind 6)
    std::function<bool(HDC, int, int, int)> drawAsset;             // ResLibr image (asset, x, y); false = missing
    std::function<SIZE(int)> assetSize;
    std::function<COLORREF(int)> pal;                              // PALETTEINDEX(n) of the game palette
};
void setTileReportContext(const ReportContext& rc, const TileReportHost& host);
bool openTileReport(opsim::MapCell* cell, bool shift);                 // Reports_OpenForTile; false = not handled
int policePlacementMode(HWND owner);                                   // the Police placement dialog (kind 0x11 variant, Tile_Cops_x4_wndProc 1020:d460): 2 Benevolent / 1 Hostile
void openColonyReport(int type, int32_t key);                          // Reports_Open (1 executive, 0x12 population ...)
void refreshTileReports();                                             // command 0xeb to every open report
void closeAllTileReports();
void hideTileReports(bool hide);
