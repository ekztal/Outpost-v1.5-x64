// winhost/reports.cpp - the original report dialogs (templates converted from OUTPOST.EXE, winhost/res/dialogs.rc),
// filled from the rebuilt simulation. Control ids are the original ones; values are computed from opsim state.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "dlgscale.h"
#include "theme.h"
#include <algorithm>
#include <cstdio>
#include <string>
#include "reports.h"
#include "opsim/typesets.h"
#include "opsim/research.h"

using namespace opsim;

namespace {

ReportContext* RC = nullptr;
int gDialogId = 0;

void setText(HWND d, int id, const std::string& s) { SetDlgItemTextA(d, id, s.c_str()); }
void setNum(HWND d, int id, long v) { char b[32]; snprintf(b, sizeof b, "%ld", v); SetDlgItemTextA(d, id, b); }

int32_t popTotal(const Colony& c) { int32_t t = 0; const int32_t* a = reinterpret_cast<const int32_t*>(c.sub.a); for (int i = 0; i < 91; ++i) t += a[i]; return t; }
int32_t band(const Colony& c, int lo, int hi) { int32_t t = 0; const int32_t* a = reinterpret_cast<const int32_t*>(c.sub.a); for (int i = std::max(0, lo); i <= hi && i < 91; ++i) t += a[i]; return t; }

struct Counts { int n = 0, operational = 0; };
Counts countSet(const Colony& c, int set) {
    Counts k;
    for (auto& r : c.refs0c) { MapCell* m = RC->ix->cell(r.first); Tile* t = m ? RC->ix->tile(m->v16) : nullptr; if (!t || !typeSetContains(t->bldType, set)) continue; k.n++; if (t->state == 5) k.operational++; }
    return k;
}
int32_t sumRange(const Colony& c, int lo, int hi) { int32_t s = 0; for (int i = lo; i <= hi; ++i) s += c.stock[i]; return s; }

// 4002 Executive Summary (C_1040_4824). Value controls sit right of their labels in the template.
void fillExecutive(HWND d, const Colony& c) {
    Counts power = countSet(c, TS_PowerSourcesIncCommand);
    int32_t demand = 0;
    for (auto& r : c.refs0c) { MapCell* m = RC->ix->cell(r.first); Tile* t = m ? RC->ix->tile(m->v16) : nullptr; if (t && t->state == 5) demand += RC->tables->ops[t->typeId].ops[R_Power]; }
    setNum(d, 6011, power.n); setNum(d, 6074, power.operational); setNum(d, 6001, c.stock[R_Power]); setNum(d, 6075, std::max<int32_t>(0, c.stock[R_Power] - demand));
    setNum(d, 6181, popTotal(c));
    Counts res = countSet(c, TS_UGResidences);
    setNum(d, 6022, res.n);
    { char b[32]; snprintf(b, sizeof b, "%d%%", res.operational ? (int)(popTotal(c) * 100 / (res.operational * 100)) : 0); setText(d, 6023, b); }
    setText(d, 6006, "Unbreatheable"); setNum(d, 6007, countSet(c, TS_CommandAndChapels).operational); setText(d, 6005, "None");
    Counts domes = countSet(c, TS_FoodProducers);
    int32_t perTurn = 0;
    for (auto& r : c.refs0c) { MapCell* m = RC->ix->cell(r.first); Tile* t = m ? RC->ix->tile(m->v16) : nullptr; if (t && t->state == 5 && typeSetContains(t->bldType, TS_FoodProducers)) perTurn += (uint16_t)t->rt_aa; }
    setNum(d, 6012, domes.n); setNum(d, 6013, perTurn); setNum(d, 6014, c.stock[R_Food]);
    setNum(d, 6038, countSet(c, TS_ActiveMines).operational); setNum(d, 6015, sumRange(c, 14, 28)); setNum(d, 6076, sumRange(c, 4, 13));
    setNum(d, 6018, countSet(c, TS_Factories).n + countSet(c, TS_UGFactories).n); setNum(d, 6016, c.stock[R_Luxury]);
    setNum(d, 6017, c.v18); setNum(d, 6019, c.v1a);
}

// 4020 Colony Totals / 4019 Tile Totals: name/value pairs (left column 6040.., values 6057..; second column 6110..)
void fillTotals(HWND d, const Colony& c) {
    int nameIds[64], valIds[64], n = 0;
    for (int i = 0; i < 17; ++i) { nameIds[n] = 6040 + i; valIds[n] = 6057 + i; ++n; }
    for (int i = 0; i < 16; ++i) { nameIds[n] = 6110 + i; valIds[n] = 6127 + i; ++n; }
    for (int i = 0; i < 3; ++i) { nameIds[n] = 6143 + 2 * i; valIds[n] = 6144 + 2 * i; ++n; }
    int k = 0;
    for (int r = 4; r < kResourceCount && k < n; ++r) {
        if (r == 32 || r == 34) continue;
        setText(d, nameIds[k], resourceName(r)); setNum(d, valIds[k], c.stock[r]); ++k;
    }
}

// 4037 Population Details (the value provider of ids 6020..6199, 1010:b3da etc.): groups of FUN_1030_3948 - 1 infants 0..3, 2 students
// 4..kid, 3 workers kid+1..39, 4 scientists 40..75, 5 retired 76..90; Workforce = groups 3 + 4 (+ robot workers, Pop+0x170);
// Unemployed = FUN_1038_540a(colony, People 0x24) = stock - this turn's commitments (turn[]), never below 0
void fillPopulation(HWND d, const Colony& c) {
    int kid = c.sub.s1ae;
    int32_t infants = band(c, 0, 3), students = band(c, 4, kid), workers = band(c, kid + 1, 39), sci = band(c, 40, 75), retired = band(c, 76, 90);
    int32_t avail = c.stock[R_People] > c.turn[R_People] ? c.stock[R_People] - c.turn[R_People] : 0;
    setNum(d, 6020, workers + sci + c.sub.l170); setNum(d, 6021, avail);
    setNum(d, 6195, infants); setNum(d, 6194, students); setNum(d, 6196, workers); setNum(d, 6197, sci); setNum(d, 6198, retired);
    setNum(d, 6199, c.blkB[1] + c.blkB[2] + c.blkB[3] + c.blkB[5]);   // robot count (unchanged; the original value for 6199 is not decoded)
}

// 4038 Research Discoveries (report type 0x13, 1040:a40e): list box 6182 of the discoveries ColonyTech+0x116[1..0x42] != 0,
// named by strings 0x664 + id (FUN_1010_ac92); none -> "None" (1329)
void fillResearch(HWND d, const Colony& c) {
    HWND lb = GetDlgItem(d, 6182);
    const ColonyTech* tech = nullptr; for (auto& s : RC->world->sites) if (s.hdr.v4 == c.colonyId) tech = &s;   // FUN_1038_3fb0 (owner)
    if (!lb) return;
    auto res = [](int id) { char b[256]; int n = LoadStringA(GetModuleHandleA(nullptr), id, b, sizeof b); return n > 0 ? std::string(b, n) : std::string(); };
    int n = 0;
    if (tech) for (int id = 1; id < 0x43; ++id) if (tech->blk116[id]) { SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)res(0x664 + id).c_str()); n++; }
    if (!n) SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)res(1329).c_str());
}

INT_PTR CALLBACK ReportProc(HWND d, UINT msg, WPARAM wp, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        { RECT r, o; GetWindowRect(d, &r); GetWindowRect(opOwner(d) ? opOwner(d) : GetDesktopWindow(), &o);   // centre on the owner
          SetWindowPos(d, nullptr, o.left + ((o.right - o.left) - (r.right - r.left)) / 2, o.top + ((o.bottom - o.top) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER); }
        const Colony* c = RC->colony;
        if (c) switch (gDialogId) {
            case 4002: fillExecutive(d, *c); break;
            case 4019: case 4020: fillTotals(d, *c); break;
            case 4037: fillPopulation(d, *c); break;
            case 4038: fillResearch(d, *c); break;
        }
        return TRUE; }
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL) { DestroyWindow(d); return TRUE; }
        if (LOWORD(wp) == 6180) { int prev = gDialogId; gDialogId = 4037; HWND sub = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4037), d, ReportProc, 0); if (sub) ShowWindow(sub, SW_SHOW); gDialogId = prev; return TRUE; }
        return FALSE;
    }
    return FALSE;
}


// MicroSpinControl (1008:818c; WndProc 1008:84f2, paint 1008:8288): a 7x12 up/down arrow pair; window text "min,max". Paint: the client
// filled black (stock black pen + brush Rectangle) with a line across the middle, for each half that is not pressed an L along its left
// and top edges in PALETTEINDEX(2) green (DS:0x368), and a filled triangle (pen + brush RGB(0, 255, 0), DS:0x364) 7 wide x 3 high at the
// half's centre, moved 1 px right / down while that half is pressed. A click on the upper half sends WM_COMMAND(id, SPIN_UP) to the parent,
// the lower half SPIN_DOWN (the original calls the owner's vslot21 with 0 / 1), repeating from a 300 ms timer while the button is held.
LRESULT CALLBACK MicroSpinProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto pressed = [&]() { return (int)(INT_PTR)GetPropA(h, "OPSpin"); };
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        int W = r.right, H = r.bottom, p = pressed();
        HGDIOBJ op = SelectObject(dc, GetStockObject(BLACK_PEN)), ob = SelectObject(dc, GetStockObject(BLACK_BRUSH));
        Rectangle(dc, 0, 0, W, H); MoveToEx(dc, 0, H / 2, nullptr); LineTo(dc, W, H / 2);
        HPEN edge = CreatePen(PS_SOLID, 1, theme::colour(COLOR_BTNTEXT)); SelectObject(dc, edge);
        if (p != 1) { MoveToEx(dc, 1, H / 2 - 2, nullptr); LineTo(dc, 1, 1); LineTo(dc, W - 1, 1); }
        if (p != 2) { MoveToEx(dc, 1, H - 2, nullptr); LineTo(dc, 1, H / 2 + 1); LineTo(dc, W - 1, H / 2 + 1); }
        HPEN tri = CreatePen(PS_SOLID, 1, RGB(0, 255, 0)); HBRUSH tb = CreateSolidBrush(RGB(0, 255, 0)); SelectObject(dc, tri); SelectObject(dc, tb);
        int u = p == 1 ? 1 : 0, d = p == 2 ? 1 : 0;
        POINT up[3] = { { W / 2 + u, H / 4 + u - 2 }, { W / 2 + u - 3, H / 4 + u + 1 }, { W / 2 + u + 3, H / 4 + u + 1 } };
        POINT dn[3] = { { W / 2 + d, H - H / 4 + d + 1 }, { W / 2 + d - 3, H - H / 4 + d - 2 }, { W / 2 + d + 3, H - H / 4 + d - 2 } };
        Polygon(dc, up, 3); Polygon(dc, dn, 3);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(edge); DeleteObject(tri); DeleteObject(tb);
        EndPaint(h, &ps); return 0; }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        RECT r; GetClientRect(h, &r); int half = (short)HIWORD(l) < r.bottom / 2 ? 1 : 2;
        SetPropA(h, "OPSpin", (HANDLE)(INT_PTR)half);
        SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), half), (LPARAM)h);   // MicroSpinControl_Step
        SetTimer(h, 0xfa6, 300, nullptr); InvalidateRect(h, nullptr, FALSE); SetCapture(h);
        return 0; }
    case WM_TIMER:
        if (w == 0xfa6) { KillTimer(h, 0xfa6); SetTimer(h, 0xfa7, 50, nullptr); }
        if ((w == 0xfa6 || w == 0xfa7) && pressed()) SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), pressed()), (LPARAM)h);
        return 0;
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        KillTimer(h, 0xfa6); KillTimer(h, 0xfa7); if (m == WM_LBUTTONUP) ReleaseCapture();
        if (pressed()) { RemovePropA(h, "OPSpin"); InvalidateRect(h, nullptr, FALSE); }
        return 0;
    case WM_NCDESTROY: RemovePropA(h, "OPSpin"); break;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcA(h, m, w, l);
}

} // namespace

void registerOriginalControlClasses(HINSTANCE inst) {
    // OPButton and MicroSpinControl are the game's own controls (1008:7f62, 1008:818c); here they superclass BUTTON.
    WNDCLASSA wc; GetClassInfoA(nullptr, "BUTTON", &wc);
    wc.lpfnWndProc = theme::buttonProc(); wc.hInstance = inst;                  // theme.cpp: the original's owner-drawn OPButton look
    wc.lpszClassName = "OPButton"; RegisterClassA(&wc);
    WNDCLASSA sc = {}; sc.style = CS_DBLCLKS; sc.lpfnWndProc = MicroSpinProc; sc.hInstance = inst; sc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    sc.lpszClassName = "MicroSpinControl"; RegisterClassA(&sc);
}

// The original's reports are modeless windows of the report manager (FUN_1010_7300 / Reports_Open); the context is kept in a static copy
// because the window outlives the caller's ReportContext.
int showReport(HWND owner, int dialogId, ReportContext& ctx) {
    static ReportContext keep; keep = ctx; RC = &keep; gDialogId = dialogId;
    HWND d = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(dialogId), owner, ReportProc, 0);
    if (d) ShowWindow(d, SW_SHOW);
    return 0;
}
