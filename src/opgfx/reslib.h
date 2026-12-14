// opgfx/reslib.h - the game's asset library (ResLibr, FUN_1010_7e40): file lookup over the opimage directories and
// the sprite tables. Terrain tiles are 107x46, building sprites are composited over the "Dozed" tile (FUN_1010_887a).
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "dib.h"

namespace opgfx {

struct ImageRec { int kind; const char* file; int sheet, x, y, w, h; };   // kind 1/3/4 = file, 2 = sheet sub-rect
struct BuildingSprite { int typeId, sheet, x, y, w, h; };
struct TerrainSprite { int typeId, x, y, w, h; };
extern const ImageRec kImages[]; extern const int kImageCount;
extern const char* const kVoiceNames[]; extern const int kVoiceCount;      // DS:0x2e34: fem1..140.wav, add1..75.wav (FUN_1010_85be)
struct MovieScreen { int windowId, nextCommand, movie, sound; };
extern const MovieScreen kMovieScreens[]; extern const int kMovieScreenCount;
struct FrameCommand { int command, windowId, exclusive; };
extern const FrameCommand kFrameCommands[]; extern const int kFrameCommandCount;
extern const char* const kSheetNames[]; extern const int kSheetCount;
extern const BuildingSprite kBuildingSprites[]; extern const int kBuildingSpriteCount;
extern const TerrainSprite kTerrainSprites[];              // 9 entries, type ids 1..9
// Tile animation (tileframes.cpp): a tile type with kTileAnim[type].first != 0 draws, over its composite, the frame kTileFrames[cur] at
// kTileFrameOffset[type]; the map painter steps cur every rand(2,5) ticks of the 115 ms timer (C_1020_9204_vslot1, FUN_1008_8b20 / ae26)
struct TileFrame { int sheet, x, y, w, h; };                // seg 1048 DS:0x1fa0 (FUN_1010_8018)
struct TileAnim { int first, last, mode; };                 // DS:0x3a4 per type: mode 1 wraps, 2 ping-pongs, 3 / 4 never step
struct TilePt { int x, y; };
extern const TileFrame kTileFrames[]; extern const int kTileFrameCount;
extern const TileAnim kTileAnim[]; extern const int kTileAnimCount;   // 138 types
extern const TilePt kTileFrameOffset[];                                // DS:0x3e8e, 138 types
extern const char* const kTerrainSheetByPlanetType[11];     // DS:0x24be
extern const char* const kBackgroundByPlanetType[11];       // DS:0x2526
struct SiteMap { int site; const char* picture; const char* terrain; int p1, p2; };
extern const SiteMap kSiteMaps[]; extern const int kSiteMapCount;

class ResLib {
public:
    // dirs: the opimage= search path of OUTPOST.INI (';'-separated), e.g. the CD's sierra\op\bitmaps;videos;music
    explicit ResLib(std::vector<std::string> dirs) : dirs_(std::move(dirs)) {}
    int planetTpl_ = 4;
    static std::vector<std::string> dirsFromIni(const std::string& iniPath);
    std::string findFile(const std::string& name, size_t startDir = 0) const;      // FUN_1010_8b14: first directory holding the file, else ""
    const Surface* sheet(int id);                             // FUN_1010_878c (cached)
    const Surface* file(const std::string& name);             // cached whole-file DIB
    Surface image(int index);                                 // FUN_1010_830a
    // FUN_1010_82f8 / 8096: sheets 1 and 2 are the current planet's rotation pictures (DS:0x2526 by template + A/B)
    void setPlanetTemplate(int tpl) { planetTpl_ = tpl; }
    Surface terrainTile(int planetType, int terrainTypeId);   // FUN_1010_89f0 (1..9)
    Surface buildingSprite(int planetType, int typeId);       // FUN_1010_887a / 81f6: sprite over the Dozed tile, 0xff transparent
    const Surface* tileFrame(int index);                      // FUN_1010_8018: animation frame kTileFrames[index] cut from its sheet (cached; 0xff transparent)
    // FUN_1030_8c66: natural terrain type id (1..9) of a cell that has no saved Tile; 0 if the site map is unavailable
    int siteTerrain(int siteIndex, int col, int row, int level);
    std::string lastError;
private:
    std::vector<std::string> dirs_;
    std::map<std::string, std::unique_ptr<Surface>> cache_;
    std::map<int, Surface> frameCache_;
};

} // namespace opgfx
