// winhost/gamemsg.cpp - see gamemsg.h. The game's message boxes are a dialog of our own with MessageBox's layout, so they are themed, placed
// and framed exactly like every other game dialog (CLAUDE.md option b: "a game-style message window instead of MessageBox"; a real
// MessageBox on Windows 11 kept a light fixed-frame band and no border colour however it was re-styled from the CBT hook).
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include "theme.h"
#include "dlgscale.h"
static HWND gFrame = nullptr;
void gameMessageBoxFrame(HWND frame) { gFrame = frame; }

namespace {
struct Box { const char* text; const char* caption; UINT flags; std::vector<int> ids; int cancelId = 0; };
const char* label(int id) {
    switch (id) { case IDOK: return "OK"; case IDCANCEL: return "Cancel"; case IDYES: return "&Yes"; case IDNO: return "&No";
                  case IDRETRY: return "&Retry"; case IDABORT: return "&Abort"; case IDIGNORE: return "&Ignore"; }
    return "";
}
INT_PTR CALLBACK BoxProc(HWND d, UINT m, WPARAM w, LPARAM l) {
    Box* b = (Box*)GetWindowLongPtrA(d, DWLP_USER);
    switch (m) {
    case WM_INITDIALOG: {
        b = (Box*)l; SetWindowLongPtrA(d, DWLP_USER, l);
        SetWindowTextA(d, b->caption); SetDlgItemTextA(d, 21, b->text);
        HFONT font = theme::systemFont(); SendDlgItemMessageA(d, 21, WM_SETFONT, (WPARAM)font, FALSE);   // Windows 3.1 message boxes: the System font
        UINT ic = b->flags & MB_ICONMASK;
        LPCSTR idi = ic == MB_ICONHAND ? IDI_HAND : ic == MB_ICONQUESTION ? IDI_QUESTION : ic == MB_ICONEXCLAMATION ? IDI_EXCLAMATION : ic == MB_ICONASTERISK ? IDI_ASTERISK : nullptr;
        int iconW = GetSystemMetrics(SM_CXICON), iconH = GetSystemMetrics(SM_CYICON);
        HWND icon = GetDlgItem(d, 20), text = GetDlgItem(d, 21);
        if (idi) SendMessageA(icon, STM_SETICON, (WPARAM)LoadIconA(nullptr, idi), 0); else ShowWindow(icon, SW_HIDE);
        const int M = 12;                                                                      // MessageBox's margins / button metrics
        RECT tr = { 0, 0, 0, 0 };
        { HDC dc = GetDC(d); HGDIOBJ of = SelectObject(dc, font);
          DrawTextA(dc, b->text, -1, &tr, DT_CALCRECT | DT_NOPREFIX);
          if (tr.right > 360) { tr = { 0, 0, 360, 0 }; DrawTextA(dc, b->text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX); }
          SelectObject(dc, of); ReleaseDC(d, dc); }
        int tx = M + (idi ? iconW + M : 0), ty = M, tw = tr.right, th = tr.bottom;
        if (idi && th < iconH) ty = M + (iconH - th) / 2;
        if (idi) SetWindowPos(icon, nullptr, M, M, iconW, iconH, SWP_NOZORDER);
        SetWindowPos(text, nullptr, tx, ty, tw, th, SWP_NOZORDER);
        int bottom = std::max(ty + th, idi ? M + iconH : 0);
        const int bw = 75, bh = 23, gap = 6; int n = (int)b->ids.size();
        int totalW = n * bw + (n - 1) * gap, cw = std::max(tx + tw + M, totalW + 2 * M), by = bottom + 14, ch = by + bh + M;
        int def = (int)((b->flags & MB_DEFMASK) >> 8); if (def >= n) def = 0;
        for (int i = 0; i < n; ++i) {
            HWND bt = CreateWindowA("BUTTON", label(b->ids[i]), WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                                    (cw - totalW) / 2 + i * (bw + gap), by, bw, bh, d, (HMENU)(INT_PTR)b->ids[i], GetModuleHandleA(nullptr), nullptr);
            SendMessageA(bt, WM_SETFONT, (WPARAM)font, FALSE);
        }
        RECT wr = { 0, 0, cw, ch }; AdjustWindowRectEx(&wr, (DWORD)GetWindowLongA(d, GWL_STYLE), FALSE, (DWORD)GetWindowLongA(d, GWL_EXSTYLE));
        int W = wr.right - wr.left, H = wr.bottom - wr.top;
        HWND f = gFrame && !IsIconic(gFrame) ? gFrame : GetWindow(d, GW_OWNER);                 // centred on the game window (C_1040_8ddc vslot29)
        RECT cr = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) }; POINT o = { 0, 0 };
        if (f) { GetClientRect(f, &cr); ClientToScreen(f, &o); }
        SetWindowPos(d, nullptr, o.x + (cr.right - W) / 2, o.y + (cr.bottom - H) / 2, W, H, SWP_NOZORDER);
        SendMessageA(d, DM_SETDEFID, (WPARAM)b->ids[def], 0); SetFocus(GetDlgItem(d, b->ids[def]));
        MessageBeep(ic);
        return FALSE; }
    case WM_COMMAND: {
        if (!b) return FALSE; int id = LOWORD(w);
        if (id == IDCANCEL && std::find(b->ids.begin(), b->ids.end(), IDCANCEL) == b->ids.end()) { if (b->cancelId) EndDialog(d, b->cancelId); return TRUE; }
        if (std::find(b->ids.begin(), b->ids.end(), id) != b->ids.end()) { EndDialog(d, id); return TRUE; }
        return FALSE; }
    case WM_CLOSE: if (b && b->cancelId) EndDialog(d, b->cancelId); return TRUE;
    }
    return FALSE;
}
}

int gameMessageBox(HWND owner, const char* text, const char* caption, UINT flags) {
    Box b{ text ? text : "", caption ? caption : "", flags };
    switch (flags & MB_TYPEMASK) {
    case MB_OKCANCEL: b.ids = { IDOK, IDCANCEL }; b.cancelId = IDCANCEL; break;
    case MB_YESNO: b.ids = { IDYES, IDNO }; break;                                                 // no close box, as MessageBox
    case MB_YESNOCANCEL: b.ids = { IDYES, IDNO, IDCANCEL }; b.cancelId = IDCANCEL; break;
    case MB_RETRYCANCEL: b.ids = { IDRETRY, IDCANCEL }; b.cancelId = IDCANCEL; break;
    case MB_ABORTRETRYIGNORE: b.ids = { IDABORT, IDRETRY, IDIGNORE }; break;
    default: b.ids = { IDOK }; b.cancelId = IDOK; break;
    }
    // DLGTEMPLATE: an icon static (20) and a text static (21), MS Sans Serif 8; everything is laid out in pixels in WM_INITDIALOG
    std::vector<WORD> t; auto dw = [&](DWORD v) { t.push_back(LOWORD(v)); t.push_back(HIWORD(v)); };
    auto str = [&](const wchar_t* s) { while (*s) t.push_back(*s++); t.push_back(0); };
    auto align = [&]() { if (t.size() % 2) t.push_back(0); };
    dw(DS_MODALFRAME | DS_SETFONT | WS_POPUP | WS_CAPTION); dw(0); t.push_back(2); t.push_back(0); t.push_back(0); t.push_back(100); t.push_back(60);
    t.push_back(0); t.push_back(0); str(L""); t.push_back(8); str(L"MS Sans Serif");
    auto item = [&](DWORD style, WORD id, WORD cls, const wchar_t* txt) {
        align(); dw(style | WS_CHILD | WS_VISIBLE); dw(0); t.push_back(0); t.push_back(0); t.push_back(10); t.push_back(10); t.push_back(id);
        t.push_back(0xffff); t.push_back(cls); str(txt); t.push_back(0); };
    item(SS_ICON, 20, 0x0082, L"");
    item(SS_LEFT | SS_NOPREFIX, 21, 0x0082, L"");
    if (!owner) owner = gFrame;
    INT_PTR r = DialogBoxIndirectParamA(GetModuleHandleA(nullptr), (LPCDLGTEMPLATEA)t.data(), owner, BoxProc, (LPARAM)&b);   // in the frame, modal through opRunModal
    return r > 0 ? (int)r : (b.cancelId ? b.cancelId : IDOK);
}
