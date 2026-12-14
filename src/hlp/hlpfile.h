// hlp/hlpfile.h - reader for WinHelp 3.1 .HLP files (the game's OUTHLP.HLP), so the rebuild can show its help on
// Windows versions without WinHlp32. Internal file system (B+ tree directory), |SYSTEM, |Phrases, |TOPIC (LZ77 blocks,
// topic links, paragraph records), |FONT, |CONTEXT, |CTXOMAP and |bmN pictures (SHG/MRB).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace hlp {

struct Font { std::string face; int halfPoints = 20; int family = 0; bool bold = false, italic = false, underline = false, strike = false; uint32_t color = 0; };

struct Picture {                       // a decoded |bmN picture (first image of the SHG/MRB file)
    int w = 0, h = 0; std::vector<uint8_t> px; uint32_t pal[256] = {}; bool ok = false;   // bitmaps: 8 bpp top-down
    bool metafile = false; std::string wmf; int mapMode = 0, mfW = 0, mfH = 0;           // type 8: Windows metafile records, extent in mapMode units
};

enum RunKind { R_TEXT, R_LINEBREAK, R_TAB, R_PICTURE };
struct Run {
    RunKind kind = R_TEXT; std::string text; int font = 0;
    int link = 0;                      // 0 none, 1 jump, 2 popup
    uint32_t hash = 0;                 // context hash of the link target (or a topic offset when byOffset)
    bool byOffset = false;             // 0xE0 / 0xE1 links (WinHelp 3.0 style) carry a topic offset
    int picture = -1, pictureAlign = 0;   // |bmN number; 0 inline (bmc), 1 left (bml), 2 right (bmr)
};
struct Para {
    std::vector<Run> runs;
    int spaceAbove = 0, spaceBelow = 0, lineSpacing = 0, leftIndent = 0, rightIndent = 0, firstIndent = 0;   // twips
    int align = 0;                     // 0 left, 1 right, 2 centre
    bool nonScroll = false;
    std::vector<int> tabs;             // twips
    int column = -1;                   // table cell column (record 0x23), -1 otherwise
};
struct Topic { uint32_t offset = 0; std::string title; std::vector<Para> paras; uint32_t browsePrev = 0xffffffff, browseNext = 0xffffffff; };

class File {
public:
    bool open(const std::string& path, std::string* err = nullptr);
    const std::string& title() const { return title_; }
    size_t topicCount() const { return topics_.size(); }
    const Topic& topic(size_t i) const { return topics_[i]; }
    int contentsTopic() const;                                // |SYSTEM CONTENTS, else the first topic
    int topicByOffset(uint32_t topicOffset) const;            // the topic that contains the offset
    int topicByHash(uint32_t hash) const;                     // |CONTEXT
    int topicForRun(const Run& r) const { return r.byOffset ? topicByOffset(r.hash) : topicByHash(r.hash); }
    int topicByContextId(uint32_t mapId) const;               // |CTXOMAP (WinHelp HELP_CONTEXT)
    const std::vector<Font>& fonts() const { return fonts_; }
    const Picture* picture(int n);                            // |bmN, decoded on first use
    std::vector<std::string> fileNames() const { std::vector<std::string> v; for (auto& e : dir_) v.push_back(e.first); return v; }
private:
    bool internalFile(const std::string& name, std::string& out) const;
    bool readBtreeLeaves(const std::string& data, std::vector<std::string>& leafEntries, int& entrySize) const;
    void readSystem(const std::string& d);
    void readPhrases(const std::string& d);
    void readFonts(const std::string& d);
    void readTopics(const std::string& d);
    void readContext(const std::string& d);
    void readCtxomap(const std::string& d);
    void parseText(const std::string& ld1, const std::string& ld2, bool table, uint8_t recType, Topic& t, bool nonScroll);
    std::string expandPhrases(const std::string& in, size_t outLen) const;

    std::string data_, title_;
    std::map<std::string, uint32_t> dir_;
    int minor_ = 0; bool lz_ = false; int blockSize_ = 4096; uint32_t contents_ = 0xffffffff; bool hasContents_ = false;
    std::vector<std::string> phrases_;
    std::vector<Font> fonts_;
    std::vector<Topic> topics_;
    std::map<uint32_t, uint32_t> context_;                    // hash -> topic offset
    std::map<uint32_t, uint32_t> ctxomap_;                    // map id -> topic offset
    std::map<int, Picture> pictures_;
};

std::string lz77(const uint8_t* p, size_t n, size_t maxOut = SIZE_MAX);   // WinHelp LZ77 (4 KB window)

} // namespace hlp
