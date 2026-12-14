// opsim/savewriter.cpp - write a World back into the .OPS format (the inverse of World::load).
// Files are written in the version they were loaded from: the original reads v1 saves (TUTOR.OPS is v1), so a
// game started from TUTOR.OPS is saved as v1 with the v1 type-id encodings and the unhandled sections (01-08)
// copied verbatim from the source file. Round trip on TUTOR.OPS is byte-identical (tools/roundtrip.cpp).
#include "world.h"
#include "savewriter.h"
#include <cstring>
#include <fstream>
#include <map>

namespace opsim {

struct ByteWriter {
    std::string out;
    void s16(int16_t v) { out.append(reinterpret_cast<const char*>(&v), 2); }
    void s32(int32_t v) { out.append(reinterpret_cast<const char*>(&v), 4); }
    void raw(const void* p, size_t n) { out.append(reinterpret_cast<const char*>(p), n); }
    void cstr(const std::string& s) { out += s; out += '\0'; }
};

static int16_t unmapTypeV1(int id) {           // inverse of FUN_1008_73ea
    static std::map<int, int> inv;
    if (inv.empty()) for (int i = 128; i >= 0; --i) inv[remapTypeIdV1(i)] = i;
    auto it = inv.find(id); return (int16_t)(it == inv.end() ? id : it->second);
}

static void writeHdr(ByteWriter& w, const ObjHeader& h) { w.s32(h.v4); w.s32(h.v8); }
static void writeHdrList(ByteWriter& w, const ObjHeader& h, const std::vector<int32_t>& l) { writeHdr(w, h); w.s32((int32_t)l.size()); for (auto v : l) w.s32(v); }
static void writeTriple(ByteWriter& w, const Triple& t) { w.s16(t.a); w.s16(t.b); w.s16(t.c); }
static void writeKeyed(ByteWriter& w, const KeyedLongs& k) { w.s16((int16_t)k.e.size()); for (auto& e : k.e) { w.s16(e.first); w.s32(e.second); } }

static void write(ByteWriter& w, const StarSystem& s, int) { writeHdrList(w, s.hdr, s.list0c); w.cstr(s.name); writeTriple(w, s.pos); w.s16((int16_t)s.planetIds.size()); for (auto v : s.planetIds) w.s16(v); }
static void write(ByteWriter& w, const Planet& p, int) {
    writeHdrList(w, p.hdr, p.list0c); w.s16(p.kind); w.cstr(p.name); writeTriple(w, p.pos); w.s16(p.sC); w.s32(p.lE); w.raw(p.blk12, 16);
    w.s16((int16_t)p.siteIds.size()); for (auto v : p.siteIds) w.s16(v); w.s16(p.v14); w.s16(p.v16); w.s16(p.v18); w.s16(p.v1a);
}
static void write(ByteWriter& w, const LandingSite& s, int) {
    writeHdrList(w, s.hdr, s.list0c); w.s16(s.siteIndex); w.s16(s.s2); w.cstr(s.name);
    w.s16((int16_t)s.entries.size()); for (auto& t : s.entries) writeTriple(w, t); writeTriple(w, s.pos); w.s16(s.v1c);
}
static void write(ByteWriter& w, const Colony& c, int version) {
    writeHdr(w, c.hdr);
    if (c.refs0c.dirty) c.refs0c.sort();                   // FUN_1008_7898 writes capacity entries through FUN_1020_c4a8 (sorts when dirty); a list
    w.s32((int32_t)c.refs0c.size());                       // nobody used since loading is written as loaded (see ColonyList::loadSort)
    for (auto& r : c.refs0c.e) { w.s32(r.first); w.s16(r.second); }
    w.s32(c.v10); w.s16(c.v18); w.s16(c.v1a); w.s16(c.v1c); w.s32(c.v1e); w.s16(c.v22); w.s16(c.v24);
    w.raw(c.stock, sizeof c.stock);
    for (const int32_t* blk : { c.blkB, c.blkC }) {
        if (version < 2) { int32_t tmp[21]; for (int i = 0; i < 21; ++i) tmp[i] = blk[remapUnitTypeV1(i)]; w.raw(tmp, sizeof tmp); }   // remap is its own inverse
        else w.raw(blk, 21 * 4);
    }
    w.raw(c.sub.a, sizeof c.sub.a); w.raw(c.sub.b, sizeof c.sub.b); w.raw(c.sub.c, sizeof c.sub.c); w.raw(c.sub.d, sizeof c.sub.d);
    w.s16(c.sub.s1a8); w.s32(c.sub.l1aa);
    if (version >= 2) { w.s32(c.sub.l170); w.s16(c.sub.s1ae); }
    w.cstr(c.name); w.s16(c.v1fe); w.s32(c.colonyId);
    w.s16(c.v204); w.s16(c.v206); w.s16(c.v208); w.s16(c.v20a); w.s16(c.v20c); w.s16(c.v20e);
    if (version >= 2) { w.s16(c.v220); w.s32(c.v222); }
}
static void write(ByteWriter& w, const Shipment& s) {   // Shipment_Save 1038:75ca
    w.s32((int32_t)s.route.size()); for (auto v : s.route) w.s32(v);
    w.s32(s.source); writeKeyed(w, s.load); w.s16(s.res); w.s16(s.product); w.s16(s.luxury); w.s32(s.qty);
    w.s16(s.pos.a); w.s16(s.pos.b); w.s16(s.pos.c); w.s32(s.target); w.s16(s.mp); w.s16(s.trucks); w.s16(s.waiting);
}
static void write(ByteWriter& w, const MonoTrain& t) {   // FUN_1030_b768
    w.s32(t.cell); w.s16(t.pos.a); w.s16(t.pos.b); w.s16(t.pos.c); w.s16(t.dir);
    w.s16((int16_t)t.cargo.size()); for (auto& s : t.cargo) write(w, s);
}
static void write(ByteWriter& w, const MapCell& m, int version) {
    writeHdr(w, m.hdr); writeTriple(w, m.pos); w.s16(m.v12); w.s16(m.v14); w.s32(m.v16);
    w.s32((int32_t)m.list1e.size()); for (auto v : m.list1e) w.s32(v);
    writeKeyed(w, m.m22); writeKeyed(w, m.m26); w.s32(m.tileRef2a);
    if (version < 2) return;
    w.s16(m.v32); w.s16(m.v34); w.s32((int32_t)m.list36.size()); for (auto v : m.list36) w.s32(v);
    for (auto* lst : { &m.items3a, &m.items3e }) { w.s16((int16_t)lst->size()); for (auto& it : *lst) for (int k = 0; k < 5; ++k) w.s16(k < (int)it.size() ? it[k] : 0); }
}
static void write(ByteWriter& w, const ListSixItem& u, int version) { writeHdr(w, u.hdr); w.s16((int16_t)(version < 2 ? remapUnitTypeV1(u.typeId) : u.typeId)); }
static void write(ByteWriter& w, const Tile& t, int version) {
    auto enc = [&](int v) { return version < 2 ? unmapTypeV1(v) : (int16_t)v; };
    w.s16(enc(t.typeId)); writeHdr(w, t.hdr); w.s16(enc(t.bldType)); w.s16(enc(t.type2)); w.s16(enc(t.type3));
    w.s16(t.state); w.s16(t.subState); w.s16(t.w1a);
    int st = t.state == 6 ? t.subState : t.state;
    switch (st) {
        case 1: case 2: case 3: w.s16(t.v14); break;
        case 4: w.s16(t.buildProgress); break;
        case 5: w.s16(t.rt_a4); w.s16((int16_t)(version < 2 ? remapUnitTypeV1(t.rt_a6) : t.rt_a6)); w.s16(t.rt_a8); w.s16(t.rt_aa); w.s16(t.rt_ac); break;
        default: break;
    }
    size_t xi = 0; auto wx = [&](int n) { for (int i = 0; i < n; ++i, ++xi) w.s16(xi < t.extra.size() ? t.extra[xi] : 0); };
    switch (tileExtrasForType(t.typeId)) {
        case TileExtras::NONE: break;
        case TileExtras::ONE_SHORT: wx(1); break;
        case TileExtras::TWO_SHORTS: wx(2); break;
        case TileExtras::ROBODOZE: if (version >= 2) w.s32(t.l20); wx(1); break;
        case TileExtras::ROBODIG: if (version >= 2) w.s32(t.l20); wx(2); break;
        case TileExtras::TEN_BYTES: wx(5); break;
        case TileExtras::LONG_SHORT: wx(3); break;
        case TileExtras::LONG_V2: if (version >= 2) w.s32(t.l20); break;
        case TileExtras::DISMINE: wx(2); if (version >= 2) wx(1); break;
        case TileExtras::FACTORY: case TileExtras::WAREHOUSE:
            if (tileExtrasForType(t.typeId) == TileExtras::FACTORY) wx(1);
            w.s16((int16_t)t.items.size()); for (auto& it : t.items) for (int k = 0; k < 5; ++k) { int16_t v = k < (int)it.size() ? it[k] : 0; if (k == 1 && version < 2) v = (int16_t)remapUnitTypeV1(v); w.s16(v); }
            break;
        case TileExtras::SMELTER: w.s32(t.accA); w.s32(t.accB); writeKeyed(w, t.out); break;
        case TileExtras::ROBOCMD:   // Tile_RoboCmd_x2_vslot3 (1030:d61c)
            for (auto& s : t.robots) { w.s32(s.due); w.s16((int16_t)(version < 2 ? remapUnitTypeV1(s.type) : s.type)); if (version >= 2) { w.s16(s.flag); w.s32(s.l28); } }
            if (version >= 4) w.s16(t.robotsAdopted);
            break;
        case TileExtras::MONOSTATION: if (version >= 2) { w.s16((int16_t)t.waiting.size()); for (auto& s : t.waiting) write(w, s); } break;
    }
}
static void write(ByteWriter& w, const ColonyTech& s, int) {
    writeHdr(w, s.hdr); w.s32((int32_t)s.list0c.size()); for (auto v : s.list0c) w.s32(v);
    w.raw(s.tech, sizeof s.tech); w.raw(s.blk116, sizeof s.blk116); w.raw(s.aiTopics, sizeof s.aiTopics); w.raw(s.turns, sizeof s.turns); w.raw(s.turnFlag, sizeof s.turnFlag);
}
template <class T> static std::string writeList(const std::vector<T>& v, int version) {
    ByteWriter w; w.s32((int32_t)v.size()); for (auto& o : v) write(w, o, version); return w.out;
}

// FUN_1008_7006 subsystem sections for a game built by the rebuild (GameState::generated)
static void writeGameSection(ByteWriter& b, const World& w, int id, int version) {
    const GameState& g = w.game;
    auto list = [&](const std::vector<ShipRecord>& v) { b.s16((int16_t)v.size()); for (auto& r : v) { b.s16(r.code); b.s16(r.count); } };
    auto cstr = [&](const std::string& t) { b.out += t; b.out += '\0'; };
    switch (id) {
    case 0x01: list(g.cargo); list(g.placeable); list(g.rebelShare); b.s16(g.countdownOn); b.s16(g.countdown); b.s16(g.aboard); break;
    case 0x02: b.s32(g.planetId); b.s32(g.starId); b.s32(g.siteId); b.s32(g.playerColonyId); b.s16((int16_t)g.colonyPos.size()); b.s16(g.posCap);
               for (auto& t : g.colonyPos) { b.s16(t.a); b.s16(t.b); b.s16(t.c); } break;
    case 0x03: b.raw(g.buildable, sizeof g.buildable); b.raw(g.products, sizeof g.products); b.s16(g.s148); break;
    case 0x04: cstr(g.aiName); cstr(g.playerName); b.s16(g.difficulty); if (version >= 2) b.s16(g.trucking); break;
    case 0x05: for (auto v : g.s2d) b.s16(v); break;
    case 0x07: for (int i = 0; i < 7; ++i) { b.s16(g.satCount[i]); b.s16(g.satDeployed[i]); } break;
    case 0x08: break;
    case 0x14: b.s16((int16_t)g.diplo.size());                    // Sub3B_save 1008:e5da: the relation records
        for (auto& d : g.diplo) { b.s32(d.a); b.s32(d.b); b.s16(d.state); b.s32(d.turn); b.s16(d.flag); } break;
    case 0x15: b.s32(g.s3fE); break;                              // Sub3F_load 1008:c98e
    case 0x16: b.s16(g.s40_22); b.s16((int16_t)g.aiBuilders.size());   // Sub40_load 1008:ba38
               for (auto& a : g.aiBuilders) { cstr(a.name); b.s16(a.on); b.s32(a.colonyId); b.s16(a.track); } break;
    case 0x17: b.s16((int16_t)w.shipments.size()); for (auto& s : w.shipments) write(b, s);   // Save_Section23_TwoLists 1038:7b20
               b.s16((int16_t)w.trains.size()); for (auto& t : w.trains) write(b, t); break;
    }
}

std::string serializeWorld(const World& w, const SaveFile& source, bool preserveHiddenDeposits) {
    int version = source.version;
    std::string out = source.sections.empty() ? std::string("SC00") + char('0' + version) : source.bytes.substr(0, source.sections[0].dataOffset - 7);
    for (auto& s : source.sections) {
        if (s.id == kHiddenDepositsSection) continue;     // replace the old discovery queue with the current one below
        char tag[8]; std::snprintf(tag, sizeof tag, "dcbSC%02x", s.id); out.append(tag, 7);
        ByteWriter b;
        switch (s.id) {
        case 0x06:
            if (!w.newspaper.loaded) { b.out = source.bytes.substr(s.dataOffset, s.dataSize); break; }
            b.s16((int16_t)w.newspaper.pending.size()); for (auto& p : w.newspaper.pending) { b.s16(p.first); b.s32(p.second); }
            b.s16(w.newspaper.firstBirth); b.s16(w.newspaper.firstDeath);
            if (version < 2) {                                          // v1: the 7 flags in the old order (see World::load)
                static const int map[7] = { 0, 3, 4, 5, 6, 8, 9 };
                for (size_t k = 0; k < w.newspaper.tail.size(); ++k) b.s16(k == 0 ? w.newspaper.v1Slot0 : k < 7 ? w.newspaper.aiButtons[map[k]] : w.newspaper.tail[k]);
            } else {
                for (auto v : w.newspaper.aiButtons) b.s16(v);
                if (version > 2) for (auto v : w.newspaper.macroButtons) b.s16(v);
                for (auto v : w.newspaper.tail) b.s16(v);
            }
            break;
        case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x07: case 0x08: case 0x14: case 0x15: case 0x16: case 0x17:
            if (s.id == 0x03 && !w.game.generated && w.game.availDirty) {   // sub 0x35 writer 1010:6846 in the file's version
                if (version < 2) {      // inverse of the v1 loader: 129 flags (index = old id), 21 products (index = old unit id), s148 as old id
                    int16_t flags[129] = {}, prod[21] = {};
                    for (int t = 0; t < 138; ++t) if (w.game.buildable[t]) { int o = unmapTypeV1(t); if (o >= 1 && o <= 0x80) flags[o] = w.game.buildable[t]; }
                    for (int i = 0; i < 21; ++i) prod[i] = w.game.products[remapUnitTypeV1(i)];
                    b.raw(flags, sizeof flags); b.raw(prod, sizeof prod); b.s16(unmapTypeV1(w.game.s148));
                } else {
                    b.raw(w.game.buildable, sizeof w.game.buildable); b.raw(w.game.products, sizeof w.game.products); b.s16(w.game.s148);
                }
                if (b.out.size() != s.dataSize && version < 2) b.out = source.bytes.substr(s.dataOffset, s.dataSize);   // unexpected layout: keep the original
                break;
            }
            if (s.id == 0x17 && w.transportLoaded) { writeGameSection(b, w, s.id, version); break; }   // the transport queue is modelled for loaded games too
            if (!w.game.generated && !(s.id < 32 && (w.game.modelled >> s.id) & 1)) { b.out = source.bytes.substr(s.dataOffset, s.dataSize); break; }
            writeGameSection(b, w, s.id, version); break;
        case 0x09: b.raw(w.globals36, sizeof w.globals36); break;
        case 0x0a: b.s32(w.turnCounter); b.s16(w.mapHdrB); writeHdrList(b, w.mapHeader.hdr, w.mapHeader.list0c); b.s16((int16_t)w.mapHeader.ids.size()); for (auto v : w.mapHeader.ids) b.s16(v); break;
        case 0x0b: if (version < 2) { b.s32(w.sec0b[0]); b.s32(w.sec0b[1]); } break;   // Save_SectionView (1020:a644) writes only the tag from v2 on
        case 0x0c: b.out = writeList(w.starSystems, version); break;
        case 0x0d: b.out = writeList(w.planets, version); break;
        case 0x0e: b.out = writeList(w.landingSites, version); break;
        case 0x0f: b.out = writeList(w.colonies, version); break;
        case 0x10: b.out = writeList(w.mapCells, version); break;
        case 0x11: b.out = writeList(w.listSix, version); break;
        case 0x12: b.out = writeList(w.tiles, version); break;
        case 0x13: b.out = writeList(w.sites, version); break;
        default: b.out = source.bytes.substr(s.dataOffset, s.dataSize); break;   // sections we do not model: verbatim
        }
        out += b.out;
    }
    bool hasHidden = false;
    for (const auto& site : w.landingSites) if (!site.hidden.empty()) hasHidden = true;
    if (preserveHiddenDeposits && (hasHidden || source.find(kHiddenDepositsSection))) {
        ByteWriter b; b.raw("HD01", 4); b.s32((int32_t)w.landingSites.size());
        for (const auto& site : w.landingSites) {
            b.s32(site.hdr.v4); b.s32((int32_t)site.hidden.size());
            for (const auto& p : site.hidden) writeTriple(b, p);
        }
        out += "dcbSCf0"; out += b.out;
    }
    return out;
}

void captureModelledSections(World& w, const SaveFile& source) {
    w.game.modelled = 0;
    if (w.game.generated) return;
    for (auto& s : source.sections) {
        if (!(s.id <= 0x07 || (s.id >= 0x14 && s.id <= 0x16)) || s.id == 0x06) continue;
        if (s.id == 0x03 && source.version < 2) continue;                       // v1 type ids: only the availDirty path writes it
        ByteWriter b; writeGameSection(b, w, s.id, source.version);
        if (b.out.size() == s.dataSize && b.out == source.bytes.substr(s.dataOffset, s.dataSize)) w.game.modelled |= 1u << s.id;
    }
}

SaveFile freshSaveLayout() {
    SaveFile f; f.version = 4; f.bytes = "SC004";
    for (int id : { 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x14, 0x15, 0x16, 0x08, 0x09, 0x0a, 0x0c, 0x0d, 0x0e, 0x0f, 0x10, 0x11, 0x12, 0x13, 0x17, 0x0b })
        f.sections.push_back({ id, 12, 0 });
    return f;
}

bool saveWorld(const World& w, const SaveFile& source, const std::string& path, std::string* err, bool preserveHiddenDeposits) {
    std::string data = serializeWorld(w, source, preserveHiddenDeposits);
    std::ofstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot write " + path; return false; }
    f.write(data.data(), (std::streamsize)data.size());
    return (bool)f;
}

} // namespace opsim
