// What a blood gem or rune drop can be. The game does not store a finished gem for an enemy but a recipe, a GemGenParam row, and
// rolls the gem when it drops. This works out the odds of that roll. It is plain arithmetic on rows handed to it, without the game
// or the host, so tests/enemy_stats_test.cpp checks it against published farming results.
//
// The recipe has up to six effects. Each names (gemeffectGenParamType) 1 a GemeffectParam row, 2 a GemCategoryParam row, 3 every
// category of a group or 4 every category of a direction ("main effects of cost 5"). Out of several, one is drawn by weight:
// manifestRate, times 100 for each of the dungeon's rites and features whose GemDropModifyParam row names the category's dungeon
// group. Effects are drawn in order, and one never shares an exclusion group with an earlier one. The Tomb Prospectors worked this
// out and compared it with thousands of farmed gems ("Hex Research Central", its Gem Pools and GemGen sheets).
#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace enemy_stats {

struct GemCategory {
    std::int32_t id = 0, direction = 0, group = 0, exclude = 0, dungeon_group = 0;
    float weight = 0.0f;
    bool negative = false;
};
struct GemBoost {  // from a GemDropModifyParam row: categories of this group or dungeon group, times this
    std::int32_t group = -1, dungeon_group = -1;
    float times = 1.0f;
    bool operator==(const GemBoost& o) const { return group == o.group && dungeon_group == o.dungeon_group && times == o.times; }
};
struct GemSource {  // one effect of a recipe
    std::uint32_t type = 0;
    std::int32_t id = -1;
    float chance = 0.0f;  // percent
};

struct GemRoll {
    std::vector<std::pair<std::string, double>> pool;  // likeliest first; one entry: always that
    bool curse = false;
};
struct Gem {
    bool known = false, rune = false;
    bool rough = false;  // outside a dungeon, or its rites were not found: base weights
    std::vector<std::pair<std::string, double>> shapes;  // likeliest first; empty for a rune
    std::vector<GemRoll> rolls;
    bool cursed() const {
        return std::any_of(rolls.begin(), rolls.end(), [](const GemRoll& r) { return r.curse; });
    }
};

// An effect's name by its category: gems by exclusion group (one per kind of effect), runes by id.
inline std::string gem_effect_name(const GemCategory& c) {
    if (c.id >= 1000000) {
        static const std::map<int, const char*> kRunes = {
            {0, "More blood echoes"}, {1, "Fewer blood echoes"}, {2, "Item discovery up"}, {3, "Max HP up"}, {5, "Max stamina up"},
            {7, "Visceral ATK up"}, {8, "Visceral restores HP"}, {10, "Visceral gives bullets"}, {12, "Visceral gives echoes"},
            {14, "Slash DEF up"}, {15, "Blunt DEF up"}, {16, "Thrust DEF up"}, {17, "Blood DEF up"}, {18, "Arcane DEF up"},
            {19, "Fire DEF up"}, {20, "Fire DEF down"}, {21, "Bolt DEF up"}, {22, "Physical DEF up"}, {23, "All DEF up"},
            {24, "All DEF down"}, {25, "Slow poison RES up"}, {26, "Rapid poison RES up"}, {27, "Frenzy RES up"}, {28, "All RES up"},
            {29, "Beasthood up"}, {30, "Slow poison eased"}, {31, "Rapid poison eased"}, {32, "Vials heal more"},
            {33, "Vials heal less"}, {34, "Max vials up"}, {35, "Max vials down"}, {36, "Max bullets up"}, {37, "Max bullets down"},
            {38, "Stamina recovery up"}, {39, "Stamina recovery down"}, {40, "Fall damage down"}, {41, "Rally up"}};
        const auto it = kRunes.find(c.id - 1000000);
        return it == kRunes.end() ? "Effect " + std::to_string(c.id) : it->second;
    }
    static const std::map<int, std::pair<const char*, const char*>> kGems = {
        {400, {"Add blood ATK", nullptr}}, {500, {"Add arcane ATK", nullptr}}, {600, {"Add fire ATK", nullptr}},
        {700, {"Add bolt ATK", nullptr}}, {800, {"Add physical ATK", nullptr}}, {1100, {"Blunt ATK up", nullptr}},
        {1200, {"Thrust ATK up", nullptr}}, {1300, {"Blood ATK up", nullptr}}, {1400, {"Arcane ATK up", nullptr}},
        {1500, {"Fire ATK up", nullptr}}, {1600, {"Bolt ATK up", nullptr}}, {1700, {"Physical ATK up", nullptr}},
        {1800, {"ATK up", "ATK down"}}, {2000, {"STR scaling", nullptr}}, {2100, {"SKL scaling", nullptr}},
        {2200, {"BLT scaling", nullptr}}, {2300, {"ARC scaling", nullptr}}, {2400, {"ATK vs beasts up", "ATK vs beasts down"}},
        {2600, {"ATK vs kin up", "ATK vs kin down"}}, {2800, {"Slow poison", nullptr}}, {2900, {"Rapid poison", nullptr}},
        {3000, {"ATK vs open foes", nullptr}}, {3100, {"Stamina costs down", "Stamina costs up"}}, {3300, {"Charge ATK up", nullptr}},
        {3400, {"HP recovers", "HP depletes"}}, {3600, {"Rally up", nullptr}}, {3700, {"Durability up", "Durability down"}},
        {3900, {"Phys. at full HP", nullptr}}, {4000, {"Phys. near death", nullptr}}, {4200, {"ATK at full HP", nullptr}},
        {4300, {"ATK near death", nullptr}}};
    const auto it = kGems.find(c.exclude);
    if (it == kGems.end()) return "Effect " + std::to_string(c.id);
    return c.negative && it->second.second ? it->second.second : it->second.first;
}

// The odds of each effect. `fixed` gives the category of a GemeffectParam row (type 1), or nullptr.
template <typename Fixed>
std::vector<GemRoll> gem_rolls(const std::vector<GemSource>& sources, const std::vector<GemCategory>& all, const std::vector<GemBoost>& boosts, Fixed&& fixed) {
    using Weighted = std::vector<std::pair<const GemCategory*, double>>;
    std::vector<Weighted> pools;
    for (const GemSource& s : sources) {
        if (s.type == 0 || !(s.chance > 0.0f)) continue;
        Weighted w;
        if (s.type == 1) {
            if (const GemCategory* c = fixed(s.id)) w.push_back({c, 1.0});
        } else {
            for (const GemCategory& c : all) {
                if (!(s.type == 2 ? c.id == s.id : s.type == 3 ? c.group == s.id : s.type == 4 && c.direction == s.id)) continue;
                double times = 1.0;
                for (const GemBoost& b : boosts)
                    if ((b.dungeon_group > 0 && b.dungeon_group == c.dungeon_group) || (b.group > 0 && b.group == c.group)) times *= b.times;
                if (c.weight > 0.0f) w.push_back({&c, c.weight * times});
            }
        }
        if (!w.empty()) pools.push_back(std::move(w));
    }
    // Every way the draws can go, the ones too rare to see left out.
    std::vector<std::vector<double>> odds;
    for (const Weighted& w : pools) odds.emplace_back(w.size(), 0.0);
    std::vector<std::int32_t> used;
    const auto draw = [&](const auto& self, std::size_t i, double p) -> void {
        if (i == pools.size()) return;
        double total = 0.0;
        const auto open = [&](const GemCategory* c) {
            return pools[i].size() == 1 || c->exclude <= 0 || std::find(used.begin(), used.end(), c->exclude) == used.end();
        };
        for (const auto& [c, w] : pools[i])
            if (open(c)) total += w;
        if (!(total > 0.0)) return;
        for (std::size_t k = 0; k < pools[i].size(); ++k) {
            const auto& [c, w] = pools[i][k];
            const double q = open(c) ? p * w / total : 0.0;
            if (q <= 0.0) continue;
            odds[i][k] += q;
            if (q < 1e-7) continue;
            used.push_back(c->exclude);
            self(self, i + 1, q);
            used.pop_back();
        }
    };
    draw(draw, 0, 1.0);
    std::vector<GemRoll> rolls;
    for (std::size_t i = 0; i < pools.size(); ++i) {
        GemRoll r;
        std::map<std::string, double> named;  // the same effect can be in the pool more than once
        for (std::size_t k = 0; k < pools[i].size(); ++k)
            if (odds[i][k] > 0.0) named[gem_effect_name(*pools[i][k].first)] += odds[i][k];
        r.pool.assign(named.begin(), named.end());
        std::stable_sort(r.pool.begin(), r.pool.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        r.curse = std::all_of(pools[i].begin(), pools[i].end(), [](const auto& c) { return c.first->negative; });
        rolls.push_back(std::move(r));
    }
    return rolls;
}

// The odds of each shape: the recipe's rates times the place's (GemDropDopingParam), a negative one being never.
inline std::vector<std::pair<std::string, double>> gem_shapes(const float (&recipe)[6], const float* place) {
    static const char* const kNames[6] = {"Radial", "Triangular", "Waning", "Circular", "Shape E", "Droplet"};
    const auto weigh = [&](const float* by) {
        std::vector<std::pair<std::string, double>> v;
        double total = 0.0;
        for (int i = 0; i < 6; ++i) {
            const double w = std::max(0.0f, recipe[i]) * (by ? std::max(0.0f, by[i]) : 1.0);
            total += w;
            if (w > 0.0) v.push_back({kNames[i], w});
        }
        for (auto& s : v) s.second /= total;
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        return v;
    };
    auto v = weigh(place);
    return v.empty() ? weigh(nullptr) : v;
}

}  // namespace enemy_stats
