// A host that pretends, for the tests: a game's memory made of plain allocations, three characters and more, parameter rows, texts
// and flags, and a table with the calls the plugin makes. Everything else in the table is null.
#pragma once
#include "bbhost/sdk.hpp"
#include <cassert>
#include <cstdarg>
#include <map>
#include <memory>

namespace fake {
inline std::map<std::uint64_t, std::vector<std::uint8_t>> image;  // by Binary Ninja address
inline std::vector<std::unique_ptr<std::vector<std::uint8_t>>> heap;
inline std::map<std::string, std::string> config;
inline std::map<std::uint32_t, int> flags;
inline std::map<std::uint32_t, bb::NPC_PARAM_ST> npcs;
inline std::map<std::uint32_t, bb::ITEMLOT_PARAM_ST> lots;
inline std::map<std::string, std::map<std::uint32_t, std::vector<std::uint8_t>>> rows;  // every other table
inline std::uint32_t block = 0x15000000;
template <typename Table>
typename Table::Row& row(std::uint32_t id) {
    auto& b = rows[Table::name][id];
    b.resize(sizeof(typename Table::Row));
    return *reinterpret_cast<typename Table::Row*>(b.data());
}
inline std::vector<BbChr> chars;
inline std::vector<BbScreenTri> tris;
inline std::uint32_t world = BB_WORLD_IN, others = 0;
inline int width = 1920, height = 1080, calls = 0, shape_calls = 0;
inline std::int64_t arcane = 5;
inline void (*frame)(void*) = nullptr;
inline void* frame_user = nullptr;
inline void (*option)(const char*, const char*, void*) = nullptr;
inline std::vector<std::string> log_lines;
constexpr std::uint64_t kBase = 0x7000000000;  // where the image is "loaded"

inline std::uint8_t* make(std::size_t n) {
    heap.push_back(std::make_unique<std::vector<std::uint8_t>>(n));
    return heap.back()->data();
}
template <typename T>
void put(std::uint8_t* at, std::size_t off, T v) { std::memcpy(at + off, &v, sizeof(v)); }
inline std::uint64_t u(const void* p) { return reinterpret_cast<std::uint64_t>(p); }
inline int read(std::uint64_t at, void* out, std::size_t n) {
    ++calls;
    for (const auto& [from, bytes] : image)
        if (at >= from && at + n <= from + bytes.size()) { std::memcpy(out, bytes.data() + (at - from), n); return 0; }
    for (const auto& b : heap)
        if (at >= u(b->data()) && at + n <= u(b->data()) + b->size()) { std::memcpy(out, reinterpret_cast<const void*>(at), n); return 0; }
    return 1;
}
inline void write_log(const char* f, ...) {
    char t[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(t, sizeof t, f, ap);
    va_end(ap);
    log_lines.push_back(t);
}
inline BbHostApi table() {
    BbHostApi a{};
    a.version = BB_PLUGIN_API_VERSION;
    a.size = sizeof(a);
    a.log = &write_log;
    a.config = [](const char* k) -> const char* { const auto it = config.find(k); return it == config.end() ? "" : it->second.c_str(); };
    a.eboot_is_109 = [] { return 1; };
    a.guest_addr = [](std::uint64_t bn) -> std::uint64_t { return bn >= 0x400000 && bn < 0x6000000 ? kBase + bn - 0x400000 : 0; };
    a.read = &read;
    a.on_frame = [](void (*f)(void*), void* user) { frame = f; frame_user = user; return 0; };
    a.param_row = [](const char* t, std::uint32_t id, std::size_t* n) -> void* {
        if (!std::strcmp(t, "NpcParam") && npcs.count(id)) { *n = sizeof(npcs[id]); return &npcs[id]; }
        if (!std::strcmp(t, "ItemLotParam") && lots.count(id)) { *n = sizeof(lots[id]); return &lots[id]; }
        const auto t2 = rows.find(t);
        if (t2 == rows.end() || !t2->second.count(id)) return nullptr;
        *n = t2->second[id].size();
        return t2->second[id].data();
    };
    a.param_ids = [](const char* t, std::uint32_t* ids, std::size_t max, std::size_t* n) {
        const auto t2 = rows.find(t);
        if (t2 == rows.end()) return 1;
        *n = 0;
        for (const auto& x : t2->second) { if (ids && *n < max) ids[*n] = x.first; ++*n; }
        return 0;
    };
    a.player_block = [](std::uint32_t* b) { *b = block; return 0; };
    a.event_flag_get = [](std::uint32_t id, int* v) { const auto it = flags.find(id); if (it == flags.end()) return 1; *v = it->second; return 0; };
    a.player_stat_get = [](const char* n, std::int64_t* v) { if (std::strcmp(n, "arcane")) return 1; *v = arcane; return 0; };
    a.chr_list = [](BbChr* out, std::size_t max, std::size_t* n) {
        if (chars.empty()) return 1;
        for (std::size_t i = 0; out && i < max && i < chars.size(); ++i) out[i] = chars[i];
        *n = chars.size();
        return 0;
    };
    a.on_option = [](const char*, void (*f)(const char*, const char*, void*), void*) { option = f; return 0; };
    a.frame_info = [](BbFrameInfo* f) { f->output_width = static_cast<std::uint32_t>(width); f->output_height = static_cast<std::uint32_t>(height); return 0; };
    a.world_state = [](BbWorldState* w) { w->flags = world; w->others = others; return 0; };
    a.screen_shapes = [](const char* name, const BbScreenTri* t, std::size_t n) {
        ++shape_calls;
        if (std::strcmp(name, "enemy_stats") || n > ENEMY_STATS_MAX_TRIS) return 1;
        tris.assign(t, t + n);
        return 0;
    };
    return a;
}

// Texts: one FMG per category, a group per text.
inline std::uint8_t* categories = nullptr;
inline void text(std::uint32_t category, const std::vector<std::pair<std::uint32_t, std::u16string>>& all) {
    if (!categories) {
        std::uint8_t* repository = make(0x20);
        std::uint8_t* versions = make(0x10);
        categories = make(0x400);
        put(versions, 0, u(categories));
        put(repository, 8, u(versions));
        image[0x5940300].resize(8);
        put(image[0x5940300].data(), 0, u(repository));
    }
    const std::size_t n = all.size(), strings = 0x28 + n * 0x18;
    std::size_t bytes = strings;
    for (const auto& t : all) bytes += (t.second.size() + 1) * 2;
    std::uint8_t* f = make(bytes);
    put(f, 0xc, static_cast<std::int32_t>(n));
    put(f, 0x18, u(f) + 0x28 + n * 0x10);
    std::size_t at = strings;
    for (std::size_t i = 0; i < n; ++i) {
        put(f, 0x28 + i * 0x10, static_cast<std::int32_t>(i));
        put(f, 0x2c + i * 0x10, all[i].first);
        put(f, 0x30 + i * 0x10, all[i].first);
        put(f, 0x28 + n * 0x10 + i * 8, static_cast<std::uint64_t>(at));
        std::memcpy(f + at, all[i].second.c_str(), (all[i].second.size() + 1) * 2);
        at += (all[i].second.size() + 1) * 2;
    }
    put(categories, category * 8, u(f));
}
inline std::uint8_t* player = nullptr;
inline std::uint8_t *lock_man = nullptr, *follow_cam = nullptr, *world_man = nullptr;
inline void lock_manager() {
    std::uint8_t* owner = make(0x100);
    lock_man = make(0x2980); follow_cam = make(0x350); world_man = make(0xb00);
    put(lock_man, 0x2830, u(owner)); put(owner, 0x60, u(follow_cam)); put(world_man, 0x60, u(player));
    for (const auto& [bn, p] : {std::pair{0x593e860ull, lock_man}, std::pair{0x593e878ull, world_man}}) { image[bn].resize(8); put(image[bn].data(), 0, u(p)); }
}
// The hunter turns to someone: not a lock-on.
inline void face(const float* p) {
    player[0xf8] = p ? 1 : 0;
    if (p) std::memcpy(player + 0x100, p, 12);
}
inline void lock(const float* p) {
    face(p);
    lock_man[0x2820] = p ? 1 : 0;
    if (p) std::memcpy(follow_cam + 0x250, p, 12);
}
// The n-th entry of the pool of lock-on points: where, whose, whether it is marked as the one held.
inline void lock_point(int n, const float* p, std::uint32_t handle, bool marked) {
    std::uint8_t *e = lock_man + 0x20 + n * 0xa0, *point = make(0x90);
    std::memcpy(e, p, 12); std::memcpy(point, p, 12); put(point, 0x78, handle);
    put(e, 0x88, u(point)); e[0x90] = marked ? 0x30 : 0x10;
}
inline void no_lock_points() { std::memset(lock_man + 0x20, 0, 0x2800); }
inline void slot(bb::ITEMLOT_PARAM_ST& r, int i, std::int32_t item, std::int32_t category, std::uint16_t base, std::uint8_t count = 1, std::uint16_t later = 0,
                 std::int32_t flag = 0, bool luck = false) {
    auto* b = reinterpret_cast<std::uint8_t*>(&r);
    put(b, 4 * i, item); put(b, 0x20 + 4 * i, category); put(b, 0x40 + 2 * i, base); put(b, 0x50 + 2 * i, later); put(b, 0x60 + 4 * i, flag);
    b[0x8a + i] = count;
    if (luck) b[0x92] = static_cast<std::uint8_t>(b[0x92] | 1 << i);
}
inline BbChr chr(std::uint32_t handle, std::int32_t npc, std::uint32_t model, int hp, int max_hp, float x, float y, float z, void* ins = nullptr) {
    BbChr c{};
    c.ins = ins ? ins : make(0x400);
    c.handle = handle; c.npc_param = npc; c.model = model; c.hp = hp; c.max_hp = max_hp;
    c.pos[0] = x; c.pos[1] = y; c.pos[2] = z;
    return c;
}
inline void game() {
    const float k[10] = {1, 8, 30, 2.1f, 50, -30, 0.02f, 1.7f, -8, 0.0318f};
    image[0x4d26ac0].resize(sizeof k);
    std::memcpy(image[0x4d26ac0].data(), k, sizeof k);
    text(10, {{900, u"Blood Vial"}, {901, u"Quicksilver Bullets"}, {1000, u"Blood Stone Shard"}});
    text(11, {{1010000, u"Saw Cleaver"}});
    text(12, {{5000, u"\u72e9\u4eba\u306e\u5e3d\u5b50"}});
    text(18, {{500, u"Cleric Beast"}, {501, u"Eileen the Crow"}});
    auto npc = [](std::uint32_t id, float height, float radius) -> bb::NPC_PARAM_ST& {
        bb::NPC_PARAM_ST r{};
        r.hitHeight = height; r.hitRadius = radius;
        r.def_phys = 120; r.def_slash = -20; r.def_blow = 15; r.def_thrust = 0; r.def_mag = 90; r.def_fire = 60; r.def_thunder = 100;
        r.resist_poison = 150; r.resist_desease = 170; r.resist_blood = 190; r.resist_curse = 210; r.superArmorDurability = 30;
        r.itemLotId_1 = r.itemLotId_2 = r.itemLotId_3 = r.itemLotId_4 = r.itemLotId_5 = r.itemLotId_6 = -1;
        return npcs[id] = r;
    };
    npc(102000, 1.8f, 0.4f).itemLotId_1 = 1000;
    npcs[102000].itemLotId_2 = 1000;  // named twice, listed once
    npc(500000, 7.0f, 2.5f).nameId = 500;
    npc(6590, 1.8f, 0.4f).nameId = 501;
    npc(114000, 1.0f, 0.4f).itemLotId_3 = 2000;
    npc(660000, 1.8f, 0.4f);
    slot(lots[1000], 0, 0, -1, 850, 0);
    slot(lots[1000], 1, 900, 4, 100, 1, 0, 0, true);
    slot(lots[1000], 2, 901, 4, 50, 2);
    slot(lots[1001], 0, 0, -1, 90, 0);
    slot(lots[1001], 1, 1000, 4, 10, 1, 90);  // rarer the first time, likelier after misses
    lots[1001].cumulateNumFlagId = 7000; lots[1001].cumulateNumMax = 4;
    slot(lots[1002], 0, 1010300, 0, 100, 1, 0, 8000);
    slot(lots[1004], 0, 901, 4, 100);  // after a gap: not part of the lot
    for (int i = 0; i < 8; ++i) slot(lots[2000], i, 900 + i, 4, 10);
    for (std::uint32_t i = 1; i < 4; ++i) for (int k2 = 0; k2 < 8; ++k2) slot(lots[2000 + i], k2, 950 + k2, 4, 10, 3);
    player = make(0x400);
    lock_manager();
    BbChr me = chr(0x10000000, -1, 0, 500, 800, 0, 0, 0, player);
    me.is_player = 1;
    chars = {me};
}
// GemCategoryParam as version 1.09 has it, the effects of cost 5 (id, weight in hundredths, direction, group, exclusion group,
// negative, dungeon group), from the Tomb Prospectors' "Hex Research Central" sheet.
constexpr int kGemCategories[][7] = {
    {40500, 1, 5, 2005, 400, 0, 0}, {50500, 1, 5, 5005, 500, 0, 45}, {60500, 5, 5, 4005, 600, 0, 34}, {70500, 5, 5, 4005, 700, 0, 34}, {79500, 10, 5, 1005, 800, 0, 22},
    {80500, 10, 5, 1005, 800, 0, 11}, {111500, 5, 15, 1015, 1100, 0, 11}, {121500, 5, 15, 1015, 1200, 0, 11}, {131500, 1, 15, 2015, 1300, 0, 0},
    {141500, 35, 15, 5015, 1400, 0, 45}, {151500, 40, 15, 4015, 1500, 0, 34}, {152500, 5, 15, 4015, 1500, 0, 45}, {161500, 20, 15, 4015, 1600, 0, 34},
    {162500, 5, 15, 4015, 1600, 0, 45}, {171500, 90, 15, 1015, 1700, 0, 11}, {172500, 75, 15, 3015, 1700, 0, 22}, {173500, 30, 15, 4015, 1700, 0, 34},
    {174500, 50, 15, 5015, 1700, 0, 45}, {181500, 1, 15, 5015, 1800, 0, 45}, {190500, 1, 105, 105, 1800, 1, 9}, {201500, 3, 15, 1015, 2000, 0, 14},
    {202500, 3, 15, 3015, 2000, 0, 22}, {211500, 3, 15, 1015, 2100, 0, 14}, {212500, 3, 15, 3015, 2100, 0, 22}, {221500, 1, 15, 2015, 2200, 0, 0},
    {231500, 1, 15, 5015, 2300, 0, 45}, {239500, 1, 5, 4005, 2400, 0, 34}, {240500, 1, 5, 3005, 2400, 0, 22}, {241500, 1, 15, 3015, 2400, 0, 22},
    {242500, 1, 15, 4015, 2400, 0, 34}, {250500, 1, 105, 105, 2400, 1, 9}, {259500, 1, 5, 4005, 2600, 0, 34}, {260500, 1, 5, 3005, 2600, 0, 22},
    {261500, 1, 15, 3015, 2600, 0, 22}, {262500, 1, 15, 4015, 2600, 0, 34}, {270500, 1, 105, 105, 2600, 1, 9}, {279500, 3, 5, 4005, 2800, 0, 34},
    {280500, 3, 5, 3005, 2800, 0, 22}, {281500, 3, 15, 3015, 2800, 0, 22}, {282500, 3, 15, 4015, 2800, 0, 34}, {289500, 3, 5, 4005, 2900, 0, 34},
    {290500, 3, 5, 3005, 2900, 0, 22}, {291500, 3, 15, 3015, 2900, 0, 22}, {292500, 3, 15, 4015, 2900, 0, 34}, {300500, 3, 5, 1005, 3000, 0, 14},
    {310500, 3, 5, 1005, 3100, 0, 12}, {311500, 3, 15, 1015, 3100, 0, 12}, {320500, 1, 105, 105, 3100, 1, 9}, {330500, 3, 5, 1005, 3300, 0, 13},
    {331500, 5, 15, 1015, 3300, 0, 13}, {340500, 3, 5, 4005, 3400, 0, 34}, {341500, 3, 15, 4015, 3400, 0, 35}, {350500, 1, 105, 105, 3400, 1, 9},
    {360500, 5, 5, 4005, 3600, 0, 34}, {370500, 3, 5, 1005, 3700, 0, 12}, {380500, 1, 105, 105, 3700, 1, 9}, {390500, 1, 5, 1005, 3900, 0, 11},
    {391500, 1, 15, 1015, 3900, 0, 11}, {399500, 1, 5, 3005, 4000, 0, 23}, {400500, 1, 5, 1005, 4000, 0, 14}, {401500, 1, 15, 1015, 4000, 0, 14},
    {402500, 1, 15, 3015, 4000, 0, 23}, {420500, 1, 5, 5005, 4200, 0, 45}, {421500, 1, 15, 5015, 4200, 0, 45}, {430500, 1, 5, 5005, 4300, 0, 45},
    {431500, 1, 15, 5015, 4300, 0, 45}};
// The evil spirit's recipe, its cursed one, a rune, a chalice whose shapes favour radial, and an altar with that chalice set.
inline std::uint8_t* ritual = nullptr;
inline void gems() {
    namespace P = bb::params;
    for (const auto& c : kGemCategories) {
        auto& r = row<P::GemCategoryParam>(static_cast<std::uint32_t>(c[0]));
        r.manifestRate = c[1] / 100.0f; r.directionalId = c[2]; r.cateGroupId = c[3]; r.excludeGroupId = c[4]; r.isNegative = c[5] ? 1u : 0u;
        r.holygrailTypeGroup = static_cast<std::uint32_t>(c[6]) & 0x7f;
    }
    row<P::GemCategoryParam>(1000007).manifestRate = 100;
    row<P::GemeffectParam>(1107001).categoryId = 1000007;
    const auto recipe = [](std::uint32_t id, std::int32_t second, bool curse) {
        auto& r = row<P::GemGenParam>(id);
        r.slotTypeRateA = r.slotTypeRateB = r.slotTypeRateC = 100; r.slotTypeRateD = 10; r.slotTypeRateE = -1; r.slotTypeRateF = 1;
        r.gemeffectGenParamType_0 = 4; r.gemeffectGenParam_0 = 15; r.manifestRate_0 = 100;
        r.gemeffectGenParamType_1 = second > 1000 ? 2 : 4; r.gemeffectGenParam_1 = second; r.manifestRate_1 = 100;
        if (curse) { r.gemeffectGenParamType_2 = 4; r.gemeffectGenParam_2 = 105; r.manifestRate_2 = 100; }
        r.equipableSegmentWeapon = 1;
    };
    recipe(52900, 400500, false); recipe(1052900, 400500, true); recipe(52500, 5, false);
    auto& rune = row<P::GemGenParam>(100502);
    rune.disableSlotRateModify = 1; rune.slotTypeRateA = 100; rune.gemeffectGenParamType_0 = 1; rune.gemeffectGenParam_0 = 1107001; rune.manifestRate_0 = 100; rune.equipableSegmentBody = 1;
    auto& place = row<P::GemDropDopingParam>(6509);
    place.slotTypeRateA = 100; place.slotTypeRateB = place.slotTypeRateC = 1; place.slotTypeRateD = 10;
    const std::pair<int, int> features[] = {{50, 11}, {67, 12}, {61, 13}, {14, 14}, {52, 34}, {38, 35}};
    for (const auto& [f, group] : features) {
        auto& feature = row<P::DungeonFeatureParam>(static_cast<std::uint32_t>(f));
        feature.gemDropCorrectParamId = 1000 + group;
        auto& m = row<P::GemDropModifyParam>(static_cast<std::uint32_t>(1000 + group));
        m.affinityCateId_0 = m.affinityCateId_1 = m.affinityCateId_2 = -1; m.affinityCateId_3 = group; m.affinityModifyRate_3 = 100;
    }
    auto& curse = row<P::DungeonFeatureParam>(70);
    curse.gemDropCorrectParamId = -1; curse.gemGenParamIdOffset = 1000000;
    std::uint8_t *owner = make(0x20), *gates = make(56), *gate = make(0x500);
    ritual = gate + 0x108 + 0xc8;
    image[0x593e9e8].resize(8);
    put(image[0x593e9e8].data(), 0, u(owner)); put(owner, 8, u(gates)); put(gates, 3 * 8, u(gate));
    put(ritual, 0x18, 0x1d320001u); put(ritual, 0x20, 6509u); put(ritual, 0x28, u(&row<P::HolygrailExParam>(6509)));
    std::memset(ritual + 0x30, 0xff, 72);
}
inline void features(std::initializer_list<int> all) {
    std::memset(ritual + 0x30, 0xff, 72);
    std::size_t i = 0;
    for (const int f : all) { put(ritual, 0x30 + 8 * i, 1); put(ritual, 0x34 + 8 * i, f); ++i; }
}
}  // namespace fake
