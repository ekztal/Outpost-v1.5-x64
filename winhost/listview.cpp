// winhost/listview.cpp - the list / tree display framework (catalog/listview_map.md). A ListModel shows a tree in two
// columns: the opened path (breadcrumb) at x = 110 and up to 10 children of its last node at x = 300; clicking a page item
// moves it into the path and lists its children, clicking a path item goes back to it. Used by the research topic
// pickers (types 9 / 0x14) and the Factory / Laboratory Masters (0xd / 0xe).
#include "listview.h"
#include "dlgscale.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include "opsim/research.h"

namespace lv {
namespace {

Host H;
std::map<int, opgfx::Surface> gImg;
const opgfx::Surface& img(int id) { auto it = gImg.find(id); if (it == gImg.end()) it = gImg.emplace(id, H.image ? H.image(id) : opgfx::Surface()).first; return it->second; }
void blit(HDC dc, const opgfx::Surface& s, int x, int y) {
    if (!s.w) return;
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
    bi.h.biSize = sizeof bi.h; bi.h.biWidth = s.w; bi.h.biHeight = -s.h; bi.h.biPlanes = 1; bi.h.biBitCount = 8; bi.h.biClrUsed = 256;
    for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = s.pal[i].r; bi.c[i].rgbGreen = s.pal[i].g; bi.c[i].rgbBlue = s.pal[i].b; }
    int stride = (s.w + 3) & ~3; std::vector<uint8_t> rows((size_t)stride * s.h);
    for (int r = 0; r < s.h; ++r) memcpy(&rows[(size_t)r * stride], &s.px[(size_t)r * s.w], s.w);
    StretchDIBits(dc, x, y, s.w, s.h, 0, 0, s.w, s.h, rows.data(), (BITMAPINFO*)&bi, DIB_RGB_COLORS, SRCCOPY);
}
COLORREF pal(int i) { return H.pal ? H.pal(i) : RGB(0, 255, 0); }

// ---- tree model
struct Node { int id = 0; std::string text; std::vector<Node*> kids; Node* parent = nullptr; int32_t cell = 0; };
struct Model;
struct Item { HWND hwnd = nullptr; Node* node = nullptr; int x = 0, y = 0, w = 0, h = 0; };   // a NodeButton (C_1040_c9f2)
struct Model {
    std::vector<std::unique_ptr<Node>> store; Node* root = nullptr;
    int kind = 1;                                             // NodeButton kind: 1 research colours, 0 masters
    std::function<bool(Node*)> childrenVisible;               // model slot 9
    std::vector<Item> path, page; int offset = 0; bool hasPrev = false, hasNext = false; int highlight = 0;
    HWND dlg = nullptr; bool master = false, labs = false;
    std::function<void(Model&)> onPage;                       // listener event 8
    Node* add(int id, const std::string& t, Node* parent) { store.push_back(std::make_unique<Node>()); Node* n = store.back().get(); n->id = id; n->text = t; n->parent = parent; if (parent) parent->kids.push_back(n); return n; }
};

// ---- NodeButton window: black box with the treebutn.bmp image (0xff), a separator at x = 29 and the wrapped text
const char* kNodeClass = "OutpostNodeButton";
Model* modelOf(HWND dlg);
COLORREF nodeColour(const Model& m, int id) {                // NodeButton_DrawText 1040:c94a
    if (m.kind == 0 || !H.techState) return pal(0x25);
    int s = H.techState(id);
    if (s == -1) return pal(0xf9);
    if (s == 0) return (id == 9 || id == 0x5b) ? pal(0xfe) : pal(0x25);
    return pal(0xfb);
}
LRESULT CALLBACK NodeProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {                                          // NodeButton_DrawEntire 1040:c74c
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        Model* m = modelOf(GetParent(h)); Node* n = (Node*)GetWindowLongPtrA(h, GWLP_USERDATA);
        HPEN pen = CreatePen(PS_SOLID, 1, pal(2)); HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(BLACK_BRUSH));
        Rectangle(dc, 0, 0, r.right, r.bottom);
        MoveToEx(dc, 29, 0, nullptr); LineTo(dc, 29, r.bottom);
        SelectObject(dc, op); SelectObject(dc, ob); DeleteObject(pen);
        const opgfx::Surface& s = img(0xff); blit(dc, s, 5, r.bottom / 2 - s.h / 2);
        if (n && m) {
            HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
            SetBkMode(dc, OPAQUE); SetBkColor(dc, RGB(0, 0, 0)); SetTextColor(dc, nodeColour(*m, n->id));
            RECT tr = { 34, 5, r.right - 5, r.bottom }; DrawTextA(dc, n->text.c_str(), -1, &tr, DT_WORDBREAK);
            SelectObject(dc, of);
        }
        EndPaint(h, &ps); return 0; }
    case WM_LBUTTONDOWN:                                      // NodeButton_OnLButtonDown: g_clickedNode, WM_COMMAND 0xfa
        SendMessageA(GetParent(h), WM_COMMAND, 0xfa, (LPARAM)h); return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}
// NodeButton_Layout (1040:c630): w = 165, h = max(24, 5 + text height) + 5 (system font, text box 121 px wide)
Item makeItem(Model& m, Node* n) {
    Item it; it.node = n;
    if (n->id == 0x71 && m.kind == 1) return it;              // "Pause" never gets a window (zero size)
    HDC dc = GetDC(nullptr); HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    RECT tr = { 34, 5, 155, 5 }; DrawTextA(dc, n->text.c_str(), -1, &tr, DT_CALCRECT | DT_WORDBREAK);
    SelectObject(dc, of); ReleaseDC(nullptr, dc);
    it.w = std::max<int>(165, tr.right + 5); it.h = std::max<int>(24, tr.bottom) + 5;
    it.x = 200; it.y = 0;
    it.hwnd = CreateWindowExA(0, kNodeClass, "", WS_CHILD | WS_VISIBLE, it.x, it.y, it.w, it.h, m.dlg, (HMENU)(INT_PTR)(200 + n->id), GetModuleHandleA(nullptr), nullptr);
    SetWindowLongPtrA(it.hwnd, GWLP_USERDATA, (LONG_PTR)n);
    return it;
}
void moveItem(Item& it, int x, int y) { it.x = x; it.y = y; if (it.hwnd) { MoveWindow(it.hwnd, x, y, it.w, it.h, TRUE); UpdateWindow(it.hwnd); } }
void destroyItem(Item& it) { if (it.hwnd) DestroyWindow(it.hwnd); it.hwnd = nullptr; }
void invalidateTree(Model& m) { RECT r; GetClientRect(m.dlg, &r); r.left = 100; InvalidateRect(m.dlg, &r, TRUE); }

// ListModel_BuildPage (1010:32f4)
void buildPage(Model& m, Node* node) {
    for (auto& it : m.page) destroyItem(it); m.page.clear();
    if (!node || (m.childrenVisible && !m.childrenVisible(node))) return;
    int cnt = (int)node->kids.size(); m.hasPrev = m.hasNext = false;
    cnt -= m.offset; if (cnt > 10) { m.hasNext = true; cnt = 10; }
    if (m.offset > 1) m.hasPrev = true;                       // sic (> 1)
    for (int i = 0; i < cnt; ++i) m.page.push_back(makeItem(m, node->kids[m.offset + i]));
    for (size_t i = 0; i < m.page.size(); ++i) moveItem(m.page[i], 300, i == 0 ? 10 : m.page[i - 1].y + m.page[i - 1].h + 8);
}
Node* pathNode(Model& m) { return m.path.empty() ? m.root : m.path.back().node; }
void showPage(Model& m) { m.offset = 0; buildPage(m, m.root); if (m.onPage) m.onPage(m); invalidateTree(m); }   // ListModel_ShowPage
void resetTree(Model& m) {                                    // cmd 0x10a: DestroyWindows + SetHighlight(0) + ShowPage
    for (auto& it : m.path) destroyItem(it); m.path.clear();
    for (auto& it : m.page) destroyItem(it); m.page.clear();
    m.offset = 0; m.highlight = 0; showPage(m);
}
// ListModel_SelectWindow (1010:305a)
void selectItem(Model& m, HWND win) {
    auto pit = std::find_if(m.path.begin(), m.path.end(), [&](const Item& i) { return i.hwnd == win; });
    auto git = std::find_if(m.page.begin(), m.page.end(), [&](const Item& i) { return i.hwnd == win; });
    Node* n = nullptr;
    if (pit != m.path.end()) {
        n = pit->node; size_t k = (size_t)(pit - m.path.begin());
        for (size_t j = k + 1; j < m.path.size(); ++j) destroyItem(m.path[j]);
        m.path.resize(k + 1);
    } else if (git != m.page.end()) {
        n = git->node; Item it = *git; git->hwnd = nullptr;
        int y = m.path.empty() ? 10 : m.path.back().y + m.path.back().h + 8;
        moveItem(it, 110, y); m.path.push_back(it);
    } else return;
    m.highlight = n->id; m.offset = 0;
    buildPage(m, n);
    if (m.onPage) m.onPage(m);
    invalidateTree(m);
    if (m.master && m.path.size() == 3 && n->cell && H.openBuildingReport) H.openBuildingReport(n->cell);   // MasterList_SelectWindow
}
void pageTurn(Model& m, int dir) {                            // ListModel_Page (1010:3202)
    if (dir == 0) m.offset = std::max(0, m.offset - 10); else m.offset += (int)m.page.size();
    buildPage(m, pathNode(m)); if (m.onPage) m.onPage(m); invalidateTree(m);
}
// ListView_Paint (1040:c226): dark-green frame, olive 2-px connectors
void paintTree(Model& m, HDC dc) {
    RECT rc; GetClientRect(m.dlg, &rc);
    FillRect(dc, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
    RECT fr = { 100, rc.top + 2, rc.right - 2, rc.bottom - 2 };
    HBRUSH g = CreateSolidBrush(RGB(0, 128, 0)); FrameRect(dc, &fr, g); DeleteObject(g);
    HPEN pen = CreatePen(PS_SOLID, 2, RGB(128, 128, 0)); HGDIOBJ op = SelectObject(dc, pen);
    if (m.path.size() >= 2) { Item& a = m.path.front(); Item& b = m.path.back(); MoveToEx(dc, a.x + a.w / 2, a.y + a.h, nullptr); LineTo(dc, b.x + b.w / 2, b.y); }
    if (!m.page.empty() && !m.path.empty()) {
        int top = 1 << 30, bot = -(1 << 30);
        for (auto& it : m.page) { int cy = it.y + it.h / 2; MoveToEx(dc, it.x, cy, nullptr); LineTo(dc, it.x - 15, cy); top = std::min(top, cy); bot = std::max(bot, cy); }
        if (m.hasPrev) top -= 13; if (m.hasNext) bot += 13;
        Item& P = m.path.back(); int py = P.y + P.h / 2;
        MoveToEx(dc, P.x + P.w, py, nullptr); LineTo(dc, 285, py);
        top = std::min(top, py); bot = std::max(bot, py); MoveToEx(dc, 285, top, nullptr); LineTo(dc, 285, bot);
    }
    SelectObject(dc, op); DeleteObject(pen);
}

// ---- image buttons (ImageButton_ctor 1008:3bd6): exactly the image, pressed image while held, WM_COMMAND on release
const char* kImgClass = "OutpostImageButton";
struct ImgBtn { int normal, pressed, disabled; bool down = false; bool fireOnDown = false; };
LRESULT CALLBACK ImgProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    ImgBtn* b = (ImgBtn*)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (msg) {
    case WM_NCDESTROY: delete b; SetWindowLongPtrA(h, GWLP_USERDATA, 0); break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        int id = !IsWindowEnabled(h) && b->disabled ? b->disabled : b->down && b->pressed ? b->pressed : b->normal;
        blit(dc, img(id), 0, 0); EndPaint(h, &ps); return 0; }
    case WM_ENABLE: InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN:
        if (b->fireOnDown) { SendMessageA(GetParent(h), WM_COMMAND, GetDlgCtrlID(h), (LPARAM)h); return 0; }   // OPButton_SubclassProc without "IsDlg": slot 7 on the down, no pressed state
        b->down = true; SetCapture(h); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: if (b->down) { b->down = false; ReleaseCapture(); InvalidateRect(h, nullptr, FALSE);
            POINT p = { (short)LOWORD(l), (short)HIWORD(l) }; RECT r; GetClientRect(h, &r);
            if (PtInRect(&r, p)) SendMessageA(GetParent(h), WM_COMMAND, GetDlgCtrlID(h), (LPARAM)h); }
        return 0;
    case WM_RBUTTONDOWN: SendMessageA(GetParent(h), WM_COMMAND, GetDlgCtrlID(h), (LPARAM)h); return 0;   // OPButton slot 8 [?]
    }
    return DefWindowProcA(h, msg, w, l);
}
HWND newImageButton(HWND parent, int id, int x, int y, int normal, int pressed, int disabled, bool fireOnDown = false) {
    const opgfx::Surface& s = img(normal);
    HWND h = CreateWindowExA(0, kImgClass, "", WS_CHILD | WS_VISIBLE, x, y, s.w ? s.w : 81, s.h ? s.h : 21, parent, (HMENU)(INT_PTR)id, GetModuleHandleA(nullptr), nullptr);
    SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)new ImgBtn{ normal, pressed, disabled, false, fireOnDown });
    return h;
}

// ---- the windows (template 4011 / 4057 / 4058: popup 475 x 400 at the view origin + (83, 40), black, no caption)
const char* kWndClass = "OutpostTreeWindow";
struct Window { Model m; bool picker = false, hot = false; int32_t cell = 0; HWND legend = nullptr; HWND prev = nullptr, next = nullptr; };
std::map<HWND, std::unique_ptr<Window>> gWnds;
Model* modelOf(HWND dlg) { auto it = gWnds.find(dlg); return it == gWnds.end() ? nullptr : &it->second->m; }
Window* winOf(HWND dlg) { auto it = gWnds.find(dlg); return it == gWnds.end() ? nullptr : it->second.get(); }
int gSortKey = 0;                                             // DAT_1050_0ecc

// Color Legend (dialog kind 0x1b, template 4051)
INT_PTR CALLBACK LegendProc(HWND d, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_INITDIALOG: return TRUE;
    case WM_CTLCOLORDLG: return (INT_PTR)GetStockObject(BLACK_BRUSH);
    case WM_CTLCOLORSTATIC: {
        int id = GetDlgCtrlID((HWND)l); int c = id == 4052 ? 0xf9 : id == 4054 ? 0xfb : id == 4055 ? 0xfe : 0x25;
        SetBkColor((HDC)w, RGB(0, 0, 0)); SetTextColor((HDC)w, pal(c)); return (INT_PTR)GetStockObject(BLACK_BRUSH); }
    case WM_CLOSE: DestroyWindow(d); return TRUE;
    }
    return FALSE;
}

void pickerEnableQueue(Window& W) {                           // 0xbbc: Tech_DiscoveryFlag(30) && state(lab topic) > 0 && !queued
    int t = H.labTopic ? H.labTopic(W.cell) : 0;
    bool on = H.discoveryFlag && H.discoveryFlag(30) && H.techState && H.techState(t) > 0 && H.isQueued && !H.isQueued(t);
    EnableWindow(GetDlgItem(W.m.dlg, 0xbbc), on);
}
void pickerCommand(Window& W, int id, LPARAM l) {
    Model& m = W.m; HWND d = m.dlg;
    switch (id) {
    case 0xfa: selectItem(m, (HWND)l); break;
    case 0x10a: resetTree(m); break;
    case 0x10b: {
        int t = m.highlight;
        if (t != opsim::kTopicNone && H.techState && H.techState(t) == 0) break;   // researched / category / nothing clicked
        if (H.setTopic) H.setTopic(W.cell, t);
        DestroyWindow(d); break; }
    case 0x10d: if (H.setTopic) H.setTopic(W.cell, opsim::kTopicPause); DestroyWindow(d); break;
    case 0x10e: if (H.discoveries) H.discoveries(W.cell); break;
    case 0x10c: DestroyWindow(d); break;
    case 0xbbb:
        if (W.legend && IsWindow(W.legend)) { DestroyWindow(W.legend); W.legend = nullptr; }
        else {
            W.legend = CreateDialogParamA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(4051), d, LegendProc, 0);
            RECT wr; GetWindowRect(d, &wr); SetWindowPos(W.legend, HWND_TOP, wr.left, wr.top, 0, 0, SWP_NOSIZE);
            if (W.hot) {                                      // Legend_HideHotLabLine: cut off the 4th line
                RECT lr, sr; GetWindowRect(W.legend, &lr); GetWindowRect(GetDlgItem(W.legend, 4055), &sr);
                SetWindowPos(W.legend, nullptr, 0, 0, lr.right - lr.left, (sr.top - lr.top) - 2, SWP_NOMOVE | SWP_NOZORDER);
            }
            ShowWindow(W.legend, SW_SHOWNORMAL);
        }
        break;
    case 0xbbc: { int t = H.labTopic ? H.labTopic(W.cell) : 0; if (H.isQueued && !H.isQueued(t) && H.queueAdd) H.queueAdd(t); EnableWindow(GetDlgItem(d, 0xbbc), FALSE); break; }
    }
}
void masterRebuild(Window& W);
void masterCommand(Window& W, int id, LPARAM l) {
    Model& m = W.m;
    switch (id) {
    case 0xfa: selectItem(m, (HWND)l); break;
    case 0xfd: case 0xfe: case 0xff:
        if (gSortKey != id - 0xfd) { gSortKey = id - 0xfd; masterRebuild(W); showPage(m); PostMessageA(m.dlg, WM_COMMAND, 0x10a, 0); }
        break;
    case 0x107: pageTurn(m, 0); break;
    case 0x108: pageTurn(m, 1); break;
    case 0x10a: resetTree(m); break;
    case 0x10c: DestroyWindow(m.dlg); break;
    }
}
LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    Window* W = winOf(h);
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (W) paintTree(W->m, dc); EndPaint(h, &ps); return 0; }
    case WM_CTLCOLORSTATIC: case WM_CTLCOLORBTN:
        SetBkColor((HDC)w, RGB(0, 0, 0)); SetTextColor((HDC)w, pal(0x25)); return (LRESULT)GetStockObject(BLACK_BRUSH);
    case WM_COMMAND: if (W) { if (W->picker) pickerCommand(*W, LOWORD(w), l); else masterCommand(*W, LOWORD(w), l); } return 0;
    case WM_DESTROY:
        if (W && W->legend && IsWindow(W->legend)) DestroyWindow(W->legend);
        return 0;
    case WM_NCDESTROY: gWnds.erase(h); return 0;
    }
    return DefWindowProcA(h, msg, w, l);
}
void registerClasses() {
    static bool done = false; if (done) return; done = true; HINSTANCE inst = GetModuleHandleA(nullptr);
    WNDCLASSA wc = {}; wc.hInstance = inst; wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpfnWndProc = NodeProc; wc.lpszClassName = kNodeClass; RegisterClassA(&wc);
    wc.lpfnWndProc = ImgProc; wc.lpszClassName = kImgClass; RegisterClassA(&wc);
    wc.lpfnWndProc = WndProc; wc.lpszClassName = kWndClass; wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH); RegisterClassA(&wc);
}
Window& newWindow() {
    registerClasses();
    POINT o = H.origin ? H.origin() : POINT{ 0, 0 };
    RECT r = { 0, 0, 475, 400 };                              // ListModel +0x0a..+0x10: (ox + 83, oy + 40), 475 x 400
    HWND parent = opParentFor(H.frame);                               // inside the frame
    HWND h = CreateWindowExA(0, kWndClass, "", parent ? opChildStyle(WS_POPUP | WS_CLIPSIBLINGS | WS_BORDER) : (WS_POPUP | WS_CLIPSIBLINGS | WS_BORDER), 0, 0, r.right, r.bottom, parent ? parent : H.frame, nullptr, GetModuleHandleA(nullptr), nullptr);
    if (parent) opInFrame(h, H.frame);
    SetWindowPos(h, nullptr, o.x + 83, o.y + 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    auto W = std::make_unique<Window>(); W->m.dlg = h; Window& ref = *W; gWnds[h] = std::move(W);
    return ref;
}

// ---- topic trees: sub 0x31 (UG labs, ids 0..111 + None/Pause under "Top" 0) and sub 0x41 (Hot Labs, 114..130 + None/Pause)
void buildTopicTree(Model& m, bool hot) {
    int rootId = hot ? 114 : 0;
    std::map<int, Node*> byId;
    m.root = byId[rootId] = m.add(rootId, H.topicName ? H.topicName(rootId) : "", nullptr);
    for (int i = 0; i < opsim::kTechCount; ++i) {           // pre-order ids: a parent precedes its children
        if (i == rootId || i == opsim::kTopicNone || i == opsim::kTopicPause) continue;
        if (hot ? !opsim::isHotLabTopic(i) : !opsim::isUGLabTopic(i)) continue;
        auto p = byId.find(opsim::kResearchParent[i]); if (p == byId.end()) continue;
        byId[i] = m.add(i, H.topicName ? H.topicName(i) : "", p->second);
    }
    m.add(opsim::kTopicNone, H.topicName ? H.topicName(opsim::kTopicNone) : "None", m.root);
    m.add(opsim::kTopicPause, H.topicName ? H.topicName(opsim::kTopicPause) : "Pause", m.root);
    // ChildrenVisible (Sub31 9488 / Sub41 eeac): only researched nodes open, with the cross-tree gates
    m.childrenVisible = [hot](Node* n) {
        auto done = [](int t) { return H.techState && H.techState(t) == 0; };
        int t = n->id;
        if (!hot) {
            if (t == 0x32) return done(0x32) && done(0x4d);
            if (t == 0x3f) return done(0x3f) && done(0x4e);
        } else {
            if (t == 0x7d) return done(0x7c) && done(0x7d) && done(0x78);
            if (t == 0x73) return done(9);
            if (t == 0x77) return done(0x2e);
            if (t == 0x79) return done(0x5b);
        }
        return done(t);
    };
}

// ---- masters: rows (colony, name, product|topic) sorted by the key, three levels
void masterRebuild(Window& W) {
    Model& m = W.m;
    for (auto& it : m.path) destroyItem(it); m.path.clear();
    for (auto& it : m.page) destroyItem(it); m.page.clear();
    m.store.clear(); m.root = nullptr;
    std::vector<MasterRow> rows = H.masterRows ? H.masterRows(W.m.labs) : std::vector<MasterRow>();
    m.root = m.add(0, "", nullptr);
    if (rows.empty()) return;
    static const int order[3][3] = { { 0, 1, 2 }, { 1, 0, 2 }, { 2, 0, 1 } };   // DS:0xeba
    const int* o = order[std::clamp(gSortKey, 0, 2)];
    auto col = [](const MasterRow& r, int c) -> const std::string& { return c == 0 ? r.colony : c == 1 ? r.name : r.col2; };
    std::stable_sort(rows.begin(), rows.end(), [&](const MasterRow& a, const MasterRow& b) {
        for (int k = 0; k < 3; ++k) { int c = _stricmp(col(a, o[k]).c_str(), col(b, o[k]).c_str()); if (c) return c < 0; } return false; });
    int nextId = 1; Node* l1 = nullptr; Node* l2 = nullptr;
    for (auto& r : rows) {
        if (!l1 || _stricmp(l1->text.c_str(), col(r, o[0]).c_str())) { l1 = m.add(nextId++, col(r, o[0]), m.root); l2 = nullptr; }
        if (!l2 || _stricmp(l2->text.c_str(), col(r, o[1]).c_str())) l2 = m.add(nextId++, col(r, o[1]), l1);
        Node* leaf = m.add(nextId++, col(r, o[2]), l2); leaf->cell = r.cell;
    }
}

// Non-original (Kyle): the original fills a Master's rows once, when it opens (and when the sort radios are clicked), so
// an open list keeps showing a lab's old topic after its report's Study button assigned a new one, and after a turn
// finished the research. Rebuild every open master from the current world and restore the open colony/lab path by text.
void refreshMastersImpl() {
    for (auto& kv : gWnds) {
        Window& W = *kv.second;
        if (W.picker || !W.m.master) continue;
        Model& m = W.m;
        std::vector<std::string> path;
        for (auto& it : m.path) path.push_back(it.node ? it.node->text : std::string());
        masterRebuild(W);                                          // destroys the old path / page windows and rebuilds the tree
        Node* n = m.root; int y = 10;
        for (auto& t : path) {
            Node* kid = nullptr;
            for (Node* k : n->kids) if (!_stricmp(k->text.c_str(), t.c_str())) { kid = k; break; }
            if (!kid) break;                                       // the row went away (lab destroyed, colony lost): show the level above
            Item it = makeItem(m, kid); moveItem(it, 110, y); m.path.push_back(it); y = it.y + it.h + 8; n = kid;
        }
        m.highlight = n->id; m.offset = 0;
        buildPage(m, n); if (m.onPage) m.onPage(m); invalidateTree(m);
    }
}

} // namespace

// the Interstellar Launch dialog (winhost/main.cpp) uses the same image button
HWND imageButton(HWND parent, int id, int x, int y, int normal, int pressed, int disabled, bool fireOnDown) { registerClasses(); return newImageButton(parent, id, x, y, normal, pressed, disabled, fireOnDown); }
void setHost(const Host& h) { H = h; gImg.clear(); }
bool pickerOpen() { for (auto& w : gWnds) if (w.second->picker) return true; return false; }
void refreshMasters() { refreshMastersImpl(); }

void openTopicPicker(bool hotLab, int32_t labCell) {
    if (pickerOpen()) return;                                 // Reports_FindOpen(0xfab): only one 4011 window
    Window& W = newWindow(); W.picker = true; W.hot = hotLab; W.cell = labCell; W.m.kind = 1;
    buildTopicTree(W.m, hotLab);
    HWND d = W.m.dlg;
    newImageButton(d, 0x10a, 10, 10, 0x80, 0x81, 0);
    newImageButton(d, 0x10b, 10, 40, 0x84, 0x85, 0);
    newImageButton(d, 0x10d, 10, 70, 0x86, 0x87, 0);
    newImageButton(d, 0x10e, 10, 100, 0x88, 0x89, 0);
    newImageButton(d, 0x10c, 10, 130, 0x82, 0x83, 0);
    newImageButton(d, 0xbbc, 10, 160, 0x8c, 0x8d, 0x8e);
    newImageButton(d, 0xbbb, 10, 210, 0x8a, 0x8b, 0);
    pickerEnableQueue(W);
    showPage(W.m);
    ShowWindow(d, SW_SHOW); SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(d);
}

void openMaster(bool labs) {
    for (auto& w : gWnds) if (!w.second->picker && w.second->m.labs == labs) { SetForegroundWindow(w.first); return; }   // single instance
    Window& W = newWindow(); W.m.master = true; W.m.labs = labs; W.m.kind = 0;
    W.m.childrenVisible = [](Node*) { return true; };
    HWND d = W.m.dlg; HINSTANCE inst = GetModuleHandleA(nullptr);
    newImageButton(d, 0x10a, 10, 10, 0x80, 0x81, 0);
    newImageButton(d, 0x10c, 10, 40, 0x82, 0x83, 0);
    W.prev = newImageButton(d, 0x107, 10, 170, 0xff, 0x100, 0x101); EnableWindow(W.prev, FALSE);
    W.next = newImageButton(d, 0x108, 10, 194, 0xff, 0x100, 0x101); EnableWindow(W.next, FALSE);
    HDC dc = GetDC(d); HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    for (int k = 0; k < 2; ++k) {
        std::string t = H.str ? H.str(1997 + k) : (k ? "Next" : "Previous"); SIZE sz; GetTextExtentPoint32A(dc, t.c_str(), (int)t.size(), &sz);
        HWND s = CreateWindowExA(0, "STATIC", t.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 34, k ? 197 : 173, sz.cx, sz.cy, d, (HMENU)(INT_PTR)(0x7cd + k), inst, nullptr);
        SendMessageA(s, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FONT), FALSE);
    }
    SelectObject(dc, of); ReleaseDC(d, dc);
    int ids[3] = { 1515, labs ? 1517 : 1516, labs ? 1519 : 1518 };
    for (int k = 0; k < 3; ++k) {
        HWND r = CreateWindowExA(0, "BUTTON", H.str ? H.str(ids[k]).c_str() : "", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | (k == 0 ? WS_GROUP : 0), 10, 90 + 20 * k, 80, 20, d, (HMENU)(INT_PTR)(0xfd + k), inst, nullptr);
        SendMessageA(r, WM_SETFONT, (WPARAM)GetStockObject(SYSTEM_FONT), FALSE);
    }
    SendMessageA(GetDlgItem(d, 0xfd), BM_SETCHECK, BST_CHECKED, 0);
    W.m.onPage = [](Model& m) { if (Window* w = winOf(m.dlg)) { EnableWindow(w->prev, m.hasPrev); EnableWindow(w->next, m.hasNext); } };   // *Master_OnModelNotify (event 8)
    gSortKey = 0; masterRebuild(W); showPage(W.m);
    ShowWindow(d, SW_SHOW); SetWindowPos(d, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); SetForegroundWindow(d);
    PostMessageA(d, WM_COMMAND, 0x10a, 0);
}

}
