// tools/setupx64.cpp - SetupX64.exe: the native 64-bit installer for the Outpost 1.51 rebuild (pass 78).
//
// It does what the original 16-bit SETUP.EXE did with the extracted CD folder (RESOURCE.000 per SIERRA.INF into
// <dest>\OUTPOST) and then what the rebuild needs on top of it:
//   * extracts the game files from RESOURCE.000 (PKWARE DCL streams, see setuparchive.h) into <dest>\OUTPOST
//   * copies LANGUAGE.INF, OUTPOST.ico, SIERRA.INF (+ the setup's [Misc] SourceDir) and the archive's OUTPOST.INI
//     base / outpost.IN~ like the original install
//   * copies the CD's BITMAPS, MUSIC and VIDEOS folders next to OUTPOST and sets
//     OUTPOST.INI  opimage=<dest>\bitmaps;<dest>\videos;<dest>\music
//   * copies the rebuilt OUTPOSTx64.exe (the one sitting next to SetupX64.exe) into <dest>\OUTPOST; it used to be
//     named OutpostRebuild.exe (pass 79 renamed it) - an old copy next to SetupX64.exe is accepted, and an old
//     OutpostRebuild.exe already in OUTPOST is removed once OUTPOSTx64.exe is in place
//   * optionally creates a Start Menu shortcut and launches the game
// The original setup's own files (SETUP.EXE, SETUP32.EXE, SETUPL.DLL, SMACK*.DLL, EREGLIB.DLL, SETUP.HLP,
// SETUP.ico, MIDI*.MID - the engine that SETUP.SOL holds) and the *SYSTEMDIR/*WINDOWSDIR 16-bit drivers
// (AAPLAY.DLL, AAVGA.DLL, OUTHELP.DLL, DIB.DRV, MCIAAP.DRV) are not installed: SetupX64 replaces the engine and
// the rebuilt game is native.
//
// Command line (optional; the dialog can do everything):
//   /src=<dir>        the extracted originals (RESOURCE.000, SIERRA.INF, BITMAPS, MUSIC, VIDEOS)
//   /dest=<dir>       install folder, default C:\SIERRA
//   /silent           no dialog: install and exit (0 = ok, 1 = failed)
//   /log=<file>       log file, default %TEMP%\OutpostSetup.log
//   /shortcut /noshortcut   Start Menu shortcut (dialog: on; silent: off)
//   /launch /nolaunch       launch OUTPOSTx64.exe when finished (dialog: on)
#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <objbase.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "setuparchive.h"
#include "setupx64_ids.h"

static const char* kShortcutFile = "Outpost Rebuild.lnk";
static const char* kExeName = "OUTPOSTx64.exe";            // the rebuilt game (pass 79; was OutpostRebuild.exe)
static const char* kOldExeName = "OutpostRebuild.exe";      // the pre-pass-79 name, migrated on install
static void logLine(const std::string& s);                 // the run's log (defined with the dialog below)

// ---------------------------------------------------------------- command line ------------------------------------------------
struct Args {
    std::string src, dest, log;
    bool silent = false;
    bool shortcut = true, shortcutSet = false;
    bool launch = true, launchSet = false;
};

static std::vector<std::string> splitArgs(const char* cmd) {
    std::vector<std::string> out;
    const char* p = cmd ? cmd : "";
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;
        std::string a; bool inq = false;
        while (*p) {                                            // quotes group and are dropped, also inside /src="..."
            if (*p == '"') { inq = !inq; ++p; continue; }
            if (!inq && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) break;
            a.push_back(*p++);
        }
        out.push_back(a);
    }
    return out;
}

static Args parseArgs() {
    Args a;
    std::vector<std::string> v = splitArgs(GetCommandLineA());
    for (size_t i = 1; i < v.size(); ++i) {                    // v[0] is the exe
        std::string s = v[i];
        if (s.size() < 2 || (s[0] != '/' && s[0] != '-')) continue;
        std::string key = setup::lower(s.substr(1));
        std::string val; size_t eq = key.find('=');
        if (eq != std::string::npos) { val = s.substr(1 + eq + 1); key = key.substr(0, eq); }
        if (key == "src") { if (val.empty() && i + 1 < v.size()) val = v[++i]; a.src = val; }
        else if (key == "dest") { if (val.empty() && i + 1 < v.size()) val = v[++i]; a.dest = val; }
        else if (key == "log") { if (val.empty() && i + 1 < v.size()) val = v[++i]; a.log = val; }
        else if (key == "silent" || key == "quiet") a.silent = true;
        else if (key == "shortcut") { a.shortcut = true; a.shortcutSet = true; }
        else if (key == "noshortcut") { a.shortcut = false; a.shortcutSet = true; }
        else if (key == "launch") { a.launch = true; a.launchSet = true; }
        else if (key == "nolaunch") { a.launch = false; a.launchSet = true; }
    }
    return a;
}

// ---------------------------------------------------------------- paths / files -----------------------------------------------
static std::string exeDir() {
    char b[MAX_PATH] = {}; GetModuleFileNameA(nullptr, b, MAX_PATH);
    std::string s = b; size_t p = s.find_last_of("\\/");
    return p == std::string::npos ? "." : s.substr(0, p);
}

static std::string stripSlash(std::string s) { while (s.size() > 1 && (s.back() == '\\' || s.back() == '/')) s.pop_back(); return s; }

// absolute, backslash form, no trailing slash (except "C:\")
static std::string fullDir(const std::string& in) {
    if (in.empty()) return "";
    std::string s = in; while (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    if (s.empty()) return "";
    char b[MAX_PATH * 2] = {};
    DWORD n = GetFullPathNameA(s.c_str(), sizeof b - 1, b, nullptr);
    s = n && n < sizeof b ? std::string(b) : s;
    for (auto& c : s) if (c == '/') c = '\\';
    s = stripSlash(s);
    if (s.size() == 2 && s[1] == ':') s += '\\';
    return s;
}

static std::string join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    if (a.back() == '\\' || a.back() == '/') return a + b;
    return a + "\\" + b;
}

static bool fileExists(const std::string& p) { DWORD a = GetFileAttributesA(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY); }
static bool dirExists(const std::string& p) { DWORD a = GetFileAttributesA(p.c_str()); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static bool samePath(const std::string& a, const std::string& b) { return setup::lower(fullDir(a)) == setup::lower(fullDir(b)); }
static size_t fileSize(const std::string& p) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &d)) return 0;
    return ((size_t)d.nFileSizeHigh << 32) | d.nFileSizeLow;
}

static bool makeDirs(const std::string& path, std::string& err) {
    std::string p = fullDir(path);
    if (p.empty()) { err = "empty folder name"; return false; }
    for (size_t i = 1; i < p.size(); ++i) {
        if (p[i] != '\\') continue;
        std::string pref = p.substr(0, i);
        if (pref.size() == 2 && pref[1] == ':') continue;
        if (!dirExists(pref) && !CreateDirectoryA(pref.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            err = "cannot create folder " + pref + " (error " + std::to_string(GetLastError()) + ")"; return false;
        }
    }
    if (!dirExists(p) && !CreateDirectoryA(p.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        err = "cannot create folder " + p + " (error " + std::to_string(GetLastError()) + ")"; return false;
    }
    return true;
}

static bool readWhole(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb"); if (!f) return false;
    std::fseek(f, 0, SEEK_END); long n = std::ftell(f); std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize((size_t)n);
    bool ok = n == 0 || std::fread(out.data(), 1, (size_t)n, f) == (size_t)n;
    std::fclose(f); return ok;
}

static bool writeWhole(const std::string& path, const void* data, size_t n, std::string& err) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) { err = "cannot write " + path; return false; }
    bool ok = n == 0 || std::fwrite(data, 1, n, f) == n;
    if (std::fclose(f) != 0) ok = false;
    if (!ok) err = "cannot write " + path;
    return ok;
}

static bool copyFileTo(const std::string& from, const std::string& to, std::string& err) {
    if (samePath(from, to)) return true;
    std::vector<uint8_t> d;
    if (!readWhole(from, d)) { err = "cannot read " + from; return false; }
    return writeWhole(to, d.empty() ? (const void*)"" : (const void*)d.data(), d.size(), err);
}

// Find a sub-folder of `root` case-insensitively (CD: BITMAPS / MUSIC / VIDEOS; a repository copy has Videos).
static std::string findSubdir(const std::string& root, const std::string& want) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(join(root, "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return "";
    std::string found;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && setup::lower(fd.cFileName) == setup::lower(want)) { found = join(root, fd.cFileName); break; }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return found;
}

// every regular file under a folder (relative paths, backslash separated)
static void collectTree(const std::string& root, const std::string& rel, std::vector<std::string>& out, size_t& bytes) {
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(join(join(root, rel), "*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    std::vector<std::string> names;
    do { if (std::strcmp(fd.cFileName, ".") && std::strcmp(fd.cFileName, "..")) names.push_back(fd.cFileName); } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(names.begin(), names.end());
    for (const auto& n : names) {
        std::string r = rel.empty() ? n : rel + "\\" + n;
        DWORD a = GetFileAttributesA(join(root, r).c_str());
        if (a == INVALID_FILE_ATTRIBUTES) continue;
        if (a & FILE_ATTRIBUTE_DIRECTORY) collectTree(root, r, out, bytes);
        else { out.push_back(r); bytes += fileSize(join(root, r)); }
    }
}

// ---------------------------------------------------------------- shortcut -----------------------------------------------------
static bool createShortcut(const std::string& lnk, const std::string& target, const std::string& workDir, const std::string& icon, std::string& err) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IShellLinkA* sl = nullptr;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkA, (void**)&sl))) {
        sl->SetPath(target.c_str());
        sl->SetWorkingDirectory(workDir.c_str());
        sl->SetDescription("Outpost 1.51 rebuilt");
        if (!icon.empty()) sl->SetIconLocation(icon.c_str(), 0);
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) {
            std::wstring w; int n = MultiByteToWideChar(CP_ACP, 0, lnk.c_str(), -1, nullptr, 0);
            if (n > 0) { w.resize((size_t)n); MultiByteToWideChar(CP_ACP, 0, lnk.c_str(), -1, &w[0], n); w.resize((size_t)n - 1); }
            ok = SUCCEEDED(pf->Save(w.c_str(), TRUE));
            pf->Release();
        }
        sl->Release();
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    if (!ok) err = "cannot create shortcut " + lnk;
    return ok;
}

// ---------------------------------------------------------------- settings (HKCU\Software\OutpostRebuild\Setup) -----------------
static void loadSettings(Args& a) {
    HKEY k;
    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\OutpostRebuild\\Setup", 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    auto getStr = [&](const char* name, std::string& v) {
        char b[MAX_PATH * 2] = {}; DWORD n = sizeof b, type = 0;
        if (RegQueryValueExA(k, name, nullptr, &type, (LPBYTE)b, &n) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ)) v = b;
    };
    auto getNum = [&](const char* name, bool& v) {
        DWORD d = 0, n = sizeof d, type = 0;
        if (RegQueryValueExA(k, name, nullptr, &type, (LPBYTE)&d, &n) == ERROR_SUCCESS && type == REG_DWORD) v = d != 0;
    };
    std::string s;
    if (a.src.empty()) { getStr("Source", s); if (!s.empty() && dirExists(s)) a.src = s; }
    if (a.dest.empty()) { s.clear(); getStr("Dest", s); if (!s.empty()) a.dest = s; }
    if (!a.shortcutSet) getNum("Shortcut", a.shortcut);
    if (!a.launchSet) getNum("Launch", a.launch);
    RegCloseKey(k);
}

static void saveSettings(const std::string& src, const std::string& dest, bool shortcut, bool launch) {
    HKEY k;
    if (RegCreateKeyExA(HKEY_CURRENT_USER, "Software\\OutpostRebuild\\Setup", 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    auto setStr = [&](const char* name, const std::string& v) { RegSetValueExA(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)v.size() + 1); };
    auto setNum = [&](const char* name, bool v) { DWORD d = v ? 1 : 0; RegSetValueExA(k, name, 0, REG_DWORD, (const BYTE*)&d, sizeof d); };
    setStr("Source", src); setStr("Dest", dest); setNum("Shortcut", shortcut); setNum("Launch", launch);
    RegCloseKey(k);
}

static std::string startMenuPrograms() {
    char b[MAX_PATH] = {};
    if (SHGetFolderPathA(nullptr, CSIDL_PROGRAMS, nullptr, 0, b) != S_OK) return "";
    return std::string(b);
}

// ---------------------------------------------------------------- the install --------------------------------------------------
struct InstallOptions { std::string src, dest; bool shortcut = false; };
struct InstallResult { bool ok = false, rebuildInstalled = false, shortcutCreated = false; std::string report, summary; };

// validate the two folders before doing anything; `err` is the message for the user
static bool validate(const InstallOptions& o, std::string& err) {
    if (o.src.empty()) { err = "Choose the extracted Outpost CD folder - the folder that holds RESOURCE.000, SIERRA.INF, BITMAPS, MUSIC and VIDEOS."; return false; }
    if (!dirExists(o.src)) { err = "The CD folder does not exist:\n" + o.src; return false; }
    if (!fileExists(join(o.src, "RESOURCE.000"))) { err = "RESOURCE.000 was not found in the CD folder:\n" + o.src + "\n\nPoint the installer at the extracted Outpost CD (it holds RESOURCE.000 and SIERRA.INF)."; return false; }
    if (!fileExists(join(o.src, "SIERRA.INF"))) { err = "SIERRA.INF was not found in the CD folder:\n" + o.src; return false; }
    if (findSubdir(o.src, "BITMAPS").empty()) { err = "The BITMAPS folder was not found in the CD folder:\n" + o.src; return false; }
    if (o.dest.empty()) { err = "Choose an install folder."; return false; }
    if (samePath(o.src, o.dest)) { err = "Choose an install folder other than the CD folder."; return false; }
    return true;
}

static bool doInstall(const InstallOptions& o, std::function<void(int, const std::string&)> prog, InstallResult& res) {
    std::string err;
    size_t done = 0, total = 0;

    auto fail = [&](const std::string& msg) { res.ok = false; res.report = "Installation failed:\n" + msg; res.summary = "Installation failed."; return false; };
    auto pct = [&]() { return total ? (int)std::min<size_t>(100, done * 100 / total) : 0; };

    prog(0, "Checking the CD folder ...");
    if (!validate(o, err)) return fail(err);

    // ---- source: SIERRA.INF + RESOURCE.000 ----
    std::vector<uint8_t> infRaw, arc;
    if (!readWhole(join(o.src, "SIERRA.INF"), infRaw)) return fail("Cannot read " + join(o.src, "SIERRA.INF"));
    std::string infText(infRaw.begin(), infRaw.end());
    std::vector<setup::InfFile> files = setup::parseInfFiles(infText);
    std::string archiveName = setup::parseInfArchive(infText);
    if (archiveName.empty()) archiveName = "RESOURCE.000";
    if (!readWhole(join(o.src, archiveName), arc)) return fail("Cannot read " + join(o.src, archiveName));
    std::vector<setup::ArchiveEntry> entries;
    size_t dataStart = 0;
    if (!setup::parseArchive(arc, entries, dataStart, err)) return fail(archiveName + ": " + err);

    // what the original install put in OUTPOST: the plain [Files] entries (the *SYSTEMDIR / *WINDOWSDIR ones are
    // the 16-bit drivers the original setup copied into Windows)
    std::vector<const setup::InfFile*> plain;
    for (const auto& f : files) {
        if (f.system) continue;
        if (setup::lower(f.archive) != setup::lower(archiveName)) continue;
        plain.push_back(&f);
    }
    if (plain.empty()) return fail("SIERRA.INF lists no game files for " + archiveName);

    // ---- totals for the progress bar ----
    struct Folder { std::string name, from; std::vector<std::string> files; size_t bytes = 0; };
    std::vector<Folder> folders;
    for (const char* n : { "BITMAPS", "MUSIC", "VIDEOS" }) {
        Folder f; f.name = n; f.from = findSubdir(o.src, n);
        if (f.from.empty()) continue;                                  // BITMAPS was validated; MUSIC / VIDEOS are optional
        collectTree(f.from, "", f.files, f.bytes);
        total += f.bytes;
        folders.push_back(std::move(f));
    }
    for (const auto* f : plain) total += f->size;                      // (OUTPOST.EXE's INF size is 256 short; close enough)
    std::string rebuildFrom = join(exeDir(), kExeName);
    if (!fileExists(rebuildFrom)) {
        std::string oldFrom = join(exeDir(), kOldExeName);          // a pre-pass-79 copy next to SetupX64: install it under the new name
        if (fileExists(oldFrom)) rebuildFrom = oldFrom;
    }
    bool haveRebuild = fileExists(rebuildFrom);
    size_t rebuildSize = haveRebuild ? fileSize(rebuildFrom) : 0;
    total += rebuildSize;
    if (!total) total = 1;

    // ---- destination ----
    const std::string outpost = join(o.dest, "OUTPOST");
    if (!makeDirs(outpost, err)) return fail(err);
    // an existing OUTPOST.INI (a previous install, or a played game) is kept; only opimage= changes
    std::vector<uint8_t> prevIni;
    readWhole(join(outpost, "OUTPOST.INI"), prevIni);

    // ---- 1. the game files from RESOURCE.000 (what SETUP.EXE's COPY did) ----
    std::vector<uint8_t> archiveIni;
    int extracted = 0;
    for (const auto* f : plain) {
        prog(pct(), "Extracting " + f->destName() + " ...");
        const setup::ArchiveEntry* e = nullptr;
        for (const auto& a : entries) if (setup::lower(a.name) == setup::lower(f->destName())) { e = &a; break; }
        if (!e) return fail("SIERRA.INF lists " + f->name + " but " + archiveName + " does not contain it");
        std::vector<uint8_t> out;
        if (!setup::extractEntry(arc, *e, out, err)) return fail(err);
        if (!writeWhole(join(outpost, f->destName()), out.empty() ? (const void*)"" : (const void*)out.data(), out.size(), err)) return fail(err);
        if (setup::lower(f->name) == "outpost.ini") archiveIni = out;
        ++extracted;
        done += out.size();
    }

    // ---- 2. the CD folders beside OUTPOST ----
    for (auto& fo : folders) {
        std::string dstRoot = join(o.dest, fo.name);
        for (size_t i = 0; i < fo.files.size(); ++i) {
            const std::string& rel = fo.files[i];
            if ((i % 8) == 0) prog(pct(), "Copying " + fo.name + " (" + std::to_string(i + 1) + "/" + std::to_string(fo.files.size()) + ") ...");
            std::string dst = join(dstRoot, rel);
            if (!makeDirs(dst.substr(0, dst.find_last_of('\\')), err)) return fail(err);
            if (!copyFileTo(join(fo.from, rel), dst, err)) return fail(err);
            done += fileSize(join(fo.from, rel));
        }
        prog(pct(), "Copied " + fo.name + " (" + std::to_string(fo.files.size()) + " files)");
    }

    // ---- 3. the files the setup generated beside the extracted ones ----
    prog(pct(), "Writing OUTPOST.INI, SIERRA.INF, LANGUAGE.INF ...");
    {   // LANGUAGE.INF (from the CD root)
        std::vector<uint8_t> lang;
        if (readWhole(join(o.src, "LANGUAGE.INF"), lang) && !writeWhole(join(outpost, "LANGUAGE.INF"), lang.empty() ? (const void*)"" : (const void*)lang.data(), lang.size(), err)) return fail(err);
    }
    {   // OUTPOST.ico - the Outpost icon, stored in this exe (the original setup wrote its own 32-bit-colour copy)
        HRSRC rs = FindResourceA(nullptr, "OPICON", RT_RCDATA);
        if (rs) {
            HGLOBAL g = LoadResource(nullptr, rs); DWORD n = SizeofResource(nullptr, rs);
            const void* p = g ? LockResource(g) : nullptr;
            if (p && n && !writeWhole(join(outpost, "OUTPOST.ico"), p, n, err)) return fail(err);
        }
    }
    {   // SIERRA.INF: the CD's file list + the setup's [Misc] SourceDir
        std::string with = setup::infWithSourceDir(infText, o.src);
        if (!writeWhole(join(outpost, "SIERRA.INF"), with.data(), with.size(), err)) return fail(err);
    }
    {   // OUTPOST.INI: base (existing INI, else the archive's 21-byte one) + general/opimage = <dest>\bitmaps;...
        std::string base;
        if (!prevIni.empty()) base.assign(prevIni.begin(), prevIni.end());
        else base.assign(archiveIni.begin(), archiveIni.end());
        std::string ini = setup::setIniOpimage(base, setup::opimageValue(o.dest));
        if (!writeWhole(join(outpost, "OUTPOST.INI"), ini.data(), ini.size(), err)) return fail(err);
        // outpost.IN~: the setup's backup of the INI before opimage= was set (the archive's OUTPOST.INI on a fresh install)
        const std::vector<uint8_t>& bak = prevIni.empty() ? archiveIni : prevIni;
        if (!writeWhole(join(outpost, "outpost.IN~"), bak.empty() ? (const void*)"" : (const void*)bak.data(), bak.size(), err)) return fail(err);
    }

    // ---- 4. the rebuilt game next to the original files ----
    if (haveRebuild) {
        prog(pct(), "Installing " + std::string(kExeName) + " ...");
        if (!copyFileTo(rebuildFrom, join(outpost, kExeName), err)) return fail(err);
        res.rebuildInstalled = true;
        done += rebuildSize;
        std::string oldPath = join(outpost, kOldExeName);           // drop a pre-pass-79 OutpostRebuild.exe from this folder
        if (fileExists(oldPath) && !samePath(oldPath, join(outpost, kExeName))) { DeleteFileA(oldPath.c_str()); logLine("removed the old " + std::string(kOldExeName)); }
    }

    // ---- 5. Start Menu shortcut ----
    int shortcutResult = 0;                                       // 0 not asked, 1 made, -1 failed
    if (o.shortcut && res.rebuildInstalled) {
        prog(pct(), "Creating the Start Menu shortcut ...");
        std::string programs = startMenuPrograms();
        if (!programs.empty()) {
            std::string lnk = join(programs, kShortcutFile);
            std::string ic = fileExists(join(outpost, "OUTPOST.ico")) ? join(outpost, "OUTPOST.ico") : join(outpost, kExeName);
            std::string serr;
            if (createShortcut(lnk, join(outpost, kExeName), outpost, ic, serr)) { res.shortcutCreated = true; shortcutResult = 1; }
            else shortcutResult = -1;
        } else shortcutResult = -1;
    }

    // ---- report ----
    std::string r = "Installed to " + o.dest + "\n";
    r += "  OUTPOST: " + std::to_string(extracted) + " game files extracted from " + archiveName + ", plus LANGUAGE.INF, OUTPOST.ico, SIERRA.INF, OUTPOST.INI, outpost.IN~\n";
    for (const auto& fo : folders) r += "  " + fo.name + ": " + std::to_string(fo.files.size()) + " files copied\n";
    if (res.rebuildInstalled) r += "  " + std::string(kExeName) + " copied into OUTPOST\n";
    else r += "  NOTE: " + std::string(kExeName) + " was not found next to SetupX64.exe - only the original game files were installed\n";
    r += "  opimage=" + setup::opimageValue(o.dest) + "\n";
    if (shortcutResult == 1) r += "  Start Menu shortcut: Outpost Rebuild\n";
    else if (shortcutResult == -1) r += "  NOTE: the Start Menu shortcut could not be created\n";
    res.ok = true; res.report = r;
    // the dialog's short summary (3 lines; the full report incl. the opimage path goes to the log)
    std::string s = "Done. Installed to " + o.dest + "\n";
    s += "OUTPOST: " + std::to_string(extracted) + " game files";
    for (const auto& fo : folders) s += "; " + fo.name + " " + std::to_string(fo.files.size());
    if (res.rebuildInstalled) s += "; " + std::string(kExeName);
    s += "\nOUTPOST.INI opimage= set";
    if (shortcutResult == 1) s += "; Start Menu shortcut created";
    else if (shortcutResult == -1) s += "; no Start Menu shortcut";
    if (!res.rebuildInstalled) s += "\nNOTE: " + std::string(kExeName) + " was not found next to SetupX64.exe";
    res.summary = s;
    prog(100, "Done.");
    return true;
}

// ---------------------------------------------------------------- logging -----------------------------------------------------
static FILE* gLogFile = nullptr;

static void logLine(const std::string& s) {
    if (!gLogFile) return;
    std::fprintf(gLogFile, "%s\n", s.c_str());
    std::fflush(gLogFile);
}

static std::string tempLogPath() {
    char b[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, b);
    return join(b, "OutpostSetup.log");
}

// ---------------------------------------------------------------- the dialog ---------------------------------------------------
static HWND gDlg = nullptr;
static volatile LONG gInstalling = 0;
static bool gDone = false;
static InstallResult gResult;
static InstallOptions gOpts;
static Args gArgs;

static const UINT WM_APP_PROGRESS = WM_APP + 1;
static const UINT WM_APP_DONE = WM_APP + 2;

static std::string getText(HWND d, int id) {
    char b[MAX_PATH * 2] = {}; GetDlgItemTextA(d, id, b, sizeof b);
    std::string s = b;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}

static bool browseFolder(HWND owner, std::string& out, const char* title, const std::string& start) {
    BROWSEINFOA bi = {};
    bi.hwndOwner = owner; bi.lpszTitle = title; bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    (void)start;
    if (!pidl) return false;
    char path[MAX_PATH] = {};
    bool ok = SHGetPathFromIDListA(pidl, path) != FALSE;
    CoTaskMemFree(pidl);
    if (ok) out = path;
    return ok;
}

static DWORD WINAPI installThread(LPVOID) {
    auto post = [](int pct, const std::string& s) {
        if (gDlg) PostMessageA(gDlg, WM_APP_PROGRESS, (WPARAM)pct, (LPARAM)new std::string(s));
    };
    doInstall(gOpts, post, gResult);
    if (gDlg) PostMessageA(gDlg, WM_APP_DONE, 0, 0);
    return 0;
}

static void enableInputs(HWND d, bool on) {
    for (int id : { IDC_SRC, IDC_SRCBROWSE, IDC_DEST, IDC_DESTBROWSE, IDC_SHORTCUT, IDC_LAUNCH, IDOK, IDCANCEL }) EnableWindow(GetDlgItem(d, id), on);
}

static bool launchGame() {
    std::string dir = join(gOpts.dest, "OUTPOST");
    std::string exe = join(dir, kExeName);
    if (!fileExists(exe)) return false;
    HINSTANCE r = ShellExecuteA(nullptr, "open", exe.c_str(), nullptr, dir.c_str(), SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
}

static INT_PTR CALLBACK dlgProc(HWND d, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: {
        gDlg = d;
        SendMessageA(d, WM_SETICON, ICON_BIG, (LPARAM)LoadIconA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(1)));
        SendMessageA(d, WM_SETICON, ICON_SMALL, (LPARAM)LoadIconA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(1)));
        RECT r, wa; GetWindowRect(d, &r); SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
        SetWindowPos(d, nullptr, wa.left + ((wa.right - wa.left) - (r.right - r.left)) / 2, wa.top + ((wa.bottom - wa.top) - (r.bottom - r.top)) / 2, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        HDC dc = GetDC(d); int dpi = GetDeviceCaps(dc, LOGPIXELSY); ReleaseDC(d, dc);
        HFONT f = CreateFontA(-MulDiv(12, dpi, 72), 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "MS Shell Dlg");
        if (f) SendDlgItemMessageA(d, IDC_TITLE, WM_SETFONT, (WPARAM)f, TRUE);
        SendDlgItemMessageA(d, IDC_PROGRESS, PBM_SETRANGE32, 0, 100);
        SendDlgItemMessageA(d, IDC_PROGRESS, PBM_SETPOS, 0, 0);
        SetDlgItemTextA(d, IDC_SRC, gArgs.src.c_str());
        SetDlgItemTextA(d, IDC_DEST, gArgs.dest.empty() ? "C:\\SIERRA" : gArgs.dest.c_str());
        CheckDlgButton(d, IDC_SHORTCUT, gArgs.shortcut ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(d, IDC_LAUNCH, gArgs.launch ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextA(d, IDC_STATUS, "Choose the extracted CD folder and the install folder, then click Install.");
        return TRUE;
    }
    case WM_APP_PROGRESS: {
        std::string* s = (std::string*)lp;
        if (s) { SendDlgItemMessageA(d, IDC_PROGRESS, PBM_SETPOS, (WPARAM)wp, 0); SetDlgItemTextA(d, IDC_STATUS, s->c_str()); delete s; }
        return TRUE;
    }
    case WM_APP_DONE: {
        InterlockedExchange(&gInstalling, 0);
        gDone = gResult.ok;
        enableInputs(d, true);
        SetDlgItemTextA(d, IDC_STATUS, gResult.summary.c_str());
        SendDlgItemMessageA(d, IDC_PROGRESS, PBM_SETPOS, gResult.ok ? 100 : 0, 0);
        logLine(gResult.report);
        logLine(gResult.ok ? "RESULT: OK" : "RESULT: FAILED");
        if (gResult.ok) {
            SetDlgItemTextA(d, IDOK, "Close");
            ShowWindow(GetDlgItem(d, IDCANCEL), SW_HIDE);          // one button after a successful install
            bool launch = IsDlgButtonChecked(d, IDC_LAUNCH) == BST_CHECKED;
            if (launch && gResult.rebuildInstalled) {
                logLine("Launching " + join(join(gOpts.dest, "OUTPOST"), kExeName));
                if (launchGame()) { EndDialog(d, 0); return TRUE; }  // the game is up: the installer's job is done
            }
        } else {
            SetDlgItemTextA(d, IDOK, "Install");
            ShowWindow(GetDlgItem(d, IDCANCEL), SW_SHOW);
            MessageBoxA(d, gResult.report.c_str(), "Outpost Setup", MB_OK | MB_ICONERROR);
        }
        SetFocus(GetDlgItem(d, IDOK));
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDC_SRCBROWSE) {
            std::string cur = getText(d, IDC_SRC), picked;
            if (browseFolder(d, picked, "Choose the extracted Outpost CD folder (RESOURCE.000, SIERRA.INF, BITMAPS, MUSIC, VIDEOS)", cur)) SetDlgItemTextA(d, IDC_SRC, picked.c_str());
            return TRUE;
        }
        if (id == IDC_DESTBROWSE) {
            std::string cur = getText(d, IDC_DEST), picked;
            if (browseFolder(d, picked, "Choose the install folder (OUTPOST, BITMAPS, MUSIC and VIDEOS are placed in it)", cur)) SetDlgItemTextA(d, IDC_DEST, picked.c_str());
            return TRUE;
        }
        if (id == IDOK) {
            if (gDone) { EndDialog(d, 0); return TRUE; }
            if (InterlockedCompareExchange(&gInstalling, 1, 0) != 0) return TRUE;
            InstallOptions o;
            o.src = fullDir(getText(d, IDC_SRC));
            o.dest = fullDir(getText(d, IDC_DEST));
            o.shortcut = IsDlgButtonChecked(d, IDC_SHORTCUT) == BST_CHECKED;
            std::string err;
            if (!validate(o, err)) { InterlockedExchange(&gInstalling, 0); MessageBoxA(d, err.c_str(), "Outpost Setup", MB_OK | MB_ICONWARNING); return TRUE; }
            gOpts = o; gResult = InstallResult(); gDone = false;
            saveSettings(o.src, o.dest, o.shortcut, IsDlgButtonChecked(d, IDC_LAUNCH) == BST_CHECKED);
            enableInputs(d, false);
            SetDlgItemTextA(d, IDOK, "Installing...");
            SetDlgItemTextA(d, IDC_STATUS, "Installing ...");
            SendDlgItemMessageA(d, IDC_PROGRESS, PBM_SETPOS, 0, 0);
            HANDLE t = CreateThread(nullptr, 0, installThread, nullptr, 0, nullptr);
            if (t) CloseHandle(t);
            else { InterlockedExchange(&gInstalling, 0); enableInputs(d, true); SetDlgItemTextA(d, IDOK, "Install"); MessageBoxA(d, "Cannot start the installer thread.", "Outpost Setup", MB_OK | MB_ICONERROR); }
            return TRUE;
        }
        if (id == IDCANCEL) {
            if (InterlockedCompareExchange(&gInstalling, 0, 0) != 0) return TRUE;   // let the copy finish
            EndDialog(d, 0);
            return TRUE;
        }
        break;
    }
    case WM_CLOSE:
        if (InterlockedCompareExchange(&gInstalling, 0, 0) != 0) return TRUE;
        EndDialog(d, 0);
        return TRUE;
    }
    return FALSE;
}

// ---------------------------------------------------------------- WinMain -----------------------------------------------------
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
    gArgs = parseArgs();
    std::string logPath = gArgs.log.empty() ? tempLogPath() : fullDir(gArgs.log);
    gLogFile = std::fopen(logPath.c_str(), "wb");
    logLine("Outpost 1.51 Rebuild Setup (SetupX64)");
    logLine(gArgs.silent ? "mode: silent" : "mode: dialog");

    if (gArgs.silent) {
        // source: /src, else this exe's folder when the extracted CD is there; dest: /dest, else C:\SIERRA
        if (gArgs.src.empty()) {
            std::string here = exeDir();
            if (fileExists(join(here, "RESOURCE.000")) && fileExists(join(here, "SIERRA.INF"))) gArgs.src = here;
        }
        InstallOptions o;
        o.src = fullDir(gArgs.src);
        o.dest = fullDir(gArgs.dest.empty() ? "C:\\SIERRA" : gArgs.dest);
        o.shortcut = gArgs.shortcutSet ? gArgs.shortcut : false;
        logLine("source: " + o.src);
        logLine("destination: " + o.dest);
        InstallResult res;
        doInstall(o, [](int pct, const std::string& s) { logLine("[" + std::to_string(pct) + "%] " + s); }, res);
        logLine(res.report);
        logLine(res.ok ? "RESULT: OK" : "RESULT: FAILED");
        if (gLogFile) std::fclose(gLogFile);
        return res.ok ? 0 : 1;
    }

    // dialog mode: /src, else the exe's folder when it holds the extracted CD, else the saved source
    if (gArgs.src.empty()) {
        std::string here = exeDir();
        if (fileExists(join(here, "RESOURCE.000")) && fileExists(join(here, "SIERRA.INF"))) gArgs.src = here;
    }
    loadSettings(gArgs);
    int rc = (int)DialogBoxParamA(inst, MAKEINTRESOURCEA(IDD_SETUP), nullptr, dlgProc, 0);
    if (gLogFile) std::fclose(gLogFile);
    return rc;
}
