// winhost/media.cpp - see media.h
#include "media.h"
#include <mmsystem.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include <memory>
#include "opgfx/flc.h"
#include "dlgscale.h"

namespace media {
namespace {

HWND gNotify = nullptr;
opgfx::ResLib* gLib = nullptr;
std::string gIni;
bool gSound = true, gMusic = true, gMovies = true;

bool iniFlag(const char* key, bool def) {
    char b[16]; GetPrivateProfileStringA("general", key, def ? "on" : "off", b, sizeof b, gIni.c_str());
    return lstrcmpiA(b, "off") != 0 && lstrcmpiA(b, "0") != 0;
}
void setIni(const char* key, bool on) { if (!gIni.empty()) WritePrivateProfileStringA("general", key, on ? "on" : "off", gIni.c_str()); }

std::string ext(const std::string& n) { size_t d = n.rfind('.'); return d == std::string::npos ? "" : n.substr(d); }

// ---- the audio thread ---------------------------------------------------------------------------------------------------------
// The original called MCI (Media_OpenAndPlay 1008:5cfe) straight from its one thread; on Windows 10 / 11 an MCI open / play / close can
// take seconds - opening the "sequencer" while a "waveaudio" voice is playing waited for the voice to end, so the game window stopped
// answering for as long as the narration of the landing slide (Kyle: "freezes until the voice is done playing", then "Program not
// responding"). Every MCI call therefore runs on this thread, which owns the two devices and receives their MM_MCINOTIFY; the game
// thread only posts requests. The original's rules are kept here: one wave and one sequence at a time, a request while that kind is
// busy is refused (it does not interrupt), a device is closed when its playback has ended.
enum { AU_PLAY = WM_APP + 1, AU_CLOSE_WAVE, AU_CLOSE_MIDI, AU_QUIT };
struct AuReq { std::string path; bool wave = true; };
HWND gAu = nullptr; HANDLE gAuThread = nullptr; volatile LONG gSoundOn = 1, gMusicOn = 1;
MCIDEVICEID gWave = 0, gMidi = 0;          // the original's owner struct: +0x0a device id, +0x10 wave busy, +0x12 midi busy (worker thread only)

void auLog(const char* what, DWORD ms) {   // a slow MCI call is written next to the exe: the evidence if the window ever stalls again
    char exe[MAX_PATH]; GetModuleFileNameA(nullptr, exe, sizeof exe); std::string p = exe; size_t d = p.find_last_of("\\/"); if (d != std::string::npos) p.resize(d + 1);
    FILE* f = std::fopen((p + "outpost_audio.log").c_str(), "a"); if (!f) return;
    std::fprintf(f, "%s took %lu ms\n", what, (unsigned long)ms); std::fclose(f);
}
DWORD mci(const char* what, MCIDEVICEID dev, UINT cmd, DWORD_PTR flags, void* parms) {
    DWORD t = GetTickCount(); DWORD r = mciSendCommandA(dev, cmd, flags, (DWORD_PTR)parms); DWORD dt = GetTickCount() - t;
    if (dt > 250) auLog(what, dt);
    return r;
}
void closeDev(MCIDEVICEID& id) { if (id) { mci("MCI_CLOSE", id, MCI_CLOSE, 0, nullptr); id = 0; } }

void auPlay(const AuReq& rq) {
    bool wave = rq.wave;
    if (wave ? !InterlockedCompareExchange(&gSoundOn, 0, 0) : !InterlockedCompareExchange(&gMusicOn, 0, 0)) return;
    MCIDEVICEID& dev = wave ? gWave : gMidi;
    if (dev) return;                           // busy: the original refuses rather than interrupting (Media_OpenAndPlay)
    MCI_OPEN_PARMSA op = {}; op.lpstrDeviceType = wave ? "waveaudio" : "sequencer"; op.lpstrElementName = rq.path.c_str();
    if (mci("MCI_OPEN", 0, MCI_OPEN, MCI_OPEN_TYPE | MCI_OPEN_ELEMENT, &op)) return;
    dev = op.wDeviceID;
    MCI_PLAY_PARMS pp = {}; pp.dwCallback = (DWORD_PTR)gAu;
    if (mci("MCI_PLAY", dev, MCI_PLAY, MCI_NOTIFY, &pp)) closeDev(dev);
}
LRESULT CALLBACK AuProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case AU_PLAY: { AuReq* rq = (AuReq*)l; auPlay(*rq); delete rq; return 0; }
    case AU_CLOSE_WAVE: closeDev(gWave); return 0;
    case AU_CLOSE_MIDI: closeDev(gMidi); return 0;
    case AU_QUIT: closeDev(gWave); closeDev(gMidi); DestroyWindow(h); return 0;
    case MM_MCINOTIFY: {                       // playback ended (or was superseded): close that device
        MCIDEVICEID id = (MCIDEVICEID)l;
        if (id == gWave) closeDev(gWave); else if (id == gMidi) closeDev(gMidi); else mci("MCI_CLOSE", id, MCI_CLOSE, 0, nullptr);
        return 0; }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(h, m, w, l);
}
DWORD WINAPI auThread(LPVOID ready) {
    WNDCLASSA wc = {}; wc.lpfnWndProc = AuProc; wc.hInstance = GetModuleHandleA(nullptr); wc.lpszClassName = "OutpostAudio"; RegisterClassA(&wc);
    gAu = CreateWindowExA(0, "OutpostAudio", "", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    SetEvent((HANDLE)ready);
    MSG m; while (gAu && GetMessageA(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    return 0;
}

} // namespace

void init(HWND notifyWindow, opgfx::ResLib* lib, const std::string& iniPath) {
    gNotify = notifyWindow; gLib = lib; gIni = iniPath;
    gSound = iniFlag("sound", true); gMusic = iniFlag("music", true); gMovies = iniFlag("movies", true);
    InterlockedExchange(&gSoundOn, gSound); InterlockedExchange(&gMusicOn, gMusic);
    if (gAuThread) return;
    HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    gAuThread = CreateThread(nullptr, 0, auThread, ready, 0, nullptr);
    if (gAuThread) WaitForSingleObject(ready, 3000);
    CloseHandle(ready);
}
bool soundOn() { return gSound; }
bool musicOn() { return gMusic; }
bool moviesOn() { return gMovies; }
void setSound(bool on) { gSound = on; InterlockedExchange(&gSoundOn, on); setIni("sound", on); if (!on && gAu) PostMessageA(gAu, AU_CLOSE_WAVE, 0, 0); }
void setMusic(bool on) { gMusic = on; InterlockedExchange(&gMusicOn, on); setIni("music", on); if (!on && gAu) PostMessageA(gAu, AU_CLOSE_MIDI, 0, 0); }
void setMovies(bool on) { gMovies = on; setIni("movies", on); }

bool playFile(const std::string& name) {
    if (!gLib || name.empty() || !gAu) return false;
    std::string e = ext(name);
    bool wave = lstrcmpiA(e.c_str(), ".mid") != 0;
    if (wave ? !gSound : !gMusic) return false;
    std::string path = gLib->findFile(name);
    if (path.empty()) return false;
    AuReq* rq = new AuReq{ path, wave };
    if (!PostMessageA(gAu, AU_PLAY, 0, (LPARAM)rq)) { delete rq; return false; }
    return true;                               // queued; the audio thread opens and plays it
}

bool playAsset(int assetIndex) {
    if (assetIndex <= 0 || assetIndex >= opgfx::kImageCount || opgfx::kImages[assetIndex].kind != 3) return false;
    std::string n = opgfx::kImages[assetIndex].file;
    if (!ext(n).empty()) return playFile(n);
    if (gSound && gLib && !gLib->findFile(n + ".wav").empty()) return playFile(n + ".wav");
    return playFile(n + ".mid");
}

bool playVoice(int voiceIndex) {
    if (voiceIndex <= 0 || voiceIndex >= opgfx::kVoiceCount) return false;
    return playFile(opgfx::kVoiceNames[voiceIndex]);
}

void stopAll() {                               // WM_DESTROY of the frame: close both devices and end the audio thread
    if (gAu) PostMessageA(gAu, AU_QUIT, 0, 0);
    if (gAuThread) { WaitForSingleObject(gAuThread, 2000); CloseHandle(gAuThread); gAuThread = nullptr; }
}

bool handleMessage(UINT, WPARAM, LPARAM) { return false; }   // the MCI notifications go to the audio thread's own window

const opgfx::MovieScreen* movieScreen(int windowId) {
    for (int i = 0; i < opgfx::kMovieScreenCount; ++i) if (opgfx::kMovieScreens[i].windowId == windowId) return &opgfx::kMovieScreens[i];
    return nullptr;
}

// ---- movie window ----------------------------------------------------------------------------------------------
namespace {
struct Movie {
    opgfx::FlcPlayer flc; bool done = false; std::vector<uint8_t> rows;   // the frame with DIB row padding
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi = {};
    void syncPalette() { for (int i = 0; i < 256; ++i) { bi.c[i].rgbRed = flc.frame().pal[i].r; bi.c[i].rgbGreen = flc.frame().pal[i].g; bi.c[i].rgbBlue = flc.frame().pal[i].b; } }
};
RECT videoRect(HWND h, const Movie* mv) {                              // where the frame sits: centred in the window
    RECT r; GetClientRect(h, &r); int fw = mv ? mv->flc.width() : 0, fh = mv ? mv->flc.height() : 0;
    int x = (r.right - fw) / 2, y = (r.bottom - fh) / 2; RECT v = { x, y, x + fw, y + fh }; return v;
}
LRESULT CALLBACK MovieProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Movie* mv = (Movie*)GetWindowLongPtrA(h, GWLP_USERDATA);
    switch (m) {
    case WM_TIMER:
        if (!mv) break;
        if (mv->flc.atEnd() || !mv->flc.next()) { mv->done = true; break; }
        if (mv->flc.paletteChanged()) mv->syncPalette();
        { RECT v = videoRect(h, mv); InvalidateRect(h, &v, FALSE); }      // only the video: the margins never change
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        RECT v = videoRect(h, mv);
        // Black only around the video. Filling the whole window and then drawing the frame over it showed the black for an instant
        // on every frame (the flicker Kyle saw); the frame itself is one StretchDIBits that replaces the old one.
        HBRUSH bk = (HBRUSH)GetStockObject(BLACK_BRUSH);
        if (mv && mv->flc.frameIndex() > 0) {
            RECT t = { r.left, r.top, r.right, std::min(v.top, r.bottom) }, b = { r.left, std::max(v.bottom, r.top), r.right, r.bottom };
            RECT lf = { r.left, v.top, std::min(v.left, r.right), v.bottom }, rt = { std::max(v.right, r.left), v.top, r.right, v.bottom };
            if (t.bottom > t.top) FillRect(dc, &t, bk); if (b.bottom > b.top) FillRect(dc, &b, bk);
            if (lf.right > lf.left) FillRect(dc, &lf, bk); if (rt.right > rt.left) FillRect(dc, &rt, bk);
            int fw = mv->flc.width(), fh = mv->flc.height();
            // DIB rows are padded to 4 bytes: a frame whose width is not a multiple of 4 (29 of the 95 videos, e.g. 159 x 120) sheared when
            // handed over unpadded, so copy it row by row into a padded buffer first
            int stride = (fw + 3) & ~3; const auto& fr = mv->flc.frame(); mv->rows.resize((size_t)stride * fh);
            for (int yy = 0; yy < fh; ++yy) memcpy(&mv->rows[(size_t)yy * stride], &fr.px[(size_t)yy * fw], fw);
            StretchDIBits(dc, v.left, v.top, fw, fh, 0, 0, fw, fh, mv->rows.data(), (BITMAPINFO*)&mv->bi, DIB_RGB_COLORS, SRCCOPY);
        } else FillRect(dc, &r, bk);                                       // before the first frame (and between the videos of a chain): black
        EndPaint(h, &ps); return 0; }
    case WM_KEYDOWN: case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: if (mv) mv->done = true; return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: if (mv) mv->done = true; return 0;
    }
    if (handleMessage(m, w, l)) return 0;
    return DefWindowProcA(h, m, w, l);
}
} // namespace

static HWND movieWindow(HWND owner) {                                 // the black window the videos play in, over the frame's client
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleA(nullptr);
    if (!registered) { WNDCLASSA wc = {}; wc.lpfnWndProc = MovieProc; wc.hInstance = inst; wc.lpszClassName = "OutpostMovie"; wc.hCursor = nullptr; RegisterClassA(&wc); registered = true; }
    RECT r; GetClientRect(owner, &r); POINT o = { 0, 0 }; ClientToScreen(owner, &o);
    HWND parent = opParentFor(owner);                                  // inside the frame (it covers the frame's client)
    HWND h = parent ? CreateWindowExA(0, "OutpostMovie", "", WS_CHILD | WS_CLIPSIBLINGS | WS_VISIBLE, 0, 0, r.right, r.bottom, parent, nullptr, inst, nullptr)
                    : CreateWindowExA(0, "OutpostMovie", "", WS_POPUP | WS_VISIBLE, o.x, o.y, r.right, r.bottom, owner, nullptr, inst, nullptr);
    if (h && parent) { opInFrame(h, owner); SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE); }
    if (h) { UpdateWindow(h); ShowCursor(FALSE); }
    return h;
}
static HWND gOverlay = nullptr; static int gOverlayDepth = 0;
void beginMovieOverlay(HWND owner) { if (gOverlayDepth++ == 0 && gMovies) gOverlay = movieWindow(owner); }
void endMovieOverlay() { if (--gOverlayDepth == 0 && gOverlay) { DestroyWindow(gOverlay); gOverlay = nullptr; ShowCursor(TRUE); } }

bool playMovie(HWND owner, int assetIndex, int soundAsset) {
    if (!gMovies || !gLib || assetIndex <= 0 || assetIndex >= opgfx::kImageCount || !opgfx::kImages[assetIndex].file) return false;
    std::string path = gLib->findFile(opgfx::kImages[assetIndex].file);
    if (path.empty()) return false;
    auto mv = std::make_unique<Movie>();
    if (!mv->flc.open(path)) return false;
    mv->bi.h.biSize = sizeof(BITMAPINFOHEADER); mv->bi.h.biWidth = mv->flc.width(); mv->bi.h.biHeight = -mv->flc.height();
    mv->bi.h.biPlanes = 1; mv->bi.h.biBitCount = 8; mv->bi.h.biClrUsed = 256;
    bool overlay = gOverlay && IsWindow(gOverlay);
    HWND h = overlay ? gOverlay : movieWindow(owner);
    if (!h) return false;
    SetWindowLongPtrA(h, GWLP_USERDATA, (LONG_PTR)mv.get());
    if (soundAsset) playAsset(soundAsset);
    SetTimer(h, 1, (UINT)mv->flc.msPerFrame(), nullptr);
    SetFocus(h);
    bool* flag = &mv->done;
    opRunModal(h, [](void* c) { return *(bool*)c; }, flag, false, !overlay);   // no dialog keys: the movie's own key / click handling
    if (overlay && IsWindow(h)) { KillTimer(h, 1); SetWindowLongPtrA(h, GWLP_USERDATA, 0); InvalidateRect(h, nullptr, FALSE); UpdateWindow(h); }   // black until the next video
    else ShowCursor(TRUE);
    return true;
}

} // namespace media
