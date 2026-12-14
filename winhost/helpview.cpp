// winhost/helpview.cpp - a small WinHelp-style window for OUTHLP.HLP (see helpview.h): Contents / Back / << / >>
// buttons, word-wrapped paragraphs in the file's fonts, embedded pictures (bitmaps and metafiles), green jump links
// (solid underline) and popup links (dotted underline, shown in a borderless popup).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "helpview.h"
#include "gamemsg.h"
#include <algorithm>
#include <map>
#include <memory>
#include <vector>
#include "hlp/hlpfile.h"

namespace helpview {
namespace {

std::unique_ptr<hlp::File> gFile; std::string gPath;
HWND gWnd = nullptr, gView = nullptr, gPopup = nullptr;
std::vector<int> gHistory; int gTopic = 0, gPopupTopic = -1;
int gScroll = 0, gContentH = 0;
enum { ID_CONTENTS = 101, ID_BACK, ID_PREV, ID_NEXT };
constexpr int kBarH = 30, kMargin = 8;

struct Hot { RECT r; int link; uint32_t hash; bool byOffset; };
std::vector<Hot> gHots, gPopupHots;
std::map<std::pair<int, int>, HFONT> gFonts;                 // (font index, underline) -> font
std::map<int, HENHMETAFILE> gMeta;

int dpi() { HDC dc = GetDC(nullptr); int d = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(nullptr, dc); return d ? d : 96; }
int tw(int twips) { return MulDiv(twips, dpi(), 1440); }
HFONT font(int idx, bool underline) {
    auto key = std::make_pair(idx, underline ? 1 : 0); auto it = gFonts.find(key); if (it != gFonts.end()) return it->second;
    hlp::Font f; if (gFile && idx >= 0 && idx < (int)gFile->fonts().size()) f = gFile->fonts()[idx];
    HFONT h = CreateFontA(-MulDiv(f.halfPoints, dpi(), 144), 0, 0, 0, f.bold ? FW_BOLD : FW_NORMAL, f.italic, underline || f.underline, f.strike,
                          ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, f.face.empty() ? "Arial" : f.face.c_str());
    gFonts[key] = h; return h;
}
COLORREF fontColor(int idx) { if (!gFile || idx < 0 || idx >= (int)gFile->fonts().size()) return RGB(0, 0, 0); uint32_t c = gFile->fonts()[idx].color; return RGB(c & 255, (c >> 8) & 255, (c >> 16) & 255); }

SIZE pictureSize(int n) {
    const hlp::Picture* p = gFile ? gFile->picture(n) : nullptr; if (!p) return { 0, 0 };
    if (p->metafile) return { MulDiv(p->mfW, dpi(), 2540), MulDiv(p->mfH, dpi(), 2540) };   // extents in 0.01 mm
    return { p->w, p->h };
}
void drawPicture(HDC dc, int n, int x, int y) {
    const hlp::Picture* p = gFile ? gFile->picture(n) : nullptr; if (!p) return;
    if (p->metafile) {
        auto it = gMeta.find(n);
        if (it == gMeta.end()) { METAFILEPICT mfp = { p->mapMode ? p->mapMode : MM_ANISOTROPIC, p->mfW, p->mfH, nullptr };
            it = gMeta.emplace(n, SetWinMetaFileBits((UINT)p->wmf.size(), (const BYTE*)p->wmf.data(), nullptr, &mfp)).first; }
        SIZE s = pictureSize(n); RECT r = { x, y, x + s.cx, y + s.cy }; if (it->second) PlayEnhMetaFile(dc, it->second, &r); return;
    }
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
    bi.h.biSize = sizeof bi.h; bi.h.biWidth = p->w; bi.h.biHeight = -p->h; bi.h.biPlanes = 1; bi.h.biBitCount = 8; bi.h.biClrUsed = 256;
    for (int i = 0; i < 256; ++i) { uint32_t c = p->pal[i]; bi.c[i].rgbBlue = c & 255; bi.c[i].rgbGreen = (c >> 8) & 255; bi.c[i].rgbRed = (c >> 16) & 255; }
    int stride = (p->w + 3) & ~3; std::vector<uint8_t> rows((size_t)stride * p->h);
    for (int r = 0; r < p->h; ++r) memcpy(&rows[(size_t)r * stride], &p->px[(size_t)r * p->w], p->w);
    StretchDIBits(dc, x, y, p->w, p->h, 0, 0, p->w, p->h, rows.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS, SRCCOPY);
}

// lay out (and optionally draw) a topic in a column of the given width; returns the height
struct Item { int kind; std::string text; int font, link; uint32_t hash; int pic; int x, w, h, ascent; bool byOffset = false; };
int layout(HDC dc, const hlp::Topic& t, int width, int yOrg, bool draw, std::vector<Hot>* hots) {
    int y = kMargin; SetBkMode(dc, TRANSPARENT);
    for (auto& para : t.paras) {
        y += tw(para.spaceAbove);
        int left = kMargin + tw(para.leftIndent), right = std::max(left + 40, width - kMargin - tw(para.rightIndent));
        std::vector<Item> line; int x = left + tw(para.firstIndent);
        auto flush = [&](bool any) {
            int asc = 0, desc = 0;
            for (auto& it : line) { asc = std::max(asc, it.ascent); desc = std::max(desc, it.h - it.ascent); }
            if (line.empty()) { if (!any) return; HGDIOBJ o = SelectObject(dc, font(0, false)); TEXTMETRICA tm; GetTextMetricsA(dc, &tm); SelectObject(dc, o); asc = tm.tmAscent; desc = tm.tmDescent; }
            int lineW = line.empty() ? 0 : line.back().x + line.back().w - line.front().x, shift = 0;
            if (para.align == 2) shift = std::max(0, (right - left - lineW) / 2 - (line.empty() ? 0 : line.front().x - left));
            else if (para.align == 1) shift = std::max(0, right - (line.empty() ? left : line.back().x + line.back().w));
            for (auto& it : line) {
                int ix = it.x + shift, iy = yOrg + y + asc - it.ascent;
                if (draw) {
                    if (it.kind == hlp::R_PICTURE) drawPicture(dc, it.pic, ix, iy);
                    else if (it.kind == hlp::R_TEXT) {
                        HGDIOBJ o = SelectObject(dc, font(it.font, it.link == 1)); SetTextColor(dc, it.link ? RGB(0, 128, 0) : fontColor(it.font));
                        TextOutA(dc, ix, iy, it.text.data(), (int)it.text.size()); SelectObject(dc, o);
                        if (it.link == 2) for (int px = ix; px < ix + it.w; px += 2) SetPixel(dc, px, iy + it.ascent + 2, RGB(0, 128, 0));
                    }
                }
                if (it.link && hots) hots->push_back({ { ix, iy, ix + it.w, iy + it.h }, it.link, it.hash, it.byOffset });
            }
            y += std::max(asc + desc, tw(para.lineSpacing));
            line.clear(); x = left;
        };
        bool any = false;
        for (auto& run : para.runs) {
            if (run.kind == hlp::R_LINEBREAK) { flush(true); continue; }
            if (run.kind == hlp::R_TAB) {
                int rel = x - left, stop = -1;
                for (int tb : para.tabs) if (tw(tb) > rel) { stop = tw(tb); break; }
                if (stop < 0) { int d = tw(720); stop = (rel / d + 1) * d; }
                x = left + stop; continue;
            }
            if (run.kind == hlp::R_PICTURE) {
                SIZE s = pictureSize(run.picture); if (!s.cx) continue;
                if (x + s.cx > right && !line.empty()) flush(true);
                line.push_back({ hlp::R_PICTURE, "", 0, 0, 0, run.picture, x, s.cx, s.cy, s.cy }); x += s.cx; any = true; continue;
            }
            HGDIOBJ o = SelectObject(dc, font(run.font, false)); TEXTMETRICA tm; GetTextMetricsA(dc, &tm);
            const std::string& s = run.text; size_t i = 0;
            while (i < s.size()) {
                size_t j = i; while (j < s.size() && s[j] != ' ') ++j; while (j < s.size() && s[j] == ' ') ++j;   // a word with its spaces
                std::string word = s.substr(i, j - i); SIZE sz; GetTextExtentPoint32A(dc, word.data(), (int)word.size(), &sz);
                if (x + sz.cx > right && !line.empty()) flush(true);
                if (!line.empty() && line.back().kind == hlp::R_TEXT && line.back().font == run.font && line.back().link == run.link && line.back().hash == run.hash && line.back().x + line.back().w == x)
                    { line.back().text += word; line.back().w += sz.cx; }
                else line.push_back({ hlp::R_TEXT, word, run.font, run.link, run.hash, -1, x, sz.cx, tm.tmHeight, tm.tmAscent, run.byOffset });
                x += sz.cx; i = j; any = true;
            }
            SelectObject(dc, o);
        }
        flush(true);
        y += tw(para.spaceBelow);
    }
    return y + kMargin;
}

void updateScroll() {
    RECT r; GetClientRect(gView, &r);
    HDC dc = GetDC(gView); gContentH = gFile && gTopic >= 0 ? layout(dc, gFile->topic(gTopic), r.right, 0, false, nullptr) : 0; ReleaseDC(gView, dc);
    gScroll = std::max(0, std::min(gScroll, gContentH - (int)r.bottom));
    SCROLLINFO si = { sizeof si, SIF_ALL | SIF_DISABLENOSCROLL, 0, std::max(0, gContentH - 1), (UINT)r.bottom, gScroll, 0 }; SetScrollInfo(gView, SB_VERT, &si, TRUE);
}
void go(int topic, bool push) {
    if (!gFile || topic < 0 || topic >= (int)gFile->topicCount()) return;
    if (push && topic != gTopic) gHistory.push_back(gTopic);
    gTopic = topic; gScroll = 0;
    SetWindowTextA(gWnd, (gFile->title() + (gFile->topic(topic).title.empty() ? "" : " - " + gFile->topic(topic).title)).c_str());
    EnableWindow(GetDlgItem(gWnd, ID_BACK), !gHistory.empty());
    EnableWindow(GetDlgItem(gWnd, ID_PREV), gFile->topicByOffset(gFile->topic(topic).browsePrev) >= 0 && gFile->topic(topic).browsePrev != 0xffffffff);
    EnableWindow(GetDlgItem(gWnd, ID_NEXT), gFile->topicByOffset(gFile->topic(topic).browseNext) >= 0 && gFile->topic(topic).browseNext != 0xffffffff);
    updateScroll(); InvalidateRect(gView, nullptr, TRUE);
}

LRESULT CALLBACK PopupProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
        gPopupHots.clear(); if (gFile && gPopupTopic >= 0) layout(dc, gFile->topic(gPopupTopic), r.right, 0, true, &gPopupHots); EndPaint(h, &ps); return 0; }
    case WM_LBUTTONDOWN: { POINT p = { (short)LOWORD(l), (short)HIWORD(l) };
        for (auto& hs : gPopupHots) if (PtInRect(&hs.r, p) && hs.link == 1) { int t = hs.byOffset ? gFile->topicByOffset(hs.hash) : gFile->topicByHash(hs.hash); DestroyWindow(h); go(t, true); return 0; }
        DestroyWindow(h); return 0; }
    case WM_KEYDOWN: case WM_KILLFOCUS: DestroyWindow(h); return 0;
    case WM_DESTROY: if (gPopup == h) gPopup = nullptr; return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
void showPopup(int topic, POINT screen) {
    if (gPopup) DestroyWindow(gPopup);
    gPopupTopic = topic; int width = MulDiv(360, dpi(), 96);
    HDC dc = GetDC(gView); int hgt = layout(dc, gFile->topic(topic), width, 0, false, nullptr); ReleaseDC(gView, dc);
    gPopup = CreateWindowExA(WS_EX_TOOLWINDOW, "OutpostHelpPopup", "", WS_POPUP | WS_BORDER, screen.x, screen.y + 16, width + 2, hgt + 2, gWnd, nullptr, GetModuleHandleA(nullptr), nullptr);
    ShowWindow(gPopup, SW_SHOW); SetFocus(gPopup);
}

LRESULT CALLBACK ViewProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r); FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
        gHots.clear(); if (gFile && gTopic >= 0) layout(dc, gFile->topic(gTopic), r.right, -gScroll, true, &gHots); EndPaint(h, &ps); return 0; }
    case WM_SIZE: updateScroll(); InvalidateRect(h, nullptr, TRUE); return 0;
    case WM_VSCROLL: { RECT r; GetClientRect(h, &r); int s = gScroll, line = MulDiv(16, dpi(), 96);
        switch (LOWORD(w)) { case SB_LINEUP: s -= line; break; case SB_LINEDOWN: s += line; break; case SB_PAGEUP: s -= r.bottom; break; case SB_PAGEDOWN: s += r.bottom; break;
                             case SB_THUMBTRACK: case SB_THUMBPOSITION: { SCROLLINFO si = { sizeof si, SIF_TRACKPOS }; GetScrollInfo(h, SB_VERT, &si); s = si.nTrackPos; break; } case SB_TOP: s = 0; break; case SB_BOTTOM: s = gContentH; break; }
        gScroll = std::max(0, std::min(s, gContentH - (int)r.bottom)); SetScrollPos(h, SB_VERT, gScroll, TRUE); InvalidateRect(h, nullptr, TRUE); return 0; }
    case WM_MOUSEWHEEL: SendMessageA(h, WM_VSCROLL, (short)HIWORD(w) > 0 ? SB_LINEUP : SB_LINEDOWN, 0); SendMessageA(h, WM_VSCROLL, (short)HIWORD(w) > 0 ? SB_LINEUP : SB_LINEDOWN, 0); SendMessageA(h, WM_VSCROLL, (short)HIWORD(w) > 0 ? SB_LINEUP : SB_LINEDOWN, 0); return 0;
    case WM_SETCURSOR: { POINT p; GetCursorPos(&p); ScreenToClient(h, &p); for (auto& hs : gHots) if (PtInRect(&hs.r, p)) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; } break; }
    case WM_LBUTTONDOWN: { POINT p = { (short)LOWORD(l), (short)HIWORD(l) }; SetFocus(h);
        for (auto& hs : gHots) if (PtInRect(&hs.r, p)) {
            int t = hs.byOffset ? gFile->topicByOffset(hs.hash) : gFile->topicByHash(hs.hash); if (t < 0) return 0;
            if (hs.link == 2) { POINT sp = { hs.r.left, hs.r.bottom }; ClientToScreen(h, &sp); showPopup(t, sp); } else go(t, true);
            return 0; }
        return 0; }
    case WM_KEYDOWN:
        if (w == VK_BACK) SendMessageA(gWnd, WM_COMMAND, ID_BACK, 0);
        else if (w == VK_NEXT) SendMessageA(h, WM_VSCROLL, SB_PAGEDOWN, 0); else if (w == VK_PRIOR) SendMessageA(h, WM_VSCROLL, SB_PAGEUP, 0);
        else if (w == VK_DOWN) SendMessageA(h, WM_VSCROLL, SB_LINEDOWN, 0); else if (w == VK_UP) SendMessageA(h, WM_VSCROLL, SB_LINEUP, 0);
        else if (w == VK_ESCAPE) DestroyWindow(gWnd);
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
LRESULT CALLBACK FrameProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: {
        const char* labels[4] = { "&Contents", "&Back", "<<", ">>" };
        for (int i = 0; i < 4; ++i) CreateWindowA("BUTTON", labels[i], WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 4 + i * 84, 3, 80, kBarH - 6, h, (HMENU)(INT_PTR)(ID_CONTENTS + i), GetModuleHandleA(nullptr), nullptr);
        gView = CreateWindowExA(WS_EX_CLIENTEDGE, "OutpostHelpView", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL, 0, kBarH, 10, 10, h, nullptr, GetModuleHandleA(nullptr), nullptr);
        return 0; }
    case WM_SIZE: MoveWindow(gView, 0, kBarH, LOWORD(l), std::max(0, (int)HIWORD(l) - kBarH), TRUE); return 0;
    case WM_SETFOCUS: SetFocus(gView); return 0;
    case WM_COMMAND:
        switch (LOWORD(w)) {
        case ID_CONTENTS: go(gFile->contentsTopic(), true); break;
        case ID_BACK: if (!gHistory.empty()) { int t = gHistory.back(); gHistory.pop_back(); go(t, false); } break;
        case ID_PREV: go(gFile->topicByOffset(gFile->topic(gTopic).browsePrev), true); break;
        case ID_NEXT: go(gFile->topicByOffset(gFile->topic(gTopic).browseNext), true); break;
        }
        SetFocus(gView); return 0;
    case WM_DESTROY: gWnd = nullptr; gView = nullptr; if (gPopup) DestroyWindow(gPopup); return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
void registerClasses() {
    static bool done = false; if (done) return; done = true; HINSTANCE inst = GetModuleHandleA(nullptr);
    WNDCLASSA wc = {}; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpfnWndProc = FrameProc; wc.lpszClassName = "OutpostHelp"; wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1)); RegisterClassA(&wc);
    wc.hIcon = nullptr; wc.lpfnWndProc = ViewProc; wc.lpszClassName = "OutpostHelpView"; wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH); RegisterClassA(&wc);
    wc.lpfnWndProc = PopupProc; wc.lpszClassName = "OutpostHelpPopup"; wc.style = CS_DROPSHADOW; RegisterClassA(&wc);
}

} // namespace

void show(HWND owner, const std::string& path, unsigned command, unsigned long data) {
    if (!gFile || gPath != path) {
        auto f = std::make_unique<hlp::File>(); std::string err;
        if (!f->open(path, &err)) { MessageBoxA(owner, ("Help is not available: " + err).c_str(), "Outpost", MB_OK | MB_ICONEXCLAMATION); return; }
        for (auto& e : gFonts) DeleteObject(e.second); gFonts.clear();
        for (auto& e : gMeta) if (e.second) DeleteEnhMetaFile(e.second); gMeta.clear();
        gFile = std::move(f); gPath = path; gHistory.clear();
    }
    int topic = command == 1 /*HELP_CONTEXT*/ ? gFile->topicByContextId((uint32_t)data) : gFile->contentsTopic();
    if (topic < 0) topic = gFile->contentsTopic();
    registerClasses();
    if (!gWnd) {
        RECT wa; SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        int w = MulDiv(560, dpi(), 96), hgt = std::min<int>(MulDiv(640, dpi(), 96), wa.bottom - wa.top - 40);
        gWnd = CreateWindowExA(0, "OutpostHelp", gFile->title().c_str(), WS_OVERLAPPEDWINDOW, wa.right - w - 20, wa.top + 20, w, hgt, owner, nullptr, GetModuleHandleA(nullptr), nullptr);
        gTopic = -1;
    }
    go(topic, gTopic >= 0);
    ShowWindow(gWnd, SW_SHOWNORMAL); SetForegroundWindow(gWnd); SetFocus(gView);
}

} // namespace helpview
