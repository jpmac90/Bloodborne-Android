// Enemy Stats: a bbhost plugin (docs/plugins.md). While the hunter is locked on to an enemy, a panel over the picture shows its
// name, health, defenses, resistances and item drops with their chances. It only reads: nothing of the game's is written or
// hooked, and none of its code is called, so it is not a gameplay plugin and changes no rules online. Other players are never shown.
//
//   [enemy_stats]
//   show = true          # the panel
//   corner = "Top right" # Top right, Top left, Bottom right, Bottom left
//   size = 1.0           # 0.5 to 2
//   opacity = 0.9        # of the panel's background
//   defenses = true
//   attack = 300         # the hit that "damage taken" is worked out for: your weapon's attack
//   poise = true         # its poise and super armor, live
//   numbers = false      # the defense numbers instead
//   drops = true
//   gems = true          # under a gem drop: its likely shape and effects
//
// Where it comes from:
// - The lock-on: LOCK_TGT_MAN, the game's lock-on manager (see "The lock-on"): its switch says whether the player is locked on, its
//   list of lock-on points whose point is held. The player's own +0xf8 and +0x100 are not enough: the game sets them as well for one
//   the hunter only turns to, such as the Doll.
// - The defenses: the enemy's NpcParam row, as the game loaded it, and the effects on it, which carry an area's, a dungeon's and New
//   Game+'s scaling. def_phys is the defense against blood (gun) damage; def_slash, def_blow and def_thrust are percent on top of it
//   for regular physical, blunt and thrust. ("BBCalc" by praske works 301 enemies out so; the tests check some of them.)
// - The drops: its ItemLotParam rows, weighed as the game's roll weighs them (src/decomp/items/item_lots.cpp): each row and the
//   ones after it draw one slot, discovery counts for the slots that ask for it, a row's misses so far raise its rarer slots, and a
//   one-time drop the player has is out of the running. Discovery is the game's own (src/decomp/player/player_data.cpp).
// - Blood gems and runes: the drop names a recipe (GemGenParam) that the game rolls; gems.hpp has the odds. In a chalice dungeon
//   the rites and features count, read from the selected altar's ritual (include/bbhost/engine/sprj/holygrail.hpp).
// - The names: the game's text for bosses, named hunters and items (whatever its language, as far as the panel's ASCII letters go), else
//   the model's name (names.hpp).
#include "bbhost/sdk.hpp"
#include "bbhost/engine/symbols.hpp"

#include "names.hpp"
#include "panel.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>

extern "C" BB_PLUGIN_EXPORT const BbPluginInfo bb_plugin_info = {
    BB_PLUGIN_API_VERSION,
    0,
    "enemy_stats",
    "Enemy Stats",
    "1.5.1",
    "John",
    "Shows the enemy you are locked on to: name, health, what hurts it, resistances, and item drops with their chances.",
};

extern "C" BB_PLUGIN_EXPORT const BbOption bb_plugin_options[] = {
    {BB_OPT_BOOL | BB_OPT_LIVE, "show", "Show the panel", "Lock on to an enemy to see its stats.", "true", 0, 0, nullptr},
    {BB_OPT_CHOICE | BB_OPT_LIVE, "corner", "Corner", "Where the panel is.", "Top right", 0, 0, "Top right|Top left|Bottom right|Bottom left"},
    {BB_OPT_FLOAT | BB_OPT_LIVE, "size", "Size", "The letters are drawn in whole pixels, so they grow in steps.", "1.0", 0.5, 2.0, nullptr},
    {BB_OPT_FLOAT | BB_OPT_LIVE, "opacity", "Background", "How solid the panel's background is.", "0.9", 0.5, 1.0, nullptr},
    {BB_OPT_BOOL | BB_OPT_LIVE, "defenses", "Damage taken and resistances", "How much of a hit gets through, by kind of damage. Gold is what hurts it most.", "true", 0, 0, nullptr},
    {BB_OPT_INT | BB_OPT_LIVE, "attack", "Your attack", "Damage taken is worked out for a hit this strong: set it to your weapon's attack.", "300", 0, 2000, nullptr},
    {BB_OPT_BOOL | BB_OPT_LIVE, "numbers", "Defense numbers", "Show the enemy's defenses instead of damage taken. Lower is weaker.", "false", 0, 0, nullptr},
    {BB_OPT_BOOL | BB_OPT_LIVE, "poise", "Poise and super armor", "How much it can take before it staggers, live, and what its moves add to that.", "true", 0, 0, nullptr},
    {BB_OPT_BOOL | BB_OPT_LIVE, "drops", "Item drops", "Chances with your discovery now. One-time drops you have say taken.", "true", 0, 0, nullptr},
    {BB_OPT_BOOL | BB_OPT_LIVE, "gems", "Blood gem details",
     "Under a blood gem or rune: its likeliest shape and effects. In a chalice dungeon the odds count its rites.", "true", 0, 0, nullptr},
    {BB_OPT_END, nullptr, nullptr, nullptr, nullptr, 0, 0, nullptr}};

#ifdef ENEMY_STATS_COPIED_ROWS
extern "C" std::uint64_t enemy_stats_row_address(const char* table, std::uint32_t id);
#endif
namespace {

using namespace enemy_stats;
using Clock = std::chrono::steady_clock;
using NpcRow = bb::NPC_PARAM_ST;
using LotRow = bb::ITEMLOT_PARAM_ST;

bb::Plugin g;
bool g_show = true;
Look g_look;

template <typename T>
bool read(std::uint64_t at, T* out) {
    return at >= 0x10000 && g.api->read(at, out, sizeof(T)) == 0;
}
std::uint64_t pointer(std::uint64_t at) {
    std::uint64_t p = 0;
    return read(at, &p) ? p : 0;
}

// Where the game keeps a row: bbhost hands out the game's own. The Android host hands out copies and says where they are from.
template <typename Table>
std::uint64_t row_address(std::uint32_t id) {
#ifdef ENEMY_STATS_COPIED_ROWS
    return enemy_stats_row_address(Table::name, id);
#else
    return reinterpret_cast<std::uint64_t>(g.param<Table>(id));
#endif
}

// ---- The game's text ----------------------------------------------------------
//
// MsgRepository (its slot 0x5940300): +0x8 the versions' tables, version 0's a pointer per category to an FMG: groups at
// +0xc, string offsets at +0x18, the groups from +0x28 (first index, first id, last id), UTF-16 strings.
constexpr std::uint64_t kMsgRepository = 0x5940300;
constexpr std::uint32_t kGoods = 10, kWeapons = 11, kArmor = 12, kNpcs = 18;

// Printable ASCII, accents dropped. Empty when most of it is not (another alphabet).
std::string plain(const std::uint16_t* w, std::size_t n) {
    static const char* const kLatin =  // U+00C0 on
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
    std::string s;
    std::size_t lost = 0;
    for (std::size_t i = 0; i < n && w[i] && w[i] != '\n'; ++i) {
        const std::uint16_t c = w[i];
        if (c >= 32 && c < 127) s += static_cast<char>(c);
        else if (c >= 0xc0 && c < 0x100) s += kLatin[c - 0xc0];
        else if (c == 0x2018 || c == 0x2019) s += '\'';
        else if (c == 0x201c || c == 0x201d) s += '"';
        else if (c == 0x2013 || c == 0x2014) s += '-';
        else if (c == 0xa0) s += ' ';
        else ++lost;
    }
    return lost * 2 > s.size() ? std::string() : s;
}
std::string game_text(std::uint32_t category, std::uint32_t id) {
    const std::uint64_t repository = pointer(kMsgRepository), versions = pointer(repository + 8), tables = pointer(versions);
    const std::uint64_t fmg = tables ? pointer(tables + category * 8ull) : 0;
    std::int32_t groups = 0;
    if (!fmg || !read(fmg + 0xc, &groups) || groups <= 0 || groups > 100000) return {};
    std::uint64_t offsets = pointer(fmg + 0x18);
    if (offsets < 0x10000000) offsets += fmg;
    struct Group {
        std::int32_t index;
        std::uint32_t first, last, pad;
    };
    std::vector<Group> all(static_cast<std::size_t>(groups));
    if (g.api->read(fmg + 0x28, all.data(), all.size() * sizeof(Group)) != 0) return {};
    for (const Group& group : all) {
        if (id < group.first || id > group.last) continue;
        const std::uint64_t offset = pointer(offsets + (static_cast<std::uint64_t>(static_cast<std::uint32_t>(group.index)) + (id - group.first)) * 8);
        if (!offset) return {};
        std::uint16_t w[80] = {};
        for (std::size_t have = 0, step = 80; have < 80 && step;) {  // in smaller steps near the end of its memory
            const std::size_t n = std::min(step, std::size_t{80} - have);
            if (g.api->read(fmg + offset + have * 2, w + have, n * 2) == 0) have += n;
            else step /= 2;
        }
        return plain(w, 80);
    }
    return {};
}

std::string item_name(std::int32_t category, std::int32_t id) {
    const auto u = static_cast<std::uint32_t>(id);
    std::string s;
    if (category == 4) s = game_text(kGoods, u);
    else if (category == 1) s = game_text(kArmor, u);
    else if (category == 0) {
        s = game_text(kWeapons, u);
        if (s.empty()) s = game_text(kWeapons, u / 10000 * 10000);  // an upgraded one has its base weapon's name
    }
    if (!s.empty()) return s;
    const char* kind = category == 0 ? "Weapon" : category == 1 ? "Attire" : category == 4 ? "Item" : category == 8 ? "Gem or rune" : "Item";
    if (category == 15) return "Item by dungeon level";  // named by an ItemLotLvdepParam row the kill picks
    return std::string(kind) + " " + std::to_string(id);
}

// ---- Effects and the defenses ----------------------------------------------------

// fn(row) for the SpEffectParam row of every effect in effect on a character.
template <typename Fn>
void each_effect(std::uint64_t character, Fn&& fn) {
    const std::uint64_t holder = pointer(character + 0x1c8);
    std::uint64_t node = holder ? pointer(holder + 8) : 0;
    for (int i = 0; node && i < 512; ++i, node = pointer(node + 0x58)) {
        std::uint32_t state = 0;
        if (!read(node + 0x1c, &state) || (state & 0x800c0003u)) continue;
        if (const std::uint64_t row = pointer(node + 0x48)) fn(row);
    }
}
void defend(const NpcRow& row, std::uint64_t character, Enemy* e) {
    double rate[4] = {1, 1, 1, 1}, points[4] = {}, after[7] = {1, 1, 1, 1, 1, 1, 1};  // physical, arcane, fire, bolt
    each_effect(character, [&](std::uint64_t at) {
        // +0x1c: damage times this, by kind (slash, blow, thrust, neutral, magic, fire, thunder); +0x68 the defenses times this;
        // +0x78 and points on them.
        float cut[7], times[4];
        std::int32_t plus[4];
        if (!read(at + 0x1c, &cut) || !read(at + 0x68, &times) || !read(at + 0x78, &plus)) return;
        const auto sane = [](float v) { return std::isfinite(v) && v >= 0.0f && v < 100.0f ? static_cast<double>(v) : 1.0; };
        for (int i = 0; i < 7; ++i) after[i] *= sane(cut[i]);
        for (int i = 0; i < 4; ++i) rate[i] *= sane(times[i]), points[i] += std::abs(plus[i]) < 100000 ? plus[i] : 0;
    });
    const auto physical = [&](int percent) { return std::max(0.0, row.def_phys * (1.0 + percent / 100.0) * rate[0] + points[0]); };
    e->physical = {physical(row.def_slash), after[0]};
    e->blunt = {physical(row.def_blow), after[1]};
    e->thrust = {physical(row.def_thrust), after[2]};
    e->blood = {physical(0), after[3]};
    e->arcane = {std::max(0.0, row.def_mag * rate[1] + points[1]), after[4]};
    e->fire = {std::max(0.0, row.def_fire * rate[2] + points[2]), after[5]};
    e->bolt = {std::max(0.0, row.def_thunder * rate[3] + points[3]), after[6]};
}

// ---- Poise -----------------------------------------------------------------------
//
// SprjChrSuperArmorModule (include/bbhost/engine/sprj/chr_module.hpp): ChrIns +0x3b0 -> the character's modules, +0x48 -> this one,
// which knows its owner at +0x08. A hit takes from `current` (+0x10), what is left over from the reserve (+0x18), and with nothing
// left the byte at +0x20 says it is broken. The limit (+0x14) is the enemy's own, its moves' and its effects' together.
Poise poise_of(const BbChr& c, const NpcRow* row) {
    Poise p;
    const std::uint64_t who = reinterpret_cast<std::uint64_t>(c.ins), module = pointer(pointer(who + 0x3b0) + 0x48);
    float v[4] = {};
    std::uint8_t broken = 0;
    if (!module || pointer(module + 0x08) != who || !read(module + 0x10, &v) || !read(module + 0x20, &broken)) return p;
    for (const float x : v)
        if (!std::isfinite(x) || std::fabs(x) > 100000.0f) return p;
    p.known = true;
    p.broken = broken != 0;
    p.limit = std::max(0.0f, v[1]);
    p.now = std::clamp(static_cast<double>(v[0]), 0.0, std::max(p.limit, static_cast<double>(v[0])));
    p.reserve = std::max(0.0f, v[2]);
    p.limit = std::max(p.limit, p.now);
    double own = row && row->superArmorDurability > 0 ? row->superArmorDurability : 0;
    each_effect(who, [&](std::uint64_t at) {
        std::int16_t points = 0;
        if (read(at + 0x13a, &points)) own += points;
    });
    p.own = std::clamp(own, 0.0, p.limit);
    return p;
}

// ---- Discovery and the drops ----------------------------------------------------

// The game's item discovery (sub_1981830): 1 below 8 arcane, 1.7 at 30, 2.1 from 50, plus every effect's itemDropRate while one
// of the hunter's is an item-discovery effect. Its constants are read where the game reads them.
float discovery(std::uint64_t player) {
    float bonus = 0.0f;
    bool any = false;
    each_effect(player, [&](std::uint64_t row) {
        std::uint16_t info = 0;
        float rate = 0.0f;
        if (!read(row + 0x156, &info) || !read(row + 0x1fc, &rate)) return;
        any = any || info == 0x42;
        bonus += rate;
    });
    if (!any) bonus = 0.0f;
    float k[10] = {};  // 1, 8, 30, 2.1, 50, -30, 0.02, 1.7, -8, 0.0318
    if (g.api->read(0x4d26ac0, k, sizeof(k)) != 0) return 1.0f;
    const auto arcane = static_cast<float>(g.stat("arcane", 0));
    const float base = k[1] > arcane ? k[0] : k[2] > arcane ? (arcane + k[8]) * k[9] + k[0] : k[4] > arcane ? (arcane + k[5]) * k[6] + k[7] : k[3];
    const float r = bonus + base;
    return r > 0.0f ? r : 0.0f;
}

// ---- Blood gems and runes ---------------------------------------------------------

// What the place does to a gem's roll.
struct Place {
    std::uint32_t doping = 0;     // its GemDropDopingParam row: the chalice's id, or the map's as a number (21010000)
    std::uint32_t recipe_add = 0;  // curses: a cursed dungeon's drops use the recipe 1000000 further on
    std::vector<GemBoost> boosts;
    bool dungeon = false;  // in a chalice dungeon whose ritual was found
    bool operator==(const Place& o) const { return doping == o.doping && recipe_add == o.recipe_add && boosts == o.boosts && dungeon == o.dungeon; }
};
Place place() {
    namespace P = bb::params;
    Place p;
    std::uint32_t block = 0;
    if (g.api->player_block(&block) != 0) return p;
    const bb::Block b = bb::Block::of(block);
    p.doping = b.area * 1000000u + b.block * 10000u;
    if (!g.param<P::GemDropDopingParam>(p.doping)) p.doping = b.area * 1000000u;
    if (b.area != 29) return p;
    // The altar in use: flags 0x233c to 0x2342, the first one set. Its ritual: SprjHolygrail +8 -> gates, gate +0x108 the helper,
    // whose selection at +0xc8 has the map at +0x18, the chalice at +0x20 with its row at +0x28 and nine {lot, feature} at +0x30.
    std::uint32_t bank = 0;
    while (bank < 7 && !g.flag(0x233c + bank)) ++bank;
    if (bank == 7) return p;
    const std::uint64_t altar = pointer(pointer(pointer(bb::SPRJ_HOLYGRAIL_SINGLETON_PTR.bn()) + 8) + bank * 8), ritual = altar + 0x108 + 0xc8;
    std::uint32_t map = 0, chalice = 0;
    std::int32_t pairs[9][2] = {};
    if (!altar || !read(ritual + 0x18, &map) || !read(ritual + 0x20, &chalice) || !read(ritual + 0x30, &pairs)) return p;
    const auto* row = g.param<P::HolygrailExParam>(chalice);
    if (map >> 24 != 29 || !row || pointer(ritual + 0x28) != row_address<P::HolygrailExParam>(chalice)) return p;
    p.dungeon = true;
    p.doping = chalice;
    for (const auto& [lot, feature] : pairs) {
        const auto* f = feature >= 0 ? g.param<P::DungeonFeatureParam>(static_cast<std::uint32_t>(feature)) : nullptr;
        if (!f) continue;
        p.recipe_add += f->gemGenParamIdOffset;
        const auto* m = f->gemDropCorrectParamId >= 0 ? g.param<P::GemDropModifyParam>(static_cast<std::uint32_t>(f->gemDropCorrectParamId)) : nullptr;
        if (!m) continue;
        const auto add = [&](std::int32_t group, std::int32_t dungeon_group, float times) {
            if ((group > 0 || dungeon_group > 0) && times > 0.0f) p.boosts.push_back({group, dungeon_group, times});
        };
        add(m->affinityCateId_0, -1, m->affinityModifyRate_0);
        add(m->affinityCateId_1, -1, m->affinityModifyRate_1);
        add(m->affinityCateId_2, -1, m->affinityModifyRate_2);
        add(-1, m->affinityCateId_3, m->affinityModifyRate_3);
    }
    return p;
}
const std::vector<GemCategory>& gem_categories() {
    static std::vector<GemCategory> all;
    if (all.empty())
        g.each_row<bb::params::GemCategoryParam>([](std::uint32_t id, const auto& r) {
            all.push_back({static_cast<std::int32_t>(id), r.directionalId, r.cateGroupId, r.excludeGroupId, static_cast<std::int32_t>(r.holygrailTypeGroup),
                           r.manifestRate, r.isNegative != 0});
        });
    return all;
}
Gem gem_of(std::int32_t id, const Place& at) {
    namespace P = bb::params;
    Gem gem;
    const auto* r = g.param<P::GemGenParam>(static_cast<std::uint32_t>(id) + at.recipe_add);
    if (!r) return gem;
    const std::vector<GemCategory>& all = gem_categories();
    gem.rolls = gem_rolls({{r->gemeffectGenParamType_0, r->gemeffectGenParam_0, r->manifestRate_0}, {r->gemeffectGenParamType_1, r->gemeffectGenParam_1, r->manifestRate_1},
                           {r->gemeffectGenParamType_2, r->gemeffectGenParam_2, r->manifestRate_2}, {r->gemeffectGenParamType_3, r->gemeffectGenParam_3, r->manifestRate_3},
                           {r->gemeffectGenParamType_4, r->gemeffectGenParam_4, r->manifestRate_4}, {r->gemeffectGenParamType_5, r->gemeffectGenParam_5, r->manifestRate_5}},
                          all, at.boosts, [&](std::int32_t effect) -> const GemCategory* {
                              const auto* e = g.param<P::GemeffectParam>(static_cast<std::uint32_t>(effect));
                              const auto c = std::find_if(all.begin(), all.end(), [&](const GemCategory& x) { return e && x.id == e->categoryId; });
                              return c == all.end() ? nullptr : &*c;
                          });
    if (gem.rolls.empty()) return gem;
    gem.known = true;
    gem.rough = !at.dungeon;
    gem.rune = r->equipableSegmentBody && !r->equipableSegmentWeapon;
    const float recipe[6] = {r->slotTypeRateA, r->slotTypeRateB, r->slotTypeRateC, r->slotTypeRateD, r->slotTypeRateE, r->slotTypeRateF};
    const auto* d = r->disableSlotRateModify ? nullptr : g.param<P::GemDropDopingParam>(at.doping);
    if (d) {
        const float rates[6] = {d->slotTypeRateA, d->slotTypeRateB, d->slotTypeRateC, d->slotTypeRateD, d->slotTypeRateE, d->slotTypeRateF};
        gem.shapes = gem_shapes(recipe, rates);
    } else {
        gem.shapes = gem_shapes(recipe, nullptr);
    }
    return gem;
}

// The same, kept: the odds only change with the place.
const Gem& known_gem(std::int32_t id, const Place& at) {
    static Place where;
    static std::map<std::int32_t, Gem> all;
    if (!(where == at)) {
        all.clear();
        where = at;
    }
    const auto it = all.find(id);
    return it != all.end() ? it->second : all[id] = gem_of(id, at);
}

// One lot: its row and every row after it, until an id is missing; each draws one slot.
void add_lot(std::uint32_t lot, float found, const Place& at, std::vector<Drop>* out) {
    for (std::uint32_t id = lot; id < lot + 64; ++id) {
        const LotRow* row = g.param<bb::params::ItemLotParam>(id);
        if (!row) return;
        LotRow r;
        std::memcpy(static_cast<void*>(&r), row, sizeof(r));
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&r);
        const auto s32 = [&](std::size_t at) { std::int32_t v; std::memcpy(&v, bytes + at, 4); return v; };
        const auto u16 = [&](std::size_t at) { std::uint16_t v; std::memcpy(&v, bytes + at, 2); return v; };
        // How often the row has missed: eight flags as a number.
        float misses = 0.0f;
        if (r.cumulateNumMax && r.cumulateNumFlagId >= 0) {
            std::uint32_t n = 0;
            for (std::uint32_t i = 0; i < 8; ++i)
                if (g.flag(static_cast<std::uint32_t>(r.cumulateNumFlagId) + i)) n |= 1u << i;
            misses = static_cast<float>(std::min<std::uint32_t>(n, r.cumulateNumMax)) / static_cast<float>(r.cumulateNumMax);
        }
        std::uint64_t total = 0;
        std::uint32_t weight[8] = {};
        bool taken[8] = {}, once[8] = {};
        const std::uint16_t luck = u16(0x92);
        for (std::size_t i = 0; i < 8; ++i) {
            const float base = u16(0x40 + 2 * i) * 100.0f, later = u16(0x50 + 2 * i) * 100.0f;
            if (!(base > 0.0f) && !(later > 0.0f)) continue;
            std::int32_t flag = s32(0x60 + 4 * i);
            if (flag == 0) flag = r.getItemFlagId;
            once[i] = flag > 0;
            taken[i] = flag > 0 && g.flag(static_cast<std::uint32_t>(flag));
            if (taken[i]) continue;
            const float w = (base + misses * (later - base)) * ((luck >> i & 1) ? found : 1.0f);
            if (w > 0.0f) weight[i] = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(w));
            total += weight[i];
        }
        for (std::size_t i = 0; i < 8; ++i) {
            const std::int32_t item = s32(4 * i), category = s32(0x20 + 4 * i);
            if ((!weight[i] && !taken[i]) || item < 0 || category < 0 || (item == 0 && category != 0) || !bytes[0x8a + i]) continue;
            Drop d;
            d.name = item_name(category, item);
            if (category == 8) {
                d.gem = known_gem(item, at);
                if (d.gem.known) d.name = d.gem.rune ? "Rune" : d.gem.cursed() ? "Cursed blood gem" : "Blood gem";
            }
            d.count = bytes[0x8a + i];
            d.once = once[i];
            d.taken = taken[i];
            d.chance = total ? static_cast<double>(weight[i]) / static_cast<double>(total) : 0.0;
            out->push_back(std::move(d));
        }
    }
}

// ---- One enemy ------------------------------------------------------------------

std::string enemy_name(const BbChr& c, const NpcRow* row) {
    if (row && row->nameId > 0)
        if (std::string s = game_text(kNpcs, static_cast<std::uint32_t>(row->nameId)); !s.empty()) return s;
    if (const char* s = model_name(c.model)) return s;
    if (c.model < 1000) return "Hunter or townsperson";  // people share the player's model, c0000
    return "Enemy c" + std::to_string(c.model);
}
Enemy describe(const BbChr& c, std::uint64_t player) {
    Enemy e;
    e.npc = c.npc_param;
    const NpcRow* row = g.param<bb::params::NpcParam>(static_cast<std::uint32_t>(c.npc_param));
    e.name = enemy_name(c, row);
    if (!row) return e;
    e.stats = true;
    defend(*row, reinterpret_cast<std::uint64_t>(c.ins), &e);
    e.slow_poison = row->resist_poison;
    e.rapid_poison = row->resist_blood;
    const float found = discovery(player);
    const Place at = place();
    std::set<std::int32_t> seen;
    for (const std::int32_t lot : {row->itemLotId_1, row->itemLotId_2, row->itemLotId_3, row->itemLotId_4, row->itemLotId_5, row->itemLotId_6})
        if (lot > 0 && seen.insert(lot).second) add_lot(static_cast<std::uint32_t>(lot), found, at, &e.drops);
    return e;
}

// The NpcParam row of a character that has the player's class (PlayerIns, 0x570 bytes): the hunters the game plays itself. The
// host's list gives -1 for them, as for other players. NpcIns keeps a reference {id, row} at +0x3c8; where PlayerIns keeps its own
// is not documented, so its fields after ChrIns are searched for one. The row's address has to be the very one the game has for
// that id, which nothing else in there can be by chance. -1 when there is none: another player - or, with no other player in the
// world, a hunter whose row was not found, who is shown without the numbers.
std::int32_t hunter_param(const BbChr& c) {
    const auto refers = [](std::uint64_t at) -> std::int32_t {
        std::int32_t id = -1;
        if (!read(at, &id) || id <= 0) return -1;
        const std::uint64_t row = pointer(at + 8);
        return row && row == row_address<bb::params::NpcParam>(static_cast<std::uint32_t>(id)) ? id : -1;
    };
    for (std::uint64_t off = 0x3b8; off + 8 <= 0x570; off += 8) {
        const std::uint64_t at = reinterpret_cast<std::uint64_t>(c.ins) + off;
        std::int32_t id = refers(at);
        if (id < 0) id = refers(pointer(at));
        if (id >= 0) return id;
    }
    return -1;
}

// Why an enemy shows no drops: the lots its row names, and what is in the first slots of each.
void log_empty(std::int32_t npc) {
    const NpcRow* row = g.param<bb::params::NpcParam>(static_cast<std::uint32_t>(npc));
    if (!row) return;
    std::string s;
    for (const std::int32_t lot : {row->itemLotId_1, row->itemLotId_2, row->itemLotId_3, row->itemLotId_4, row->itemLotId_5, row->itemLotId_6}) {
        s += (s.empty() ? "" : "; ") + std::to_string(lot);
        const LotRow* r = lot > 0 ? g.param<bb::params::ItemLotParam>(static_cast<std::uint32_t>(lot)) : nullptr;
        if (lot > 0 && !r) s += " (no such lot)";
        if (!r) continue;
        s += " (";
        for (std::size_t i = 0; i < 3; ++i) {
            std::int32_t item = 0, category = 0;
            std::uint16_t points = 0;
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(r);
            std::memcpy(&item, bytes + 4 * i, 4), std::memcpy(&category, bytes + 0x20 + 4 * i, 4), std::memcpy(&points, bytes + 0x40 + 2 * i, 2);
            s += (i ? ", " : "") + std::to_string(category) + ":" + std::to_string(item) + " x" + std::to_string(bytes[0x8a + i]) + " at " + std::to_string(points);
        }
        s += ", flag " + std::to_string(r->getItemFlagId) + ")";
    }
    g.log("enemy_stats: no drops for NpcParam %d; its lots: %s", npc, s.c_str());
}
// For checking the odds against the game: what the roll was worked out from.
void log_gems(const Enemy& e) {
    for (const Drop& d : e.drops) {
        if (!d.gem.known) continue;
        const Place at = place();
        std::string s = at.dungeon ? "chalice " + std::to_string(at.doping) : "place " + std::to_string(at.doping);
        if (at.recipe_add) s += ", curse " + std::to_string(at.recipe_add);
        for (const GemBoost& b : at.boosts) s += ", group " + std::to_string(std::max(b.group, b.dungeon_group)) + " x" + std::to_string(std::lround(b.times));
        for (const auto& shape : d.gem.shapes) s += ", " + shape.first + " " + percent(shape.second);
        g.log("enemy_stats: gem odds: %s", s.c_str());
        return;
    }
}

// ---- The lock-on ----------------------------------------------------------------
//
// LOCK_TGT_MAN (its slot 0x593e860). Its switches at +0x2820, one byte each: locked on, the button's request, drop the lock
// (plugins/hunter_cam/hunter_cam.cpp has the same three). Before them, from +0x20, a pool of 64 lock-on points in range, 0xa0 bytes each, as
// in the engine's other games (Smithbox, src/Andre/Andre.Memory/{DS3,SDT,ER}/Layouts/LockTgtMan.cs, LockOnCandidate.cs, LockOnPoint.cs):
// the position first, at +0x88 the character's point, which has its owner's handle, at +0x90 flags, 0x20 the one held "or the one
// a lock-on would pick". +0x2830 -> +0x60 is the follow camera, which turns to the point at +0x250 while locked on
// (src/decomp/camera/follow_camera.cpp). Which of these hold in Bloodborne is checked as they are read: a point only counts
// when it is where the camera or the hunter looks and names a character that is there.
constexpr std::uint64_t kLockTgtMan = 0x593e860, kWorldChrMan = 0x593e878;
constexpr std::size_t kPool = 0x20, kEntries = 64, kEntry = 0xa0;

float apart(const float a[3], const float b[3]) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

struct Lock {
    bool on = false, request = false, faced = false;  // faced: the hunter turns to someone (+0xf8), locked on or not
    float camera[3] = {}, hunter[3] = {};             // the points the two look at
    bool has_camera = false, has_hunter = false;
    const float* point() const { return has_camera ? camera : has_hunter ? hunter : nullptr; }
    float off(const float p[3]) const { return std::min(has_camera ? apart(p, camera) : 1e9f, has_hunter ? apart(p, hunter) : 1e9f); }
};
Lock read_lock(std::uint64_t player) {
    Lock l;
    const std::uint64_t man = pointer(kLockTgtMan);
    std::uint8_t f[3] = {}, faced = 0;
    if (!man || !read(man + 0x2820, &f)) return l;
    l.on = f[0] != 0;
    l.request = f[1] != 0;
    l.faced = read(player + 0xf8, &faced) && faced;
    if (!l.on) return l;
    const auto point = [](std::uint64_t at, float (&p)[3]) {
        return at >= 0x10000 && read(at, &p) && std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && (p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f);
    };
    const std::uint64_t camera = pointer(pointer(man + 0x2830) + 0x60);
    l.has_camera = camera && point(camera + 0x250, l.camera);
    l.has_hunter = l.faced && point(player + 0x100, l.hunter);
    return l;
}
// The character a lock-on point belongs to: its handle is in the point (at +0x78 in Sekiro), and nothing else in there looks like one.
const BbChr* owner_of(std::uint64_t point, const std::vector<BbChr>& all) {
    std::uint32_t words[0x90 / 4] = {};
    if (point < 0x10000 || !read(point, &words)) return nullptr;
    const auto who = [&](std::uint32_t handle) -> const BbChr* {
        if (handle >> 28 != 1) return nullptr;
        for (const BbChr& c : all)
            if (c.handle == handle && !c.is_player) return &c;
        return nullptr;
    };
    if (const BbChr* c = who(words[0x78 / 4])) return c;
    for (const std::uint32_t w : words)
        if (const BbChr* c = who(w)) return c;
    return nullptr;
}
// The points of the pool that have an owner here, with how far each is from what is looked at.
struct LockPoint {
    const BbChr* owner;
    float off;
    bool marked;
};
std::vector<LockPoint> lock_points(const Lock& l, const std::vector<BbChr>& all) {
    static std::array<std::uint8_t, kEntries * kEntry> pool;
    std::vector<LockPoint> v;
    const std::uint64_t man = pointer(kLockTgtMan);
    if (!man || g.api->read(man + kPool, pool.data(), pool.size()) != 0) return v;
    for (std::size_t i = 0; i < kEntries; ++i) {
        const std::uint8_t* e = &pool[i * kEntry];
        float p[3];
        std::uint64_t point = 0;
        std::memcpy(p, e, sizeof(p)), std::memcpy(&point, e + 0x88, 8);
        if (const BbChr* c = owner_of(point, all))
            v.push_back({c, std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) ? l.off(p) : 1e9f, (e[0x90] & 0x20) != 0});
    }
    return v;
}
// The owner of the point that is held: the one that is where the camera or the hunter looks, else the only one marked. The game goes
// on while the Android version reads, so the target may have moved a little between two reads.
const BbChr* held(const std::vector<LockPoint>& points) {
    const BbChr *best = nullptr, *marked = nullptr;
    float best_score = 1e9f;
    bool several = false;
    for (const LockPoint& p : points) {
        if (p.marked) several = several || (marked && marked != p.owner), marked = p.owner;
        const float score = p.off - (p.marked ? 1.0f : 0.0f);
        if (p.off < 1.5f && score < best_score) best_score = score, best = p.owner;
    }
    return best ? best : several ? nullptr : marked;
}

// ---- The target by its body --------------------------------------------------------
//
// For when the pool does not say: the locked-on point is known, not whose it is. Only characters with a point in the pool are asked,
// unless none ever had one (the layout above would not be this game's then). Each frame every character gets a distance from that point to its body (a capsule from its
// NpcParam row); the target's stays small however it moves, a bystander's does not, so the smoothed distances tell them apart even
// in a pack. A point that jumps is a switch to another target, and the choice starts again.
class Target {
public:
    void reset() { seen_.clear(); have_ = false; handle_ = 0; }
    // The character locked onto, or nullptr.
    const BbChr* choose(const std::vector<BbChr>& all, const float point[3]) {
        if (have_ && apart(point, last_) > 1.5f) reset();
        std::copy(point, point + 3, last_);
        have_ = true;
        std::map<std::uint32_t, float> now;
        const BbChr* best = nullptr;
        float best_score = kFar;
        for (const BbChr& c : all) {
            if (c.is_player || (c.hp <= 0 && c.handle != handle_)) continue;
            const float d = to_body(c, point);
            if (!(d < kFar)) continue;
            const auto was = seen_.find(c.handle);
            const float smooth = was == seen_.end() ? d : was->second + (d - was->second) * 0.15f;
            now[c.handle] = smooth;
            const float score = smooth - (c.handle == handle_ ? 0.1f : 0.0f);  // no flicker between two that are as near
            if (score < best_score) {
                best_score = score;
                best = &c;
            }
        }
        seen_.swap(now);
        handle_ = best ? best->handle : 0;
        return best;
    }

private:
    static constexpr float kFar = 12.0f;  // metres: the largest bosses' lock points are off their own capsule
    std::map<std::uint32_t, float> seen_;
    float last_[3] = {};
    bool have_ = false;
    std::uint32_t handle_ = 0;

    static float to_body(const BbChr& c, const float p[3]) {
        float height = 1.8f, radius = 0.4f;
        if (c.npc_param >= 0)
            if (const NpcRow* row = g.param<bb::params::NpcParam>(static_cast<std::uint32_t>(c.npc_param))) {
                if (row->hitHeight > 0.0f && row->hitHeight < 100.0f) height = row->hitHeight;
                if (row->hitRadius > 0.0f && row->hitRadius < 50.0f) radius = row->hitRadius;
            }
        const float up = p[1] < c.pos[1] ? c.pos[1] - p[1] : std::max(0.0f, p[1] - c.pos[1] - height);
        // The middle of a body beats the edge of the one beside it: distance inside the radius counts too, for less.
        const float across = std::hypot(p[0] - c.pos[0], p[2] - c.pos[2]);
        return std::hypot(across > radius ? across - radius + radius * 0.25f : across * 0.25f, up);
    }
};

Target g_target;
bool g_pool_known = false;           // a point of the pool has had an owner: the pool is as described
std::uint32_t g_held = 0;            // the handle locked on to
std::uint32_t g_switch = 0;            // another one, seen once
Clock::time_point g_held_at;         // when it was last seen so
int g_lock_logged = 0;

// The character locked on to, or nullptr.
const BbChr* locked_on(const Lock& l, const std::vector<BbChr>& all, Clock::time_point now) {
    const auto by_handle = [&](std::uint32_t handle) -> const BbChr* {
        for (const BbChr& c : all)
            if (handle && c.handle == handle && !c.is_player) return &c;
        return nullptr;
    };
    std::vector<LockPoint> points;
    const char* how = "nobody";
    const BbChr* c = nullptr;
    if (l.on) {
        points = lock_points(l, all);
        g_pool_known = g_pool_known || !points.empty();
        c = held(points);
        if (c) {
            how = "by its lock-on point";
            g_target.reset();
        } else if (l.point()) {
            std::vector<BbChr> some;
            for (const BbChr& x : all)
                if (!g_pool_known || std::any_of(points.begin(), points.end(), [&](const LockPoint& p) { return p.owner->handle == x.handle; })) some.push_back(x);
            if (const BbChr* near = g_target.choose(some, l.point())) c = by_handle(near->handle), how = "by where it stands";
        }
    } else {
        g_target.reset();
    }
    // One odd read is not a switch, nor the end of a lock.
    if (c && g_held && c->handle != g_held && c->handle != g_switch && by_handle(g_held)) {
        g_switch = c->handle;
        c = by_handle(g_held);
    } else if (c) {
        g_held = c->handle;
        g_switch = 0;
        g_held_at = now;
    } else if (g_held && now - g_held_at < std::chrono::milliseconds(l.on ? 400 : 120)) {
        c = by_handle(g_held);
    } else {
        g_held = g_switch = 0;
    }
    // For checking all this against the game: every change of what it says.
    static std::array<std::uint32_t, 4> said{};
    const std::array<std::uint32_t, 4> now_says{l.on, l.faced && g_lock_logged < 60, c ? c->handle : 0, static_cast<std::uint32_t>(how[0] == 'n' ? 0 : how[3])};
    if (said != now_says && g_lock_logged < 200) {
        ++g_lock_logged;
        g.log("enemy_stats: lock-on %s (button %d), the hunter turns to %s; camera's point %s, %zu lock-on points: c%04u, %s", l.on ? "on" : "off", l.request ? 1 : 0,
              l.faced ? "someone" : "nobody", l.has_camera ? "known" : "not known", points.size(), c ? c->model : 0u, how);
    }
    said = now_says;
    return c;
}
Enemy g_enemy;
std::uint32_t g_enemy_handle = 0;
std::uint32_t g_hunter = 0;  // the last target of the player's class, and its row
std::int32_t g_hunter_param = -1;
Clock::time_point g_read_at, g_seen_at;
bool g_up = false;
int g_changes = 0;  // counts what the panel must be laid out again for, besides health
int g_logged = 0, g_poise_logged = 0;

void take_down() {
    if (g_up) g.api->screen_shapes("enemy_stats", nullptr, 0);
    g_up = false;
    g_enemy_handle = 0;
}

bool g_alone = false;  // no other player's character in this world

bool in_play() {
    BbWorldState w{};
    w.size = sizeof(w);
    if (g.api->world_state(&w) != 0) return false;
    g_alone = w.others == 0 && !(w.flags & BB_WORLD_VISITING);
    return (w.flags & BB_WORLD_IN) && !(w.flags & (BB_WORLD_LOADING | BB_WORLD_CUTSCENE | BB_WORLD_MENU | BB_WORLD_VIEW));
}

void draw() {
    BbFrameInfo f{};
    f.size = sizeof(f);
    int w = 1920, h = 1080;
    if (g.api->frame_info(&f) == 0 && (g_look.unit > 0.0 || (f.output_width >= 320 && f.output_height >= 200))) {
        w = static_cast<int>(f.output_width);
        h = static_cast<int>(f.output_height);
    }
    // Laid out again only when something on it changed; most frames show the one before's.
    static Panel panel;
    static std::array<int, 9> laid{-1, -1, -1, -1, -1, -1, -1, -1, -1};
    const Poise& p = g_enemy.poise;
    const std::array<int, 9> now{g_enemy.max_hp, w, h, g_changes * 2 + (p.known ? 1 : 0), g_enemy.hp, static_cast<int>(std::lround(p.now)), static_cast<int>(std::lround(p.limit)), static_cast<int>(std::lround(p.reserve)), p.broken ? 1 : 0};
    if (laid != now) panel.build(g_enemy, g_look, w, h, std::equal(laid.begin(), laid.begin() + 4, now.begin()));
    laid = now;
    g_up = !panel.tris.empty() && g.api->screen_shapes("enemy_stats", panel.tris.data(), panel.tris.size()) == 0;
}

void frame() {
    if (!g_show || !in_play()) {
        g_target.reset();
        g_held = 0;
        take_down();
        return;
    }
    const auto now = Clock::now();
    const std::uint64_t player = pointer(pointer(kWorldChrMan) + 0x60);
    const Lock lock = player ? read_lock(player) : Lock{};
    std::vector<BbChr> all;
    if (lock.on || g_held) all = g.characters();
    const BbChr* c = locked_on(lock, all, now);
    BbChr known{};
    if (c) {
        known = *c;
        if (known.npc_param < 0) {
            if (known.handle != g_hunter) {
                g_hunter = known.handle;
                g_hunter_param = hunter_param(known);
                if (g_hunter_param < 0) g.log("enemy_stats: locked on to a hunter with no NpcParam row found: %s", g_alone ? "name and health only" : "maybe another player, not shown");
            }
            known.npc_param = g_hunter_param;
        }
        c = &known;
    } else {
        g_hunter = 0;
    }
    if (!c || (c->npc_param < 0 && !g_alone)) {  // nobody, or another player
        // The panel stays a moment, so a lock that moves on to the next enemy does not blink.
        if (c || !g_up || now - g_seen_at > std::chrono::milliseconds(500)) take_down();
        else draw();
        return;
    }
    g_seen_at = now;
    if (c->handle != g_enemy_handle || now - g_read_at > std::chrono::seconds(1)) {
        if (c->handle != g_enemy_handle && g_logged < 60) {
            ++g_logged;
            g.log("enemy_stats: locked on to c%04u (NpcParam %d, HP %d/%d)", c->model, c->npc_param, c->hp, c->max_hp);
        }
        const bool fresh = c->handle != g_enemy_handle;
        g_enemy = describe(*c, player);
        ++g_changes;
        if (fresh && g_logged < 60) log_gems(g_enemy);
        if (fresh && g_logged < 60 && g_enemy.stats && g_enemy.drops.empty()) log_empty(c->npc_param);
        g_enemy_handle = c->handle;
        g_read_at = now;
    }
    g_enemy.hp = std::max(0, c->hp);
    g_enemy.max_hp = c->max_hp;
    const Poise before = g_enemy.poise;
    g_enemy.poise = poise_of(*c, g_enemy.stats ? g.param<bb::params::NpcParam>(static_cast<std::uint32_t>(c->npc_param)) : nullptr);
    const Poise& p = g_enemy.poise;
    if (p.known && before.known && g_poise_logged < 80 && (p.now + p.reserve < before.now + before.reserve - 0.5 || p.broken != before.broken || std::fabs(p.limit - before.limit) > 0.5)) {
        ++g_poise_logged;
        g.log("enemy_stats: poise %.0f of %.0f and %.0f, now %.0f of %.0f and %.0f%s; its own %.0f", before.now, before.limit, before.reserve, p.now, p.limit, p.reserve, p.broken ? ", broken" : "", p.own);
    }
    draw();
}

void read_options() {
    g_show = g.config_bool("enemy_stats.show", true);
    const std::string corner = g.config("enemy_stats.corner", "Top right");
    g_look.corner = corner == "Top left" ? 1 : corner == "Bottom right" ? 2 : corner == "Bottom left" ? 3 : 0;
    g_look.size = std::clamp(g.config_number("enemy_stats.size", 1.0), 0.5, 2.0);
    g_look.opacity = std::clamp(g.config_number("enemy_stats.opacity", 0.9), 0.5, 1.0);
    g_look.defenses = g.config_bool("enemy_stats.defenses", true);
    g_look.numbers = g.config_bool("enemy_stats.numbers", false);
    g_look.attack = std::clamp(g.config_number("enemy_stats.attack", 300.0), 0.0, 2000.0);
    g_look.unit = std::clamp(g.config_number("enemy_stats.unit", 0.0), 0.0, 60.0);  // the Android app's
    if (g_look.attack < 10.0) g_look.attack = 300.0;  // 0 was 1.4's "my weapon"
    g_look.poise = g.config_bool("enemy_stats.poise", true);
    g_look.drops = g.config_bool("enemy_stats.drops", true);
    g_look.gems = g.config_bool("enemy_stats.gems", true);
    ++g_changes;
}

}  // namespace

extern "C" BB_PLUGIN_EXPORT int bb_plugin_image(const BbHostApi* api) {
    if (!g.attach(api, 30)) return 1;  // screen_shapes
    if (!api->eboot_is_109()) {
        api->log("enemy_stats: needs the 1.09 eboot");
        return 1;
    }
    read_options();
    g.every_frame(frame);
    api->on_option("enemy_stats", [](const char*, const char*, void*) { read_options(); }, nullptr);
    g.log("enemy_stats: ready; lock on to an enemy");
    return 0;
}
