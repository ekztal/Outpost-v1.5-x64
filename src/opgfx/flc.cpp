// opgfx/flc.cpp - FLI (0xAF11) / FLC (0xAF12) decoder (Autodesk Animator file format).
#include "flc.h"
#include <cstring>
#include <fstream>
#include <iterator>

namespace opgfx {

static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t u32(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); }

bool FlcPlayer::open(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return openMemory(std::move(d), err);
}

bool FlcPlayer::openMemory(std::vector<uint8_t> data, std::string* err) {
    d_ = std::move(data);
    if (d_.size() < 128) { if (err) *err = "file too small"; return false; }
    uint16_t magic = u16(&d_[4]);
    if (magic != 0xAF11 && magic != 0xAF12) { if (err) *err = "not a FLI/FLC file"; return false; }
    flc_ = magic == 0xAF12;
    frames_ = u16(&d_[6]); w_ = u16(&d_[8]); h_ = u16(&d_[10]);
    uint32_t speed = u32(&d_[16]);
    speedMs_ = flc_ ? (int)speed : (int)(u16(&d_[16]) * 1000 / 70);   // FLI: 1/70 s ticks
    if (speedMs_ <= 0) speedMs_ = 70;
    first_ = 128; second_ = 0;
    if (flc_) { uint32_t o1 = u32(&d_[80]), o2 = u32(&d_[84]); if (o1) first_ = o1; second_ = o2; }
    if (w_ <= 0 || h_ <= 0 || w_ > 4096 || h_ > 4096) { if (err) *err = "bad dimensions"; return false; }
    surf_ = Surface::blank(w_, h_, 0); surf_.hasPal = true;
    rewind();
    return true;
}

void FlcPlayer::rewind() { pos_ = first_; index_ = 0; }

bool FlcPlayer::next() {
    palChanged_ = false;
    if (index_ >= frames_) {                 // loop: the ring frame after the last one leads back to frame 2
        pos_ = second_ ? second_ : first_; index_ = second_ ? 1 : 0;
    }
    while (pos_ + 6 <= d_.size()) {
        uint32_t size = u32(&d_[pos_]); uint16_t type = u16(&d_[pos_ + 4]);
        if (size < 6 || pos_ + size > d_.size()) return false;
        size_t at = pos_; pos_ += size;
        if (type == 0xF1FA) { bool ok = decodeFrameChunk(at, size); ++index_; if (index_ == 1 && !second_) second_ = pos_; return ok; }
        // 0xF100 prefix chunks and anything unknown are skipped
    }
    return false;
}

bool FlcPlayer::decodeFrameChunk(size_t at, size_t size) {
    const uint8_t* p = &d_[at]; uint16_t chunks = u16(p + 6);
    size_t off = 16;
    for (int c = 0; c < chunks && off + 6 <= size; ++c) {
        uint32_t csize = u32(p + off); uint16_t ctype = u16(p + off + 4);
        if (csize < 6 || off + csize > size) break;
        const uint8_t* q = p + off + 6; size_t n = csize - 6;
        switch (ctype) {
            case 4:  colorChunk(q, n, false); break;                   // COLOR_256
            case 11: colorChunk(q, n, true); break;                    // COLOR_64
            case 7:  deltaFlc(q, n); break;                            // DELTA_FLC (word runs)
            case 12: deltaFli(q, n); break;                            // DELTA_FLI (byte runs)
            case 13: std::fill(surf_.px.begin(), surf_.px.end(), 0); break;   // BLACK
            case 15: byteRun(q, n); break;                             // BYTE_RUN (full frame RLE)
            case 16: if (n >= (size_t)w_ * h_) std::memcpy(surf_.px.data(), q, (size_t)w_ * h_); break;   // FLI_COPY
            default: break;                                            // 18 PSTAMP and others: thumbnails, ignored
        }
        off += csize;
    }
    return true;
}

void FlcPlayer::colorChunk(const uint8_t* p, size_t n, bool sixBit) {
    if (n < 2) return;
    uint16_t packets = u16(p); size_t i = 2; int idx = 0;
    for (int k = 0; k < packets && i + 2 <= n; ++k) {
        idx += p[i++]; int count = p[i++]; if (count == 0) count = 256;
        for (int c = 0; c < count && i + 3 <= n && idx < 256; ++c, ++idx) {
            uint8_t r = p[i++], g = p[i++], b = p[i++];
            if (sixBit) { r = (uint8_t)(r << 2 | r >> 4); g = (uint8_t)(g << 2 | g >> 4); b = (uint8_t)(b << 2 | b >> 4); }
            surf_.pal[idx] = { r, g, b };
        }
    }
    palChanged_ = true;
}

void FlcPlayer::byteRun(const uint8_t* p, size_t n) {
    size_t i = 0;
    for (int y = 0; y < h_ && i < n; ++y) {
        uint8_t* row = &surf_.px[(size_t)y * w_]; int x = 0;
        ++i;                                                           // packet count byte (unreliable, ignored)
        while (x < w_ && i < n) {
            int8_t cnt = (int8_t)p[i++];
            if (cnt > 0) { if (i >= n) return; uint8_t v = p[i++]; for (int k = 0; k < cnt && x < w_; ++k) row[x++] = v; }
            else { int len = -cnt; for (int k = 0; k < len && x < w_ && i < n; ++k) row[x++] = p[i++]; }
        }
    }
}

void FlcPlayer::deltaFli(const uint8_t* p, size_t n) {
    if (n < 4) return;
    int y = u16(p), lines = u16(p + 2); size_t i = 4;
    for (int l = 0; l < lines && y < h_ && i < n; ++l, ++y) {
        uint8_t* row = &surf_.px[(size_t)y * w_]; int x = 0;
        int packets = p[i++];
        for (int k = 0; k < packets && i < n; ++k) {
            x += p[i++]; if (i >= n) return;
            int8_t cnt = (int8_t)p[i++];
            if (cnt > 0) { for (int c = 0; c < cnt && i < n; ++c) { if (x < w_) row[x] = p[i]; ++x; ++i; } }
            else { if (i >= n) return; uint8_t v = p[i++]; for (int c = 0; c < -cnt; ++c) { if (x < w_) row[x] = v; ++x; } }
        }
    }
}

void FlcPlayer::deltaFlc(const uint8_t* p, size_t n) {
    if (n < 2) return;
    int lines = u16(p); size_t i = 2; int y = 0;
    for (int l = 0; l < lines && i + 2 <= n;) {
        int16_t word = (int16_t)u16(p + i); i += 2;
        if (word < 0) {
            if ((uint16_t)word & 0x4000) { y += -word; continue; }      // skip lines
            if (y < h_) surf_.px[(size_t)y * w_ + w_ - 1] = (uint8_t)(word & 0xff);   // last byte of an odd-width line
            continue;
        }
        int packets = word; if (y >= h_) return;
        uint8_t* row = &surf_.px[(size_t)y * w_]; int x = 0;
        for (int k = 0; k < packets && i + 2 <= n; ++k) {
            x += p[i++]; int8_t cnt = (int8_t)p[i++];
            if (cnt > 0) { for (int c = 0; c < cnt && i + 2 <= n; ++c) { if (x < w_) row[x] = p[i]; if (x + 1 < w_) row[x + 1] = p[i + 1]; x += 2; i += 2; } }
            else { if (i + 2 > n) return; uint8_t a = p[i], b = p[i + 1]; i += 2; for (int c = 0; c < -cnt; ++c) { if (x < w_) row[x] = a; if (x + 1 < w_) row[x + 1] = b; x += 2; } }
        }
        ++y; ++l;
    }
}

} // namespace opgfx
