// The panel's lettering: an engraved roman in capitals and small capitals, made for bbhost's screen_shapes, which takes flat
// triangles and few of them. Every letter is a handful of strokes, thick and thin, about six triangles; a serif is one more, flared
// into its stem. Strokes are whole pixels wide and stand on whole pixels, since nothing smooths their edges.
//
// Closed letters (O, D, 0...) are drawn solid and their inside is painted back in the panel's colour, half the triangles of a ring.
#pragma once

#include "bbhost_plugin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace enemy_stats {

struct Point {
    double x, y;
};

// Triangles in pixels, given to the host as parts of the picture.
struct Ink {
    std::vector<BbScreenTri>* out = nullptr;
    double picture_w = 1, picture_h = 1;
    void tri(Point a, Point b, Point c, std::uint32_t rgba) const {
        const auto x = [&](double v) { return static_cast<float>(v / picture_w); };
        const auto y = [&](double v) { return static_cast<float>(v / picture_h); };
        out->push_back({{x(a.x), x(b.x), x(c.x)}, {y(a.y), y(b.y), y(c.y)}, rgba});
    }
    void convex(std::initializer_list<Point> p, std::uint32_t rgba) const {
        const Point* v = p.begin();
        for (std::size_t i = 2; i < p.size(); ++i) tri(v[0], v[i - 1], v[i], rgba);
    }
    void box(double x0, double y0, double x1, double y1, std::uint32_t rgba) const { convex({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, rgba); }
};

struct Hand {  // how to letter
    double height = 16;        // of a capital, in pixels
    double spacing = 0;        // added between letters
    bool serifs = false;
    bool plain = false;  // round letters in fewer facets, for a crowded panel
    std::uint32_t colour = 0xffffffff, inside = 0x000000ff;
};

class Letters {
public:
    explicit Letters(const Ink* ink) : ink_(ink) {}

    // Draws from x, capitals' top at y, and returns the width. Without ink it only measures.
    double write(const std::string& s, double x, double y, const Hand& hand) const {
        const double from = x;
        const double small = std::max(5.0, std::round(hand.height * 0.80));
        double gap = 0;
        for (const char raw : s) {
            if (raw == ' ') {
                x += std::round(hand.height * 0.36) + hand.spacing;
                continue;
            }
            const bool lower = raw >= 'a' && raw <= 'z';
            const char c = lower ? static_cast<char>(raw - 32) : raw;
            const double h = lower ? small : hand.height;
            gap = std::max(1.0, std::round(hand.height * (hand.serifs ? 0.17 : 0.13))) + hand.spacing;
            x += letter(c, std::round(x), std::round(y + hand.height - h), h, hand) + gap;
        }
        return s.empty() ? 0.0 : std::round(x - from - (s.back() == ' ' ? 0 : gap));
    }
    static double width(const std::string& s, const Hand& hand) { return Letters(nullptr).write(s, 0, 0, hand); }
    static std::size_t cost(const std::string& s, const Hand& hand) {  // in triangles
        std::vector<BbScreenTri> out;
        const Ink ink{&out, 1, 1};
        Letters(&ink).write(s, 0, 0, hand);
        return out.size();
    }
    static std::string fit(std::string s, double room, const Hand& hand) {
        if (width(s, hand) <= room) return s;
        while (!s.empty() && width(s + "..", hand) > room) s.pop_back();
        while (!s.empty() && s.back() == ' ') s.pop_back();
        return s + "..";
    }

private:
    const Ink* ink_;

    double letter(char c, double ox, double oy, double H, const Hand& hand) const {
        const double T = std::max(2.0, std::round(hand.height * 0.135)), N = std::max(1.0, std::round(hand.height * 0.062));  // thick, thin
        const double e = std::max(1.0, std::round(H * 0.10)), flare = std::round(H * 0.24);
        const auto w = [&](double part) { return std::max(T + 2, std::round(H * part)); };
        const auto P = [&](double x, double y) { return Point{ox + std::round(x), oy + std::round(y)}; };
        const auto poly = [&](std::initializer_list<Point> p, bool inside = false) {
            if (ink_) ink_->convex(p, inside ? hand.inside : hand.colour);
        };
        const auto box = [&](double x0, double y0, double x1, double y1, bool inside = false) { poly({P(x0, y0), P(x1, y0), P(x1, y1), P(x0, y1)}, inside); };
        // A slanted stroke `t` wide, from the top at x0 to the bottom at x1.
        const auto slant = [&](double x0, double y0, double x1, double y1, double t) { poly({P(x0, y0), P(x0 + t, y0), P(x1 + t, y1), P(x1, y1)}); };
        const auto foot = [&](double x, double t) { if (hand.serifs) poly({P(x - e, H), P(x + t + e, H), P(x + t / 2, H - flare)}); };
        const auto head = [&](double x, double t) { if (hand.serifs) poly({P(x - e, 0), P(x + t + e, 0), P(x + t / 2, flare)}); };
        const auto beak = [&](Point a, Point b, Point d) { if (hand.serifs) poly({a, b, d}); };
        // The round parts, as an engraver's facets.
        const auto bowl = [&](double x0, double y0, double x1, double y1) {  // the right side round, the left straight
            const double h = y1 - y0, in = (x1 - x0) * 0.42;
            if (hand.plain) return poly({P(x0, y0), P(x1 - in, y0), P(x1, y0 + h * 0.5), P(x1 - in, y1), P(x0, y1)});
            poly({P(x0, y0), P(x1 - in, y0), P(x1, y0 + h * 0.30), P(x1, y0 + h * 0.70), P(x1 - in, y1), P(x0, y1)});
        };
        const auto hollow = [&](double x0, double y0, double x1, double y1) {
            const double h = y1 - y0, in = (x1 - x0) * 0.45;
            if (hand.plain) return poly({P(x0, y0), P(x1 - in, y0), P(x1, y0 + h * 0.5), P(x1 - in, y1), P(x0, y1)}, true);
            poly({P(x0, y0), P(x1 - in, y0), P(x1, y0 + h * 0.32), P(x1, y0 + h * 0.68), P(x1 - in, y1), P(x0, y1)}, true);
        };
        const auto round = [&](double x0, double y0, double x1, double y1, double side, double cap) {  // an O
            const double W = x1 - x0, h = y1 - y0;
            if (hand.plain) {
                poly({P(x0 + W * 0.27, y0), P(x0 + W * 0.73, y0), P(x1, y0 + h * 0.5), P(x0 + W * 0.73, y1), P(x0 + W * 0.27, y1), P(x0, y0 + h * 0.5)});
                return poly({P(x0 + W * 0.5, y0 + cap), P(x1 - side, y0 + h * 0.5), P(x0 + W * 0.5, y1 - cap), P(x0 + side, y0 + h * 0.5)}, true);
            }
            poly({P(x0 + W * 0.32, y0), P(x0 + W * 0.68, y0), P(x1, y0 + h * 0.30), P(x1, y0 + h * 0.70), P(x0 + W * 0.68, y1), P(x0 + W * 0.32, y1),
                  P(x0, y0 + h * 0.70), P(x0, y0 + h * 0.30)});
            poly({P(x0 + W * 0.5, y0 + cap), P(x1 - side, y0 + h * 0.30), P(x1 - side, y0 + h * 0.70), P(x0 + W * 0.5, y1 - cap), P(x0 + side, y0 + h * 0.70),
                  P(x0 + side, y0 + h * 0.30)}, true);
        };
        const auto small_round = [&](double x0, double y0, double x1, double y1) {  // the closed part of a 6, 8 or 9
            const double W = x1 - x0, h = y1 - y0, m = (y0 + y1) / 2;
            if (hand.plain) {
                poly({P(x0 + W * 0.27, y0), P(x0 + W * 0.73, y0), P(x1, m), P(x0 + W * 0.73, y1), P(x0 + W * 0.27, y1), P(x0, m)});
                return poly({P(x0 + W * 0.5, y0 + N), P(x1 - std::max(1.0, T - 1), m), P(x0 + W * 0.5, y1 - N), P(x0 + std::max(1.0, T - 1), m)}, true);
            }
            poly({P(x0, m - h * 0.14), P(x0 + W * 0.30, y0), P(x0 + W * 0.70, y0), P(x1, m - h * 0.14), P(x1, m + h * 0.14), P(x0 + W * 0.70, y1), P(x0 + W * 0.30, y1), P(x0, m + h * 0.14)});
            const double side = std::max(1.0, T - 1);
            poly({P(x0 + W * 0.5, y0 + N), P(x1 - side, m - h * 0.06), P(x1 - side, m + h * 0.06), P(x0 + W * 0.5, y1 - N), P(x0 + side, m + h * 0.06), P(x0 + side, m - h * 0.06)}, true);
        };

        double W = 0;
        switch (c) {
            case 'A':
                W = w(0.86);
                slant(W * 0.44, 0, 0, H, N + 1);
                slant(W * 0.40, 0, W - T, H, T);
                if (hand.plain) poly({P(W * 0.24, H * 0.62), P(W * 0.74, H * 0.62), P(W * 0.5, H * 0.62 + N * 2)});
                else box(W * 0.24, H * 0.64, W * 0.74, H * 0.64 + N);
                foot(0, N), foot(W - T, T);
                return W;
            case 'B':
                W = w(0.66);
                bowl(0, 0, W * 0.94, H * 0.52), bowl(0, H * 0.46, W, H);
                poly({P(T, N), P(W * 0.5, N), P(W * 0.94 - T, H * 0.25), P(W * 0.5, H * 0.46), P(T, H * 0.46)}, true);
                poly({P(T, H * 0.46 + N), P(W * 0.55, H * 0.46 + N), P(W - T, H * 0.72), P(W * 0.55, H - N), P(T, H - N)}, true);
                return W;
            case 'C':
            case 'G':
                W = w(c == 'C' ? 0.78 : 0.84);
                box(0, H * 0.30, T, H * 0.70);
                poly({P(0, H * 0.30), P(W * 0.40, 0), P(W * 0.52, N), P(T, H * 0.36)});
                poly({P(0, H * 0.70), P(T, H * 0.64), P(W * 0.52, H - N), P(W * 0.40, H)});
                poly({P(W * 0.30, H * 0.05), P(W * 0.95, H * 0.03), P(W * 0.96, H * 0.22)});
                if (c == 'C') {
                    poly({P(W * 0.30, H * 0.95), P(W * 0.98, H * 0.78), P(W * 0.92, H * 0.94)});
                } else {
                    poly({P(W * 0.38, H), P(W * 0.45, H - N - 1), P(W - T, H * 0.84), P(W, H * 0.90)});
                    box(W - T, H * 0.55, W, H * 0.90);
                    beak(P(W - T - e, H * 0.55), P(W + e, H * 0.55), P(W - T / 2, H * 0.55 + flare));
                }
                return W;
            case 'D':
                W = w(0.84);
                bowl(0, 0, W, H), hollow(T, N, W - T, H - N);
                return W;
            case 'E':
            case 'F':
                W = w(c == 'E' ? 0.62 : 0.58);
                box(0, 0, T, H);
                box(T, 0, W, N), box(T, H * 0.47, W * 0.80, H * 0.47 + N);
                if (c == 'E') box(T, H - N, W, H), beak(P(W, H), P(W, H - flare), P(W * 0.62, H));
                else foot(0, T);
                beak(P(W, 0), P(W, flare), P(W * 0.62, 0));
                return W;
            case 'H':
                W = w(0.84);
                box(0, 0, T, H), box(W - T, 0, W, H), box(T, H * 0.48, W - T, H * 0.48 + N);
                foot(0, T), foot(W - T, T), head(0, T), head(W - T, T);
                return W;
            case 'I':
                box(0, 0, T, H);
                foot(0, T), head(0, T);
                return T;
            case 'J':
                W = w(0.38);
                box(W - T, 0, W, H * 0.80);
                poly({P(W - T, H * 0.76), P(W, H * 0.80), P(0, H * 1.06)});
                head(W - T, T);
                return W;
            case 'K':
                W = w(0.80);
                box(0, 0, T, H);
                poly({P(W * 0.80, 0), P(W * 0.80 + N + 1, 0), P(T, H * 0.62), P(T, H * 0.52)});
                poly({P(T + W * 0.10, H * 0.46), P(T + W * 0.30, H * 0.34), P(W, H), P(W - T - 1, H)});
                foot(0, T), head(0, T);
                return W;
            case 'L':
                W = w(0.60);
                box(0, 0, T, H), box(T, H - N, W, H);
                head(0, T), beak(P(W, H), P(W, H - flare), P(W * 0.55, H));
                return W;
            case 'M':
                W = w(1.02);
                slant(W * 0.09, 0, 0, H, N), box(W - T, 0, W, H);
                poly({P(W * 0.07, 0), P(W * 0.07 + T, 0), P(W * 0.52 + 1, H * 0.92), P(W * 0.52 - 1, H * 0.92)});
                poly({P(W - T, 0), P(W, 0), P(W * 0.52 + N, H * 0.92), P(W * 0.52 - N, H * 0.92)});
                foot(0, N), foot(W - T, T);
                return W;
            case 'N':
                W = w(0.86);
                box(0, 0, N, H), box(W - N, 0, W, H);
                slant(0, 0, W - T, H, T);
                foot(0, N), head(W - N, N);
                return W;
            case 'O':
            case 'Q':
                W = w(0.92);
                round(0, 0, W, H, T, N);
                if (c == 'Q') poly({P(W * 0.45, H * 0.80), P(W * 0.65, H * 0.78), P(W * 1.05, H * 1.15)});
                return W;
            case 'P':
            case 'R':
                W = w(c == 'P' ? 0.64 : 0.78);
                box(0, H * 0.5, T, H);
                bowl(0, 0, W * (c == 'P' ? 1.0 : 0.86), H * 0.56);
                {
                    const double r = W * (c == 'P' ? 1.0 : 0.86);
                    poly({P(T, N), P(r * 0.58, N), P(r - T, H * 0.28), P(r * 0.58, H * 0.56 - N), P(T, H * 0.56 - N)}, true);
                }
                if (c == 'R') poly({P(W * 0.34, H * 0.54), P(W * 0.34 + T, H * 0.54), P(W + 1, H), P(W - T, H)});
                foot(0, T);
                return W;
            case 'S':
                W = w(0.60);
                poly({P(0, H * 0.20), P(W, H * 0.62), P(W, H * 0.78), P(0, H * 0.37)});
                poly({P(0, H * 0.24), P(W * 0.36, 0), P(W * 0.60, N), P(T, H * 0.30)});
                poly({P(W, H * 0.74), P(W * 0.64, H), P(W * 0.40, H - N), P(W - T, H * 0.69)});
                poly({P(W * 0.30, H * 0.02), P(W * 0.92, H * 0.02), P(W * 0.92, H * 0.22)});
                poly({P(W * 0.70, H * 0.98), P(W * 0.05, H * 0.98), P(W * 0.05, H * 0.77)});
                return W;
            case 'T':
                W = w(0.74);
                box(0, 0, W, N), box(std::round((W - T) / 2), 0, std::round((W - T) / 2) + T, H);
                foot(std::round((W - T) / 2), T), beak(P(0, 0), P(0, flare), P(W * 0.34, 0)), beak(P(W, 0), P(W, flare), P(W * 0.66, 0));
                return W;
            case 'U':
                W = w(0.82);
                box(0, 0, T, H * 0.70), box(W - N, 0, W, H * 0.70);
                poly({P(0, H * 0.70), P(T, H * 0.66), P(W * 0.56, H - N - 1), P(W * 0.42, H)});
                poly({P(W, H * 0.70), P(W * 0.62, H), P(W * 0.42, H), P(W - N, H * 0.68)});
                head(0, T), head(W - N, N);
                return W;
            case 'V':
                W = w(0.84);
                slant(0, 0, W * 0.44, H, T);
                poly({P(W - N - 1, 0), P(W, 0), P(W * 0.50, H), P(W * 0.44, H)});
                head(0, T), head(W - N, N);
                return W;
            case 'W':
                W = w(1.22);
                slant(0, 0, W * 0.24, H, T), slant(W * 0.44, 0, W * 0.68, H, T);
                poly({P(W * 0.50 - N, 0), P(W * 0.50 + 1, 0), P(W * 0.29, H), P(W * 0.24, H)});
                poly({P(W - N - 1, 0), P(W, 0), P(W * 0.73, H), P(W * 0.68, H)});
                head(0, T), head(W - N, N);
                return W;
            case 'X':
                W = w(0.80);
                slant(0, 0, W - T, H, T), slant(W - N - 1, 0, 0, H, N + 1);
                return W;
            case 'Y':
                W = w(0.78);
                {
                    const double m = std::round((W - T) / 2);
                    box(m, H * 0.50, m + T, H);
                    poly({P(0, 0), P(T, 0), P(m + T, H * 0.52), P(m, H * 0.52)});
                    poly({P(W - N - 1, 0), P(W, 0), P(m + T, H * 0.55), P(m + T * 0.5, H * 0.55)});
                    foot(m, T);
                }
                return W;
            case 'Z':
                W = w(0.72);
                box(0, 0, W, N), box(0, H - N, W, H);
                slant(W - T - 1, 0, 0, H, T);
                beak(P(0, 0), P(0, flare), P(W * 0.3, 0)), beak(P(W, H), P(W, H - flare), P(W * 0.7, H));
                return W;
            case '0':
                W = w(0.62);
                round(0, 0, W, H, T, N);
                return W;
            case '1':
                W = w(0.36);
                box(W - T, 0, W, H);
                poly({P(W - T, 0), P(W - T, H * 0.22), P(0, H * 0.24)});
                foot(W - T, T);
                return W;
            case '2':
                W = w(0.60);
                poly({P(0, H * 0.26), P(W * 0.06, H * 0.08), P(W * 0.64, 0)});
                poly({P(W * 0.34, 0), P(W * 0.66, 0), P(W, H * 0.22), P(W, H * 0.38), P(W - T, H * 0.42), P(W - T, H * 0.18)});
                poly({P(W - T, H * 0.36), P(W, H * 0.38), P(N * 2, H - N), P(0, H - N)});
                box(0, H - N - 1, W, H);
                return W;
            case '3':
                W = w(0.56);
                box(0, 0, W, N);
                poly({P(W - N - 1, 0), P(W, 0), P(W * 0.42, H * 0.42), P(W * 0.24, H * 0.42)});
                poly({P(W * 0.24, H * 0.38), P(W * 0.60, H * 0.38), P(W, H * 0.60), P(W, H * 0.74), P(W - T, H * 0.74), P(W - T, H * 0.58)});
                poly({P(W, H * 0.72), P(W * 0.50, H), P(W * 0.30, H - N), P(W - T, H * 0.70)});
                poly({P(W * 0.60, H), P(0, H * 0.98), P(0, H * 0.78)});
                return W;
            case '4':
                W = w(0.64);
                box(W * 0.60, 0, W * 0.60 + T, H), box(0, H * 0.66, W, H * 0.66 + N + (N < 2 ? 1 : 0));
                poly({P(W * 0.60, 0), P(W * 0.60 + 1, H * 0.12), P(N + 1, H * 0.66), P(0, H * 0.66)});
                return W;
            case '5':
                W = w(0.56);
                box(W * 0.10, 0, W * 0.92, N + (N < 2 ? 1 : 0)), box(W * 0.10, 0, W * 0.10 + N, H * 0.46);
                poly({P(W * 0.10, H * 0.38), P(W * 0.58, H * 0.34), P(W, H * 0.56), P(W, H * 0.72), P(W - T, H * 0.72), P(W - T, H * 0.54), P(W * 0.10, H * 0.46)});
                poly({P(W, H * 0.70), P(W * 0.50, H), P(W * 0.30, H - N), P(W - T, H * 0.68)});
                poly({P(W * 0.60, H), P(0, H * 0.98), P(0, H * 0.78)});
                return W;
            case '6':
                W = w(0.60);
                small_round(0, H * 0.38, W, H);
                poly({P(W * 0.72, 0), P(W * 0.86, N), P(T, H * 0.60), P(0, H * 0.60)});
                return W;
            case '7':
                W = w(0.58);
                box(0, 0, W, N + (N < 2 ? 1 : 0));
                poly({P(W - N - 1, 0), P(W, 0), P(W * 0.24 + T, H), P(W * 0.24, H)});
                beak(P(0, 0), P(0, flare), P(W * 0.3, 0));
                return W;
            case '8':
                W = w(0.60);
                {  // six triangles each half, and two for each eye
                    const auto half = [&](double x0, double y0, double x1, double y1) {
                        if (hand.plain) return small_round(x0, y0, x1, y1);
                        const double w8 = x1 - x0, h8 = y1 - y0, m = (y0 + y1) / 2, side = std::max(1.0, T - 1);
                        poly({P(x0, m - h8 * 0.14), P(x0 + w8 * 0.30, y0), P(x0 + w8 * 0.70, y0), P(x1, m - h8 * 0.14), P(x1, m + h8 * 0.14), P(x0 + w8 * 0.70, y1), P(x0 + w8 * 0.30, y1), P(x0, m + h8 * 0.14)});
                        poly({P(x0 + w8 * 0.5, y0 + N), P(x1 - side, m), P(x0 + w8 * 0.5, y1 - N), P(x0 + side, m)}, true);
                    };
                    half(W * 0.06, 0, W * 0.94, H * 0.50), half(0, H * 0.46, W, H);
                }
                return W;
            case '9':
                W = w(0.60);
                small_round(0, 0, W, H * 0.62);
                poly({P(W * 0.28, H), P(W * 0.14, H - N), P(W - T, H * 0.40), P(W, H * 0.40)});
                return W;
            case '%': {
                W = w(0.74);
                const double r = std::max(2.0, std::round(H * 0.17));
                const auto drop = [&](double x, double y) { poly({P(x, y - r - 1), P(x + r, y), P(x, y + r + 1), P(x - r, y)}); };
                drop(r, H * 0.22), drop(W - r, H * 0.78);
                poly({P(W * 0.78, 0), P(W * 0.78 + N, 0), P(W * 0.22, H), P(W * 0.22 - N, H)});
                return W;
            }
            case '.':
                box(0, H - T, T, H);
                return T;
            case ',':
                poly({P(0, H - T), P(T, H - T), P(0, H + T)});
                return T;
            case '\'':
                poly({P(0, 0), P(T, 0), P(T / 2, H * 0.32)});
                return T;
            case '-':
                W = w(0.32);
                box(0, H * 0.52, W, H * 0.52 + N + 1);
                return W;
            case '+':
                W = w(0.44);
                box(0, H * 0.54, W, H * 0.54 + N), box(std::round(W / 2), H * 0.54 - std::round(W / 2), std::round(W / 2) + N, H * 0.54 + std::round(W / 2) + N);
                return W;
            case '/':
                W = w(0.42);
                slant(W - N - 1, 0, 0, H, N + 1);
                return W;
            case '(':
            case ')': {
                W = std::max(3.0, std::round(H * 0.24));
                const bool open = c == '(';
                const auto at = [&](double x, double y) { return P(open ? x : W - x, y); };
                poly({at(W, 0), at(0, H * 0.35), at(N + 1, H * 0.38), at(W, N)});
                poly({at(0, H * 0.35), at(0, H * 0.70), at(N + 1, H * 0.68), at(N + 1, H * 0.36)});
                poly({at(W, H * 1.05), at(0, H * 0.70), at(N + 1, H * 0.67), at(W, H * 1.05 - N)});
                return W;
            }
            case '<':
                W = w(0.42);
                poly({P(W, H * 0.26), P(W, H * 0.26 + N + 1), P(N + 1, H * 0.6), P(0, H * 0.58)}), poly({P(W, H * 0.92), P(W, H * 0.92 - N - 1), P(N + 1, H * 0.57), P(0, H * 0.6)});
                return W;
            case '~':
                W = w(0.50);
                poly({P(0, H * 0.62), P(W * 0.28, H * 0.44), P(W * 0.34, H * 0.44 + N + 1), P(0, H * 0.62 + N)});
                poly({P(W * 0.28, H * 0.44), P(W * 0.74, H * 0.56), P(W * 0.72, H * 0.56 + N + 1), P(W * 0.30, H * 0.44 + N + 1)});
                poly({P(W, H * 0.42), P(W * 0.74, H * 0.56), P(W * 0.72, H * 0.56 + N + 1), P(W, H * 0.42 + N)});
                return W;
            case ':':
                box(0, H * 0.40, T, H * 0.40 + T), box(0, H - T, T, H);
                return T;
            case '&':
                W = w(0.80);
                small_round(W * 0.14, 0, W * 0.66, H * 0.46), small_round(0, H * 0.40, W * 0.74, H);
                slant(W * 0.34, H * 0.40, W - T, H, T);
                return W;
            default:  // a mark that no name here needs: a small lozenge in its place
                W = w(0.36);
                poly({P(W / 2, H * 0.36), P(W, H * 0.58), P(W / 2, H * 0.80), P(0, H * 0.58)});
                return W;
        }
    }
};

}  // namespace enemy_stats
