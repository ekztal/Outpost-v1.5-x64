#include "savefile.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace opsim {

bool SaveFile::open(const std::string& path, std::string* err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    std::ostringstream ss; ss << f.rdbuf(); bytes = ss.str();
    if (bytes.size() < 5 || bytes.compare(0, 2, "SC") != 0) { if (err) *err = "not an Outpost save (no SC header)"; return false; }
    version = std::atoi(bytes.substr(2, 3).c_str());
    sections.clear();
    const char* tag = "dcbSC";
    size_t pos = 0;
    while ((pos = bytes.find(tag, pos)) != std::string::npos) {
        if (pos + 7 > bytes.size()) break;
        int id = (int)std::strtol(bytes.substr(pos + 5, 2).c_str(), nullptr, 16);
        if (!sections.empty()) sections.back().dataSize = pos - sections.back().dataOffset;
        sections.push_back({ id, pos + 7, 0 });
        pos += 7;
    }
    if (!sections.empty()) sections.back().dataSize = bytes.size() - sections.back().dataOffset;
    return true;
}

const SaveSection* SaveFile::find(int id) const {
    for (auto& s : sections) if (s.id == id) return &s;
    return nullptr;
}

} // namespace opsim
