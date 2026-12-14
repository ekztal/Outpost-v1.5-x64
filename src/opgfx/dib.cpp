#include "dib.h"
#include <cstdio>
#include <cstring>

namespace opgfx {

Surface Surface::blank(int w, int h, uint8_t fill) { Surface s; s.w = w; s.h = h; s.px.assign((size_t)w * h, fill); return s; }

static uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

bool loadBmp(const std::string& path, Surface& out, std::string* err) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    std::vector<uint8_t> b; { uint8_t buf[65536]; size_t n; while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n); }
    std::fclose(f);
    if (b.size() < 54 || b[0] != 'B' || b[1] != 'M') { if (err) *err = "not a BMP: " + path; return false; }
    uint32_t bitsOff = rd32(&b[10]); uint32_t hdrSize = rd32(&b[14]);
    int32_t w = (int32_t)rd32(&b[18]), h = (int32_t)rd32(&b[22]); uint16_t bpp = rd16(&b[28]); uint32_t comp = rd32(&b[30]);
    uint32_t clrUsed = rd32(&b[46]);
    if (bpp != 8 && bpp != 4 && bpp != 1) { if (err) *err = "unsupported bpp in " + path; return false; }
    bool bottomUp = h > 0; if (h < 0) h = -h;
    out.w = w; out.h = h; out.px.assign((size_t)w * h, 0);
    int colours = clrUsed ? (int)clrUsed : (1 << bpp);
    const uint8_t* pal = &b[14 + hdrSize];
    for (int i = 0; i < colours && i < 256; ++i) { out.pal[i].b = pal[i * 4]; out.pal[i].g = pal[i * 4 + 1]; out.pal[i].r = pal[i * 4 + 2]; }
    out.hasPal = true;
    const uint8_t* bits = &b[bitsOff]; size_t avail = b.size() - bitsOff;
    auto row = [&](int y) { return bottomUp ? h - 1 - y : y; };
    if (comp == 0) {
        size_t stride = (((size_t)w * bpp + 31) / 32) * 4;
        for (int y = 0; y < h; ++y) {
            const uint8_t* src = bits + (size_t)y * stride; if ((size_t)(src - bits) + stride > avail) break;
            uint8_t* dst = &out.px[(size_t)row(y) * w];
            if (bpp == 8) std::memcpy(dst, src, w);
            else if (bpp == 4) for (int x = 0; x < w; ++x) dst[x] = (x & 1) ? (src[x / 2] & 15) : (src[x / 2] >> 4);
            else for (int x = 0; x < w; ++x) dst[x] = (src[x / 8] >> (7 - (x & 7))) & 1;
        }
    } else if (comp == 1 && bpp == 8) {              // BI_RLE8
        size_t i = 0; int x = 0, y = 0;
        while (i + 1 < avail && y < h) {
            uint8_t n = bits[i], v = bits[i + 1]; i += 2;
            if (n) { for (int k = 0; k < n && x < w; ++k) out.px[(size_t)row(y) * w + x++] = v; }
            else if (v == 0) { x = 0; y++; }
            else if (v == 1) break;
            else if (v == 2) { if (i + 1 < avail) { x += bits[i]; y += bits[i + 1]; i += 2; } }
            else { for (int k = 0; k < v && i < avail; ++k, ++i) if (x < w && y < h) out.px[(size_t)row(y) * w + x++] = bits[i]; if (v & 1) i++; }
        }
    } else { if (err) *err = "unsupported compression in " + path; return false; }
    return true;
}

bool saveBmp(const std::string& path, const Surface& s) {
    FILE* f = std::fopen(path.c_str(), "wb"); if (!f) return false;
    size_t stride = ((size_t)s.w + 3) & ~3u; uint32_t bitsOff = 14 + 40 + 256 * 4, size = bitsOff + (uint32_t)(stride * s.h);
    uint8_t hdr[54] = { 'B', 'M' };
    auto w32 = [&](int o, uint32_t v) { hdr[o] = v & 255; hdr[o + 1] = (v >> 8) & 255; hdr[o + 2] = (v >> 16) & 255; hdr[o + 3] = v >> 24; };
    auto w16 = [&](int o, uint16_t v) { hdr[o] = v & 255; hdr[o + 1] = v >> 8; };
    w32(2, size); w32(10, bitsOff); w32(14, 40); w32(18, (uint32_t)s.w); w32(22, (uint32_t)s.h); w16(26, 1); w16(28, 8); w32(34, (uint32_t)(stride * s.h)); w32(46, 256);
    std::fwrite(hdr, 1, 54, f);
    for (int i = 0; i < 256; ++i) { uint8_t q[4] = { s.pal[i].b, s.pal[i].g, s.pal[i].r, 0 }; std::fwrite(q, 1, 4, f); }
    std::vector<uint8_t> line(stride, 0);
    for (int y = s.h - 1; y >= 0; --y) { std::memcpy(line.data(), &s.px[(size_t)y * s.w], s.w); std::fwrite(line.data(), 1, stride, f); }
    std::fclose(f); return true;
}

Surface cut(const Surface& src, int x, int y, int w, int h) {
    Surface d = Surface::blank(w, h, 0xff); std::memcpy(d.pal, src.pal, sizeof d.pal); d.hasPal = src.hasPal;
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) { int sx = x + i, sy = y + j; if (sx >= 0 && sy >= 0 && sx < src.w && sy < src.h) d.at(i, j) = src.at(sx, sy); }
    return d;
}

void blit(Surface& dst, const Surface& src, int dx, int dy, int keyColour) {
    for (int j = 0; j < src.h; ++j) { int y = dy + j; if (y < 0 || y >= dst.h) continue;
        for (int i = 0; i < src.w; ++i) { int x = dx + i; if (x < 0 || x >= dst.w) continue; uint8_t v = src.at(i, j); if ((int)v == keyColour) continue; dst.at(x, y) = v; } }
}

} // namespace opgfx
