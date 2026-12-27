// The Enemy Stats panel: what it says and how it looks, laid out in whole pixels and drawn as flat triangles (plugin API 30's
// screen_shapes has neither text nor pictures). Nothing here knows the game or the host, so tests/enemy_stats_test.cpp runs it alone.
//
// The look: old silver on black, engraved small capitals (letters.hpp), rules that run out to points, and blood. The host takes
// 2048 triangles a plugin. When there is more to say than that, serifs go first, then a gem's rarer effects, then long labels and
// headings, and the end of the drop list last.
#pragma once

#include "gems.hpp"
#include "letters.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace enemy_stats {

#ifndef ENEMY_STATS_MAX_TRIS
#define ENEMY_STATS_MAX_TRIS 2048  // what bbhost takes; the Android host takes more
#endif
inline constexpr std::size_t kMaxTris = ENEMY_STATS_MAX_TRIS;

struct Drop {
    std::string name;
    double chance = 0.0;  // 0 to 1, with the player's discovery and the row's misses so far
    int count = 1;
    bool taken = false;  // a one-time drop the player has
    bool once = false;
    Gem gem;  // known when it is a blood gem or a rune
};
// Its defense against one kind of attack, as the game reckons with it, and what other things (effects on it) do to the damage after.
struct Guard {
    double defense = 0.0, after = 1.0;
};
// What part of an attack gets through a defense: the game's curve, by the ratio of the two (bloodborne-wiki.com, "Damage
// Calculation"): a tenth when the defense is over eight times the attack, nine tenths when it is under an eighth of it.
inline double through(double attack, const Guard& g) {
    if (attack <= 0.0) return 0.0;
    const double r = g.defense > 0.0 ? attack / g.defense : 1e9;
    const double part = r <= 0.125 ? 0.1
                        : r <= 1.0 ? 19.2 / 49.0 * (r - 0.125) * (r - 0.125) + 0.1
                        : r <= 2.5 ? -0.4 / 3.0 * (r - 2.5) * (r - 2.5) + 0.7
                        : r <= 8.0 ? -0.8 / 121.0 * (r - 8.0) * (r - 8.0) + 0.9
                                   : 0.9;
    return std::max(0.0, part * g.after);
}
// Its poise as it is now. The game keeps one number for all of it, and a reserve behind it for some moves.
struct Poise {
    bool known = false, broken = false;
    double now = 0.0, limit = 0.0, reserve = 0.0;
    double own = 0.0;  // of the limit, what it has when it does nothing; the rest is a move's super armor
    double super_armor() const { return std::max(0.0, limit - own) + reserve; }
};
struct Enemy {
    std::string name;
    std::int32_t npc = -1, hp = 0, max_hp = 0;
    bool stats = false;  // its NpcParam row was found
    Guard physical, blunt, thrust, blood, arcane, fire, bolt;
    int slow_poison = 0, rapid_poison = 0;
    Poise poise;
    std::vector<Drop> drops;
};
struct Look {
    int corner = 0;  // 0 top right, 1 top left, 2 bottom right, 3 bottom left
    double size = 1.0, opacity = 0.9;
    bool defenses = true, poise = true, drops = true, gems = true;
    bool numbers = false;   // the defenses themselves, not what gets through them
    double attack = 300.0;  // the hit that what gets through is worked out for
    double unit = 0.0;      // the Android app's: a capital's height in pixels, and the picture is the room the panel has, at 0, 0
};

inline std::string percent(double chance) {
    const double p = chance * 100.0;
    char t[24];
    if (p > 0.0 && p < 0.05) return "<0.1%";
    std::snprintf(t, sizeof(t), p < 9.95 && std::fabs(p - std::round(p)) >= 0.05 ? "%.1f%%" : "%.0f%%", p);
    return t;
}
inline std::string roman(int n) { return n == 1 ? "I" : n == 2 ? "II" : n == 3 ? "III" : n == 4 ? "IV" : n == 5 ? "V" : "VI"; }

namespace tone {
inline constexpr std::uint32_t kGround = 0x0c0a0a00, kInside = 0x0c0a0aff, kName = 0xe2d9c3ff, kText = 0xc9c0aaff, kLabel = 0x9c927dff, kFaint = 0x7c7463ff,
                               kGold = 0xbfa066ff, kSilver = 0x8d8674ff, kLine = 0x57503fff, kBlood = 0x8a1218ff, kWet = 0xb8262aff, kDark = 0x4a0a0eff,
                               kEmpty = 0x241516ff;
}

class Panel {
public:
    std::vector<BbScreenTri> tris;
    int width = 0, height = 0, left = 0, top = 0;  // in pixels
    std::size_t shown_drops = 0;
    bool is_short = false;
    int shown_effects = 0;  // of each of a gem's rolls
    int serifs = 0;         // -1 none and plainer letters, 0 none, 1 the name, 2 headings too, 3 everywhere

    // `again`: only health or poise moved since the last time, which the layout has room for as it is.
    void build(const Enemy& e, const Look& look, int picture_w, int picture_h, bool again = false) {
        if (again && !tris.empty()) {
            const std::size_t all = look.drops && e.stats ? e.drops.size() : 0;
            lay_out(e, look, picture_w, picture_h, std::min(shown_drops, all), all - std::min(shown_drops, all), shown_effects, is_short, serifs);
            if (tris.size() <= kMaxTris) return;
        }
        const std::size_t want = look.drops && e.stats ? e.drops.size() : 0;
        const bool gems = look.gems && std::any_of(e.drops.begin(), e.drops.end(), [](const Drop& d) { return d.gem.known; });
        const auto fits = [&](std::size_t n, int effects, bool shorter, int fine) {
            lay_out(e, look, picture_w, picture_h, n, want - n, effects, shorter, fine);
            return tris.size() + spare_ <= kMaxTris && top >= 0 && top + height <= picture_h;
        };
        const auto settle = [&](std::size_t n, int effects, bool shorter) {  // the finest that fits
            if (!fits(n, effects, shorter, 0)) return fits(n, effects, shorter, -1);
            for (const int fine : {3, 2, 1})
                if (fits(n, effects, shorter, fine)) return true;
            return fits(n, effects, shorter, 0);
        };
        if (gems) {
            for (const int effects : {3, 2, 1})
                if (settle(want, effects, false)) return;
            for (const int effects : {3, 2, 1})
                if (settle(want, effects, true)) return;
        }
        if (settle(want, 0, false)) return;
        for (std::size_t n = want;; --n)
            if (settle(n, 0, true) || n == 0) return;
    }

    // A gem's lines under its drop: the shape, then each effect with its likeliest `effects` outcomes and what the rest add up to.
    struct Line {
        std::string mark, what, value;
        bool light;
    };
    static std::vector<Line> gem_lines(const Gem& g, int effects) {
        std::vector<Line> v;
        if (!g.known || effects <= 0) return v;
        const auto odds = [&](double p) { return p > 0.99995 ? std::string("always") : (g.rough ? "~" : "") + percent(p); };
        if (!g.rune && !g.shapes.empty()) v.push_back({"", g.shapes[0].first, odds(g.shapes[0].second), false});
        int nth = 0;
        for (const GemRoll& r : g.rolls) {
            if (r.pool.empty()) continue;
            const std::string mark = r.curse ? "-" : g.rolls.size() > 1 ? roman(++nth) : "";
            if (r.curse && r.pool.size() > 1 && r.pool.front().second < r.pool.back().second * 1.5) {  // as good as even
                v.push_back({mark, "Curse", "1 of " + std::to_string(r.pool.size()), true});
                continue;
            }
            const std::size_t n = std::min(r.pool.size(), static_cast<std::size_t>(effects));
            double rest = 1.0;
            for (std::size_t i = 0; i < n; ++i) {
                rest -= r.pool[i].second;
                v.push_back({i ? "" : mark, r.pool[i].first, odds(r.pool[i].second), true});
            }
            if (r.pool.size() > n) v.push_back({"", std::to_string(r.pool.size() - n) + " others", odds(std::max(rest, 1e-6)), false});
        }
        return v;
    }

private:
    Ink ink_;
    std::size_t spare_ = 0;  // what its health could still add: the layout must not change with every hit

    // A rule from its middle out to two points, with room for a word, or a lozenge on it.
    void rule(double x0, double x1, double y, double thick, std::uint32_t rgba) const {  // thick at x0, a point at x1
        ink_.tri({x0, y}, {x0, y + thick}, {x1, y + thick / 2}, rgba);
    }
    void lozenge(double x, double y, double rx, double ry, std::uint32_t light, std::uint32_t dark) const {
        ink_.tri({x, y - ry}, {x + rx, y}, {x, y + ry}, dark);
        ink_.tri({x, y - ry}, {x - rx, y}, {x, y + ry}, light);
    }
    // The gem itself, cut in its likeliest shape and lit from the left.
    void gem(double x, double y, double r, const Gem& g) const {
        using namespace tone;
        const std::string shape = g.shapes.empty() ? "" : g.shapes[0].first;
        const std::uint32_t a = g.rune ? kSilver : kWet, b = g.rune ? kLine : kBlood, c = g.rune ? kFaint : kDark;
        if (shape == "Triangular") {
            ink_.tri({x, y - r}, {x + r, y + r * 0.8}, {x, y + r * 0.2}, b);
            ink_.tri({x, y - r}, {x - r, y + r * 0.8}, {x, y + r * 0.2}, a);
            ink_.tri({x - r, y + r * 0.8}, {x + r, y + r * 0.8}, {x, y + r * 0.2}, c);
        } else if (shape == "Waning") {
            ink_.convex({{x - r * 0.1, y - r}, {x - r * 0.1, y}, {x - r, y}, {x - r * 0.75, y - r * 0.7}}, a);
            ink_.convex({{x - r * 0.1, y + r}, {x - r * 0.1, y}, {x - r, y}, {x - r * 0.75, y + r * 0.7}}, b);
            ink_.tri({x - r * 0.1, y - r}, {x + r * 0.6, y - r * 0.85}, {x - r * 0.1, y}, a);
            ink_.tri({x - r * 0.1, y + r}, {x + r * 0.6, y + r * 0.85}, {x - r * 0.1, y}, c);
            ink_.convex({{x + r * 0.6, y - r * 0.85}, {x, y - r * 0.55}, {x - r * 0.3, y}, {x, y + r * 0.55}, {x + r * 0.6, y + r * 0.85}}, kInside);
        } else if (shape == "Droplet") {
            ink_.convex({{x, y - r * 1.1}, {x, y + r}, {x - r * 0.45, y + r * 0.85}, {x - r * 0.7, y + r * 0.35}}, a);
            ink_.convex({{x, y - r * 1.1}, {x, y + r}, {x + r * 0.45, y + r * 0.85}, {x + r * 0.7, y + r * 0.35}}, b);
        } else if (shape == "Circular") {
            ink_.convex({{x, y - r}, {x, y + r}, {x - r * 0.7, y + r * 0.7}, {x - r, y}, {x - r * 0.7, y - r * 0.7}}, a);
            ink_.convex({{x, y - r}, {x, y + r}, {x + r * 0.7, y + r * 0.7}, {x + r, y}, {x + r * 0.7, y - r * 0.7}}, b);
        } else {  // radial, and a rune's stone
            ink_.tri({x, y - r}, {x - r * 0.8, y}, {x, y}, a);
            ink_.tri({x, y - r}, {x + r * 0.8, y}, {x, y}, b);
            ink_.tri({x, y + r}, {x - r * 0.8, y}, {x, y}, b);
            ink_.tri({x, y + r}, {x + r * 0.8, y}, {x, y}, c);
        }
    }
    // A corner of the frame: a bracket, its thorns and a stone.
    void corner(double x, double y, double dx, double dy, double u) const {
        using namespace tone;
        ink_.tri({x, y}, {x + dx * u * 3.2, y}, {x, y + dy * u * 0.22}, kSilver);
        ink_.tri({x, y}, {x, y + dy * u * 3.2}, {x + dx * u * 0.22, y}, kSilver);
        ink_.tri({x, y}, {x + dx * u * 1.05, y + dy * u * 0.62}, {x + dx * u * 0.62, y + dy * u * 1.05}, kLine);  // two thorns, the
        ink_.tri({x, y}, {x + dx * u * 0.86, y + dy * u * 0.60}, {x + dx * u * 0.60, y + dy * u * 0.86}, kInside);  // gap between them
        ink_.tri({x + dx * u * 0.30, y + dy * u * 0.30}, {x + dx * u * 0.52, y + dy * u * 0.36}, {x + dx * u * 0.36, y + dy * u * 0.52}, kSilver);
        lozenge(x, y, u * 0.34, u * 0.34, kName, kSilver);
    }

    void lay_out(const Enemy& e, const Look& look, int picture_w, int picture_h, std::size_t drops, std::size_t hidden, int effects, bool shorter, int fine) {
        using namespace tone;
        tris.clear();
        ink_ = {&tris, static_cast<double>(std::max(picture_w, 1)), static_cast<double>(std::max(picture_h, 1))};
        shown_drops = drops;
        shown_effects = effects;
        is_short = shorter;
        serifs = fine;
        const Letters letters(&ink_);

        // Everything is in units of a capital's height.
        const bool alone = look.unit > 0.0;
        double u = std::max(8.0, std::round(alone ? look.unit : picture_h / 1080.0 * 15.0 * look.size));
        while (u > 8 && u * 25.5 > picture_w * (alone ? 1.0 : 0.5)) --u;
        const double line = std::round(u * 1.42), gap = std::round(u * (shorter ? 0.55 : 0.75)), pad = std::round(u * 1.35), title = std::round(u * 1.28);
        width = static_cast<int>(std::round(u * 25.5));
        const double bar_h = std::max(4.0, std::round(u * 0.6)), heading_h = shorter ? std::round(u * 0.55) : std::round(u * 1.62);
        const bool with_stats = e.stats && look.defenses, with_drops = e.stats && look.drops, with_poise = e.poise.known && look.poise;
        const double poise_bar = std::max(2.0, std::round(u * 0.22)) + std::round(u * 0.7);

        Hand body;
        body.height = u;
        body.serifs = fine >= 3;
        body.plain = fine < 0;
        body.colour = kText;
        body.inside = kInside;
        const auto hand = [&](std::uint32_t colour) { Hand h = body; h.colour = colour; return h; };
        Hand heading_hand = hand(kGold);
        heading_hand.height = std::round(u * 0.92);
        heading_hand.spacing = std::round(u * 0.16);
        heading_hand.serifs = fine >= 2;
        Hand name_hand = hand(kName);
        name_hand.height = title;
        name_hand.spacing = std::round(u * 0.07);
        name_hand.serifs = fine >= 1;

        double lines = 0;
        if (with_drops) {
            lines = static_cast<double>(drops + (hidden || e.drops.empty() ? 1 : 0));
            for (std::size_t i = 0; i < drops; ++i) lines += static_cast<double>(gem_lines(e.drops[i].gem, effects).size());
        }
        double h = pad + title + std::round(u * 0.95) + bar_h + std::round(u * 0.62) + line;
        if (!e.stats) h += line;
        if (with_stats) h += 2 * (gap + heading_h) + 6 * line;
        if (with_poise) h += gap + heading_h + poise_bar + 2 * line;
        if (with_drops) h += gap + heading_h + lines * line;
        height = static_cast<int>(h + pad - (line - u) + std::round(u * 0.35));

        // Clear of the game's own HUD: the echoes and insight at the top right, health at the top left, items at the bottom left.
        const int side = static_cast<int>(picture_w * 0.02), above = static_cast<int>(picture_h * 0.155), below = static_cast<int>(picture_h * 0.06);
        left = look.corner == 0 || look.corner == 2 ? picture_w - side - width : side;
        top = look.corner < 2 ? above : picture_h - below - height;
        if (look.corner < 2 && top + height > picture_h - static_cast<int>(u)) top = std::max(static_cast<int>(u * 0.4), picture_h - static_cast<int>(u) - height);
        if (look.corner < 2 && top + height > picture_h) top = picture_h - height;
        if (alone) left = top = 0;
        const double x0 = left, y0 = top, x1 = left + width, y1 = top + height, mid = std::round((x0 + x1) / 2);

        // The ground: darker towards the middle, a hairline frame inside its edge, a stone at each corner.
        const auto alpha = static_cast<std::uint32_t>(std::lround(std::clamp(look.opacity, 0.5, 1.0) * 255.0));
        const double in = std::round(u * 0.42);
        ink_.box(x0, y0, x1, y1, kGround | alpha);
        for (const double y : {y0 + in, y1 - in - 1}) ink_.box(x0 + in, y, x1 - in, y + 1, kLine);
        for (const double x : {x0 + in, x1 - in - 1}) ink_.box(x, y0 + in, x + 1, y1 - in, kLine);
        for (const double dx : {1.0, -1.0})
            for (const double dy : {1.0, -1.0}) corner(dx > 0 ? x0 + in : x1 - in, dy > 0 ? y0 + in : y1 - in, dx, dy, u);
        lozenge(mid, y1 - in, u * 0.5, u * 0.26, kSilver, kLine);

        const double from = x0 + pad, to = x1 - pad, room = to - from;
        double y = y0 + pad;
        const auto right = [&](const std::string& s, double x, double at, const Hand& how) { letters.write(s, x - Letters::width(s, how), at, how); };

        // Its name, over a rule that runs out both ways.
        {
            const std::string name = Letters::fit(e.name, room, name_hand);
            letters.write(name, std::round(mid - Letters::width(name, name_hand) / 2), y, name_hand);
            y += title + std::round(u * 0.95);
        }
        // Its blood, in a silver case, dripping where it is cut.
        const std::size_t before = tris.size();
        const double part = e.max_hp > 0 ? std::clamp(static_cast<double>(e.hp) / e.max_hp, 0.0, 1.0) : 0.0;
        {
            const double end = std::round(from + (part > 0.0 ? std::max(2.0, room * part) : 0.0)), shine = std::max(1.0, std::round(bar_h * 0.28));
            ink_.box(from - 2, y - 2, to + 2, y + bar_h + 2, kSilver);
            ink_.box(from - 1, y - 1, to + 1, y + bar_h + 1, kInside);
            ink_.box(from, y, to, y + bar_h, kEmpty);
            if (part > 0.0) {
                ink_.box(from, y, end, y + bar_h, kBlood);
                ink_.box(from, y, end, y + shine, kWet);
                const auto drip = [&](double back, double wide, double fall) {
                    const double x = end - u * back;
                    if (part >= 1.0 || x - wide < from) return;
                    ink_.tri({x - wide, y + bar_h}, {x + wide, y + bar_h}, {x, y + bar_h + fall}, kBlood);
                };
                drip(0.35, u * 0.17, u * 0.62), drip(0.95, u * 0.12, u * 0.34), drip(2.1, u * 0.15, u * 0.48);
            }
            lozenge(from - 2, y + bar_h / 2, u * 0.32, u * 0.52, kName, kSilver);
            lozenge(to + 2, y + bar_h / 2, u * 0.32, u * 0.52, kName, kSilver);
            y += bar_h + std::round(u * 0.62);
            const long whole = std::lround(part * 100.0);
            letters.write(std::to_string(e.hp) + " / " + std::to_string(e.max_hp), from, y, hand(kName));
            right(whole == 0 && e.hp > 0 ? "<1%" : std::to_string(whole) + "%", to, y, hand(kLabel));
            y += line;
            // Room for the dearest it gets: the bar with its drips, and all eights.
            const std::string eights(std::to_string(e.max_hp).size(), '8');
            const std::size_t most = 25 + Letters::cost(eights + " / " + std::to_string(e.max_hp), hand(kName)) + Letters::cost("88%", hand(kLabel));
            spare_ = most > tris.size() - before ? most - (tris.size() - before) : 0;
        }
        if (!e.stats) letters.write(Letters::fit("Its stats were not found", room, body), from, y, hand(kFaint));

        const auto heading = [&](const char* s) {
            y += gap;
            const double thick = std::max(1.0, std::round(u * 0.1)), at = y + std::round((shorter ? u * 0.05 : heading_hand.height * 0.55));
            if (shorter) {
                rule(mid + u * 0.7, to, at, thick, kSilver), rule(mid - u * 0.7, from, at, thick, kSilver);
                lozenge(mid, at + thick / 2, u * 0.36, u * 0.24, kSilver, kLine);
            } else {
                const double half = std::round(Letters::width(s, heading_hand) / 2);
                letters.write(s, mid - half, y, heading_hand);
                rule(mid + half + u * 0.9, to, at, thick, kSilver), rule(mid - half - u * 0.9, from, at, thick, kSilver);
                lozenge(mid + half + u * 0.75, at + thick / 2, u * 0.2, u * 0.26, kSilver, kLine), lozenge(mid - half - u * 0.75, at + thick / 2, u * 0.2, u * 0.26, kSilver, kLine);
            }
            y += heading_h;
        };
        if (with_stats) {
            const double split = std::round(u * 0.8);
            // One half of a row; the best of them stand out, the hopeless ones step back.
            const auto cell = [&](bool second, const char* label, const std::string& value, std::uint32_t name_tone, std::uint32_t value_tone) {
                letters.write(label, second ? mid + split : from, y, hand(name_tone));
                right(value, second ? to : mid - split, y, hand(value_tone));
            };
            const std::array<const Guard*, 7> all{&e.physical, &e.blunt, &e.thrust, &e.blood, &e.arcane, &e.fire, &e.bolt};
            double best = 0.0, worst = 1e9;
            for (const Guard* g : all) best = std::max(best, through(look.attack, *g)), worst = std::min(worst, through(look.attack, *g));
            const auto guard = [&](bool second, const char* label, const Guard& g) {
                const double part = through(look.attack, g);
                const bool weak = best - worst > 0.03 && part > best - 0.03, poor = part < best * 0.5;
                const std::string value = look.numbers ? std::to_string(std::lround(g.defense)) : std::to_string(std::lround(part * 100.0)) + "%";
                cell(second, label, value, weak ? kName : poor ? kFaint : kLabel, weak ? kGold : poor ? kFaint : kText);
            };
            heading(look.numbers ? "Defense" : "Damage taken");
            guard(false, shorter ? "Phys." : "Physical", e.physical), guard(true, "Arcane", e.arcane);
            y += line;
            guard(false, "Blunt", e.blunt), guard(true, "Fire", e.fire);
            y += line;
            guard(false, "Thrust", e.thrust), guard(true, "Bolt", e.bolt);
            y += line;
            guard(false, "Blood", e.blood);
            y += line;
            heading("Resistance");
            for (const auto& [label, v] : {std::pair{"Slow poison", e.slow_poison}, std::pair{"Rapid poison", e.rapid_poison}}) {
                letters.write(label, from, y, hand(v >= 999 ? kFaint : kLabel)), right(v >= 999 ? "immune" : std::to_string(v), to, y, hand(v >= 999 ? kFaint : kText));
                y += line;
            }
        }
        if (with_poise) {
            heading("Poise");
            const std::size_t bare = tris.size();
            const Poise& p = e.poise;
            const double thick = std::max(2.0, std::round(u * 0.22)), full = std::max(p.limit + p.reserve, 1.0), own = std::min(p.own, p.limit), have = p.broken ? 0.0 : p.now + p.reserve;
            const auto at = [&](double v) { return std::round(from + room * std::clamp(v / full, 0.0, 1.0)); };
            ink_.box(from, y, to, y + thick, kLine);
            if (have > 0.0 && own > 0.0) ink_.box(from, y, at(std::min(have, own)), y + thick, kText);
            if (have > own) ink_.box(at(own), y, at(have), y + thick, kGold);  // a move's own, past what it always has
            y += poise_bar;
            const auto whole = [](double v) { return std::to_string(std::lround(v)); };
            const bool none = p.limit + p.reserve <= 0.0;
            const double wide = shorter ? letters.write("Poise", from, y, hand(none ? kFaint : kLabel)) + u * 0.6 : 0.0;  // the heading says it
            letters.write(p.broken ? "Broken" : none ? "None" : whole(p.now) + " / " + whole(p.limit), from + wide, y, hand(p.broken ? kGold : none ? kFaint : kName));
            if (!p.broken && p.limit > 0.0) right(whole(std::clamp(p.now / p.limit, 0.0, 1.0) * 100.0) + "%", to, y, hand(kLabel));
            y += line;
            const double extra = p.super_armor();
            letters.write("Super armor", from, y, hand(extra >= 0.5 ? kName : kFaint));
            right(extra >= 0.5 ? "+" + whole(extra) : "none", to, y, hand(extra >= 0.5 ? kGold : kFaint));
            y += line;
            // Room for the dearest it gets, for as many digits as it has (two at least).
            const std::string eights(std::max<std::size_t>(2, whole(std::max(p.limit, p.own)).size()), '8');
            const std::size_t most = 6 + Letters::cost((shorter ? "Poise " : "") + eights + " / " + eights + " 88% Super armor +" + eights, body), took = tris.size() - bare;
            spare_ += most > took ? most - took : 0;
        }
        if (with_drops) {
            heading("Spoils");
            const double indent = std::round(u * 1.15), deeper = std::round(u * 2.35);
            for (std::size_t i = 0; i < drops; ++i) {
                const Drop& d = e.drops[i];
                const std::string chance = d.taken ? "taken" : percent(d.chance);
                const std::string what = d.name + (d.count > 1 ? " x" + std::to_string(d.count) : "") + (d.once && !d.taken ? " (once)" : "");
                const double cy = y + std::round(u * 0.55);
                if (d.gem.known) gem(from + u * 0.45, cy, u * 0.55, d.gem);
                else lozenge(from + u * 0.4, cy, u * 0.2, u * 0.3, d.taken ? kLine : kWet, d.taken ? kLine : kBlood);
                letters.write(Letters::fit(what, room - indent - Letters::width(chance, body) - u, body), from + indent, y, hand(d.taken ? kFaint : kName));
                right(chance, to, y, hand(d.taken ? kFaint : kGold));
                y += line;
                for (const Line& l : gem_lines(d.gem, effects)) {
                    if (!l.mark.empty()) letters.write(l.mark, from + indent, y, hand(l.mark == "-" ? kWet : kGold));
                    letters.write(Letters::fit(l.what, room - deeper - Letters::width(l.value, body) - u, body), from + deeper, y, hand(l.light ? kText : kFaint));
                    right(l.value, to, y, hand(l.light ? kLabel : kFaint));
                    y += line;
                }
            }
            if (e.drops.empty()) letters.write("None", from + indent, y, hand(kFaint));
            else if (hidden) letters.write("+" + std::to_string(hidden) + " more", from + indent, y, hand(kFaint));
        }
    }
};

}  // namespace enemy_stats
