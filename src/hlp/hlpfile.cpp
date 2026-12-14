// hlp/hlpfile.cpp - WinHelp 3.1 reader (see hlpfile.h). Layout follows the published HLP format descriptions
// (Manfred Winterhoff's helpfile.txt / helpdeco); checked against OUTHLP.HLP with tools/hlpdump.
#include "hlpfile.h"
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace hlp {
namespace {

uint16_t u16(const std::string& s, size_t o) { return o + 2 <= s.size() ? (uint16_t)((uint8_t)s[o] | (uint8_t)s[o + 1] << 8) : 0; }
int16_t s16(const std::string& s, size_t o) { return (int16_t)u16(s, o); }
uint32_t u32(const std::string& s, size_t o) { return o + 4 <= s.size() ? (uint32_t)u16(s, o) | (uint32_t)u16(s, o + 2) << 16 : 0; }

// compressed integers (helpfile.txt "scanword/scanint/scanlong")
struct Reader {
    const std::string& s; size_t p;
    bool ok() const { return p < s.size(); }
    uint8_t byte() { return p < s.size() ? (uint8_t)s[p++] : 0; }
    uint16_t word() { uint16_t v = u16(s, p); p += 2; return v; }
    uint32_t dword() { uint32_t v = u32(s, p); p += 4; return v; }
    unsigned cword() { uint8_t b = p < s.size() ? (uint8_t)s[p] : 0; if (b & 1) { unsigned v = word(); return v >> 1; } p++; return b >> 1; }          // compressed unsigned short
    int cint() { uint8_t b = p < s.size() ? (uint8_t)s[p] : 0; if (b & 1) { int v = (int)(word() >> 1); return v - 0x4000; } p++; return (int)(b >> 1) - 0x40; }   // compressed signed short
    uint32_t clong() { uint16_t w = u16(s, p); if (w & 1) { uint32_t v = dword(); return v >> 1; } p += 2; return w >> 1; }                            // compressed unsigned long
    int32_t cslong() { uint16_t w = u16(s, p); if (w & 1) { uint32_t v = dword(); return (int32_t)(v >> 1) - 0x40000000; } p += 2; return (int32_t)(w >> 1) - 0x4000; }
    std::string cstr() { std::string r; while (p < s.size() && s[p]) r += s[p++]; p++; return r; }
};

} // namespace

std::string lz77(const uint8_t* p, size_t n, size_t maxOut) {
    std::string out; size_t i = 0;
    while (i < n && out.size() < maxOut) {
        uint8_t flags = p[i++];
        for (int bit = 0; bit < 8 && i < n && out.size() < maxOut; ++bit) {
            if (flags & (1 << bit)) {
                if (i + 1 >= n) { i = n; break; }
                unsigned w = p[i] | p[i + 1] << 8; i += 2;
                size_t len = (w >> 12) + 3, dist = (w & 0x0fff) + 1;
                for (size_t k = 0; k < len; ++k) out += dist <= out.size() ? out[out.size() - dist] : ' ';
            } else out += (char)p[i++];
        }
    }
    return out;
}

bool File::open(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary); if (!f) { if (err) *err = "cannot open " + path; return false; }
    data_.assign(std::istreambuf_iterator<char>(f), {});
    if (u32(data_, 0) != 0x00035f3f) { if (err) *err = "not a WinHelp file"; return false; }
    uint32_t dirStart = u32(data_, 4);
    // the directory: an internal file whose content is a B+ tree of (name, offset)
    std::string dir = data_.size() > dirStart + 9 ? data_.substr(dirStart + 9, u32(data_, dirStart + 4)) : std::string();
    std::vector<std::string> leaves; int es = 0;
    if (!readBtreeLeaves(dir, leaves, es)) { if (err) *err = "bad directory"; return false; }
    for (auto& page : leaves) {
        int n = s16(page, 2); Reader r{ page, 8 };
        for (int i = 0; i < n && r.ok(); ++i) { std::string name = r.cstr(); uint32_t off = r.dword(); dir_[name] = off; }
    }
    std::string d;
    if (internalFile("|SYSTEM", d)) readSystem(d);
    if (internalFile("|Phrases", d)) readPhrases(d);
    if (internalFile("|FONT", d)) readFonts(d);
    if (internalFile("|CONTEXT", d)) readContext(d);
    if (internalFile("|CTXOMAP", d)) readCtxomap(d);
    if (internalFile("|TOPIC", d)) readTopics(d);
    if (topics_.empty()) { if (err) *err = "no topics"; return false; }
    return true;
}

bool File::internalFile(const std::string& name, std::string& out) const {
    auto it = dir_.find(name); if (it == dir_.end()) return false;
    uint32_t off = it->second; if (off + 9 > data_.size()) return false;
    uint32_t used = u32(data_, off + 4);
    out = data_.substr(off + 9, used); return true;
}

// B+ tree (BTREEHEADER, 38 bytes): magic 0x293b, flags, page size, structure[16], 0, page splits, root page, -1,
// total pages, levels, total entries. Index pages: {unused, n, first child}; leaf pages: {unused, n, prev, next}.
bool File::readBtreeLeaves(const std::string& d, std::vector<std::string>& leaves, int& entrySize) const {
    entrySize = 0;
    if (d.size() < 38 || u16(d, 0) != 0x293b) return false;
    int pageSize = u16(d, 4), root = s16(d, 26), levels = s16(d, 32);
    auto page = [&](int n) { size_t o = 38 + (size_t)n * pageSize; return o + pageSize <= d.size() ? d.substr(o, pageSize) : std::string(); };
    int cur = root;
    for (int l = 1; l < levels; ++l) { std::string pg = page(cur); if (pg.empty()) return false; cur = s16(pg, 4); }
    for (int guard = 0; cur != -1 && guard < 65536; ++guard) { std::string pg = page(cur); if (pg.empty()) return false; leaves.push_back(pg); cur = s16(pg, 6); }
    return true;
}

void File::readSystem(const std::string& d) {
    minor_ = u16(d, 2); int flags = u16(d, 10);
    if (minor_ <= 16) { title_ = Reader{ d, 12 }.cstr(); lz_ = false; blockSize_ = 2048; return; }
    lz_ = flags == 4 || flags == 8; blockSize_ = flags == 8 ? 2048 : 4096;
    size_t p = 12;
    while (p + 4 <= d.size()) {
        int type = u16(d, p), size = u16(d, p + 2); std::string rec = d.substr(p + 4, size); p += 4 + size;
        if (type == 1) title_ = Reader{ rec, 0 }.cstr();
        else if (type == 3 && rec.size() >= 4) { contents_ = u32(rec, 0); hasContents_ = true; }
    }
}

// |Phrases (3.1): count, 0x0100, [decompressed size if LZ77], offsets[count+1] (from the offset table), phrase text
void File::readPhrases(const std::string& d) {
    int n = u16(d, 0); size_t hdr = 4; uint32_t dsize = 0;
    if (lz_ && minor_ > 16) { dsize = u32(d, 4); hdr = 8; }
    std::string table = d.substr(hdr, (size_t)(n + 1) * 2);
    std::string text = d.substr(hdr + (n + 1) * 2);
    if (lz_ && minor_ > 16) text = lz77((const uint8_t*)text.data(), text.size(), dsize);
    std::string all = table + text;
    for (int i = 0; i < n; ++i) { size_t a = u16(table, i * 2), b = u16(table, i * 2 + 2); phrases_.push_back(a <= b && b <= all.size() ? all.substr(a, b - a) : std::string()); }
}

std::string File::expandPhrases(const std::string& in, size_t outLen) const {
    if (in.size() >= outLen || phrases_.empty()) return in;
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        uint8_t c = (uint8_t)in[i];
        if (c > 0 && c < 0x10 && i + 1 < in.size()) {
            unsigned code = 256 * (c - 1) + (uint8_t)in[++i];
            unsigned idx = code / 2; if (idx < phrases_.size()) out += phrases_[idx];
            if (code & 1) out += ' ';
        } else out += (char)c;
    }
    return out;
}

// |FONT (3.1): {facenames, descriptors, facename offset, descriptor offset}; descriptors are 11 bytes:
// attributes, half points, family, facename index (short), foreground RGB, background RGB
void File::readFonts(const std::string& d) {
    int nf = u16(d, 0), nd = u16(d, 2), fo = u16(d, 4), dof = u16(d, 6);
    int flen = nf ? (dof - fo) / nf : 20; std::vector<std::string> faces;
    for (int i = 0; i < nf; ++i) { std::string s = d.substr(fo + i * flen, flen); faces.push_back(s.c_str()); }
    for (int i = 0; i < nd; ++i) {
        size_t o = dof + (size_t)i * 11; if (o + 11 > d.size()) break;
        Font f; uint8_t a = (uint8_t)d[o]; f.bold = a & 1; f.italic = a & 2; f.underline = a & 4; f.strike = a & 8;
        f.halfPoints = (uint8_t)d[o + 1]; f.family = (uint8_t)d[o + 2]; int fi = u16(d, o + 3);
        f.face = fi < (int)faces.size() ? faces[fi] : "Arial";
        f.color = (uint8_t)d[o + 5] | (uint8_t)d[o + 6] << 8 | (uint8_t)d[o + 7] << 16;
        fonts_.push_back(f);
    }
}

void File::readContext(const std::string& d) {
    std::vector<std::string> leaves; int es;
    if (!readBtreeLeaves(d, leaves, es)) return;
    for (auto& pg : leaves) { int n = s16(pg, 2); for (int i = 0; i < n; ++i) context_[u32(pg, 8 + i * 8)] = u32(pg, 12 + i * 8); }
}
void File::readCtxomap(const std::string& d) {
    int n = u16(d, 0); for (int i = 0; i < n; ++i) ctxomap_[u32(d, 2 + i * 8)] = u32(d, 6 + i * 8);
}

// |TOPIC: blocks of blockSize_ bytes {last link, first link, last topic header} + data (LZ77: up to 16 KB). TOPICPOS =
// block * 0x4000 + offset (the 12-byte header counted); TOPICOFFSET = block * 0x8000 + characters so far in the block.
void File::readTopics(const std::string& d) {
    const size_t span = lz_ ? 0x4000 : (size_t)blockSize_;
    size_t nblocks = (d.size() + blockSize_ - 1) / blockSize_;
    std::string flat; std::vector<size_t> start(nblocks + 1, 0);
    for (size_t b = 0; b < nblocks; ++b) {
        start[b] = flat.size();
        size_t o = b * blockSize_ + 12, n = std::min(d.size(), (b + 1) * blockSize_) - std::min(d.size(), o);
        if (o >= d.size()) break;
        std::string blk = lz_ ? lz77((const uint8_t*)d.data() + o, n, span - 12) : d.substr(o, n);
        if (blk.size() < span - 12 && b + 1 < nblocks) blk.resize(span - 12, '\0');   // keep TOPICPOS arithmetic exact
        flat += blk;
    }
    start[nblocks] = flat.size();
    auto toFlat = [&](uint32_t pos) -> size_t { size_t b = pos / span, off = pos % span; if (b >= nblocks || off < 12) return SIZE_MAX; return start[b] + off - 12; };
    uint32_t pos = u32(d, 4);                                        // first block's first link
    uint32_t charBlock = 0xffffffff, chars = 0; Topic* cur = nullptr; int guard = 0;
    uint32_t nsStart = 0xffffffff, nsEnd = 0xffffffff;                // the topic's non-scrolling region [NonScroll, Scroll)
    while (pos != 0xffffffff && guard++ < 200000) {
        size_t fo = toFlat(pos); if (fo == SIZE_MAX || fo + 21 > flat.size()) break;
        uint32_t blockSize = u32(flat, fo), dataLen2 = u32(flat, fo + 4), next = u32(flat, fo + 12), dataLen1 = u32(flat, fo + 16);
        uint8_t type = (uint8_t)flat[fo + 20];
        if (blockSize < 21 || dataLen1 < 21 || dataLen1 > blockSize || fo + blockSize > flat.size()) break;
        std::string ld1 = flat.substr(fo + 21, dataLen1 - 21), ld2raw = flat.substr(fo + dataLen1, blockSize - dataLen1);
        std::string ld2 = expandPhrases(ld2raw, dataLen2);
        uint32_t blk = pos / span; if (blk != charBlock) { charBlock = blk; chars = 0; }
        uint32_t toff = blk * 0x8000 + chars;
        if (type == 2) {                                             // topic header
            topics_.push_back(Topic()); cur = &topics_.back(); cur->offset = toff;
            if (ld1.size() >= 12) { cur->browsePrev = u32(ld1, 4); cur->browseNext = u32(ld1, 8); }
            nsStart = ld1.size() >= 24 ? u32(ld1, 16) : 0xffffffff; nsEnd = ld1.size() >= 24 ? u32(ld1, 20) : 0xffffffff;
            cur->title = ld2.c_str();
        } else if ((type == 0x20 || type == 0x23) && cur) {
            bool nonScroll = nsStart != 0xffffffff && pos >= nsStart && (nsEnd == 0xffffffff || pos < nsEnd);
            if (getenv("HLPDEBUG") && topics_.size() <= 1) { std::fprintf(stderr, "rec %02x ld1:", type); for (unsigned char ch : ld1) std::fprintf(stderr, " %02x", ch); std::fprintf(stderr, "\n  ld2: "); for (char ch : ld2) std::fprintf(stderr, "%c", ch ? ch : '|'); std::fprintf(stderr, "\n"); }
            parseText(ld1, ld2, type == 0x23, type, *cur, nonScroll);
            chars += dataLen2;
        }
        if (next == pos) break;
        pos = next;
    }
}

void File::parseText(const std::string& ld1, const std::string& ld2, bool table, uint8_t, Topic& t, bool nonScroll) {
    Reader r{ ld1, 0 };
    r.clong();                                                       // TopicSize
    r.cword();                                                       // TopicLength
    int cols = 0;
    if (table) { cols = r.byte(); int ttype = r.byte(); if (ttype == 0 || ttype == 2) r.word(); for (int i = 0; i < cols; ++i) { r.word(); r.word(); } }
    size_t tp = 0;                                                   // position in the text (LinkData2)
    auto nextText = [&]() { std::string s; while (tp < ld2.size() && ld2[tp]) s += ld2[tp++]; tp++; return s; };
    for (int guard = 0; r.ok() && guard < 4096; ++guard) {
        Para para; para.nonScroll = nonScroll;
        if (table) { int16_t col = (int16_t)r.word(); if (col == -1) break; para.column = col; r.word(); r.byte(); }
        r.byte(); r.byte();                                          // unknown (0), biased char (0x80)
        r.word();                                                    // id
        unsigned bits = r.word();
        if (bits & 0x0001) r.clong();
        if (bits & 0x0002) para.spaceAbove = r.cint();
        if (bits & 0x0004) para.spaceBelow = r.cint();
        if (bits & 0x0008) para.lineSpacing = r.cint();
        if (bits & 0x0010) para.leftIndent = r.cint();
        if (bits & 0x0020) para.rightIndent = r.cint();
        if (bits & 0x0040) para.firstIndent = r.cint();
        if (bits & 0x0100) { r.byte(); r.word(); }                    // border
        if (bits & 0x0200) { int n = r.cint(); for (int i = 0; i < n; ++i) { unsigned tab = r.cword(); if (tab & 0x4000) r.cword(); para.tabs.push_back(tab & 0x3fff); } }
        if (bits & 0x0400) para.align = 1; else if (bits & 0x0800) para.align = 2;
        int font = 0, link = 0; uint32_t hash = 0; bool byOffset = false;
        auto addText = [&](const std::string& s) { if (s.empty()) return; Run run; run.text = s; run.font = font; run.link = link; run.hash = hash; run.byOffset = byOffset; para.runs.push_back(run); };
        addText(nextText());
        bool endPara = false;
        for (int g2 = 0; r.ok() && g2 < 100000; ++g2) {
            uint8_t c = r.byte();
            if (c == 0xff) { endPara = true; break; }               // end of the paragraph's formatting
            switch (c) {
            case 0x20: r.dword(); break;                            // vfld
            case 0x21: r.word(); break;                             // dtype
            case 0x80: font = r.word(); break;
            case 0x81: { Run b; b.kind = R_LINEBREAK; para.runs.push_back(b); break; }
            case 0x82: t.paras.push_back(para); para.runs.clear(); break;   // end of paragraph (same attributes go on)
            case 0x83: { Run b; b.kind = R_TAB; para.runs.push_back(b); break; }
            case 0x86: case 0x87: case 0x88: {                       // picture: inline / left / right
                uint8_t ptype = r.byte(); int32_t size = r.cslong();
                if (ptype == 0x22) r.cword();                         // number of hotspots
                size_t after = r.p + (size_t)std::max<int32_t>(0, size);
                Run b; b.kind = R_PICTURE; b.pictureAlign = c - 0x86;
                if (ptype == 0x22 || ptype == 0x03) { int embedded = r.word(); int num = r.word(); if (!embedded) b.picture = num; }
                r.p = after; para.runs.push_back(b); break; }
            case 0x89: link = 0; hash = 0; byOffset = false; break;  // end of hotspot
            case 0x8b: addText("\xa0"); break;
            case 0x8c: addText("-"); break;
            case 0xc8: case 0xcc: { int n = r.word(); r.p += n; break; }   // macro
            case 0xe0: case 0xe1: link = c == 0xe0 ? 2 : 1; hash = r.dword(); byOffset = true; break;   // to a topic offset (3.0)
            case 0xe2: case 0xe3: case 0xe6: case 0xe7: link = (c & 1) ? 1 : 2; hash = r.dword(); break;
            case 0xea: case 0xeb: case 0xee: case 0xef: { int n = r.word(); size_t after = r.p + n; uint8_t ty = r.byte(); link = (c & 1) ? 1 : 2; hash = r.dword(); (void)ty; r.p = after; break; }
            default: break;
            }
            addText(nextText());
        }
        if (!para.runs.empty()) t.paras.push_back(para);
        if (!table && endPara) break;
        if (!table) break;
    }
}

int File::contentsTopic() const { if (hasContents_) { int i = topicByOffset(contents_); if (i >= 0) return i; } return 0; }
int File::topicByOffset(uint32_t off) const {
    int best = -1; for (size_t i = 0; i < topics_.size(); ++i) if (topics_[i].offset <= off && (best < 0 || topics_[i].offset >= topics_[best].offset)) best = (int)i;
    return best;
}
int File::topicByHash(uint32_t h) const {
    auto it = context_.find(h); return it == context_.end() ? -1 : topicByOffset(it->second);
}
int File::topicByContextId(uint32_t id) const { auto it = ctxomap_.find(id); return it == ctxomap_.end() ? -1 : topicByOffset(it->second); }

// |bmN: SHG/MRB ("lp"/"lP") with the first picture: type 5 (DDB) / 6 (DIB), packing 0 none, 1 RLE, 2 LZ77, 3 LZ77+RLE
const Picture* File::picture(int n) {
    auto it = pictures_.find(n); if (it != pictures_.end()) return it->second.ok ? &it->second : nullptr;
    Picture& pic = pictures_[n]; std::string d;
    if (!internalFile("|bm" + std::to_string(n), d) && !internalFile("bm" + std::to_string(n), d)) return nullptr;
    uint16_t magic = u16(d, 0); if (magic != 0x506c && magic != 0x706c) return nullptr;
    size_t po = u32(d, 4); Reader r{ d, po };
    int ptype = r.byte(), packing = r.byte();
    if (ptype == 8) {                                                   // metafile: mapping mode, width, height, sizes, offsets
        pic.mapMode = (int)r.cword(); pic.mfW = r.word(); pic.mfH = r.word();
        uint32_t dsize = r.clong(), csize = r.clong(); r.clong(); uint32_t coff = r.dword(); r.dword();
        std::string raw = d.substr(po + coff, csize);
        if (packing == 2 || packing == 3) raw = lz77((const uint8_t*)raw.data(), raw.size(), dsize ? dsize : SIZE_MAX);
        if (packing == 1 || packing == 3) { std::string o; for (size_t i = 0; i < raw.size();) { uint8_t c = (uint8_t)raw[i++]; if (c & 0x80) { size_t k = c & 0x7f; o.append(raw, i, k); i += k; } else if (i < raw.size()) o.append(c, raw[i++]); } raw = o; }
        pic.wmf = raw; pic.metafile = true; pic.ok = !raw.empty();
        // a metafile that is just one StretchDIB (0x0f43) / DIBStretchBlt (0x0b41) record: take the DIB itself
        for (size_t o = 18; o + 6 <= raw.size();) {
            uint32_t sz = u32(raw, o); uint16_t fn = u16(raw, o + 4); if (!sz) break;
            if (fn == 0x0f43 || fn == 0x0b41) {
                size_t dib = o + 6 + (fn == 0x0f43 ? 22 : 20);
                int bw = (int)u32(raw, dib + 4), bh = (int)(int32_t)u32(raw, dib + 8), bpp = u16(raw, dib + 14); uint32_t comp = u32(raw, dib + 16), used = u32(raw, dib + 32);
                if (comp == 0 && (bpp == 1 || bpp == 4 || bpp == 8) && bw > 0 && bw <= 4096 && bh != 0 && std::abs(bh) <= 4096) {
                    int ncol = used ? (int)used : 1 << bpp; size_t pix = dib + u32(raw, dib) + (size_t)ncol * 4, stride = (((size_t)bw * bpp + 31) / 32) * 4;
                    int ah = std::abs(bh); Picture q; q.w = bw; q.h = ah; q.px.assign((size_t)bw * ah, 0);
                    for (int i = 0; i < ncol && i < 256; ++i) q.pal[i] = u32(raw, dib + u32(raw, dib) + i * 4);
                    for (int y = 0; y < ah; ++y) { size_t row = pix + (size_t)(bh > 0 ? ah - 1 - y : y) * stride;
                        for (int x = 0; x < bw; ++x) { size_t bit = (size_t)x * bpp, b = row + bit / 8; uint8_t v = b < raw.size() ? (uint8_t)raw[b] : 0;
                            q.px[(size_t)y * bw + x] = bpp == 8 ? v : bpp == 4 ? ((x & 1) ? v & 15 : v >> 4) : ((v >> (7 - (x & 7))) & 1); } }
                    q.ok = true; pic = q;
                }
                break;
            }
            o += (size_t)sz * 2;
        }
        return pic.ok ? &pic : nullptr;
    }
    if (ptype != 5 && ptype != 6) return nullptr;
    r.clong(); r.clong(); r.cword(); int bpp = r.cword();
    int w = (int)r.clong(), h = (int)r.clong(); uint32_t used = r.clong(); r.clong();
    uint32_t csize = r.clong(); r.clong(); uint32_t coff = r.dword(); r.dword();
    uint32_t pal[256] = {}; int ncol = bpp <= 8 ? (used ? (int)used : 1 << bpp) : 0;
    if (ptype == 6) for (int i = 0; i < ncol && i < 256; ++i) pal[i] = r.dword();
    else { pal[0] = 0x000000; pal[1] = 0xffffff; }
    std::string raw = d.substr(po + coff, csize);
    auto rle = [](const std::string& in) { std::string o; for (size_t i = 0; i < in.size();) { uint8_t c = (uint8_t)in[i++]; if (c & 0x80) { size_t k = c & 0x7f; o.append(in, i, k); i += k; } else if (i < in.size()) { o.append(c, in[i++]); } } return o; };
    if (packing == 2 || packing == 3) raw = lz77((const uint8_t*)raw.data(), raw.size());
    if (packing == 1 || packing == 3) raw = rle(raw);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096 || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24)) return nullptr;
    size_t stride = ptype == 6 ? (((size_t)w * bpp + 31) / 32) * 4 : (((size_t)w * bpp + 15) / 16) * 2;   // DIB: 4-byte rows, DDB: 2-byte rows
    pic.w = w; pic.h = h; pic.px.assign((size_t)w * h, 0); std::memcpy(pic.pal, pal, sizeof pal);
    if (bpp == 24) { pic.px.clear(); return nullptr; }
    for (int y = 0; y < h; ++y) {
        size_t row = ptype == 6 ? (size_t)(h - 1 - y) * stride : (size_t)y * stride;   // DIBs are bottom-up
        for (int x = 0; x < w; ++x) {
            size_t bit = (size_t)x * bpp, o = row + bit / 8; uint8_t v = o < raw.size() ? (uint8_t)raw[o] : 0;
            uint8_t idx = bpp == 8 ? v : bpp == 4 ? ((x & 1) ? v & 15 : v >> 4) : ((v >> (7 - (x & 7))) & 1);
            pic.px[(size_t)y * w + x] = idx;
        }
    }
    pic.ok = true; return &pic;
}

} // namespace hlp
