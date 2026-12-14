// opgfx/flc.h - Autodesk Animator FLI/FLC player core. The original played the CD's .FLC movies through the
// "mciaap.drv" MCI driver (DS:0x28c, FUN_1008_53ae), which does not exist on modern Windows; this decoder reads the
// same files directly. Frames are 8-bit with a 256-colour palette, like the game's other images.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "dib.h"

namespace opgfx {

class FlcPlayer {
public:
    bool open(const std::string& path, std::string* err = nullptr);
    bool openMemory(std::vector<uint8_t> data, std::string* err = nullptr);
    int width() const { return w_; }
    int height() const { return h_; }
    int frameCount() const { return frames_; }
    int msPerFrame() const { return speedMs_; }
    // Decodes the next frame into frame(); after the last frame it loops to frame 1 (ring frame). Returns false on error.
    bool next();
    int frameIndex() const { return index_; }
    bool atEnd() const { return index_ >= frames_; }
    const Surface& frame() const { return surf_; }
    bool paletteChanged() const { return palChanged_; }
    void rewind();
private:
    bool decodeFrameChunk(size_t at, size_t size);
    void colorChunk(const uint8_t* p, size_t n, bool sixBit);
    void byteRun(const uint8_t* p, size_t n);
    void deltaFli(const uint8_t* p, size_t n);
    void deltaFlc(const uint8_t* p, size_t n);
    std::vector<uint8_t> d_;
    int w_ = 0, h_ = 0, frames_ = 0, speedMs_ = 70, index_ = 0;
    size_t first_ = 0, second_ = 0, pos_ = 0;
    bool flc_ = true, palChanged_ = false;
    Surface surf_;
};

} // namespace opgfx
