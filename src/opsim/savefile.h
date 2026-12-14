// opsim/savefile.h - .OPS save-game container (Game_SaveToFile / Game_LoadFromFile, 1008:6eee/6f7a)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace opsim {

// Optional rebuild section: "HD01", u32 site count, then {i32 site id, u32 count, count x {i16 a,b,level}}.
// Original save sections retain their layouts; the hidden-deposit section is appended to the same .OPS file.
constexpr int kHiddenDepositsSection = 0xf0;

// File = "SC%03d" version header (1 or 4 accepted by the original), then sections introduced by the
// 7-byte ASCII tag "dcbSC%02x" (FUN_1008_7cfe scans for them; data starts right after the tag).
// v4 section ids: 08 world, 09 36-byte globals, 0a map header, 0c..13 the eight world lists, 17 two lists.
struct SaveSection { int id; size_t dataOffset; size_t dataSize; };

struct SaveFile {
    int version = 0;
    std::string bytes;
    std::vector<SaveSection> sections;
    bool open(const std::string& path, std::string* err = nullptr);
    const SaveSection* find(int id) const;
};

} // namespace opsim
