#include <cctype>
#include "reslib.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sys/stat.h>
#include <dirent.h>
#include <map>

namespace opgfx {

static bool exists(const std::string& p) { struct stat st; return ::stat(p.c_str(), &st) == 0; }
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

std::vector<std::string> ResLib::dirsFromIni(const std::string& iniPath) {
    std::vector<std::string> out; std::ifstream f(iniPath); std::string line;
    while (std::getline(f, line)) {
        if (lower(line.substr(0, 8)) != "opimage=") continue;
        std::string v = line.substr(8); size_t p = 0;
        while (p <= v.size()) { size_t q = v.find(';', p); std::string d = v.substr(p, q == std::string::npos ? std::string::npos : q - p);
            while (!d.empty() && (d.back() == '\r' || d.back() == ' ')) d.pop_back(); if (!d.empty()) out.push_back(d); if (q == std::string::npos) break; p = q + 1; }
    }
    return out;
}

std::string ResLib::findFile(const std::string& name, size_t startDir) const {
    for (size_t di = startDir; di < dirs_.size(); ++di) { const std::string& d = dirs_[di];
        std::string p = d; if (!p.empty() && p.back() != '\\' && p.back() != '/') p += '/';
        if (exists(p + name)) return p + name;
        if (exists(p + lower(name))) return p + lower(name);
        // case-insensitive match (the CD's names are mixed case; only matters on case-sensitive hosts)
        static std::map<std::string, std::map<std::string, std::string>> listing;
        auto it = listing.find(p);
        if (it == listing.end()) {
            std::map<std::string, std::string> names;
            if (DIR* dh = opendir(p.c_str())) { while (dirent* e = readdir(dh)) names[lower(e->d_name)] = e->d_name; closedir(dh); }
            it = listing.emplace(p, std::move(names)).first;
        }
        auto f = it->second.find(lower(name)); if (f != it->second.end()) return p + f->second;
    }
    return "";
}

const Surface* ResLib::file(const std::string& name) {
    std::string key = lower(name);
    auto it = cache_.find(key); if (it != cache_.end()) return it->second.get();
    // the first copy that loads: a later search directory may hold the original when an earlier one has a
    // modified file the game cannot use (e.g. a 24-bit re-save of an 8-bit sheet)
    auto s = std::make_unique<Surface>();
    std::string path, failed; bool ok = false;
    for (size_t di = 0; di < dirs_.size() && !ok; ++di) {
        path = findFile(name, di); if (path.empty()) break;
        ok = loadBmp(path, *s, &lastError);
        if (!ok) { if (failed.empty()) failed = path + ": " + lastError; for (size_t k = di; k < dirs_.size(); ++k) if (path.rfind(dirs_[k], 0) == 0) { di = k; break; } }
    }
    if (!ok) { lastError = failed.empty() ? "missing asset: " + name : "cannot use " + failed; cache_[key] = nullptr; return nullptr; }   // keep the first real failure (a 24-bit re-save, say), not the "missing" of the last directory
    const Surface* r = s.get(); cache_[key] = std::move(s); return r;
}

const Surface* ResLib::sheet(int id) {
    if ((id == 1 || id == 2) && planetTpl_ > 0 && planetTpl_ < 11 && kBackgroundByPlanetType[planetTpl_]) {
        std::string b = kBackgroundByPlanetType[planetTpl_]; b = b.substr(0, b.size() - 4) + (id == 1 ? "A.bmp" : "B.bmp");
        if (const Surface* s = file(b)) return s;
    }
    if (id <= 0 || id >= kSheetCount || !kSheetNames[id]) return nullptr; return file(kSheetNames[id]); }

Surface ResLib::image(int index) {
    if (index < 0 || index >= kImageCount) return {};
    const ImageRec& r = kImages[index];
    if (r.kind == 2) { const Surface* sh = sheet(r.sheet); return sh ? cut(*sh, r.x, r.y, r.w, r.h) : Surface{}; }
    if (r.file) { const Surface* f = file(r.file); return f ? *f : Surface{}; }
    return {};
}

Surface ResLib::terrainTile(int planetType, int terrainTypeId) {
    if (terrainTypeId < 1 || terrainTypeId > 9 || planetType < 0 || planetType > 10 || !kTerrainSheetByPlanetType[planetType]) return {};
    const Surface* sh = file(kTerrainSheetByPlanetType[planetType]); if (!sh) return {};
    const TerrainSprite& t = kTerrainSprites[terrainTypeId - 1];
    return cut(*sh, t.x, t.y, t.w, t.h);
}

Surface ResLib::buildingSprite(int planetType, int typeId) {
    const BuildingSprite* b = nullptr;
    for (int i = 0; i < kBuildingSpriteCount; ++i) if (kBuildingSprites[i].typeId == typeId) b = &kBuildingSprites[i];
    if (!b) return {};
    const Surface* sh = sheet(b->sheet); if (!sh) return {};
    Surface spr = cut(*sh, b->x, b->y, b->w, b->h);
    Surface dozed = terrainTile(planetType, 5);                 // FUN_1010_887a composites over cache entry 5 = Dozed
    if (dozed.w == 0) return spr;
    int W = std::max(spr.w, dozed.w), H = std::max(spr.h, dozed.h);
    Surface out = Surface::blank(W, H, 0xff); std::memcpy(out.pal, spr.pal, sizeof out.pal); out.hasPal = true;
    blit(out, dozed, (W - dozed.w) / 2, H - dozed.h, 0xff);
    blit(out, spr, 7, 0, 0xff);                                 // FUN_1008_3e76(7, 0, 0) at 1010:89b6: the (mostly 94 wide) sprite is centred on the 107 wide tile
    return out;
}

const Surface* ResLib::tileFrame(int index) {
    if (index <= 0 || index >= kTileFrameCount) return nullptr;
    auto it = frameCache_.find(index); if (it != frameCache_.end()) return it->second.w ? &it->second : nullptr;
    const TileFrame& f = kTileFrames[index]; Surface& slot = frameCache_[index];
    if (const Surface* sh = sheet(f.sheet)) slot = cut(*sh, f.x, f.y, f.w, f.h);
    return slot.w ? &slot : nullptr;
}

int ResLib::siteTerrain(int siteIndex, int col, int row, int level) {
    const SiteMap* sm = nullptr; for (int i = 0; i < kSiteMapCount; ++i) if (kSiteMaps[i].site == siteIndex) sm = &kSiteMaps[i];
    if (!sm) return 0;
    const Surface* t = file(sm->terrain); if (!t || col < 0 || row < 0 || col >= t->w || row >= t->h) return 0;
    int v = t->at(col, row);
    if (level <= 0) return v + 1;                    // 1 Clear, 2 Rough, 3 Hostile, 4 Hopeless
    if (v == 0) return 7;                            // as decompiled (UGDiff)
    return (v >= 1 && v <= 2) ? 8 : 9;
}

} // namespace opgfx
