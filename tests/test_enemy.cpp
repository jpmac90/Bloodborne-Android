// SPDX-License-Identifier: GPL-3.0-or-later
// The enemy panel's host (src/enemy/host.cpp) against a pretend game laid out in memory as version 1.09 is. enemy_fake_game.hpp is
// the pretend host the panel's own tests use; the same scenes are put into raw memory here, and what the panel draws from the memory has
// to be, triangle by triangle, what it draws on that host. BB_ENEMY_TEST_DUMP: where to leave the shared file for the app's tests.
#include "../src/enemy/enemy_stats.cpp"
#include "../src/enemy/host.cpp"
#include "enemy_fake_game.hpp"
#include <atomic>
#include <chrono>
#include <thread>
#undef NDEBUG
#include <cassert>

namespace {
constexpr std::size_t kSize = 0x5600000;
std::uint8_t *image, *man, *flow, *helper, *remo, *session, *flag_man;
std::uint8_t* at(std::uint64_t bn) { return image + (bn - 0x400000); }
void set(std::uint64_t bn, const void* p) { const std::uint64_t v = fake::u(p); std::memcpy(at(bn), &v, 8); }
template <typename T> void put(std::uint8_t* p, std::size_t off, T v) { std::memcpy(p + off, &v, sizeof(v)); }

// A table's file: the wide record form of the game's, or the narrow one.
std::uint8_t* file_of(const std::map<std::uint32_t, std::vector<std::uint8_t>>& rows, bool wide) {
    const std::size_t size = rows.begin()->second.size(), stride = wide ? 0x18 : 0xc, from = 0x40 + rows.size() * stride;
    std::uint8_t* f = fake::make(from + rows.size() * size);
    put(f, 0xa, static_cast<std::uint16_t>(rows.size()));
    f[0x2d] = wide ? 4 : 3; f[0x2e] = 2;
    std::size_t i = 0;
    for (const auto& [id, bytes] : rows) {
        put(f, 0x40 + i * stride, id);
        if (wide) put(f, 0x48 + i * stride, static_cast<std::uint64_t>(from + i * size));
        else put(f, 0x44 + i * stride, static_cast<std::uint32_t>(from + i * size));
        std::memcpy(f + from + i * size, bytes.data(), size);
        ++i;
    }
    return f;
}
void name_at(std::uint8_t* p, std::size_t off, const std::string& s, std::size_t length_at, std::size_t capacity_at) {  // a std::wstring of 16-bit units
    std::uint8_t* to = p + off;
    if (s.size() > 7) { to = fake::make(s.size() * 2 + 2); put(p, off, fake::u(to)); }
    for (std::size_t i = 0; i < s.size(); ++i) put(to, i * 2, static_cast<std::uint16_t>(s[i]));
    put(p, length_at, static_cast<std::uint64_t>(s.size())); put(p, capacity_at, static_cast<std::uint64_t>(std::max<std::size_t>(7, s.size())));
}
std::uint8_t* repository;
template <typename Row>
std::map<std::uint32_t, std::vector<std::uint8_t>> bytes_of(const std::map<std::uint32_t, Row>& rows) {
    std::map<std::uint32_t, std::vector<std::uint8_t>> all;
    for (const auto& [id, r] : rows) { const auto* b = reinterpret_cast<const std::uint8_t*>(&r); all[id].assign(b, b + sizeof(r)); }
    return all;
}
void tables() {
    auto all = fake::rows;
    all["NpcParam"] = bytes_of(fake::npcs);
    all["ItemLotParam"] = bytes_of(fake::lots);
    all["Magic"][1].resize(16);  // one it does not want, with a short name
    int slot = 5;
    for (const auto& [name, rows] : all) {
        std::uint8_t *cap = fake::make(0x80), *holder = fake::make(0x80);
        name_at(cap, 0x18, name, 0x28, 0x30);
        put(cap, 0x70, fake::u(holder)); put(holder, 0x70, fake::u(file_of(rows, slot % 3 != 0)));
        put(repository, 0x70 + slot * 0x48, 1); put(repository, 0x78 + slot * 0x48, fake::u(cap));
        slot += 4;
    }
}
void characters() {
    std::uint8_t *set1 = fake::make(0x10), *set2 = fake::make(0x10);
    const std::size_t n = fake::chars.size();
    std::uint8_t *e1 = fake::make(0x38 * (2 * n + 40)), *e2 = fake::make(0x38 * 2);
    static std::uint8_t *player_class = fake::make(8), *npc_class = fake::make(8);
    for (std::size_t i = 0; i < n; ++i) {
        const BbChr& c = fake::chars[i];
        auto* ins = static_cast<std::uint8_t*>(c.ins);
        const bool person = c.npc_param < 0;
        put(ins, 0, fake::u(person ? player_class : npc_class)); put(ins, 8, c.handle);
        std::uint64_t modules = 0;
        std::memcpy(&modules, ins + 0x3b0, 8);
        auto* m = modules ? reinterpret_cast<std::uint8_t*>(modules) : fake::make(0x100);
        std::uint8_t *stats = fake::make(0x180), *physics = fake::make(0x200);
        put(ins, 0x3b0, fake::u(m)); put(m, 0x20, fake::u(stats)); put(m, 0x68, fake::u(physics));
        put(stats, 0xf8, c.hp); put(stats, 0xfc, c.max_hp);
        char model[24]; std::snprintf(model, sizeof model, "c%04u", c.model);
        name_at(stats, 0x158, i % 2 ? std::string(model) : std::string(model) + "_0000", 0x168, 0x170);  // in place, and by pointer
        std::memcpy(physics + 0x1e0, c.pos, 12);
        if (!person) { std::uint8_t* ref = fake::make(0x10); put(ref, 0, c.npc_param); put(ins, 0x3c8, fake::u(ref)); }
        put(e1, (i + i / 3) * 0x38, fake::u(ins));  // with gaps
    }
    put(e1, (2 * n + 20) * 0x38, std::uint64_t{0x7fff12345678});  // gone from memory
    put(set1, 0, static_cast<std::uint32_t>(2 * n + 40)); put(set1, 8, fake::u(e1));
    put(set2, 0, 2u); put(set2, 8, fake::u(e2)); put(e2, 0, fake::u(fake::chars.back().ins));  // the same one again
    put(man, 0x60, fake::u(fake::player)); put(man, 0x850, fake::u(set1)); put(man, 0x850 + 5 * 8, fake::u(set2)); put(man, 0x850 + 6 * 8, std::uint64_t{0x7fff00000000});
    put(fake::player, 0x3f8, fake::block);
}
void flags() {  // blocks of 1000, a small tree of both kinds of storage
    std::uint8_t *nil = fake::make(0x40), *pool = fake::make(125 * 8);
    nil[0x19] = 1;
    std::map<std::uint32_t, std::uint8_t*> blocks;
    for (const auto& [id, v] : fake::flags) blocks[id / 1000];
    std::vector<std::pair<std::uint32_t, std::uint8_t*>> nodes;
    std::uint32_t i = 0;
    for (auto& [block, data] : blocks) {
        std::uint8_t* node = fake::make(0x40);
        put(node, 0, fake::u(nil)); put(node, 0x10, fake::u(nil)); put(node, 0x20, block);
        if (i % 2) { data = fake::make(125); put(node, 0x28, 2); put(node, 0x30, fake::u(data)); }
        else { data = pool + 125 * i; put(node, 0x28, 1); put(node, 0x30, i); }
        nodes.push_back({block, node}); ++i;
    }
    for (const auto& [id, v] : fake::flags) if (v) blocks[id / 1000][id % 1000 >> 3] |= static_cast<std::uint8_t>(0x80 >> (id % 1000 & 7));
    const std::size_t mid = nodes.size() / 2;
    for (std::size_t k = mid; k-- > 0;) put(k + 1 == mid ? nodes[mid].second : nodes[k + 1].second, 0, fake::u(nodes[k].second));
    for (std::size_t k = mid + 1; k < nodes.size(); ++k) put(nodes[k - 1].second, 0x10, fake::u(nodes[k].second));
    put(nil, 8, fake::u(nodes[mid].second));
    put(flag_man, 0x1c, 1000u); put(flag_man, 0x20, 125u); put(flag_man, 0x28, fake::u(pool)); put(flag_man, 0x38, fake::u(nil));
}
void make_game() {
    image = static_cast<std::uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(image != MAP_FAILED);
    std::memcpy(image + 0x18db3c0, kBuild, sizeof kBuild); std::memcpy(image + 0x13cfc00, kFlags, sizeof kFlags);
    man = fake::world_man; flow = fake::make(0xb20); helper = fake::make(0x60); remo = fake::make(0x200); session = fake::make(0x130); flag_man = fake::make(0x40); repository = fake::make(0x70 + 63 * 0x48);
    std::uint8_t *data_man = fake::make(0x20), *record = fake::make(0x100), *owner = fake::make(0x10);
    put(data_man, 8, fake::u(record)); put(record, 0x70, static_cast<std::int32_t>(fake::arcane)); put(owner, 8, fake::u(remo)); put(session, 0x124, 0);
    helper[0x50] = 1; flow[0xb11] = 1;
    set(0x593e878, man); set(0x5980e38, flow); set(0x593e8b8, helper); set(0x5940058, owner); set(0x5940290, session); set(0x593b100, flag_man); set(0x5940340, repository); set(0x593b130, data_man);
    for (const auto& [bn, bytes] : fake::image) std::memcpy(at(bn), bytes.data(), bytes.size());
}
std::vector<BbScreenTri> sent() {  // what the shared file has, as the host's fractions
    std::uint32_t n = 0;
    std::memcpy(&n, g_map + 16, 4);
    std::vector<BbScreenTri> v(n);
    if (n) std::memcpy(v.data(), g_map + kTrisAt, n * sizeof(BbScreenTri));
    return v;
}
int differ(const std::vector<BbScreenTri>& a, const std::vector<BbScreenTri>& b) {  // a in pixels, b in fractions
    if (a.size() != b.size()) return -1;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].rgba != b[i].rgba) return static_cast<int>(i) + 1;
        for (int k = 0; k < 3; ++k) if (std::fabs(a[i].x[k] - b[i].x[k] * fake::width) > .01f || std::fabs(a[i].y[k] - b[i].y[k] * fake::height) > .01f) return static_cast<int>(i) + 1;
    }
    return 0;
}
void fresh() { if (g_map) publish(1, nullptr, 0); g_target.reset(); g_held = g_switch = 0; g_pool_known = false; g_enemy_handle = 0; g_enemy = Enemy{}; g_up = false; g_hunter = 0; ++g_changes; }
void write_file(const std::string& path, const std::string& text) { std::FILE* f = std::fopen(path.c_str(), "w"); assert(f); std::fwrite(text.data(), 1, text.size(), f); std::fclose(f); }
}  // namespace

int main() {
    std::setbuf(stdout, nullptr);
    fake::game();
    fake::arcane = 30;
    // The scenes: a pack with an evil spirit that has a gem, a scorpion, a boss by name, a dog with 32 drops, a hunter of the game's, another player.
    fake::gems();
    fake::block = 0x1d320000; fake::flags[0x233c + 3] = 1; fake::features({50, 67, 61, 14});
    fake::flags[7001] = 1; fake::flags[8000] = 1; fake::flags[7000] = 0; fake::flags[12345678] = 1; fake::flags[3] = 1;
    fake::slot(fake::lots[3000], 0, 0, -1, 92, 0); fake::slot(fake::lots[3000], 1, 52900, 8, 8);
    fake::npcs[102000].itemLotId_3 = 3000;
    fake::slot(fake::lots[1002], 0, 1010300, 0, 100, 1, 0, 8000);
    for (int i = 0; i < 3; ++i) fake::chars.push_back(fake::chr(0x10008001u + static_cast<std::uint32_t>(i), i == 1 ? 114000 : 102000, i == 1 ? 1140 : 1020, 143 + i, 212, 3 + i * .7f, 0, 5));
    fake::chars.push_back(fake::chr(0x1000c000, 500000, 5000, 3000, 3015, 20, 0, 20));
    fake::chars.push_back(fake::chr(0x10010000, -1, 0, 900, 900, -20, 0, -20, fake::make(0x570)));
    fake::chars.push_back(fake::chr(0x10000001, -1, 0, 700, 700, 40, 0, 40, fake::make(0x570)));
    // Poise of the first, with a move's super armor, and an effect on its defenses.
    auto* who = static_cast<std::uint8_t*>(fake::chars[1].ins);
    std::uint8_t *modules = fake::make(0x100), *armor = fake::make(0x28), *list = fake::make(0x10), *node = fake::make(0x60), *effect = fake::make(0x200);
    put(who, 0x3b0, fake::u(modules)); put(modules, 0x48, fake::u(armor)); put(armor, 8, fake::u(who)); put(armor, 0x10, 34.f); put(armor, 0x14, 50.f);
    put(who, 0x1c8, fake::u(list)); put(list, 8, fake::u(node)); put(node, 0x48, fake::u(effect));
    for (int i = 0; i < 7; ++i) put(effect, 0x1c + 4 * i, 1.f);
    for (int i = 0; i < 4; ++i) put(effect, 0x68 + 4 * i, 1.4f);

    make_game();
    BbHostApi pretend = fake::table();
    assert(!g.attach(host(), 99) && g.attach(&pretend, 30));
    char folder[] = "/tmp/enemy-XXXXXX";
    assert(mkdtemp(folder));
    const std::string file = std::string(folder) + "/enemy.shm", options = std::string(folder) + "/options.txt";
    assert(open_file(file.c_str()) && pipe2(g_pipe, O_NONBLOCK | O_CLOEXEC) == 0);
    { std::vector<std::uint8_t> other(0x1000); assert(!bind(other.data(), other.size()) && !bind(nullptr, kSize)); }
    image[0x18db3c0] ^= 1; assert(!bind(image, kSize)); image[0x18db3c0] ^= 1; assert(bind(image, kSize));

    // Reads: nothing outside the image's or the heap's memory, and never a fault.
    {
        std::uint64_t v = 0;
        assert(api_read(0x593e878, &v, 8) == 0 && v == fake::u(man) && api_read(8, &v, 8) && api_read(0x5ffffff, &v, 8) && api_read(0x7fff00000000, &v, 8) && api_read(~0ull - 3, &v, 8));
        auto* page = static_cast<std::uint8_t*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        munmap(page + 4096, 4096);
        assert(api_read(fake::u(page + 4096 - 8), &v, 8) == 0 && api_read(fake::u(page + 4096 - 4), &v, 8) && api_read(fake::u(page + 100), &v, 8) == 0);
        std::vector<std::uint8_t> big(100000, 7), copy(100000);
        assert(api_read(fake::u(big.data()), copy.data(), big.size()) == 0 && copy == big);
    }
    tables(); characters(); flags(); find_tables();
    // The addresses of rows that the game keeps in its objects.
    put(fake::ritual, 0x28, row_at("HolygrailExParam", 6509, nullptr));
    assert(g_tables.size() == std::size(kWanted) && !g_tables.count("Magic") && row_at("NpcParam", 102000, nullptr) && !row_at("NpcParam", 102001, nullptr) && !row_at("Nothing", 1, nullptr));
    { std::size_t n = 0; const auto* r = static_cast<const bb::NPC_PARAM_ST*>(api_param_row("NpcParam", 500000, &n)); assert(r && n == sizeof(*r) && r->nameId == 500 && !api_param_row("NpcParam", 1, &n)); }
    for (const auto& [id, v] : fake::flags) { int have = -1; assert(api_event_flag_get(id, &have) == 0 && have == v); }
    { int v; assert(api_event_flag_get(99000, &v) == 1 && api_event_flag_get(4000000000u, &v) == 1); }
    const auto scene = [&](const float (&p)[3]) {
        g.api = &pretend; fake::lock(p); fresh(); read_options(); fake::tris.clear(); frame();
        const auto want = fake::tris; const Enemy e = g_enemy;
        g.api = host(); fresh(); read_options(); publish(1, nullptr, 0); g_listed = false; frame();
        const int d = differ(sent(), want);
        if (d || g_enemy.name != e.name) std::fprintf(stderr, "%s and %s differ at %d: %zu and %zu triangles\n", g_enemy.name.c_str(), e.name.c_str(), d, sent().size(), want.size());
        assert(!d && g_enemy.name == e.name && g_enemy.npc == e.npc);
        return want.size();
    };
    // The app's room, and a television's.
    const float spirit[3] = {3.05f, 1.2f, 5.f}, dog[3] = {3.7f, .6f, 5.f}, boss[3] = {21.f, 6.f, 19.f}, eileen[3] = {-20.f, 1.2f, -20.f}, other[3] = {40.f, 1.2f, 40.f};
    for (const auto& [w, h, unit] : {std::array{460, 704, 18}, std::array{1920, 1080, 0}, std::array{512, 1048, 20}, std::array{300, 420, 11}}) {
        fake::width = w, fake::height = h;
        fake::config["enemy_stats.unit"] = g_options["unit"] = std::to_string(unit);
        g_options["width"] = std::to_string(w), g_options["height"] = std::to_string(h);
        const std::size_t n = scene(spirit);
        assert(g_enemy.name == "Huntsman" && g_enemy.drops.size() == 5 && g_enemy.drops[4].gem.known && !g_enemy.drops[4].gem.rough && g_enemy.poise.known && std::fabs(g_enemy.poise.super_armor() - 20) < .01);
        std::printf("%dx%d: %zu triangles", w, h, n);
        std::printf(", %zu", scene(dog)); std::printf(", %zu", scene(boss));
        assert(g_enemy.name == "Cleric Beast");
        std::printf(", %zu\n", scene(eileen));
        assert(!g_enemy.stats && g_enemy.name == "Hunter or townsperson" && g_enemy.max_hp == 900);
    }
    // A hunter whose row the game keeps in it, and another player.
    put(static_cast<std::uint8_t*>(fake::chars[5].ins), 0x550, std::int32_t{6590}); put(static_cast<std::uint8_t*>(fake::chars[5].ins), 0x558, row_at("NpcParam", 6590, nullptr));
    const auto step_now = [&](const float* p) { fake::lock(p); for (int i = 0; i < 2; ++i) { g_listed = false; frame(); } return sent().size(); };
    fresh(); assert(step_now(eileen) && g_enemy.name == "Eileen the Crow" && g_enemy.stats);
    {
        std::uint8_t *players = fake::make(0x38 * 4); put(players, 0x38, fake::u(fake::chars[6].ins)); put(players, 0, fake::u(fake::player));
        put(man, 0x30, 4u); put(man, 0x38, fake::u(players));
        BbWorldState w{}; w.size = sizeof w; assert(api_world_state(&w) == 0 && w.others == 1 && w.flags == BB_WORLD_IN);
        fresh(); assert(!step_now(other)); assert(step_now(spirit));
        put(man, 0x30, 0u); fresh(); assert(step_now(other) && !g_enemy.stats);
        put(session, 0x124, 6); assert(api_world_state(&w) == 0 && (w.flags & BB_WORLD_VISITING)); put(session, 0x124, 0);
    }
    // What John saw on the phone: the hunter turning to the Doll, or to an enemy, is not a lock-on; and one that is held shows at once.
    {
        const auto faces = [&](const float* p, int n) { fake::lock(nullptr); fake::face(p); std::size_t most = 0; for (int i = 0; i < n; ++i) { g_listed = false; frame(); most = std::max(most, sent().size()); } return most; };
        fresh(); assert(!faces(spirit, 30) && !faces(boss, 30)); assert(step_now(spirit) && g_enemy.name == "Huntsman");
        // With its lock-on points: the owner, not the nearest body, also while the game rebuilds the pool and moves everyone.
        const float away[3] = {9, 1, 9};
        fake::lock_point(2, away, 0x10008001, false); fake::lock_point(5, spirit, 0x10008002, true); fresh(); assert(step_now(spirit) && g_enemy.name == "Hunting Dog" && g_pool_known);
        std::atomic<bool> stop{false};
        std::uint8_t* e = fake::lock_man + 0x20;
        const std::vector<std::uint8_t> full(e, e + 0x2800);
        std::thread game([&] {
            for (int i = 0; !stop; ++i) {
                float p[3] = {spirit[0] + std::sin(i * .01f) * .3f, spirit[1], spirit[2]};
                std::memset(e, 0, 0x2800); std::memcpy(e, full.data(), full.size());
                std::memcpy(e + 5 * 0xa0, p, 12); std::memcpy(fake::follow_cam + 0x250, p, 12); std::memcpy(fake::player + 0x100, p, 12);
                fake::player[0xf8] = i % 3 == 0; usleep(200);
            }
        });
        int wrong = 0, none = 0;
        for (int i = 0; i < 3000; ++i) { g_listed = false; frame(); wrong += g_enemy.name != "Hunting Dog"; none += sent().empty(); }
        stop = true; game.join();
        std::printf("while the game goes on: %d wrong, %d without, of 3000\n", wrong, none);
        assert(!wrong && !none);
        fake::no_lock_points(); fresh();
    }
    // Menus, cutscenes, loading, the title.
    const auto down = [&](std::uint8_t* p, std::size_t off, std::uint8_t v) { fresh(); assert(step_now(spirit)); const std::uint8_t was = p[off]; p[off] = v; assert(!step_now(spirit)); p[off] = was; assert(step_now(spirit)); };
    down(flow, 0xa8a, 1); down(flow, 0xb11, 0); down(remo, 0x168, 1); down(remo, 0xf8, 1); down(helper, 0x50, 0);
    // Health and poise are live; a character that goes away, a world that does.
    fresh(); step_now(spirit); auto before = sent(); put(armor, 0x10, 0.f); armor[0x20] = 1; step_now(spirit); assert(g_enemy.poise.broken && differ(sent(), before)); armor[0x20] = 0; put(armor, 0x10, 34.f);
    set(0x593e878, nullptr); assert(!step_now(spirit)); set(0x593e878, reinterpret_cast<void*>(0x7fff00000000)); assert(!step_now(spirit)); set(0x593e878, man); assert(step_now(spirit));
    // Tables loaded again elsewhere: the old rows are gone, the new ones are used.
    fake::npcs[102000].resist_blood = 555; tables(); find_tables(); put(fake::ritual, 0x28, row_at("HolygrailExParam", 6509, nullptr)); fresh(); assert(step_now(spirit) && g_enemy.rapid_poison == 555);
    // The cost of a frame with the target held among 400 characters.
    for (int i = 0; i < 400; ++i) fake::chars.push_back(fake::chr(0x10020000u + static_cast<std::uint32_t>(i), 102000, 1020, 90, 90, 200.f + i, 0, 5));
    characters(); fresh(); step_now(spirit); assert(g_chars.size() == 7);
    {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < 200; ++i) step_now(spirit);
        const double each = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / 200;
        fake::lock(nullptr); const auto idle_from = std::chrono::steady_clock::now();
        for (int i = 0; i < 200; ++i) { g_listed = false; frame(); }
        std::printf("a frame among 400 characters: %.0f us, with no target %.0f us\n", each, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - idle_from).count() / 200);
    }

    // The whole of it: the thread, the options file and the shared file.
    munmap(g_map, kFileSize); g_map = nullptr; g_sent.clear(); g_options.clear(); g_options_text.clear(); g_tables.clear(); fresh();
    setenv("BB_ENEMY_FILE", file.c_str(), 1); setenv("BB_ENEMY_OPTIONS_FILE", options.c_str(), 1);
    write_file(options, "width=460\nheight=704\nunit=18\ndefenses=true\nattack=300\n");
    fake::lock(spirit);
    g = bb::Plugin{};
    runtime_enemy_start(image, kSize);
    const auto wait = [&](auto&& until) { for (int i = 0; i < 100; ++i) { if (until()) return true; usleep(50000); } return false; };
    const auto number = [&](std::size_t off) { std::uint32_t v = 0; if (g_map) std::memcpy(&v, g_map + off, 4); return v; };
    const auto real = [&](std::size_t off) { float v = 0; if (g_map) std::memcpy(&v, g_map + off, 4); return v; };
    assert(wait([&] { return number(16) > 500 && real(20) == 459.f; }) && number(0) == 0x4e454242 && number(4) == 3 && number(12) == 1 && real(20) == 459.f && real(24) <= 704.f && real(24) > 500.f);
    const float full = real(24);
    if (const char* dump = std::getenv("BB_ENEMY_TEST_DUMP")) { usleep(200000); std::vector<std::uint8_t> copy(g_map, g_map + kFileSize); std::FILE* f = std::fopen(dump, "wb"); assert(f); std::fwrite(copy.data(), 1, copy.size(), f); std::fclose(f); }
    write_file(options, "width=460\nheight=704\nunit=18\ndrops=false\npoise=false\nattack=300\n");
    assert(wait([&] { return real(24) < full - 200; }));
    write_file(options, "width=460\nheight=704\nunit=14\nattack=300\n");
    assert(wait([&] { return real(20) == 357.f; }));
    fake::lock(nullptr); fake::face(spirit); assert(wait([&] { return number(16) == 0; }));
    std::remove(file.c_str()); std::remove(options.c_str()); rmdir(folder);
    std::puts("enemy panel host: passed");
    std::_Exit(0);  // the thread goes on
}
