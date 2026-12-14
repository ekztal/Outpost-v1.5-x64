#include <algorithm>
#include "world.h"
#include "savewriter.h"
#include "crt.h"
#include "rng.h"
#include <type_traits>
#include <cstring>
#include <cstdio>

namespace opsim {

// DS:0x4ea4 (OUTPOST.EXE 1.51): the colony building list's sort key per building type (FUN_1020_c4f4 / C_1020_c834_vslot3 read
// it with the tile's bldType). Low keys are walked first by Colony_Consume & co. 1.0 saves (TUTOR) carry 34 where this has 35.
const int16_t kColonyListKey[138] = {
    /*  0 */  0, 35, 35, 35, 35, 35, 35, 35, 35, 35,
    /* 10 */ 35, 13,  7,  2, 18, 31, 35, 32,  3,  2,
    /* 20 */  2,  2, 30, 30, 30, 30, 30, 11, 11, 11,
    /* 30 */ 18, 18, 18, 34,  6,  6,  6, 15, 15, 15,
    /* 40 */ 17, 17,  5,  5,  1, 33, 33, 28, 28, 20,
    /* 50 */ 20, 10, 10,  7,  7, 13, 14, 14,  9,  9,
    /* 60 */  8,  8, 35, 29, 30, 35, 35, 35, 35, 35,
    /* 70 */ 35, 35, 35, 35, 35, 35, 35, 35, 35, 12,
    /* 80 */ 12, 12, 22, 22, 25, 25, 25, 24, 24, 24,
    /* 90 */ 21, 23, 23, 16, 16, 16, 35, 35, 35, 35,
    /*100 */ 35, 19, 26, 26, 27, 27, 35, 35, 20, 20,
    /*110 */  4, 35, 35, 35, 35, 35, 35, 35, 35, 35,
    /*120 */ 35, 35, 35, 35, 35, 35, 35, 35, 35, 35,
    /*130 */ 35, 35, 35, 35, 35, 35, 35, 35
};

static int colonyListCmp(const void* a, const void* b) {                   // FUN_1020_c7fa: 16-bit key difference
    return (int)(int16_t)(((const ColonyList::Entry*)a)->second - ((const ColonyList::Entry*)b)->second);
}
void ColonyList::sort() const {                                             // FUN_1020_c6a4
    if (!e.empty() && used != 0) { crtQsort(e.data(), e.size(), sizeof(Entry), colonyListCmp); dirty = false; }
    loadSort = false;
}
void ColonyList::finishLoad(uint32_t n) {                                   // FUN_1008_7548
    used = (int32_t)n;
    if (n == 0) return;                                                     // no list object is made for an empty one
    initial = n < 200 ? 200 : (int32_t)n;                                   // C_1020_c834_ctor(growth 100, initial max(n, 200))
    e.resize((size_t)initial);                                              // the first append (vslot10 1020:c644) grows to `initial` (vslot8: zero-filled, dirty)
    loadSort = true;                                                        // vslot7 (1020:c694) sorts once all entries are in - done at the first use here
}
bool ColonyList::contains(int32_t id) const {                               // Colony_vslot2's scan over count = capacity with get(i) (sorts)
    sortIfDirty();
    for (auto& x : e) if (x.first == id) return true;
    return false;
}
static size_t freeSlot(const std::vector<ColonyList::Entry>& e) { for (size_t i = 0; i < e.size(); ++i) if (e[i].first == 0) return i; return e.size(); }
void ColonyList::insert(int32_t id, int16_t key) {                          // C_1020_c834_vslot3
    sortIfDirty();                                                          // FUN_1020_c6de(0) sorts first when dirty
    size_t slot = freeSlot(e);
    if (slot == e.size()) {                                                 // vslot8: capacity 0 -> initial, else + growth; new slots are zero; dirty
        e.resize(e.empty() ? (size_t)initial : e.size() + (size_t)growth);
        dirty = true;
        sortIfDirty();                                                      // c6de(0) again: the zeros move to the front
        slot = freeSlot(e);
        if (slot == e.size()) return;
    }
    dirty = true; ++used;
    e[slot] = { id, key };
}
void ColonyList::setKey(int32_t id, int16_t key) {                          // FUN_1020_c4f4: in place, the list is left as it is
    sortIfDirty();
    for (auto& x : e) if (x.first == id) { x.second = key; return; }
}

int16_t ByteReader::s16() { int16_t v = 0; raw(&v, 2); return v; }
int32_t ByteReader::s32() { int32_t v = 0; raw(&v, 4); return v; }
uint32_t ByteReader::u32() { uint32_t v = 0; raw(&v, 4); return v; }
void ByteReader::raw(void* dst, size_t n) {
    if (pos + n <= end) std::memcpy(dst, b.data() + pos, n); else std::memset(dst, 0, n);
    pos += n;
}
std::string ByteReader::cstr() {
    std::string s;
    while (pos < end && b[pos] != '\0') s += b[pos++];
    if (pos < end) ++pos;
    return s;
}

void ObjHeader::read(ByteReader& r) { v4 = r.s32(); v8 = r.s32(); }

static std::string fixedStr(ByteReader& r, size_t n) {
    std::string s(n, '\0'); r.raw(&s[0], n);
    size_t z = s.find('\0'); if (z != std::string::npos) s.resize(z);
    return s;
}

bool Colony::read(ByteReader& r, int version) {
    hdr.read(r);
    uint32_t n = r.u32();                       // FUN_1008_7548
    for (uint32_t i = 0; i < n && r.ok(); ++i) { int32_t a = r.s32(); int16_t b = r.s16(); refs0c.e.push_back({a, b}); }
    refs0c.finishLoad(n);                       // capacity max(n, 200), then the list is qsorted (zero slots first)
    v10 = r.s32(); v18 = r.s16(); v1a = r.s16(); v1c = r.s16(); v1e = r.s32(); v22 = r.s16(); v24 = r.s16();
    r.raw(stock, sizeof stock);
    r.raw(blkB, sizeof blkB);                   // v1: blk[remap(i)] = file[i] (FUN_1008_72bc swaps 4 and 5)
    if (version < 2) { int32_t tmp[21]; std::memcpy(tmp, blkB, sizeof tmp); for (int i = 0; i < 21; ++i) blkB[remapUnitTypeV1(i)] = tmp[i]; }
    r.raw(blkC, sizeof blkC);
    if (version < 2) { int32_t tmp[21]; std::memcpy(tmp, blkC, sizeof tmp); for (int i = 0; i < 21; ++i) blkC[remapUnitTypeV1(i)] = tmp[i]; }
    r.raw(sub.a, sizeof sub.a); r.raw(sub.b, sizeof sub.b); r.raw(sub.c, sizeof sub.c); r.raw(sub.d, sizeof sub.d);
    sub.s1a8 = r.s16(); sub.l1aa = r.s32();
    if (version >= 2) { sub.l170 = r.s32(); sub.s1ae = r.s16(); } else sub.s1ae = 16;   // v1 files predate the field; the ctor (C_1030_3af2_ctor, 1030:314c) sets +0x1ae = 0x10
    name = r.cstr();
    v1fe = r.s16(); colonyId = r.s32();
    v204 = r.s16(); v206 = r.s16(); v208 = r.s16(); v20a = r.s16(); v20c = r.s16(); v20e = r.s16();
    if (version >= 2) { v220 = r.s16(); v222 = r.s32(); }
    return r.ok();
}

bool ColonyTech::read(ByteReader& r, int /*version*/) {
    hdr.read(r);
    uint32_t n = r.u32();                       // FUN_1008_76e4 list of longs at +0xc
    for (uint32_t i = 0; i < n && r.ok(); ++i) list0c.push_back(r.s32());
    r.raw(tech, sizeof tech); r.raw(blk116, sizeof blk116); r.raw(aiTopics, sizeof aiTopics);
    r.raw(turns, sizeof turns); r.raw(turnFlag, sizeof turnFlag);
    return r.ok();
}

static void readHdrAndList(ByteReader& r, ObjHeader& h, std::vector<int32_t>& l) {   // FUN_1030_19b4
    h.read(r); uint32_t n = r.u32(); for (uint32_t i = 0; i < n && r.ok(); ++i) l.push_back(r.s32());
}

bool StarSystem::read(ByteReader& r, int) {
    readHdrAndList(r, hdr, list0c);
    name = r.cstr(); pos.read(r);
    int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) planetIds.push_back(r.s16());
    return r.ok();
}

bool Planet::read(ByteReader& r, int) {
    readHdrAndList(r, hdr, list0c);
    kind = r.s16(); name = r.cstr(); pos.read(r); sC = r.s16(); lE = r.s32(); r.raw(blk12, 16);
    int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) siteIds.push_back(r.s16());
    v14 = r.s16(); v16 = r.s16(); v18 = r.s16(); v1a = r.s16();
    return r.ok();
}

bool LandingSite::read(ByteReader& r, int) {
    readHdrAndList(r, hdr, list0c);
    siteIndex = r.s16(); s2 = r.s16(); name = r.cstr();
    int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { Triple t; t.read(r); entries.push_back(t); }
    pos.read(r); v1c = r.s16();
    return r.ok();
}

bool Tile::read(ByteReader& r, int version, uint32_t* sessionRngState) {
    auto fix = [&](int16_t v) { return version < 2 ? (int16_t)remapTypeIdV1(v) : v; };
    typeId = fix(r.s16());                  // read by the list loader (FUN_1028_e628) before the factory
    // Load factory 1030:0000 -> 1028:3e94 -> 3fa2: the base ctor's bldType is still zero.
    // All three SPEW classes therefore draw rand(0,2), before saved common fields are read.
    // Carry has no saved subclass payload. Share the session's draw stream in tile-list order.
    uint32_t standaloneRng = 1;
    spewCarry = (typeId >= 34 && typeId <= 36) ? originalRand(sessionRngState ? *sessionRngState : standaloneRng, 0, 2) : 0;
    hdr.read(r);                            // FUN_1030_1730 (no listener list for tiles)
    bldType = fix(r.s16()); type2 = fix(r.s16()); type3 = fix(r.s16());   // FUN_1008_73ea on v1 files
    state = r.s16(); subState = r.s16(); w1a = r.s16();
    int st = state == 6 ? subState : state;
    switch (st) {
        case 1: case 2: case 3: v14 = r.s16(); break;
        case 4: buildProgress = r.s16(); break;
        case 5: rt_a4 = r.s16(); rt_a6 = r.s16(); rt_a8 = r.s16(); rt_aa = r.s16(); rt_ac = r.s16(); if (version < 2) rt_a6 = (int16_t)remapUnitTypeV1(rt_a6); break;   // rt_a6 = product/unit type id
        default: break;                     // 9 and others: no extra data
    }
    // subclass overrides of slot 4. Sizes verified byte-exact against TUTOR.OPS (v1); v>=2 branches follow the
    // decompiled loaders (see catalog/tile_v1_extras_learned.json and ARCHITECTURE_NOTES).
    auto rd = [&](int n) { for (int i = 0; i < n; ++i) extra.push_back(r.s16()); };
    switch (tileExtrasForType(typeId)) {
        case TileExtras::NONE: break;
        case TileExtras::ONE_SHORT: rd(1); break;                       // UGUniv, HotLab
        case TileExtras::TWO_SHORTS: rd(2); break;
        case TileExtras::TEN_BYTES: rd(5); break;                       // TerraForm
        case TileExtras::LONG_SHORT: rd(3); break;                      // SeedCommand/Command (and 112-114): long + short
        // Shared_vslot4_1030_dec4 (1030:dec4) reads one long from v2 on (a field of its own: the original's saves have 0 there while the shorts
        // that follow are non-zero); RoboDoze / RoboDig then read their shorts, RoboMine / RoboExplr nothing more
        case TileExtras::ROBODOZE: if (version >= 2) l20 = r.s32(); rd(1); break;
        case TileExtras::ROBODIG: if (version >= 2) l20 = r.s32(); rd(2); break;
        case TileExtras::LONG_V2: if (version >= 2) l20 = r.s32(); break;
        case TileExtras::DISMINE: rd(2); if (version >= 2) rd(1); break;
        case TileExtras::FACTORY: case TileExtras::WAREHOUSE: {
            if (tileExtrasForType(typeId) == TileExtras::FACTORY) rd(1);
            int16_t n = r.s16();
            for (int i = 0; i < n && r.ok(); ++i) { std::vector<int16_t> it; for (int k = 0; k < 5; ++k) it.push_back(r.s16()); if (version < 2) it[1] = (int16_t)remapUnitTypeV1(it[1]); items.push_back(it); }   // product id: ResIdx_RemapV1
            break; }
        case TileExtras::SMELTER: {   // Tile+0x20/+0x24: PrecA/PrecB remainder accumulators; +0x28: output map (FUN_1008_7ad4: resourceIdx:short, amount:long)
            accA = r.s32(); accB = r.s32();
            int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { int16_t k = r.s16(); int32_t v = r.s32(); out.e.push_back({k, v}); }
            break; }
        case TileExtras::ROBOCMD:   // Tile_RoboCmd_x2_vslot4 (1030:d72e): 10 x (long due, short type[, short flag, long]) [+ DAT_1050_5812]
            for (auto& s : robots) {
                s.due = r.s32(); s.type = r.s16(); if (version < 2) s.type = (int16_t)remapUnitTypeV1(s.type);
                if (version >= 2) { s.flag = r.s16(); s.l28 = r.s32(); } else { s.flag = 3; s.l28 = 0; }
            }
            if (version >= 4) robotsAdopted = r.s16();
            break;
        case TileExtras::MONOSTATION: if (version >= 2) { uint16_t n = (uint16_t)r.s16(); for (uint16_t i = 0; i < n && r.ok(); ++i) { Shipment sh; sh.read(r); waiting.push_back(sh); } } break;   // Tile_MonoStation_vslot4 1028:24a2
    }
    return r.ok();
}

bool Shipment::read(ByteReader& r) {
    { uint32_t n = r.u32(); for (uint32_t i = 0; i < n && r.ok(); ++i) route.push_back(r.s32()); }   // FUN_1008_766e
    source = r.s32(); load.read(r); res = r.s16(); product = r.s16(); luxury = r.s16(); qty = r.s32(); pos.read(r);
    target = r.s32(); mp = r.s16(); trucks = r.s16(); waiting = r.s16();
    return r.ok();
}
bool MonoTrain::read(ByteReader& r) {
    cell = r.s32(); pos.read(r); dir = r.s16();
    uint16_t n = (uint16_t)r.s16(); for (uint16_t i = 0; i < n && r.ok(); ++i) { Shipment sh; sh.read(r); cargo.push_back(sh); }
    return r.ok();
}
bool MapCell::read(ByteReader& r, int version) {
    hdr.read(r); pos.read(r); v12 = r.s16(); v14 = r.s16(); v16 = r.s32();
    { uint32_t n = r.u32(); for (uint32_t i = 0; i < n && r.ok(); ++i) list1e.push_back(r.s32()); }   // FUN_1008_76e4
    m22.read(r); m26.read(r); tileRef2a = r.s32();
    if (version < 2) return r.ok();
    v32 = r.s16(); v34 = r.s16();
    { uint32_t n = r.u32(); for (uint32_t i = 0; i < n && r.ok(); ++i) list36.push_back(r.s32()); }   // FUN_1008_766e
    for (auto* lst : { &items3a, &items3e }) { int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { std::vector<int16_t> it; for (int k = 0; k < 5; ++k) it.push_back(r.s16()); lst->push_back(it); } }
    return r.ok();
}

bool ListSixItem::read(ByteReader& r, int version) { hdr.read(r); typeId = r.s16(); if (version < 2) typeId = (int16_t)remapUnitTypeV1(typeId); return r.ok(); }   // Shared_vslot4_1028_b2c8 uses the unit-type remap
bool MapHeader::read(ByteReader& r, int) { readHdrAndList(r, hdr, list0c); int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) ids.push_back(r.s16()); return r.ok(); }

template <class T>
static bool readList(const SaveFile& sv, int sectionId, int version, std::vector<T>& out, std::string& log, uint32_t* sessionRngState = nullptr) {
    const SaveSection* s = sv.find(sectionId);
    if (!s) { log += "missing section\n"; return false; }
    ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
    uint32_t count = r.u32();
    for (uint32_t i = 0; i < count; ++i) {
        T t; bool ok;
        if constexpr (std::is_same_v<T, Tile>) ok = t.read(r, version, sessionRngState);
        else ok = t.read(r, version);
        if (!ok) { log += "object " + std::to_string(i) + " overran section\n"; return false; }
        out.push_back(std::move(t));
    }
    char buf[128]; std::snprintf(buf, sizeof buf, "section %02x: %u objects, %zu of %zu bytes consumed\n", sectionId, count, r.pos - s->dataOffset, s->dataSize);
    log += buf;
    return r.pos == s->dataOffset + s->dataSize;
}

static bool readHiddenDeposits(World& w, const SaveFile& sv) {
    const SaveSection* section = sv.find(kHiddenDepositsSection);
    if (!section || originalRulesRequested()) return true;
    auto invalid = [&]() { w.log += "invalid or unsupported hidden-deposit save section\n"; return false; };
    if (section->dataSize < 8 || sv.bytes.compare(section->dataOffset, 4, "HD01") != 0) return invalid();
    ByteReader r(sv.bytes, section->dataOffset + 4, section->dataSize - 4);
    uint32_t count = r.u32();
    if (count != w.landingSites.size()) return invalid();
    std::vector<std::vector<Triple>> hidden(count);
    std::vector<bool> seen(count, false);
    for (uint32_t i = 0; i < count; ++i) {
        if (r.left() < 8) return invalid();
        int32_t id = r.s32(); uint32_t deposits = r.u32();
        auto site = std::find_if(w.landingSites.begin(), w.landingSites.end(), [&](const LandingSite& s) { return s.hdr.v4 == id; });
        if (site == w.landingSites.end() || deposits > r.left() / 6) return invalid();
        size_t index = (size_t)(site - w.landingSites.begin());
        if (seen[index]) return invalid();
        seen[index] = true;
        for (uint32_t j = 0; j < deposits; ++j) {
            Triple p; p.read(r);
            if (p.a < 0 || p.b < 0 || p.a >= site->pos.a || p.b >= site->pos.b || p.c != 0) return invalid();
            auto same = [&](const Triple& other) { return other.a == p.a && other.b == p.b && other.c == p.c; };
            if (std::any_of(site->entries.begin(), site->entries.end(), same) ||
                std::any_of(hidden[index].begin(), hidden[index].end(), same)) return invalid();
            hidden[index].push_back(p);
        }
    }
    if (!r.ok() || r.left() != 0) return invalid();
    for (size_t i = 0; i < hidden.size(); ++i) w.landingSites[i].hidden = std::move(hidden[i]);
    w.log += "section f0: hidden deposits restored\n";
    return true;
}

int32_t World::allocId(int tag) {
    std::vector<char> used; int32_t mx = 0;
    auto scan = [&](auto& v) { for (auto& o : v) { int32_t i = o.hdr.v4 & 0xffffff; mx = std::max(mx, i); if (i >= (int32_t)used.size()) used.resize(i + 1, 0); used[i] = 1; } };
    switch (tag) {
    case 1: scan(starSystems); break; case 2: scan(planets); break; case 3: scan(landingSites); break; case 4: scan(colonies); break;
    case 5: scan(mapCells); break; case 6: scan(listSix); break; case 7: scan(tiles); break; case 8: scan(sites); break;
    default: return 0;
    }
    if (tag < 9 && holeFlag[tag]) {                                      // FUN_1030_12ca: the lowest empty slot 1..count-1 (count = highest slot + 1)
        int32_t count = std::max(mx, globals36[tag]) + 1;
        for (int32_t i = 1; i < count; ++i) if (i >= (int32_t)used.size() || !used[i]) return (tag << 24) | i;
        holeFlag[tag] = 0;                                               // none: the flag is cleared and the counter used
    }
    int32_t idx = std::max(mx, globals36[tag]) + 1;
    globals36[tag] = idx;
    return (tag << 24) | idx;
}

bool World::load(const SaveFile& sv, uint32_t sessionRngState) {
    loadRngState = sessionRngState;
    version = sv.version;
    bool ok = true;
    if (const SaveSection* s = sv.find(0x06)) {
        ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        int16_t n = r.s16();
        for (int i = 0; i < n && r.ok(); ++i) { int16_t id = r.s16(); int32_t col = r.s32(); newspaper.pending.push_back({ id, col }); }
        newspaper.firstBirth = r.s16(); newspaper.firstDeath = r.s16();
        // Sub2B load (1010:0c7c): 10 button flags; v1 indices go through FUN_1008_738c (0->0, 1->3, 2->4, 3->5, 4->6,
        // 5->8, 6->9, 7->10 (= the first Master Reports flag), 8/9->0). v1 files hold only 7, so the loader's last three
        // reads take the next section's tag bytes ("dc", "bS", "C0"), the last of which lands in button 0.
        auto rd = [&](size_t at) -> int16_t { return at + 2 <= sv.bytes.size() ? (int16_t)((uint8_t)sv.bytes[at] | ((uint8_t)sv.bytes[at + 1] << 8)) : 0; };
        if (version < 2) {
            static const int map[10] = { 0, 3, 4, 5, 6, 8, 9, 10, 0, 0 };
            size_t at = r.pos;
            for (int k = 0; k < 10; ++k, at += 2) { int16_t v = rd(at); if (k == 0) newspaper.v1Slot0 = v; if (map[k] < 10) newspaper.aiButtons[map[k]] = v; }
            while (r.ok() && r.pos + 2 <= s->dataOffset + s->dataSize) newspaper.tail.push_back(r.s16());   // the 7 saved flags, kept for writing
        } else {
            for (auto& v : newspaper.aiButtons) if (r.left() >= 2) v = r.s16();
            if (version > 2) for (auto& v : newspaper.macroButtons) if (r.left() >= 2) v = r.s16();
            while (r.ok() && r.pos + 2 <= s->dataOffset + s->dataSize) newspaper.tail.push_back(r.s16());
        }
        newspaper.loaded = r.ok();
    }
    auto shipList = [](ByteReader& r, std::vector<ShipRecord>& v) { int16_t n = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { ShipRecord x; x.code = r.s16(); x.count = r.s16(); v.push_back(x); } };
    if (const SaveSection* s = sv.find(0x01)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        shipList(r, game.cargo); shipList(r, game.placeable); shipList(r, game.rebelShare);
        game.countdownOn = r.s16(); game.countdown = r.s16(); game.aboard = r.s16(); }
    if (const SaveSection* s = sv.find(0x02)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        game.planetId = r.s32(); game.starId = r.s32(); game.siteId = r.s32(); game.playerColonyId = r.s32();
        int16_t n = r.s16(); game.posCap = r.s16(); for (int i = 0; i < n && r.ok(); ++i) { Triple t; t.read(r); game.colonyPos.push_back(t); } }
    if (const SaveSection* s = sv.find(0x03)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);   // sub 0x35 (1010:68c6)
        if (version < 2) {      // v1 (1010:68c6): 129 shorts through FUN_1008_73ea for 1..0x80, 21 product shorts through FUN_1008_72bc, +0x148 through 73ea
            int16_t flags[129] = {}; for (int i = 0; i < 129 && r.left() >= 2; ++i) flags[i] = r.s16();
            for (int i = 1; i <= 0x80; ++i) game.buildable[remapTypeIdV1(i)] = flags[i];
            for (int i = 0; i < 21 && r.left() >= 2; ++i) game.products[remapUnitTypeV1(i)] = r.s16();
            if (r.left() >= 2) game.s148 = (int16_t)remapTypeIdV1(r.s16());
        } else {                // v4: 138 type flags (0x114 bytes), 21 product flags (0x2a), short
            for (int i = 0; i < 138 && r.left() >= 2; ++i) game.buildable[i] = r.s16();
            for (int i = 0; i < 21 && r.left() >= 2; ++i) game.products[i] = r.s16();
            if (r.left() >= 2) game.s148 = r.s16();
        } }
    if (const SaveSection* s = sv.find(0x04)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        game.aiName = r.cstr(); game.playerName = r.cstr(); game.difficulty = r.s16(); if (r.left() >= 2) game.trucking = r.s16(); }
    if (const SaveSection* s = sv.find(0x05)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize); for (auto& v : game.s2d) if (r.left() >= 2) v = r.s16(); }
    if (const SaveSection* s = sv.find(0x16)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);   // Sub40 reader 1008:bb5e (v>=2)
        game.s40_22 = r.s16(); int16_t n = r.s16();
        for (int i = 0; i < n && r.ok(); ++i) { GameState::AiBuilder b; b.name = r.cstr(); b.on = r.s16(); b.colonyId = r.s32(); b.track = r.s16(); game.aiBuilders.push_back(b); } }
    if (const SaveSection* s = sv.find(0x15)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize); game.s3fE = r.s32(); }
    if (const SaveSection* s = sv.find(0x14); s && version >= 2) {   // Sub3B_load 1008:e70e
        ByteReader r(sv.bytes, s->dataOffset, s->dataSize); uint16_t n = (uint16_t)r.s16();
        for (uint16_t i = 0; i < n && r.left() >= 14; ++i) { GameState::DiploRec d; d.a = r.s32(); d.b = r.s32(); d.state = r.s16(); d.turn = r.s32(); d.flag = r.s16(); game.diplo.push_back(d); } }
    if (const SaveSection* s = sv.find(0x07)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        for (int i = 0; i < 7 && r.left() >= 4; ++i) { game.satCount[i] = r.s16(); game.satDeployed[i] = r.s16(); } }
    if (const SaveSection* s = sv.find(0x17); s && version >= 2) {   // Load_Section23_TwoLists 1038:7c02
        ByteReader r(sv.bytes, s->dataOffset, s->dataSize);
        uint16_t n = (uint16_t)r.s16(); for (uint16_t i = 0; i < n && r.ok(); ++i) { Shipment sh; sh.read(r); shipments.push_back(sh); }
        uint16_t m = (uint16_t)r.s16(); for (uint16_t i = 0; i < m && r.ok(); ++i) { MonoTrain t; t.read(r); trains.push_back(t); }
        transportLoaded = r.ok() && r.pos == s->dataOffset + s->dataSize;
        char b[96]; std::snprintf(b, sizeof b, "section 17: %zu shipments, %zu trains%s\n", shipments.size(), trains.size(), transportLoaded ? "" : " (layout mismatch: kept verbatim)"); log += b;
    }
    if (const SaveSection* s = sv.find(0x09)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize); r.raw(globals36, sizeof globals36); log += "section 09: 36-byte globals\n"; }
    if (const SaveSection* s = sv.find(0x0a)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize); mapHdrA = r.s32(); turnCounter = mapHdrA; mapHdrB = r.s16(); mapHeader.read(r, version);   // Load_Section10_MapLayers: World+0 = turn counter, World+8 = short
        char b[96]; std::snprintf(b, sizeof b, "section 0a: map header, %zu of %zu bytes consumed\n", r.pos - s->dataOffset, s->dataSize); log += b; ok &= (r.pos == s->dataOffset + s->dataSize); }
    if (const SaveSection* s = sv.find(0x0b)) { ByteReader r(sv.bytes, s->dataOffset, s->dataSize); sec0b[0] = r.s32(); sec0b[1] = r.s32(); }
    ok &= readList(sv, 0x0c, version, starSystems, log);
    ok &= readList(sv, 0x0d, version, planets, log);
    ok &= readList(sv, 0x0e, version, landingSites, log);
    ok &= readList(sv, 0x0f, version, colonies, log);
    ok &= readList(sv, 0x10, version, mapCells, log);
    ok &= readList(sv, 0x11, version, listSix, log);
    ok &= readList(sv, 0x12, version, tiles, log, &loadRngState);
    ok &= readList(sv, 0x13, version, sites, log);
    if (ok) ok = readHiddenDeposits(*this, sv);
    // A tile no cell points at (a building demolished and the game saved before the turn ran) stays: the original's SCKillBldg task is not in
    // the save, so the object lives on there too (scenario P7: the orphan keeps its slot, the next tiles take higher ids - and the original
    // crashes on it some turns later, which the rebuild must not).
    captureModelledSections(*this, sv);   // savewriter.cpp: which subsystem sections can be written from this state
    return ok;
}

} // namespace opsim
