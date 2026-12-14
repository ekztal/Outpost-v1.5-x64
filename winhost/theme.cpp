// winhost/theme.cpp - see theme.h
#include "theme.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace theme {
namespace {
const COLORREF K = RGB(0, 0, 0), G = RGB(0, 128, 0);
// FUN_1008_357e: SetSysColors(21, ...) in COLOR_* order 0..20 (SCROLLBAR .. BTNHIGHLIGHT). BTNHIGHLIGHT is 0xc0c0c0 on a monochrome display.
const COLORREF kScheme[21] = {
    G,                  // 0 SCROLLBAR
    K,                  // 1 BACKGROUND
    K,                  // 2 ACTIVECAPTION
    K,                  // 3 INACTIVECAPTION
    K,                  // 4 MENU
    K,                  // 5 WINDOW
    G,                  // 6 WINDOWFRAME
    G,                  // 7 MENUTEXT
    G,                  // 8 WINDOWTEXT
    G,                  // 9 CAPTIONTEXT
    G,                  // 10 ACTIVEBORDER
    G,                  // 11 INACTIVEBORDER
    K,                  // 12 APPWORKSPACE
    K,                  // 13 HIGHLIGHT
    RGB(255, 255, 0),   // 14 HIGHLIGHTTEXT
    K,                  // 15 BTNFACE
    RGB(128, 128, 128), // 16 BTNSHADOW
    RGB(192, 192, 0),   // 17 GRAYTEXT
    G,                  // 18 BTNTEXT
    G,                  // 19 INACTIVECAPTIONTEXT
    G,                  // 20 BTNHIGHLIGHT
};
const char* kThemed = "OPThemed";       // window property: the control is painted here (push buttons: value 1; checks / radios / groups: 2)
const char* kDefault = "OPDefault";     // push button: it is the default button (BS_DEFPUSHBUTTON before the owner-draw conversion)
const char* kOldProc = "OPOldProc";     // subclassed windows: the previous window procedure

bool gOn = false, gDecided = false;
WNDPROC gBase = nullptr;                // the BUTTON class procedure
COLORREF (*gPal)(int) = nullptr;        // the game palette (theme::setPalette)

void fill(HDC dc, int l, int t, int r, int b, int idx) { RECT rc = { l, t, r, b }; FillRect(dc, &rc, brush(idx)); }
bool isClass(HWND h, const char* name) { char c[32] = {}; GetClassNameA(h, c, sizeof c); return _stricmp(c, name) == 0; }
int buttonType(HWND h) { return (int)(GetWindowLongA(h, GWL_STYLE) & 0xF); }
HFONT fontOf(HWND h) { HFONT f = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0); return f ? f : (HFONT)GetStockObject(DEFAULT_GUI_FONT); }
WNDPROC baseProc() { if (!gBase) { WNDCLASSA wc; GetClassInfoA(nullptr, "BUTTON", &wc); gBase = wc.lpfnWndProc; } return gBase; }

// ---- push buttons: painted as the original's "OPButton" window class does (C_1040_a230, WM_PAINT FUN_1040_9948): the client filled
// black; a 2 px bevel with pen (192,192,192) (DS:0x5ebe) on the top / left sides and pen (128,128,128) (DS:0x5ec2) on the bottom / right;
// the default button (BM_SETSTYLE BS_DEFPUSHBUTTON, +0x56) first draws a 1 px rectangle in the dark pen on the outer edge and bevels the
// rect deflated by 2; pressed (+4 bit 1) draws only the left and top sides in the dark pen and moves the text 2 px right / down; the text is
// centred (DrawText DT_CALCRECT then DT_CENTER) in PALETTEINDEX(2) green (DS:0x5ec6), RGB(255, 255, 0) when the control has the focus
// (DS:0x5eca, +4 bit 3), GrayString when disabled (+4 bit 2), on a PALETTEINDEX(0) black background. The template "BUTTON" push buttons
// (message boxes, Interview answers) get the same look. ----
void paintPush(HDC dc, RECT r, HWND b, UINT state) {
    bool def = GetPropA(b, kDefault) != nullptr, pushed = (state & ODS_SELECTED) != 0, dis = (state & ODS_DISABLED) != 0, focus = (state & ODS_FOCUS) != 0;
    FillRect(dc, &r, brush(COLOR_BTNFACE));
    HPEN dark = CreatePen(PS_SOLID, 1, RGB(128, 128, 128)), light = CreatePen(PS_SOLID, 1, RGB(192, 192, 192));
    HGDIOBJ op = SelectObject(dc, dark);
    int l = r.left, t = r.top, rt = r.right - 1, bt = r.bottom - 1;                 // inclusive edges, as the original's rect maths
    if (def) {
        MoveToEx(dc, l, t, nullptr); LineTo(dc, l, bt); LineTo(dc, rt, bt); LineTo(dc, rt, t); LineTo(dc, l, t);
        l += 2; t += 2; rt -= 2; bt -= 2;
    }
    int tdx = 0;
    if (!pushed) {
        for (int k = 0; k < 2; ++k) {
            SelectObject(dc, dark); MoveToEx(dc, l + k, bt - k, nullptr); LineTo(dc, rt - k, bt - k); LineTo(dc, rt - k, t + k);
            SelectObject(dc, light); LineTo(dc, l + k, t + k); LineTo(dc, l + k, bt - k);
        }
    } else {
        SelectObject(dc, dark); MoveToEx(dc, l, bt, nullptr); LineTo(dc, l, t); LineTo(dc, rt + 1, t);
        tdx = 2;
    }
    SelectObject(dc, op); DeleteObject(dark); DeleteObject(light);
    char text[256] = {}; GetWindowTextA(b, text, sizeof text);
    if (text[0]) {
        HGDIOBJ of = SelectObject(dc, fontOf(b));
        RECT m = { 0, 0, 0, 0 }; DrawTextA(dc, text, -1, &m, DT_CALCRECT);
        int w = m.right, h = m.bottom;
        RECT tr = { l + (rt - l - w) / 2 + tdx, t + (bt - t - h) / 2 + tdx, 0, 0 }; tr.right = tr.left + w; tr.bottom = tr.top + h;
        // the text stays inside the bevel: the original's opaque black text box could cut the frame lines when the text is moved for the
        // pressed state (Kyle's capture); the face is black anyway, so the text is drawn transparent and clipped to the inside of the frame
        int saved = SaveDC(dc); IntersectClipRect(dc, l + 1, t + 1, rt, bt);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, dis ? RGB(128, 128, 128) : focus ? RGB(255, 255, 0) : (gPal ? gPal(2) : colour(COLOR_BTNTEXT)));   // GrayString's grey when disabled
        DrawTextA(dc, text, -1, &tr, DT_CENTER);
        RestoreDC(dc, saved);
        SelectObject(dc, of);
    }
}

// ---- check boxes, radio buttons, group boxes: the BUTTON class paints them directly on state changes (GetDC in BM_SETCHECK / BM_SETSTATE /
// focus / WM_LBUTTON*), so those messages run with WS_VISIBLE cleared (nothing is painted) and the control is repainted here afterwards ----
void paintCheck(HWND h, HDC dc) {
    LONG st = GetWindowLongA(h, GWL_STYLE); int type = st & 0xF;
    RECT r; GetClientRect(h, &r); FillRect(dc, &r, brush(COLOR_BTNFACE));
    bool radio = type == BS_RADIOBUTTON || type == BS_AUTORADIOBUTTON, dis = !IsWindowEnabled(h), focus = GetFocus() == h;
    LRESULT check = SendMessageA(h, BM_GETCHECK, 0, 0); bool pressed = GetPropA(h, "OPPressed") != nullptr;
    HGDIOBJ of = SelectObject(dc, fontOf(h));
    TEXTMETRICA tm = {}; GetTextMetricsA(dc, &tm);
    int box = 13, by = (r.bottom - r.top - box) / 2;
    if (st & BS_TOP) by = 1; else if (st & BS_BOTTOM) by = r.bottom - box - 1;
    bool leftText = (st & BS_LEFTTEXT) != 0;
    int bx = leftText ? r.right - box - 1 : r.left + 1;
    RECT bb = { bx, by, bx + box, by + box };
    HPEN pen = CreatePen(PS_SOLID, 1, colour(COLOR_WINDOWFRAME)); HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, brush(pressed ? COLOR_BTNSHADOW : COLOR_WINDOW));
    if (radio) {
        Ellipse(dc, bb.left, bb.top, bb.right, bb.bottom);
        if (check) { HBRUSH dot = brush(COLOR_WINDOWTEXT); HGDIOBJ ob2 = SelectObject(dc, dot); Ellipse(dc, bb.left + 4, bb.top + 4, bb.right - 4, bb.bottom - 4); SelectObject(dc, ob2); }
    } else {
        Rectangle(dc, bb.left, bb.top, bb.right, bb.bottom);
        if (check) {                                                   // the Windows 3.1 check mark: two strokes, 2 px thick
            HPEN mark = CreatePen(PS_SOLID, 1, colour(check == BST_INDETERMINATE ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT)); HGDIOBJ om = SelectObject(dc, mark);
            for (int k = 0; k < 2; ++k) { MoveToEx(dc, bb.left + 3, bb.top + 6 + k, nullptr); LineTo(dc, bb.left + 5, bb.top + 8 + k); LineTo(dc, bb.left + 10, bb.top + 3 + k); }
            SelectObject(dc, om); DeleteObject(mark);
        }
    }
    SelectObject(dc, ob); SelectObject(dc, op); DeleteObject(pen);
    char text[256] = {}; GetWindowTextA(h, text, sizeof text);
    if (text[0]) {
        RECT tr = r; if (leftText) tr.right = bx - 3; else tr.left = bx + box + 4;
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, colour(dis ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
        UINT fmt = (st & BS_MULTILINE) ? DT_WORDBREAK : (DT_SINGLELINE | DT_VCENTER);
        if (st & BS_MULTILINE) { RECT m = tr; DrawTextA(dc, text, -1, &m, DT_WORDBREAK | DT_CALCRECT); int th = m.bottom - m.top; tr.top += ((tr.bottom - tr.top) - th) / 2; tr.bottom = tr.top + th; }
        DrawTextA(dc, text, -1, &tr, fmt);
        if (focus) { RECT fr = tr; if (!(st & BS_MULTILINE)) { fr.top = (r.bottom - tm.tmHeight) / 2 - 1; fr.bottom = fr.top + tm.tmHeight + 2; }
            RECT m = tr; DrawTextA(dc, text, -1, &m, DT_SINGLELINE | DT_CALCRECT); fr.right = std::min<LONG>(fr.right, fr.left + m.right - m.left + 2); fr.left -= 1; DrawFocusRect(dc, &fr); }
    }
    SelectObject(dc, of);
}
void paintGroup(HWND h, HDC dc) {                                      // frame + title only: the controls inside the box are siblings underneath it
    RECT r; GetClientRect(h, &r);
    HGDIOBJ of = SelectObject(dc, fontOf(h));
    TEXTMETRICA tm = {}; GetTextMetricsA(dc, &tm);
    RECT fr = r; fr.top += tm.tmHeight / 2;
    FrameRect(dc, &fr, brush(COLOR_WINDOWFRAME));                     // Windows 3.1: a single WINDOWFRAME rectangle, the text over its top edge
    char text[256] = {}; GetWindowTextA(h, text, sizeof text);
    if (text[0]) {
        SIZE sz; GetTextExtentPoint32A(dc, text, (int)strlen(text), &sz);
        RECT tr = { r.left + 8, r.top, r.left + 8 + sz.cx + 4, r.top + tm.tmHeight };
        FillRect(dc, &tr, brush(COLOR_BTNFACE));
        SetBkMode(dc, TRANSPARENT); SetTextColor(dc, colour(IsWindowEnabled(h) ? COLOR_BTNTEXT : COLOR_GRAYTEXT));
        tr.left += 2; DrawTextA(dc, text, -1, &tr, DT_SINGLELINE | DT_LEFT);
    }
    SelectObject(dc, of);
}
bool directPaintMessage(UINT m) {                                      // messages on which the BUTTON class paints with GetDC: run unseen, then repaint
    switch (m) {
    case BM_SETCHECK: case BM_SETSTATE: case BM_SETSTYLE: case WM_SETFOCUS: case WM_KILLFOCUS: case WM_ENABLE: case WM_SETTEXT:
        return true;
    }
    return false;
}
// A click on a themed check box / radio button (the BUTTON class's own mouse handling takes the capture and paints directly, which does not
// survive the unseen-call trick: the capture stayed with the button and swallowed every later click): BM_SETCHECK as the auto types do
// (an auto radio button unchecks its group in the BUTTON class), then BN_CLICKED to the parent.
void checkClick(HWND h) {
    int t = buttonType(h);
    if (t == BS_AUTOCHECKBOX) SendMessageA(h, BM_SETCHECK, SendMessageA(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    else if (t == BS_AUTO3STATE) SendMessageA(h, BM_SETCHECK, (SendMessageA(h, BM_GETCHECK, 0, 0) + 1) % 3, 0);
    else if (t == BS_AUTORADIOBUTTON) {                                 // uncheck the rest of the group here (the BUTTON class walks the group with
        HWND p = GetParent(h);                                          // GetNextDlgGroupItem, which skips a control that is run unseen), then check this one as a plain radio
        for (HWND c = GetNextDlgGroupItem(p, h, FALSE); c && c != h; c = GetNextDlgGroupItem(p, c, FALSE)) { int ct = (int)(GetWindowLongA(c, GWL_STYLE) & 0xF); if (ct == BS_RADIOBUTTON || ct == BS_AUTORADIOBUTTON) SendMessageA(c, BM_SETCHECK, BST_UNCHECKED, 0); }
        LONG st = GetWindowLongA(h, GWL_STYLE); SetWindowLongA(h, GWL_STYLE, (st & ~0xFL) | BS_RADIOBUTTON);
        SendMessageA(h, BM_SETCHECK, BST_CHECKED, 0);
        SetWindowLongA(h, GWL_STYLE, st);
    }
    SendMessageA(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), (LPARAM)h);
}
void setPressed(HWND h, bool on) { if ((GetPropA(h, "OPPressed") != nullptr) == on) return; if (on) SetPropA(h, "OPPressed", (HANDLE)1); else RemovePropA(h, "OPPressed"); InvalidateRect(h, nullptr, FALSE); }

LRESULT CALLBACK ButtonProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC base = (WNDPROC)GetPropA(h, kOldProc); if (!base) base = baseProc();
    LONG_PTR themed = (LONG_PTR)GetPropA(h, kThemed);
    switch (m) {
    case WM_CREATE: { LRESULT r = CallWindowProcA(base, h, m, w, l); if (on()) control(h); return r; }
    case WM_NCDESTROY: {
        LRESULT r = CallWindowProcA(base, h, m, w, l);
        RemovePropA(h, kThemed); RemovePropA(h, kDefault); RemovePropA(h, kOldProc); RemovePropA(h, "OPPressed"); return r; }
    }
    if (themed == 1) {                                                 // an owner-drawn push button that still behaves as a (default) push button
        switch (m) {
        case WM_GETDLGCODE: {
            LRESULT r = CallWindowProcA(base, h, m, w, l);
            return (r & ~(DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) | (GetPropA(h, kDefault) ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON); }
        case BM_SETSTYLE: {
            int t = (int)(w & 0xF);
            if (t == BS_PUSHBUTTON || t == BS_DEFPUSHBUTTON) { SetPropA(h, kDefault, (HANDLE)(INT_PTR)(t == BS_DEFPUSHBUTTON)); if (l) InvalidateRect(h, nullptr, TRUE); return 0; }
            break; }
        case WM_SETTEXT: { LRESULT r = CallWindowProcA(base, h, m, w, l); InvalidateRect(h, nullptr, TRUE); return r; }
        }
    } else if (themed == 2) {                                          // check box / radio button / group box painted here
        switch (m) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
            if (buttonType(h) == BS_GROUPBOX) paintGroup(h, dc); else paintCheck(h, dc);
            EndPaint(h, &ps); return 0; }
        }
        if (buttonType(h) != BS_GROUPBOX) {                            // the group box keeps the BUTTON class's mouse handling (HTTRANSPARENT: clicks reach the controls in it)
            switch (m) {
            case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: SetFocus(h); SetCapture(h); setPressed(h, true); return 0;
            case WM_MOUSEMOVE: if (GetCapture() == h) { RECT r; GetClientRect(h, &r); POINT p = { (short)LOWORD(l), (short)HIWORD(l) }; setPressed(h, PtInRect(&r, p) != 0); } return 0;
            case WM_LBUTTONUP: if (GetCapture() == h) { ReleaseCapture(); RECT r; GetClientRect(h, &r); POINT p = { (short)LOWORD(l), (short)HIWORD(l) }; setPressed(h, false); if (PtInRect(&r, p)) checkClick(h); } return 0;
            case WM_CAPTURECHANGED: setPressed(h, false); return 0;
            case WM_KEYDOWN: if (w == VK_SPACE) { setPressed(h, true); return 0; } break;
            case WM_KEYUP: if (w == VK_SPACE) { setPressed(h, false); checkClick(h); return 0; } break;
            }
        }
        if (directPaintMessage(m)) {
            LONG st = GetWindowLongA(h, GWL_STYLE); bool vis = (st & WS_VISIBLE) != 0;
            if (vis) SetWindowLongA(h, GWL_STYLE, st & ~WS_VISIBLE);
            LRESULT r = CallWindowProcA(base, h, m, w, l);
            if (vis && IsWindow(h)) { SetWindowLongA(h, GWL_STYLE, GetWindowLongA(h, GWL_STYLE) | WS_VISIBLE); InvalidateRect(h, nullptr, FALSE); }
            return r;
        }
    }
    return CallWindowProcA(base, h, m, w, l);
}

// ---- captions ----
typedef HRESULT (WINAPI* DwmSetFn)(HWND, DWORD, LPCVOID, DWORD);
DwmSetFn dwmSet() {
    static DwmSetFn f = nullptr; static bool tried = false;
    if (!tried) { tried = true; if (HMODULE m = LoadLibraryA("dwmapi.dll")) f = (DwmSetFn)GetProcAddress(m, "DwmSetWindowAttribute"); }
    return f;
}
// The resizable top-level windows (the frame, the help viewer) keep their DWM frame with the scheme's colours (Windows 11) / a dark caption (Windows 10).
void dwmCaption(HWND h) {
    DwmSetFn f = dwmSet(); if (!f) return;
    BOOL dark = TRUE; if (FAILED(f(h, 20, &dark, sizeof dark))) f(h, 19, &dark, sizeof dark);   // DWMWA_USE_IMMERSIVE_DARK_MODE (Windows 10 1809+ / 2004+)
    int corner = 1; f(h, 33, &corner, sizeof corner);                                       // DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_DONOTROUND (Windows 11): square corners as the original
    COLORREF cap = colour(COLOR_ACTIVECAPTION), txt = colour(COLOR_CAPTIONTEXT), bor = colour(COLOR_ACTIVEBORDER);
    f(h, 35, &cap, sizeof cap); f(h, 36, &txt, sizeof txt); f(h, 34, &bor, sizeof bor);          // DWMWA_CAPTION_COLOR / TEXT_COLOR / BORDER_COLOR (Windows 11)
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);   // the frame is recomposed only on a frame change
}
// Every other captioned game window - the dialogs, the Update window, the message boxes, and the captioned child panes of the main screen -
// gets the original's non-client area, painted here in the Windows 3.1 layout the original's own pane painter (C_1020_7f72, FUN_1020_7cc8)
// and Kyle's captures show: a 1 px frame, a 20 px (at 96 dpi; Windows 3.1's SM_CYCAPTION) black caption with the title centred in the bold
// System font, a line under the caption, the close box at the right when the window has a system menu. The visual-style engine and (for
// top-level windows) the DWM frame are switched off for them, WM_NCCALCSIZE lays the client out with these metrics (the client size the
// window was created with is kept), WM_NCHITTEST / WM_NCLBUTTONDOWN move the window by its caption and close it by the box.
void noVisualStyle(HWND h) {
    typedef HRESULT (WINAPI* Fn)(HWND, LPCWSTR, LPCWSTR);
    static Fn f = nullptr; static bool tried = false;
    if (!tried) { tried = true; if (HMODULE m = LoadLibraryA("uxtheme.dll")) f = (Fn)GetProcAddress(m, "SetWindowTheme"); }
    if (f) f(h, L"", L"");
}
int dpi() { static int d = 0; if (!d) { HDC dc = GetDC(nullptr); d = dc ? GetDeviceCaps(dc, LOGPIXELSY) : 96; if (dc) ReleaseDC(nullptr, dc); } return d; }
int capH() { return MulDiv(20, dpi(), 96); }                           // Windows 3.1: caption 19 px + the 1 px line under it
const int kBorder = 1;
const char* kActive = "OPActive";
HFONT captionFont() {
    static HFONT f = nullptr;
    if (!f) { NONCLIENTMETRICSA ncm = {}; ncm.cbSize = sizeof ncm; if (SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0)) { ncm.lfCaptionFont.lfWeight = FW_BOLD; f = CreateFontIndirectA(&ncm.lfCaptionFont); } }
    return f ? f : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}
bool hasCloseBox(HWND h) { LONG st = GetWindowLongA(h, GWL_STYLE); return (st & WS_SYSMENU) != 0; }   // top-level windows (the help viewer) and the in-frame windows that add the flag themselves: the templates lose it (opChildStyle), so the game windows are plain like Master Reports except the Turns window, which shows a close box in the original
bool inFrameWindow(HWND h) { return (GetWindowLongA(h, GWL_STYLE) & WS_CHILD) != 0; }
RECT closeRect(HWND h) {                                               // window coordinates
    RECT wr; GetWindowRect(h, &wr); int W = wr.right - wr.left, H = capH();
    if (inFrameWindow(h)) {                                            // the original's system-menu box (Kyle's capture of the Turns window): 13 x 13 at (3, 3) of the window, left of the title
        int o = MulDiv(3, dpi(), 96), sz = MulDiv(13, dpi(), 96); RECT r = { o, o, o + sz, o + sz }; return r;
    }
    int sz = H - 5; RECT r = { W - kBorder - 2 - sz, kBorder + 2, W - kBorder - 2, kBorder + 2 + sz }; return r;
}
// The Windows 3.1 system-menu box as the original paints it: a 1 px square in the frame colour with a 9 x 4 bar outline
// inside at (+2, +4). Clicking it closes the window (the original's menu had Close; Kyle uses it as the close button).
void paintSysBox(HDC dc, const RECT& r, COLORREF c) {
    HPEN pen = CreatePen(PS_SOLID, 1, c); HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, r.left, r.top, r.right, r.bottom);
    int u = std::max(1, MulDiv(1, dpi(), 96));
    Rectangle(dc, r.left + 2 * u, r.top + 4 * u, r.right - 2 * u, r.top + 8 * u);
    SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
}
void paintFrame(HWND h) {
    LONG st = GetWindowLongA(h, GWL_STYLE); if (!(st & WS_VISIBLE)) return;
    HDC dc = GetWindowDC(h); if (!dc) return;
    RECT wr; GetWindowRect(h, &wr); int W = wr.right - wr.left, Hh = wr.bottom - wr.top, H = capH();
    ExcludeClipRect(dc, kBorder, kBorder + H, W - kBorder, Hh - kBorder);
    RECT all = { 0, 0, W, Hh }; FillRect(dc, &all, brush(COLOR_ACTIVECAPTION));
    bool child = (st & WS_CHILD) != 0, active = GetPropA(h, kActive) != nullptr;
    COLORREF c = child && gPal ? gPal(active ? 0x43 : 0x25) : colour(COLOR_WINDOWFRAME);
    HPEN pen = CreatePen(PS_SOLID, 1, c); HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, 0, 0, nullptr); LineTo(dc, 0, Hh - 1); LineTo(dc, W - 1, Hh - 1); LineTo(dc, W - 1, 0); LineTo(dc, 0, 0);
    int line = kBorder + H - 1;                                        // the line under the caption
    MoveToEx(dc, 0, line, nullptr); LineTo(dc, W, line);
    RECT tr = { kBorder, kBorder, W - kBorder, line };
    if (hasCloseBox(h)) {
        RECT cr = closeRect(h);
        if (inFrameWindow(h)) { paintSysBox(dc, cr, c); tr.left = cr.right + 1; }                       // title centred between the box and the right edge, as the original
        else { DrawFrameControl(dc, &cr, DFC_CAPTION, DFCS_CAPTIONCLOSE); tr.right = cr.left - 2; tr.left = kBorder + (W - kBorder - cr.left); }
    }
    char text[128] = {}; GetWindowTextA(h, text, sizeof text);
    if (text[0]) {
        HGDIOBJ of = SelectObject(dc, captionFont()); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, child ? c : colour(COLOR_CAPTIONTEXT));
        DrawTextA(dc, text, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, of);
    }
    SelectObject(dc, op); DeleteObject(pen);
    ReleaseDC(h, dc);
}
LRESULT CALLBACK FrameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC base = (WNDPROC)GetPropA(h, kOldProc);
    switch (m) {
    case WM_NCCALCSIZE: {
        RECT* r = w ? &((NCCALCSIZE_PARAMS*)l)->rgrc[0] : (RECT*)l;
        r->left += kBorder; r->right -= kBorder; r->top += kBorder + capH(); r->bottom -= kBorder; return 0; }
    case WM_NCHITTEST: {
        POINT pt = { (short)LOWORD(l), (short)HIWORD(l) }; RECT wr; GetWindowRect(h, &wr);
        if (!PtInRect(&wr, pt)) return HTNOWHERE;
        POINT p = { pt.x - wr.left, pt.y - wr.top }; int W = wr.right - wr.left, Hh = wr.bottom - wr.top;
        if (p.x >= kBorder && p.x < W - kBorder && p.y >= kBorder + capH() && p.y < Hh - kBorder) return HTCLIENT;
        if (p.y < kBorder + capH()) { if (hasCloseBox(h)) { RECT cr = closeRect(h); if (PtInRect(&cr, p)) return HTCLOSE; } return HTCAPTION; }
        return HTBORDER; }
    case WM_NCLBUTTONDOWN: if (w == HTCLOSE) { PostMessageA(h, WM_SYSCOMMAND, SC_CLOSE, l); return 0; } break;
    case WM_MOUSEACTIVATE: if (GetWindowLongA(h, GWL_STYLE) & WS_CHILD) BringWindowToTop(h); break;   // an in-frame window comes to the front when clicked (FUN_1038_b72e for the dialog kinds)
    case WM_NCLBUTTONDBLCLK: if (w == HTCAPTION) return 0; break;      // no maximise by double click
    case WM_NCPAINT: case 0xAE: case 0xAF: paintFrame(h); return 0;     // WM_NCUAHDRAWCAPTION / WM_NCUAHDRAWFRAME: Windows' own caption repaints
    case WM_NCACTIVATE: SetPropA(h, kActive, (HANDLE)(INT_PTR)(w != 0)); paintFrame(h); return TRUE;
    case WM_SETTEXT: {                                                 // DefWindowProc paints the caption itself: run it unseen, then paint ours
        LONG st = GetWindowLongA(h, GWL_STYLE); SetWindowLongA(h, GWL_STYLE, st & ~WS_VISIBLE);
        LRESULT r = CallWindowProcA(base, h, m, w, l);
        SetWindowLongA(h, GWL_STYLE, GetWindowLongA(h, GWL_STYLE) | (st & WS_VISIBLE)); paintFrame(h); return r; }
    case WM_NCDESTROY: { LRESULT r = CallWindowProcA(base, h, m, w, l); RemovePropA(h, kOldProc); RemovePropA(h, kThemed); RemovePropA(h, kActive); return r; }
    }
    return CallWindowProcA(base, h, m, w, l);
}
void ownFrame(HWND h) {
    RECT c; GetClientRect(h, &c);                                      // the client size the window was created with
    LONG st = GetWindowLongA(h, GWL_STYLE);
    if (!(st & WS_CHILD)) { if (DwmSetFn f = dwmSet()) { int policy = 1; f(h, 2, &policy, sizeof policy); } }   // DWMWA_NCRENDERING_POLICY = DWMNCRP_DISABLED
    noVisualStyle(h);
    SetPropA(h, kThemed, (HANDLE)3); SetPropA(h, kOldProc, (HANDLE)GetWindowLongPtrA(h, GWLP_WNDPROC));
    SetWindowLongPtrA(h, GWLP_WNDPROC, (LONG_PTR)FrameProc);
    SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    RECT c2; GetClientRect(h, &c2);
    if (c2.right != c.right || c2.bottom != c.bottom) {
        RECT wr; GetWindowRect(h, &wr);
        SetWindowPos(h, nullptr, 0, 0, (wr.right - wr.left) + (c.right - c2.right), (wr.bottom - wr.top) + (c.bottom - c2.bottom), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    RedrawWindow(h, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE);
}

// ---- dialogs ----
DLGPROC gPending = nullptr;
std::map<HWND, DLGPROC> gProcs;
INT_PTR CALLBACK ThemedDlgProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    DLGPROC real; auto it = gProcs.find(d);
    if (it != gProcs.end()) real = it->second;
    else { real = gPending; gPending = nullptr; if (real) gProcs[d] = real; }
    INT_PTR r = real ? real(d, m, w, l) : FALSE;
    if (m == WM_NCDESTROY) { gProcs.erase(d); return r; }
    if (!on()) return r;
    switch (m) {
    case WM_INITDIALOG: dialogInit(d); break;
    case WM_CTLCOLORDLG: case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORSCROLLBAR:
        if (!r) r = ctlColor(m, (HDC)w, (HWND)l); break;
    case WM_DRAWITEM: if (!r && drawItem((const DRAWITEMSTRUCT*)l)) r = TRUE; break;
    }
    return r;
}
BOOL CALLBACK themeChild(HWND c, LPARAM) { if (isClass(c, "Button") || isClass(c, "OPButton")) control(c); return TRUE; }
BOOL CALLBACK findDefault(HWND c, LPARAM l) { if (GetPropA(c, kDefault)) { *(int*)l = GetDlgCtrlID(c); return FALSE; } return TRUE; }

HHOOK gHook = nullptr;
LRESULT CALLBACK CbtProc(int code, WPARAM w, LPARAM l) {
    if (code == HCBT_ACTIVATE) {
        HWND h = (HWND)w;
        if (!(GetWindowLongA(h, GWL_STYLE) & WS_CHILD) && !isClass(h, "#32770")) window(h);   // dialogs: dialogInit; common dialogs: left alone
    }
    return CallNextHookEx(gHook, code, w, l);
}
} // namespace

bool on() {
    if (!gDecided) { gDecided = true; gOn = getenv("OUTPOST_NOTHEME") == nullptr; }
    return gOn;
}
COLORREF colour(int i) { return on() && i >= 0 && i < 21 ? kScheme[i] : GetSysColor(i); }
HBRUSH brush(int i) {
    if (!on() || i < 0 || i >= 21) return GetSysColorBrush(i);
    static HBRUSH b[21] = {};
    if (!b[i]) b[i] = CreateSolidBrush(kScheme[i]);
    return b[i];
}
void setPalette(COLORREF (*lookup)(int)) { gPal = lookup; }
void install() { if (on() && !gHook) gHook = SetWindowsHookExA(WH_CBT, CbtProc, nullptr, GetCurrentThreadId()); }
void window(HWND h) {
    if (!on() || !h || GetPropA(h, kThemed)) return;
    LONG st = GetWindowLongA(h, GWL_STYLE);
    if (!(st & WS_CAPTION)) return;
    if (!(st & WS_CHILD) && (st & WS_THICKFRAME)) { SetPropA(h, kThemed, (HANDLE)3); dwmCaption(h); }
    else ownFrame(h);
}
void dialogInit(HWND d) {
    if (!on()) return;
    window(d);
    EnumChildWindows(d, themeChild, 0);
    // the template's default button is now BS_OWNERDRAW: record its id, so the dialog manager restores it as the default
    // when the focus moves to a control that is not a push button (DM_GETDEFID would otherwise find no BS_DEFPUSHBUTTON)
    int id = 0; EnumChildWindows(d, findDefault, (LPARAM)&id); if (id) SendMessageA(d, DM_SETDEFID, (WPARAM)id, 0);
}
void control(HWND h) {
    if (!on() || GetPropA(h, kThemed)) return;
    int t = buttonType(h);
    bool push = t == BS_PUSHBUTTON || t == BS_DEFPUSHBUTTON;
    bool check = t == BS_CHECKBOX || t == BS_AUTOCHECKBOX || t == BS_RADIOBUTTON || t == BS_AUTORADIOBUTTON || t == BS_3STATE || t == BS_AUTO3STATE || t == BS_GROUPBOX;
    if (!push && !check) return;
    if ((WNDPROC)GetWindowLongPtrA(h, GWLP_WNDPROC) != ButtonProc) {                 // a template / runtime "BUTTON": subclass it
        SetPropA(h, kOldProc, (HANDLE)GetWindowLongPtrA(h, GWLP_WNDPROC));
        SetWindowLongPtrA(h, GWLP_WNDPROC, (LONG_PTR)ButtonProc);
    }
    if (push) {
        SetPropA(h, kDefault, (HANDLE)(INT_PTR)(t == BS_DEFPUSHBUTTON));
        SetPropA(h, kThemed, (HANDLE)1);
        LONG st = GetWindowLongA(h, GWL_STYLE);
        SendMessageA(h, BM_SETSTYLE, (WPARAM)((st & 0xFFFF & ~0xF) | BS_OWNERDRAW), FALSE);
    } else SetPropA(h, kThemed, (HANDLE)2);
    InvalidateRect(h, nullptr, TRUE);
}
INT_PTR ctlColor(UINT m, HDC dc, HWND) {
    if (!on()) return 0;
    switch (m) {
    case WM_CTLCOLORDLG: case WM_CTLCOLORMSGBOX: return (INT_PTR)brush(COLOR_BTNFACE);
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        SetBkColor(dc, colour(COLOR_BTNFACE)); SetTextColor(dc, colour(COLOR_WINDOWTEXT)); return (INT_PTR)brush(COLOR_BTNFACE);
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
        SetBkColor(dc, colour(COLOR_WINDOW)); SetTextColor(dc, colour(COLOR_WINDOWTEXT)); return (INT_PTR)brush(COLOR_WINDOW);
    case WM_CTLCOLORSCROLLBAR: return (INT_PTR)brush(COLOR_SCROLLBAR);
    }
    return 0;
}
bool drawItem(const DRAWITEMSTRUCT* di) {
    if (!on() || !di || di->CtlType != ODT_BUTTON || (LONG_PTR)GetPropA(di->hwndItem, kThemed) != 1) return false;
    paintPush(di->hDC, di->rcItem, di->hwndItem, di->itemState);
    return true;
}
WNDPROC buttonProc() { baseProc(); return ButtonProc; }
DLGPROC wrapDialogProc(DLGPROC real) { if (real == ThemedDlgProc) return real; gPending = real; return ThemedDlgProc; }
bool dialogMessage(MSG* m) {
    for (auto& kv : gProcs) if (IsWindow(kv.first) && IsWindowVisible(kv.first) && IsWindowEnabled(kv.first) && IsDialogMessageA(kv.first, m)) return true;
    return false;
}
HFONT systemFont() {
    static HFONT f = nullptr;
    if (!f) { NONCLIENTMETRICSA ncm = {}; ncm.cbSize = sizeof ncm; if (SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0)) { ncm.lfMessageFont.lfWeight = FW_BOLD; f = CreateFontIndirectA(&ncm.lfMessageFont); } }
    return f ? f : (HFONT)GetStockObject(DEFAULT_GUI_FONT);
}
} // namespace theme
