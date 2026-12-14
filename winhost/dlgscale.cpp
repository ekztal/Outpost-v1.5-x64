// winhost/dlgscale.cpp - see dlgscale.h (calls the real CreateDialogParamA / DialogBoxParamA, so it does not include the header's macros)
#include <windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include "theme.h"
HWND opCreateDialogParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp);
INT_PTR opDialogBoxParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp);
HWND opCreateDialogIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp);
INT_PTR opDialogBoxIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA t, HWND owner, DLGPROC proc, LPARAM lp);
void opDialogScale(double& sx, double& sy);
void opSetFrame(HWND frame);
HWND opFrame();
HWND opParentFor(HWND owner);
DWORD opChildStyle(DWORD style);
void opInFrame(HWND h, HWND owner);
HWND opOwner(HWND h);
INT_PTR opRunModal(HWND h, bool (*done)(void*), void* ctx, bool dialogKeys, bool destroy);
void opEndDialog(HWND h, INT_PTR result);
BOOL opSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags);

namespace {
struct Scale { double sx = 1, sy = 1; bool done = false; };
Scale& scale() {
    static Scale s;
    if (s.done) return s;
    s.done = true;
    if (getenv("OUTPOST_DLG_NOSCALE")) return s;
    HDC dc = GetDC(nullptr); if (!dc) return s;
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    // the font the templates ask for (DS_SETFONT 8 "MS Sans Serif") and the base units Windows derives from it for a dialog
    HFONT f = CreateFontA(-MulDiv(8, dpi, 72), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                          DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, "MS Sans Serif");
    HGDIOBJ of = SelectObject(dc, f);
    SIZE sz = {}; GetTextExtentPoint32A(dc, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ", 52, &sz);
    TEXTMETRICA tm = {}; GetTextMetricsA(dc, &tm);
    int baseX = (sz.cx / 26 + 1) / 2, baseY = tm.tmHeight;
    SelectObject(dc, of); DeleteObject(f); ReleaseDC(nullptr, dc);
    if (baseX > 0) s.sx = 7.0 * dpi / 96 / baseX;          // Windows 3.1: MS Sans Serif 8 -> 7 x 13 at 96 dpi
    if (baseY > 0) s.sy = 13.0 * dpi / 96 / baseY;
    return s;
}
int16_t mul(int16_t v, double s) { return (int16_t)std::lround(v * s); }

// A 16-bit-style DLGTEMPLATE (what windres makes of a DIALOG statement) with every x / cx and y / cy multiplied by the factors.
std::vector<uint8_t> scaledTemplate(HINSTANCE inst, LPCSTR name) {
    HRSRC r = FindResourceA(inst, name, RT_DIALOG); if (!r) return {};
    HGLOBAL g = LoadResource(inst, r); DWORD n = SizeofResource(inst, r); const uint8_t* p = (const uint8_t*)LockResource(g);
    if (!p || n < 18) return {};
    std::vector<uint8_t> t(p, p + n);
    Scale& s = scale();
    auto w16 = [&](size_t off) -> uint16_t& { return *(uint16_t*)&t[off]; };
    auto i16 = [&](size_t off) -> int16_t& { return *(int16_t*)&t[off]; };
    if (w16(2) == 0xFFFF) return t;                                   // a DIALOGEX: none in the original, left alone
    uint32_t style = *(uint32_t*)&t[0];
    size_t off = 8; uint16_t cdit = w16(off); off += 2;
    i16(off) = mul(i16(off), s.sx); i16(off + 2) = mul(i16(off + 2), s.sy); i16(off + 4) = mul(i16(off + 4), s.sx); i16(off + 6) = mul(i16(off + 6), s.sy); off += 8;
    auto skipSz = [&]() { if (off + 2 > t.size()) return; if (w16(off) == 0) off += 2; else if (w16(off) == 0xFFFF) off += 4; else { while (off + 2 <= t.size() && w16(off)) off += 2; off += 2; } };
    skipSz(); skipSz(); skipSz();                                     // menu, class, title
    if (style & DS_SETFONT) { off += 2; while (off + 2 <= t.size() && w16(off)) off += 2; off += 2; }   // point size, face
    for (int i = 0; i < cdit; ++i) {
        off = (off + 3) & ~(size_t)3; if (off + 18 > t.size()) break;
        off += 8;                                                     // style, exstyle
        i16(off) = mul(i16(off), s.sx); i16(off + 2) = mul(i16(off + 2), s.sy); i16(off + 4) = mul(i16(off + 4), s.sx); i16(off + 6) = mul(i16(off + 6), s.sy); off += 8;
        off += 2;                                                     // id
        skipSz(); skipSz();                                           // class, title
        if (off + 2 > t.size()) break; uint16_t cd = w16(off); off += 2 + cd;   // creation data
    }
    return t;
}
}

void opDialogScale(double& sx, double& sy) { Scale& s = scale(); sx = s.sx; sy = s.sy; }

// ---- in-frame windows (see dlgscale.h) ----
namespace {
HWND gFrameWnd = nullptr;
const char* kInFrame = "OPInFrame";      // 1 = a child of the frame created from an owner inside it: SetWindowPos positions are screen coordinates
const char* kOwner = "OPOwner";          // the owner the creator gave
const char* kModal = "OPModal";          // runs in opRunModal
const char* kDone = "OPModalDone";       // opEndDialog was called (value = result + 1)
int gCreating = 0; HWND gCreatingOwner = nullptr;   // inside CreateDialog of an in-frame dialog: WM_INITDIALOG places the window before createIn can mark it
bool isDialogClass(HWND h) { char c[16] = {}; GetClassNameA(h, c, sizeof c); return !strcmp(c, "#32770"); }
std::vector<uint8_t> templateCopy(LPCDLGTEMPLATEA t) {
    // a DLGTEMPLATE (not EX): the header, menu / class / title strings, the font and cdit items - copy up to the last item's end
    const uint8_t* p = (const uint8_t*)t; size_t off = 18;
    auto w16 = [&](size_t o) { return *(const uint16_t*)(p + o); };
    uint16_t cdit = w16(8); uint32_t style = *(const uint32_t*)p;
    auto skipSz = [&]() { if (w16(off) == 0) off += 2; else if (w16(off) == 0xFFFF) off += 4; else { while (w16(off)) off += 2; off += 2; } };
    skipSz(); skipSz(); skipSz();
    if (style & DS_SETFONT) { off += 2; while (w16(off)) off += 2; off += 2; }
    for (int i = 0; i < cdit; ++i) { off = (off + 3) & ~(size_t)3; off += 18; skipSz(); skipSz(); uint16_t cd = w16(off); off += 2 + cd; }
    return std::vector<uint8_t>(p, p + off);
}
// An EDIT inside a WS_CHILD dialog that keeps WS_CAPTION (how every in-frame window is made: the caption is painted by
// theme.cpp) does not take the keyboard focus when it is clicked: Windows focuses an edit in a child dialog only when
// the dialog has no caption (DS_CONTROL / no WS_CAPTION). The edit's class only sets focus on a click when the parent
// is not such a dialog, so clicking a count box in a window that already lost the focus did nothing (Kyle: the Turns
// count box could not be clicked again after clicking off the window, only re-opened with F5 / a right-click on the
// Turn button). Give the edit the focus ourselves on the click; every other message goes on to the EDIT class.
const char* kEditOld = "OPEditOld";
LRESULT CALLBACK editFocusProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    WNDPROC old = (WNDPROC)GetPropA(h, kEditOld);
    if (m == WM_LBUTTONDOWN || m == WM_LBUTTONDBLCLK) SetFocus(h);
    if (m == WM_NCDESTROY) { LRESULT r = old ? CallWindowProcA(old, h, m, w, l) : DefWindowProcA(h, m, w, l); RemovePropA(h, kEditOld); return r; }
    return old ? CallWindowProcA(old, h, m, w, l) : DefWindowProcA(h, m, w, l);
}
BOOL CALLBACK subclassEdits(HWND c, LPARAM) {
    char cls[16] = {}; GetClassNameA(c, cls, sizeof cls);
    if (!lstrcmpiA(cls, "Edit") && !GetPropA(c, kEditOld)) {
        SetPropA(c, kEditOld, (HANDLE)GetWindowLongPtrA(c, GWLP_WNDPROC));
        SetWindowLongPtrA(c, GWLP_WNDPROC, (LONG_PTR)editFocusProc);
    }
    return TRUE;
}
// create a template as a child of the frame when the owner is inside it; the template's style is rewritten in the copy
HWND createIn(HINSTANCE inst, std::vector<uint8_t>& t, HWND owner, DLGPROC proc, LPARAM lp, bool* inFrame) {
    HWND parent = opParentFor(owner); *inFrame = parent != nullptr;
    uint32_t* style = (uint32_t*)t.data(); bool centre = (*style & DS_CENTER) != 0;
    if (parent) *style = opChildStyle(*style);
    int wasCreating = gCreating; HWND wasOwner = gCreatingOwner;
    if (parent) { ++gCreating; gCreatingOwner = owner; }
    HWND d = CreateDialogIndirectParamA(inst, (LPCDLGTEMPLATEA)t.data(), parent ? parent : owner, proc, lp);
    gCreating = wasCreating; gCreatingOwner = wasOwner;
    if (d && parent) {
        opInFrame(d, owner);
        EnumChildWindows(d, subclassEdits, 0);   // the edits created in WM_INITDIALOG are there by now
        SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);   // above the map window and the other children
        if (centre) { RECT r, c; GetWindowRect(d, &r); GetClientRect(parent, &c); POINT o = { (c.right - (r.right - r.left)) / 2, (c.bottom - (r.bottom - r.top)) / 2 };
                      SetWindowPos(d, nullptr, o.x, o.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); }
    }
    return d;
}
INT_PTR modalIn(HINSTANCE inst, std::vector<uint8_t>& t, HWND owner, DLGPROC proc, LPARAM lp) {
    bool inFrame = false;
    if (!opParentFor(owner)) return DialogBoxIndirectParamA(inst, (LPCDLGTEMPLATEA)t.data(), owner, proc, lp);
    HWND d = createIn(inst, t, owner, proc, lp, &inFrame);
    if (!d) return -1;
    return opRunModal(d, nullptr, nullptr, true, true);
}
bool (*gPassThrough)(HWND, const MSG&) = nullptr;
bool blockedFor(HWND modal, const MSG& m) {
    bool mouse = (m.message >= WM_MOUSEFIRST && m.message <= WM_MOUSELAST) || (m.message >= WM_NCMOUSEMOVE && m.message <= WM_NCXBUTTONDBLCLK);
    bool key = m.message >= WM_KEYFIRST && m.message <= WM_KEYLAST;
    if (!mouse && !key) return false;
    if (m.hwnd == modal || IsChild(modal, m.hwnd)) return false;
    if (gPassThrough && gPassThrough(modal, m)) return false;          // map navigation the game lets through (the Routing window)
    return gFrameWnd && (m.hwnd == gFrameWnd || IsChild(gFrameWnd, m.hwnd));   // the rest of the frame waits; other top-level windows (help) go on
}
}
void opSetFrame(HWND frame) { gFrameWnd = frame; }
void opSetModalPassThrough(bool (*f)(HWND modal, const MSG& m)) { gPassThrough = f; }
HWND opFrame() { return gFrameWnd; }
HWND opParentFor(HWND owner) {
    if (!gFrameWnd || !owner || !IsWindow(gFrameWnd)) return nullptr;
    return owner == gFrameWnd || IsChild(gFrameWnd, owner) ? gFrameWnd : nullptr;
}
DWORD opChildStyle(DWORD style) { return (style & ~(WS_POPUP | DS_CENTER | DS_SYSMODAL | WS_SYSMENU)) | WS_CHILD | WS_CLIPSIBLINGS; }   // no system menu / close box in the caption
void opInFrame(HWND h, HWND owner) { SetPropA(h, kInFrame, (HANDLE)1); SetPropA(h, kOwner, (HANDLE)owner); }
HWND opOwner(HWND h) { HWND o = (HWND)GetPropA(h, kOwner); return o && IsWindow(o) ? o : GetParent(h); }
BOOL opSetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags) {
    bool in = GetPropA(h, kInFrame) != nullptr;
    if (!in && gCreating && gFrameWnd && GetParent(h) == gFrameWnd && isDialogClass(h)) { opInFrame(h, gCreatingOwner); in = true; }   // placed from its own WM_INITDIALOG
    if (!(flags & SWP_NOMOVE) && in) { if (HWND p = GetParent(h)) { POINT pt = { x, y }; ScreenToClient(p, &pt); x = pt.x; y = pt.y; } }
    return SetWindowPos(h, after, x, y, cx, cy, flags);
}
void opEndDialog(HWND h, INT_PTR result) {
    if (GetPropA(h, kModal)) { SetPropA(h, kDone, (HANDLE)(INT_PTR)(result + 1)); return; }
    EndDialog(h, result);
}
INT_PTR opRunModal(HWND h, bool (*done)(void*), void* ctx, bool dialogKeys, bool destroy) {
    SetPropA(h, kModal, (HANDLE)1);
    ShowWindow(h, SW_SHOW); SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    HWND f = GetFocus(); if (!f || !(f == h || IsChild(h, f))) SetFocus(h);   // DefDlgProc moves it to the first / last control
    INT_PTR result = 0; MSG m;
    for (;;) {
        if (!IsWindow(h)) break;
        if (HANDLE r = GetPropA(h, kDone)) { result = (INT_PTR)r - 1; break; }
        if (done && done(ctx)) break;
        BOOL g = GetMessageA(&m, nullptr, 0, 0);
        if (g <= 0) { if (g == 0) PostQuitMessage((int)m.wParam); break; }
        if (blockedFor(h, m)) continue;
        if (dialogKeys && IsWindow(h) && IsDialogMessageA(h, &m)) continue;
        TranslateMessage(&m); DispatchMessageA(&m);
    }
    if (IsWindow(h)) { RemovePropA(h, kModal); RemovePropA(h, kDone); if (destroy) DestroyWindow(h); }
    return result;
}
HWND opCreateDialogParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp) {
    proc = theme::wrapDialogProc(proc);
    if (IS_INTRESOURCE(name)) { std::vector<uint8_t> t = scaledTemplate(inst, name); if (!t.empty()) { bool in; return createIn(inst, t, owner, proc, lp, &in); } }
    return CreateDialogParamA(inst, name, owner, proc, lp);
}
INT_PTR opDialogBoxParamA(HINSTANCE inst, LPCSTR name, HWND owner, DLGPROC proc, LPARAM lp) {
    proc = theme::wrapDialogProc(proc);
    if (IS_INTRESOURCE(name)) { std::vector<uint8_t> t = scaledTemplate(inst, name); if (!t.empty()) return modalIn(inst, t, owner, proc, lp); }
    return DialogBoxParamA(inst, name, owner, proc, lp);
}
HWND opCreateDialogIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA tp, HWND owner, DLGPROC proc, LPARAM lp) {
    proc = theme::wrapDialogProc(proc); std::vector<uint8_t> t = templateCopy(tp); bool in;
    return createIn(inst, t, owner, proc, lp, &in);
}
INT_PTR opDialogBoxIndirectParamA(HINSTANCE inst, LPCDLGTEMPLATEA tp, HWND owner, DLGPROC proc, LPARAM lp) {
    proc = theme::wrapDialogProc(proc); std::vector<uint8_t> t = templateCopy(tp);
    return modalIn(inst, t, owner, proc, lp);
}
