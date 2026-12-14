// tools/setuparchive.h - the original Sierra Setup files, shared by SetupX64.exe (the 64-bit installer) and
// setupverify (the portable check of its extraction): the SETUP.SOL / RESOURCE.000 archive, its PKWARE DCL
// compressed streams, the SIERRA.INF file list and the OUTPOST.INI opimage= update.  Header-only, C++17, no
// Windows calls, so the portable tools can test it.
//
// Archive format (from SETUP.SOL / RESOURCE.000; every stream checked against C:\SIERRA\OUTPOST, pass 78):
//   "DISK01" then a table of 26-byte records:
//      0..3   "DH91"
//      4..17  file name, NUL terminated (the rest of the 14-byte field is not part of the name)
//     18..21  compressed stream length (u32 LE)
//     22..25  DOS date/time (u32 LE)
//   The table ends with a record named THE_END.  After it come the compressed streams in table order, each a
//   PKWARE Data Compression Library "implode" stream - the original SETUP.EXE links the PKWARE DCL ("PKWARE
//   Data Compression Library(tm)"), and every stream starts 00 06 (literals uncoded, 8 KB request -> the
//   dictionary bits 6 = 4096+... the decoders take dict 4..6).  The declared lengths add up to the archive size.
//
// The bare files of RESOURCE.000 (BLDGBLD.DAT, BLDGOPS.DAT, OUTPOST.EXE, OUTHLP.HLP, TUTOR.OPS, READ.ME,
// 0WSCINIT.MID, MARS.MID, OUTPOST.INI) and the setup engine files of SETUP.SOL (SETUP.EXE, SETUP32.EXE,
// SETUPL.DLL, SMACKER*.DLL, EREGLIB.DLL, SETUP.HLP, MIDI*.MID) extract to their original bytes.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace setup {

// ---------------------------------------------------------------- small text helpers ------------------------------------------------
inline std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c + 32); return s; }
inline std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}
inline std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> out; size_t p = 0;
    while (p <= text.size()) {
        size_t q = text.find('\n', p);
        std::string l = text.substr(p, q == std::string::npos ? std::string::npos : q - p);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (q == std::string::npos) { if (p < text.size() || !text.empty()) out.push_back(l); break; }
        out.push_back(l); p = q + 1;
    }
    return out;
}
inline uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// ---------------------------------------------------------------- PKWARE DCL "explode" ---------------------------------------------
// A port of Mark Adler's blast.c (zlib/contrib/blast, public domain; the format notes are Ben Rudiak-Gould's).
// Every stream the original installer extracts was decoded with this and compared byte for byte against the
// installed files; setupverify does the same in the regression suite.
namespace dcl {
constexpr int kMaxBits = 13;
struct Huff { short count[kMaxBits + 1]; short symbol[256]; };

inline void construct(Huff& h, const unsigned char* rep, int n) {
    short length[256]; int symbol = 0;
    do { int len = *rep++; int left = (len >> 4) + 1; len &= 15; do { length[symbol++] = (short)len; } while (--left); } while (--n);
    for (int len = 0; len <= kMaxBits; ++len) h.count[len] = 0;
    for (int s = 0; s < symbol; ++s) h.count[length[s]]++;
    short offs[kMaxBits + 1] = {};
    for (int len = 1; len < kMaxBits; ++len) offs[len + 1] = (short)(offs[len] + h.count[len]);
    for (int s = 0; s < symbol; ++s) if (length[s]) h.symbol[offs[length[s]]++] = (short)s;
}
inline const Huff& litCode() {
    static const Huff h = [] { Huff t{}; const unsigned char rep[] = {
        11, 124, 8, 7, 28, 7, 188, 13, 76, 4, 10, 8, 12, 10, 12, 10, 8, 23, 8, 9, 7, 6, 7, 8, 7, 6, 55, 8, 23, 24, 12, 11, 7, 9, 11, 12,
        6, 7, 22, 5, 7, 24, 6, 11, 9, 6, 7, 22, 7, 11, 38, 7, 9, 8, 25, 11, 8, 11, 9, 12, 8, 12, 5, 38, 5, 38, 5, 11, 7, 5, 6, 21, 6, 10,
        53, 8, 7, 24, 10, 27, 44, 253, 253, 253, 252, 252, 252, 13, 12, 45, 12, 45, 12, 61, 12, 45, 44, 173 };
        construct(t, rep, (int)sizeof rep); return t; }();
    return h;
}
inline const Huff& lenCode() {
    static const Huff h = [] { Huff t{}; const unsigned char rep[] = { 2, 35, 36, 53, 38, 23 }; construct(t, rep, (int)sizeof rep); return t; }();
    return h;
}
inline const Huff& distCode() {
    static const Huff h = [] { Huff t{}; const unsigned char rep[] = { 2, 20, 53, 230, 247, 151, 248 }; construct(t, rep, (int)sizeof rep); return t; }();
    return h;
}

struct Reader {
    const uint8_t* in = nullptr; size_t len = 0, pos = 0; int bitbuf = 0, bitcnt = 0;
    bool bits(int need, int& v) {
        int val = bitbuf;
        while (bitcnt < need) {
            if (pos >= len) return false;
            val |= (int)in[pos++] << bitcnt;
            bitcnt += 8;
        }
        bitbuf = val >> need; bitcnt -= need;
        v = val & ((1 << need) - 1);
        return true;
    }
    // returns the symbol, or a negative value on error (-9 bad code / -10 out of input)
    int decode(const Huff& h) {
        int bb = bitbuf, left = bitcnt, code = 0, first = 0, index = 0, ln = 1;
        const short* next = h.count + 1;
        for (;;) {
            while (left > 0) {
                --left;
                code |= (bb & 1) ^ 1; bb >>= 1;
                int count = *next++;
                if (code < first + count) { bitbuf = bb; bitcnt = (bitcnt - ln) & 7; return h.symbol[index + (code - first)]; }
                index += count; first += count; first <<= 1; code <<= 1; ln++;
            }
            left = (kMaxBits + 1) - ln;
            if (left == 0) return -9;
            if (pos >= len) return -10;
            bb = in[pos++];
            if (left > 8) left = 8;
        }
    }
};
} // namespace dcl

// Decompress one PKWARE DCL stream (the first two bytes are its header: literal encoding + dictionary bits).
// `consumed` gets the number of bytes read from `in`; on success the stream's end code has been read.
inline bool explode(const uint8_t* in, size_t len, std::vector<uint8_t>& out, size_t& consumed, std::string& err) {
    static const short base[16] = { 3, 2, 4, 5, 6, 7, 8, 9, 10, 12, 16, 24, 40, 72, 136, 264 };
    static const char extra[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8 };
    dcl::Reader r; r.in = in; r.len = len;
    out.clear();
    int lit = 0, dict = 0;
    if (!r.bits(8, lit) || !r.bits(8, dict)) { err = "short header"; return false; }
    if (lit > 1) { err = "bad literal mode"; return false; }
    if (dict < 4 || dict > 6) { err = "bad dictionary size"; return false; }
    for (;;) {
        int flag = 0; if (!r.bits(1, flag)) { err = "out of input"; return false; }
        if (flag) {
            int sym = r.decode(dcl::lenCode());
            if (sym < 0) { err = sym == -10 ? "out of input" : "bad length code"; return false; }
            int ex = 0; if (!r.bits(extra[sym], ex)) { err = "out of input"; return false; }
            int n = base[sym] + ex;
            if (n == 519) break;                                              // end of stream
            int dsym = (n == 2) ? 2 : dict;
            sym = r.decode(dcl::distCode());
            if (sym < 0) { err = sym == -10 ? "out of input" : "bad distance code"; return false; }
            int d = 0; if (!r.bits(dsym, d)) { err = "out of input"; return false; }
            size_t dist = ((size_t)sym << dsym) + (size_t)d + 1;
            if (dist > out.size()) { err = "distance too far back"; return false; }
            for (int i = 0; i < n; ++i) out.push_back(out[out.size() - dist]);
        } else {
            int sym = 0;
            if (lit) { sym = r.decode(dcl::litCode()); if (sym < 0) { err = sym == -10 ? "out of input" : "bad literal code"; return false; } }
            else if (!r.bits(8, sym)) { err = "out of input"; return false; }
            out.push_back((uint8_t)sym);
        }
    }
    consumed = r.pos;
    return true;
}

// ---------------------------------------------------------------- archive table -----------------------------------------------------
struct ArchiveEntry {
    std::string name;
    uint32_t clen = 0;          // compressed stream length
    uint32_t dtime = 0;         // DOS date/time field (not used)
    size_t offset = 0;          // stream offset in the archive file
    size_t outSize = 0;         // decompressed size (known after extraction; 0 before)
};

// Parse the "DISK01" table.  `entries` gets the records in order (THE_END omitted), `dataStart` the first stream.
inline bool parseArchive(const std::vector<uint8_t>& file, std::vector<ArchiveEntry>& entries, size_t& dataStart, std::string& err) {
    entries.clear(); dataStart = 0;
    if (file.size() < 6 + 26 || std::memcmp(file.data(), "DISK01", 6) != 0) { err = "not a Sierra setup archive (no DISK01 header)"; return false; }
    size_t p = 6;
    for (;;) {
        if (p + 26 > file.size()) { err = "archive table runs past the end"; return false; }
        const uint8_t* rec = file.data() + p;
        if (std::memcmp(rec, "DH9", 3) != 0) { err = "bad archive record magic"; return false; }
        std::string name; for (int i = 4; i < 18 && rec[i]; ++i) name.push_back((char)rec[i]);
        ArchiveEntry e; e.name = name; e.clen = le32(rec + 18); e.dtime = le32(rec + 22);
        p += 26;
        if (name == "THE_END") break;
        if (name.empty()) { err = "archive record without a name"; return false; }
        entries.push_back(e);
    }
    dataStart = p;
    size_t off = dataStart;
    for (auto& e : entries) { e.offset = off; off += e.clen; }
    if (off != file.size()) { err = "archive stream lengths do not add up to the file size"; return false; }
    return true;
}

// Extract one entry (stream offset/length are already in the entry).
inline bool extractEntry(const std::vector<uint8_t>& file, const ArchiveEntry& e, std::vector<uint8_t>& out, std::string& err) {
    if (e.offset + e.clen > file.size()) { err = "entry past the end of the archive"; return false; }
    size_t used = 0;
    if (!explode(file.data() + e.offset, e.clen, out, used, err)) { err = e.name + ": " + err; return false; }
    return true;
}

// ---------------------------------------------------------------- SIERRA.INF ---------------------------------------------------------
struct InfFile {
    std::string name;           // as listed, e.g. "BLDGBLD.DAT" or "*SYSTEMDIR\\AAPLAY.DLL"
    std::string archive;        // which archive it lives in, e.g. "RESOURCE.000"
    uint32_t size = 0;          // size of the extracted file
    bool system = false;        // *SYSTEMDIR\\ / *WINDOWSDIR\\ entry: the original setup put those 16-bit drivers into Windows
    std::string destName() const { size_t s = name.find_last_of("\\/"); return system ? name.substr(s == std::string::npos ? 0 : s + 1) : name; }
};

// Parse the [Files] section of a SIERRA.INF: NAME,ARCHIVE,SIZE,FLAG per line.
inline std::vector<InfFile> parseInfFiles(const std::string& text) {
    std::vector<InfFile> out; bool inFiles = false;
    for (const std::string& raw : splitLines(text)) {
        std::string line = trim(raw);
        if (line.empty() || line[0] == ';') continue;
        if (line.front() == '[') { inFiles = lower(line) == "[files]"; continue; }
        if (!inFiles) continue;
        std::vector<std::string> f; size_t p = 0;
        while (p <= line.size()) { size_t q = line.find(',', p); f.push_back(trim(line.substr(p, q == std::string::npos ? std::string::npos : q - p))); if (q == std::string::npos) break; p = q + 1; }
        if (f.size() < 2 || f[0].empty()) continue;
        InfFile e; e.name = f[0]; e.archive = f[1];
        e.size = f.size() > 2 ? (uint32_t)strtoul(f[2].c_str(), nullptr, 10) : 0;
        e.system = !e.name.empty() && e.name[0] == '*';
        out.push_back(e);
    }
    return out;
}

// Parse the first name of [Archives] (RESOURCE.000,1,0,1).
inline std::string parseInfArchive(const std::string& text) {
    bool inArchives = false;
    for (const std::string& raw : splitLines(text)) {
        std::string line = trim(raw);
        if (line.empty() || line[0] == ';') continue;
        if (line.front() == '[') { inArchives = lower(line) == "[archives]"; continue; }
        if (!inArchives) continue;
        size_t q = line.find(',');
        return trim(line.substr(0, q));
    }
    return "";
}

// What the original setup wrote at the end of the installed SIERRA.INF: its own location (for a later run of
// SETUP.EXE).  The extracted originals' copy has no [Misc] section; C:\SIERRA\OUTPOST\SIERRA.INF has it.
inline std::string infWithSourceDir(const std::string& text, const std::string& sourceDir) {
    std::string s = text; while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    std::string dir = sourceDir; if (!dir.empty() && dir.back() != '\\' && dir.back() != '/') dir += '\\';
    return s + "\r\n[Misc]\r\nSourceDir=" + dir + "\r\n";
}

// ---------------------------------------------------------------- OUTPOST.INI --------------------------------------------------------
// opimage= of an INI text ("" when there is none)
inline std::string iniOpimage(const std::string& ini) {
    for (const std::string& raw : splitLines(ini)) {
        std::string t = trim(raw);
        if (lower(t.substr(0, 8)) == "opimage=") return trim(t.substr(8));
    }
    return "";
}

// Set general/opimage (like the setup's ADDTOINI outpost.ini,general,opimage,...): replace an existing opimage=
// line, else add one under [general], else put [general] + opimage= at the top; the other lines stay.
inline std::string setIniOpimage(const std::string& ini, const std::string& value) {
    std::vector<std::string> lines = splitLines(ini);
    while (!lines.empty() && trim(lines.back()).empty()) lines.pop_back();
    int general = -1; bool haveOpimage = false;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::string t = trim(lines[i]);
        if (lower(t.substr(0, 8)) == "opimage=") { lines[i] = "opimage=" + value; haveOpimage = true; break; }
        if (general < 0 && lower(t) == "[general]") general = (int)i;
    }
    if (!haveOpimage) {
        if (general >= 0) lines.insert(lines.begin() + general + 1, "opimage=" + value);
        else { lines.insert(lines.begin(), "opimage=" + value); lines.insert(lines.begin(), "[general]"); }
    }
    std::string out;
    for (const auto& l : lines) out += l + "\r\n";
    return out;
}

// "C:\SIERRA" -> "C:\SIERRA\bitmaps;C:\SIERRA\videos;C:\SIERRA\music" (the original setup's value named the
// CD's bitmaps/videos/music folders; with the folders copied next to OUTPOST the same three names point at the
// install root).
inline std::string opimageValue(const std::string& destRoot) {
    std::string d = destRoot;
    while (!d.empty() && (d.back() == '\\' || d.back() == '/')) d.pop_back();
    return d + "\\bitmaps;" + d + "\\videos;" + d + "\\music";
}

} // namespace setup
