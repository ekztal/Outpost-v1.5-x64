// winhost/news.cpp - see news.h
#include "news.h"
#include "theme.h"
#include "media.h"
#include "dlgscale.h"
#include <vector>
#include <algorithm>
#include <cstdio>
#include "opgfx/flc.h"

namespace news {
namespace {

// FUN_1010_0538: story string ids per advisor message id (headline = 0x757 + id). Id 0x1e falls through to 0x1f
// in the original's switch, so both use the 0x1f set.
const std::vector<int>& storyIds(int id) {
    static const std::vector<int> sets[32] = {
        {}, {0x777,0x796}, {0x778,0x797}, {0x779,0x798,0x799}, {0x77a,0x79a}, {0x77b,0x79b}, {0x77c,0x79c,0x79d},
        {0x77d,0x79e}, {0x77e,0x79f}, {0x77f,0x7a0,0x7a1}, {0x780,0x7a2}, {0x781,0x7a3}, {0x782,0x7a4,0x7a5},
        {0x783,0x7a6}, {0x784,0x7a7,0x7a8}, {0x785,0x7a9}, {0x786,0x7aa,0x7ab}, {0x787,0x7ac,0x7ad}, {0x788,0x7ae,0x7af},
        {0x789,0x7b0,0x7b1}, {0x78a,0x7b2,0x7b3}, {0x78b,0x7b4,0x7b5}, {0x78c,0x7b6}, {0x78d,0x7b7,0x7b8},
        {0x78e,0x7b9,0x7ba}, {0x78f,0x7bb,0x7bc,0x7bd}, {0x790,0x7be,0x7bf,0x7c0}, {0x791,0x7c1,0x7c2,0x7c3},
        {0x792,0x7c4,0x7c5}, {0x793,0x7c6,0x7c7}, {0x795,0x7ca,0x7cb,0x7cc}, {0x795,0x7ca,0x7cb,0x7cc} };
    static const std::vector<int> none;
    return (id > 0 && id < 32) ? sets[id] : none;
}

std::string str(int id) { char b[1024]; int n = LoadStringA(GetModuleHandleA(nullptr), id, b, sizeof b); return n > 0 ? std::string(b, n) : std::string(); }

// FUN_1010_09b4: %P/%p -> player name (Settings +0x6c), %C/%c -> colony name
std::string subst(std::string s, const std::string& player, const std::string& colony) {
    for (size_t i = 0; (i = s.find('%', i)) != std::string::npos;) {
        if (i + 1 >= s.size()) break;
        char c = s[i + 1];
        const std::string* r = (c == 'P' || c == 'p') ? &player : (c == 'C' || c == 'c') ? &colony : nullptr;
        if (!r) { ++i; continue; }
        s.replace(i, 2, *r); i += r->size();
    }
    return s;
}

struct Page { opgfx::Surface img; std::string head, body; bool done = false; HWND ok = nullptr; };
LRESULT CALLBACK PageProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Page* p = (Page*)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (p && p->img.w) {
            struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
            bi.h.biSize = sizeof bi.h; bi.h.biWidth = p->img.w; bi.h.biHeight = -p->img.h; bi.h.biPlanes = 1; bi.h.biBitCount = 8; bi.h.biClrUsed = 256;
            for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = p->img.pal[i].r; bi.c[i].rgbGreen = p->img.pal[i].g; bi.c[i].rgbBlue = p->img.pal[i].b; }
            std::vector<uint8_t> rows((size_t)((p->img.w + 3) & ~3) * p->img.h);
            for (int y = 0; y < p->img.h; ++y) memcpy(&rows[(size_t)y * ((p->img.w + 3) & ~3)], &p->img.px[(size_t)y * p->img.w], p->img.w);
            StretchDIBits(dc, 0, 0, p->img.w, p->img.h, 0, 0, p->img.w, p->img.h, rows.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS, SRCCOPY);
            // C_1040_237e_vslot24: headline in palette colour 0xf9, story in 0x25, word-wrapped below the masthead
            SetBkMode(dc, TRANSPARENT);
            HFONT f = (HFONT)SendMessageA(h, WM_GETFONT, 0, 0); HFONT of = f ? (HFONT)SelectObject(dc, f) : nullptr;
            RECT hr = { 10, p->img.h + 10, r.right - 10, r.bottom }, br = { 10, p->img.h + 30, r.right - 10, r.bottom - 40 };
            const opgfx::Rgb& hc = p->img.pal[0xf9]; SetTextColor(dc, RGB(hc.r, hc.g, hc.b));
            DrawTextA(dc, p->head.c_str(), -1, &hr, DT_WORDBREAK | DT_CENTER);
            const opgfx::Rgb& bc = p->img.pal[0x25]; SetTextColor(dc, RGB(bc.r, bc.g, bc.b));
            DrawTextA(dc, p->body.c_str(), -1, &br, DT_WORDBREAK);
            if (of) SelectObject(dc, of);
        }
        EndPaint(h, &ps); return 0; }
    case WM_COMMAND: if (p && LOWORD(w) == IDOK) p->done = true; return 0;
    case WM_DRAWITEM: if (theme::drawItem((const DRAWITEMSTRUCT*)l)) return TRUE; break;
    case WM_KEYDOWN: if (p && (w == VK_RETURN || w == VK_ESCAPE)) p->done = true; return 0;
    case WM_CLOSE: if (p) p->done = true; return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

} // namespace

std::string headline(int id, const std::string& player, const std::string& colonyName) { return subst(str(0x757 + id), player, colonyName); }
std::string story(int id, const std::string& player, const std::string& colonyName) {
    std::string s; for (int sid : storyIds(id)) s += str(sid);
    return subst(s, player, colonyName);
}

void showNewspaper(HWND owner, opgfx::ResLib& lib, int id, const std::string& player, const std::string& colonyName) {
    Page page; page.head = headline(id, player, colonyName); page.body = story(id, player, colonyName);
    if (page.head.empty() && page.body.empty()) return;
    opgfx::Surface img = lib.image(460);                              // 684a.bmp (FUN_1010_830a(.., 0x1cc))
    page.img = img;
    int W = img.w ? img.w : 480, H = 0x1d6;
    static bool reg = false; HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!reg) { WNDCLASSA wc = {}; wc.lpfnWndProc = PageProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = "OutpostNewspaper"; RegisterClassA(&wc); reg = true; }
    HWND parent = opParentFor(owner); DWORD style = parent ? opChildStyle(WS_POPUP | WS_BORDER) : (WS_POPUP | WS_BORDER);   // inside the frame
    RECT orc; if (parent) { GetClientRect(parent, &orc); POINT o = { 0, 0 }; ClientToScreen(parent, &o); OffsetRect(&orc, o.x, o.y); } else GetWindowRect(owner, &orc);
    RECT want = { 0, 0, W, H }; AdjustWindowRect(&want, style, FALSE);
    int ww = want.right - want.left, wh = want.bottom - want.top;
    HWND h = CreateWindowExA(WS_EX_DLGMODALFRAME, "OutpostNewspaper", "", style, 0, 0, ww, wh, parent ? parent : owner, nullptr, inst, nullptr);
    if (parent) opInFrame(h, owner);
    SetWindowPos(h, HWND_TOP, orc.left + ((orc.right - orc.left) - ww) / 2, orc.top + 5, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)&page);
    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT); SendMessageA(h, WM_SETFONT, (WPARAM)font, 0);
    std::string okText = str(0x592); if (okText.empty()) okText = "OK";
    page.ok = CreateWindowA("OPButton", okText.c_str(), WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, (W - 88) / 2, H - 0x28, 88, 25, h, (HMENU)IDOK, inst, nullptr);
    SendMessageA(page.ok, WM_SETFONT, (WPARAM)font, 0);
    SetFocus(page.ok);
    opRunModal(h, [](void* c) { return *(bool*)c; }, &page.done);      // the rest of the frame waits (the original disables the owner)
}

// ---- subsystem 0x37 news ----------------------------------------------------------------------------------------
NewsItem newsItem(int kind, int count, const std::string& colonyName, bool* once) {
    NewsItem n;
    // FUN_1008_ab80: kind -> frame command (a movie screen) shown when movies are on
    switch (kind) {
        case 8: n.command = 0x82; break; case 9: n.command = 0x7f; break; case 10: n.command = 0x80; break; case 0xb: n.command = 0x84; break;
        case 0xc: n.command = 0x89; break; case 0xd: n.command = 0x8a; break; case 0xe: n.command = 0x8c; break; case 0xf: n.command = 0x8e; break;
        case 0x10: n.command = 0x8f; break; case 0x11: n.command = 0x90; break; case 0x12: n.command = 0x91; break; case 0x13: n.command = 0x95; break;
        case 0x14: n.command = 0x96; break; case 0x16: n.command = 0x9b; break; case 0x17: n.command = 0x9f; break; case 0x18: n.command = 0xa2; break;
        case 0x19: n.command = 0xa4; break; case 0x1b: case 0x1c: n.command = 0xa7; break; case 0x1d: n.command = 0xaa; break; case 0x1e: n.command = 0xac; break;
        case 0x1f: n.command = 0xad; break; case 0x20: n.command = 0xae; break; case 0x21: n.command = 0xb1; break; case 0x22: n.command = 0xb3; break;
        case 0x23: n.command = 0xb4; break; case 0x24: n.command = 0xb5; break; case 0x25: n.command = 0xb6; break; case 0x26: n.command = 0xb7; break;
        case 0x27: n.command = 0xab; break; case 0x28: n.command = 0xb9; break; case 0x29: n.command = 0xba; break; case 0x2a: n.command = 0xbc; break;
        case 0x2b: n.command = 0xbe; break; case 0x2c: n.command = 0xdf; break; case 0x2d: n.command = 0xe0; break;
    }
    auto onceOnly = [&](int slot) { if (once[slot]) { n.command = 0; n.show = false; return false; } once[slot] = true; return true; };
    // FUN_1008_a1f0: text and picture by kind
    switch (kind) {
        case 1: n.text = str(0x59a); n.picture = 0xd1; break;
        case 2: { char b[512]; std::snprintf(b, sizeof b, str(0x3ff).c_str(), colonyName.c_str(), count); n.text = b; break; }
        case 5: n.text = str(0x59b); break;
        case 6: n.text = str(0x631); n.picture = 0xd4; break;
        case 7: n.text = str(0x400); break;
        case 9: onceOnly(0); break;
        case 0xb: onceOnly(2); break;
        case 0xe: onceOnly(3); break;
        case 0x14: if (onceOnly(1)) { n.text = str(0x72a) + str(0x72b); n.picture = 0x4c; } break;
        case 0x16: n.text = str(0x713); n.picture = 0x28; break;
        case 0x17: n.text = str(0x717); n.picture = 0x2c; break;
        case 0x18: n.text = str(0x719); n.picture = 0x2e; break;
        case 0x1b: n.text = str(0x71b); n.picture = 0x30; break;
        case 0x1c: n.text = str(0x71d); n.picture = 0x32; break;
        case 0x1f: n.text = str(0x720); n.picture = 0x34; break;
        case 0x21: onceOnly(4); break;
        case 0x24: n.text = str(0x715); n.picture = 0x2a; break;
        case 0x31: n.text = str(0x712); n.picture = 0x27; break;
        case 0x32: n.text = str(0x714); n.picture = 0x29; break;
        case 0x33: n.text = str(0x716); n.picture = 0x2b; break;
        case 0x34: n.text = str(0x718); n.picture = 0x2d; break;
        case 0x35: n.text = str(0x71a); n.picture = 0x2f; break;
        case 0x36: n.text = str(0x71c); n.picture = 0x31; break;
        case 0x37: n.text = str(0x71e) + str(0x71f); n.picture = 0x33; break;
        case 0x38: n.text = str(0x721); n.picture = 0x35; break;
        case 0x39: n.text = str(0x722); n.picture = 0x36; break;
        case 0x3a: n.text = str(0x723); n.picture = 0x37; break;
        case 0x3b: n.text = str(0x724); n.picture = 0x38; break;
        case 0x3c: n.text = str(0x725); n.picture = 0x39; break;
        default:
            if (kind >= 0x3d && kind <= 0x45) { static const int pic[9] = { 0xce, 0xcf, 0xd0, 0xd1, 0xd2, 0xd3, 0xd5, 0xd6, 0xd7 }; n.text = str(0x742 + (kind - 0x3d)); n.picture = pic[kind - 0x3d]; }
            break;
    }
    return n;
}

namespace {
struct Upd { opgfx::Surface still; opgfx::FlcPlayer flc; bool anim = false; std::string text; bool done = false; int picW = 0, picH = 0; RECT textRect = {}; };
void drawSurface(HDC dc, int x, int y, const opgfx::Surface& s) {
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
    bi.h.biSize = sizeof bi.h; bi.h.biWidth = s.w; bi.h.biHeight = -s.h; bi.h.biPlanes = 1; bi.h.biBitCount = 8; bi.h.biClrUsed = 256;
    for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = s.pal[i].r; bi.c[i].rgbGreen = s.pal[i].g; bi.c[i].rgbBlue = s.pal[i].b; }
    int stride = (s.w + 3) & ~3; std::vector<uint8_t> rows((size_t)stride * s.h);
    for (int r = 0; r < s.h; ++r) memcpy(&rows[(size_t)r * stride], &s.px[(size_t)r * s.w], s.w);
    StretchDIBits(dc, x, y, s.w, s.h, 0, 0, s.w, s.h, rows.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS, SRCCOPY);
}
LRESULT CALLBACK UpdProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Upd* u = (Upd*)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_TIMER: if (u && u->anim) { if (u->flc.atEnd()) u->flc.rewind(); u->flc.next(); RECT r = { 10, 10, 10 + u->picW, 10 + u->picH }; InvalidateRect(h, &r, FALSE); } return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        FillRect(dc, &r, theme::brush(COLOR_BTNFACE));
        if (u) {
            if (u->anim && u->flc.frameIndex() > 0) drawSurface(dc, 10, 10, u->flc.frame());
            else if (u->still.w) drawSurface(dc, 10, 10, u->still);
            HFONT f = theme::systemFont(); HFONT of = (HFONT)SelectObject(dc, f);   // the font the text was measured with (the original: the System font)
            SetBkMode(dc, TRANSPARENT); SetTextColor(dc, theme::colour(COLOR_WINDOWTEXT));
            RECT tr = u->textRect;                                                                 // C_1040_8ddc_vslot24: DrawText(DT_WORDBREAK) into the measured rect
            DrawTextA(dc, u->text.c_str(), -1, &tr, DT_WORDBREAK);
            if (of) SelectObject(dc, of);
        }
        EndPaint(h, &ps); return 0; }
    case WM_COMMAND: if (u && LOWORD(w) == IDOK) u->done = true; return 0;
    case WM_DRAWITEM: if (theme::drawItem((const DRAWITEMSTRUCT*)l)) return TRUE; break;
    case WM_CLOSE: if (u) u->done = true; return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
}

void showUpdate(HWND owner, opgfx::ResLib& lib, const std::string& text, int pictureAsset) {
    if (text.empty() && !pictureAsset) return;
    Upd u; u.text = text;
    // The news item's second value (FUN_1008_a1f0: 0xd1 for a discovery, 0xd4, 0x28.. for the disasters) is not a picture: C_1040_8ddc_vslot27
    // hands it to Media_OpenAndPlay (FUN_1008_5c7c) when sound is on, which opens the asset's file as "waveaudio" (.WAV) or "sequencer"
    // (anything else) through MCI - an FLC / BMP fails there and nothing is shown or heard (Kyle's capture: text and OK only). So: no picture;
    // a sound asset plays, anything else is ignored.
    (void)lib; if (pictureAsset > 0) media::playAsset(pictureAsset);
    // C_1040_8ddc (template 4035, "Update"): the window is sized from the text (FUN_1040_8d14 / 8c66): text rect at (20, 10) - or right of the
    // icon slot (SM_CXICON + 0x28) when there is a picture - measured with DT_CALCRECT | DT_WORDBREAK; width = text right + 0x14; the OK button
    // (OPButton, 88 x 23, string 0x592) sits at y = text bottom + SM_CYCAPTION + 10, x = (width - 0x58) / 2, and the window ends 0x30 below the
    // text + caption. The wrap width is the rebuild's choice (360 px): the original measures into an unset rect.
    static bool reg = false; HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!reg) { WNDCLASSA wc = {}; wc.lpfnWndProc = UpdProc; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = "OutpostUpdate"; RegisterClassA(&wc); reg = true; }
    HFONT font = theme::systemFont();
    int left = u.picW ? 10 + u.picW + 30 : 20, right = left, bottom = 10;
    { HDC dc = GetDC(owner); HGDIOBJ of = SelectObject(dc, font);
      RECT tr = { left, 10, left, 10 }; DrawTextA(dc, u.text.c_str(), -1, &tr, DT_CALCRECT);                       // natural size (its own line breaks)
      if (tr.right - left > 360) { tr = { left, 10, left + 360, 10 }; DrawTextA(dc, u.text.c_str(), -1, &tr, DT_CALCRECT | DT_WORDBREAK); }
      right = tr.right; bottom = tr.bottom; u.textRect = tr; SelectObject(dc, of); ReleaseDC(owner, dc); }
    if (u.picH) bottom = std::max<int>(bottom, 10 + u.picH);
    int W = right + 20, btnY = bottom + GetSystemMetrics(SM_CYCAPTION) + 10, H = btnY + 23 + 4;
    HWND parent = opParentFor(owner); DWORD style = parent ? opChildStyle(WS_POPUP | WS_CAPTION) : (WS_POPUP | WS_CAPTION);   // inside the frame
    RECT want = { 0, 0, W, H }; AdjustWindowRect(&want, style, FALSE);
    int ww = want.right - want.left, wh = want.bottom - want.top;
    RECT orc; if (parent) { GetClientRect(parent, &orc); POINT o = { 0, 0 }; ClientToScreen(parent, &o); OffsetRect(&orc, o.x, o.y); } else GetWindowRect(owner, &orc);
    std::string title = str(0x59c); if (title.empty()) title = "Update";
    HWND h = CreateWindowExA(WS_EX_DLGMODALFRAME, "OutpostUpdate", title.c_str(), style, 0, 0, ww, wh, parent ? parent : owner, nullptr, inst, nullptr);
    if (parent) opInFrame(h, owner);
    theme::window(h);                                                  // the original's caption (a top-level one got it from the activation hook)
    SetWindowPos(h, HWND_TOP, orc.left + ((orc.right - orc.left) - ww) / 2, orc.top + ((orc.bottom - orc.top) - wh) / 2, 0, 0, SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)&u);
    SendMessageA(h, WM_SETFONT, (WPARAM)font, 0);
    std::string okText = str(0x592); if (okText.empty()) okText = "OK";
    HWND ok = CreateWindowA("OPButton", okText.c_str(), WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, (W - 88) / 2, btnY, 88, 23, h, (HMENU)IDOK, inst, nullptr);
    SendMessageA(ok, WM_SETFONT, (WPARAM)font, 0);
    if (u.anim) SetTimer(h, 1, (UINT)u.flc.msPerFrame(), nullptr);
    SetFocus(ok);
    opRunModal(h, [](void* c) { return *(bool*)c; }, &u.done);
}

} // namespace news
