// opgfx/dib.h - 8-bit palettised surfaces, the only pixel format the original game uses (Dib_LoadBmpFile 1008:49e8,
// C_1008_48de). Dependency-free; the Win32 host wraps these in DIB sections.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace opgfx {

struct Rgb { uint8_t r = 0, g = 0, b = 0; };

struct Surface {
    int w = 0, h = 0;
    std::vector<uint8_t> px;          // top-down, w*h, palette indices
    Rgb pal[256] = {};
    bool hasPal = false;
    uint8_t& at(int x, int y) { return px[(size_t)y * w + x]; }
    uint8_t at(int x, int y) const { return px[(size_t)y * w + x]; }
    static Surface blank(int w, int h, uint8_t fill = 0);
};

// Load a Windows .bmp (8-bit, uncompressed or RLE8; 24-bit files are rejected since the game never ships them).
bool loadBmp(const std::string& path, Surface& out, std::string* err = nullptr);
bool saveBmp(const std::string& path, const Surface& s);           // 8-bit, for inspection
Surface cut(const Surface& src, int x, int y, int w, int h);        // FUN_1008_6562 / 64c8: sub-image (clipped)
// FUN_1008_4480 / C_1008_685a: blit with a transparent key colour (0xff in the game); -1 = opaque copy
void blit(Surface& dst, const Surface& src, int dx, int dy, int keyColour = 0xff);

} // namespace opgfx
