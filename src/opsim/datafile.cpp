#include "datafile.h"
#include <cctype>
#include <fstream>
#include <sstream>

namespace opsim {

std::string decodeObfuscatedText(const std::string& raw) {
    std::string out(raw);
    for (char& c : out) {
        unsigned char u = (unsigned char)c;
        if (u >= 0x80) c = (char)(u - 0x80);   // inverse of: if (!iscntrl(c)) c += 0x80
    }
    return out;
}

static bool readFile(const std::string& path, std::string& data) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf(); data = ss.str();
    return true;
}

// Mirrors BldgBuildRec_ParseLine / BldgOpsRec_ParseLine: strtok(",") over the line, quoted tokens are
// the name (not stored in the original), numeric tokens fill slot i in order.
static void parseLine(const std::string& line, std::string& name, std::vector<long>& nums) {
    std::string tok; nums.clear(); name.clear();
    std::istringstream ss(line);
    while (std::getline(ss, tok, ',')) {
        if (tok.empty()) continue;
        if (tok[0] == '"') { name = tok.substr(1, tok.find('"', 1) - 1); continue; }
        nums.push_back(std::strtol(tok.c_str(), nullptr, 10));
    }
}

int BldgTables::typeIdOf(const std::string& n) const {
    for (size_t i = 0; i < names.size(); ++i) if (names[i] == n) return (int)i;
    return -1;
}

bool loadBldgTables(const std::string& dir, BldgTables& t, std::string* err) {
    std::string raw;
    for (int which = 0; which < 2; ++which) {
        const char* fn = which == 0 ? "BLDGBLD.DAT" : "BLDGOPS.DAT";
        if (!readFile(dir + "/" + fn, raw)) { if (err) *err = std::string("cannot open ") + fn; return false; }
        std::istringstream ss(decodeObfuscatedText(raw));
        std::string line, name; std::vector<long> v; int row = 0;
        while (std::getline(ss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            parseLine(line, name, v);
            if (which == 0) {
                t.names.push_back(name);
                BldgBuildRec r;
                for (int i = 0; i < 37 && i < (int)v.size(); ++i) r.cost[i] = (int32_t)v[i];
                if (v.size() > 37) r.buildTurns = (int16_t)v[37];
                if (v.size() > 38) r.col38 = (int16_t)v[38];
                t.build.push_back(r);
            } else {
                BldgOpsRec r;
                for (int i = 0; i < 37 && i < (int)v.size(); ++i) r.ops[i] = (int32_t)v[i];
                int16_t* sh[8] = { &r.morale, &r.col38, &r.col39, &r.col40, &r.col41, &r.col42, &r.col43, &r.col44 };
                for (int i = 0; i < 8 && 37 + i < (int)v.size(); ++i) *sh[i] = (int16_t)v[37 + i];
                t.ops.push_back(r);
                if (row < (int)t.names.size() && t.names[row] != name && err) *err = "row name mismatch at " + std::to_string(row);
            }
            ++row;
        }
    }
    if (t.build.size() != t.ops.size()) { if (err) *err = "row count mismatch between BLDGBLD and BLDGOPS"; return false; }
    return true;
}

} // namespace opsim
