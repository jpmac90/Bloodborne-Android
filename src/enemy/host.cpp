// SPDX-License-Identifier: GPL-3.0-or-later
// The enemy panel's host in the game's process. The panel itself (enemy_stats.cpp and its headers) is the bbhost plugin of the same
// name, compiled as it is; this file is the part of bbhost it asks: the game's memory, tables, flags and characters, and where
// its triangles go.
//
// It works like the map's publisher (runtime_atlas.c): a thread reads the game's memory through a pipe (an unmapped range gives
// EFAULT, never a fault), writes nothing to the game, calls none of its functions and hooks none of its code. bbhost runs a plugin
// on the game's own thread and hands it the game's rows; here the game goes on meanwhile, so a row is always a copy.
//
// The addresses are those of the 1.09 build (minus 0x400000: offsets in the image), from bbhost (https://github.com/droogie/bbhost,
// GPL-3.0-or-later): src/host/plugins.cpp, src/engine/{params,event_flags,player_data,world_chr,loading,menu_pointer}.cpp.
//
// BB_ENEMY_FILE: a 118784-byte shared file, seqlock as in atlas.shm (little endian). It is written when the panel changes.
//    0 u32 magic 0x4e454242 ("BBEN")   4 u32 version = 3   8 u32 seq (odd while being written)
//   12 u32 state: 0 this build of the game is not known, 1 reading   16 u32 triangles (0: no panel)   20 f32 width   24 f32 height
//   64.. triangles, 28 bytes each: f32 x, y of the three corners, in pixels from the panel's top left; u32 0xRRGGBBAA
// BB_ENEMY_OPTIONS_FILE: the app's choices, "key=value" lines (the options of enemy_stats.cpp without their "enemy_stats.", and
// width, height: the room the panel has, in pixels). It is read again when it changes.
#include "bbhost/sdk.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

extern "C" int bb_plugin_image(const BbHostApi* api);
extern "C" std::uint64_t enemy_stats_row_address(const char* table, std::uint32_t id);
extern "C" void runtime_enemy_start(void* image, std::uint64_t size);

namespace {

constexpr std::size_t kFileSize = 118784, kTrisAt = 64, kTriSize = 28, kMaxTris = ENEMY_STATS_MAX_TRIS;
static_assert(kTrisAt + kMaxTris * kTriSize <= kFileSize && sizeof(BbScreenTri) == kTriSize);
constexpr long kTickNs = 40L * 1000 * 1000;
constexpr int kTicksPerSecond = 25;

// ---- The game's memory ------------------------------------------------------------

int g_pipe[2] = {-1, -1};
std::uint64_t g_image = 0, g_image_size = 0;

bool read_some(std::uint64_t at, void* out, std::size_t n) {  // up to a page
    const ssize_t put = ::write(g_pipe[1], reinterpret_cast<const void*>(static_cast<std::uintptr_t>(at)), n);
    if (put <= 0) return false;
    std::size_t got = 0;
    while (got < static_cast<std::size_t>(put)) {  // drain what went in, even a short write
        const ssize_t r = ::read(g_pipe[0], static_cast<std::uint8_t*>(out) + got, static_cast<std::size_t>(put) - got);
        if (r <= 0) break;
        got += static_cast<std::size_t>(r);
    }
    return got == n;
}
bool read_mem(std::uint64_t at, void* out, std::size_t n) {
    if (at < 0x10000 || !n || at + n < at || n > (64u << 20)) return false;
    for (std::size_t done = 0; done < n;) {
        const std::size_t step = std::min<std::size_t>(n - done, 4096);
        if (!read_some(at + done, static_cast<std::uint8_t*>(out) + done, step)) return false;
        done += step;
    }
    return true;
}
template <typename T>
bool rd(std::uint64_t at, T* out) { return read_mem(at, out, sizeof(T)); }
std::uint64_t ptr(std::uint64_t at) {
    std::uint64_t p = 0;
    return rd(at, &p) ? p : 0;
}
// A Binary Ninja address (the image at 0x400000) as it is in this process; 0 outside the image.
constexpr std::uint64_t kBn = 0x400000, kBnEnd = 0x6000000;
std::uint64_t guest(std::uint64_t bn, std::size_t n = 1) { return bn >= kBn && bn - kBn + n <= g_image_size ? g_image + (bn - kBn) : 0; }
std::uint64_t slot(std::uint64_t bn) {
    const std::uint64_t at = guest(bn, 8);
    return at ? ptr(at) : 0;
}

// ---- The parameter tables -----------------------------------------------------------
//
// SoloParamRepository: from +0x70 63 slots of 0x48 bytes, each a count and up to eight caps; a cap has its table's name at +0x18
// (a std::wstring) and [[cap+0x70]+0x70] is the file. The record index of a file is copied once, a row when it is asked for.
struct Table {
    std::uint64_t file = 0;
    std::uint16_t rows = 0;
    std::size_t row_size = 0;
    std::vector<std::pair<std::uint32_t, std::uint64_t>> index;  // id, address; the ids ascend
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> copies;
};
std::map<std::string, Table> g_tables;
struct Wanted {
    const char* name;
    std::size_t row_size;
};
template <typename T>
constexpr Wanted wanted() { return {T::name, sizeof(typename T::Row)}; }
namespace P = bb::params;
constexpr Wanted kWanted[] = {wanted<P::NpcParam>(), wanted<P::ItemLotParam>(), wanted<P::GemGenParam>(), wanted<P::GemeffectParam>(), wanted<P::GemCategoryParam>(),
                              wanted<P::GemDropDopingParam>(), wanted<P::GemDropModifyParam>(), wanted<P::HolygrailExParam>(), wanted<P::DungeonFeatureParam>()};

std::string cap_name(std::uint64_t cap) {
    std::uint64_t capacity = 0;
    if (!rd(cap + 0x30, &capacity)) return {};
    const std::uint64_t at = capacity >= 8 ? ptr(cap + 0x18) : cap + 0x18;
    std::string s;
    for (unsigned i = 0; i < 64; ++i) {
        std::uint16_t c = 0;
        if (!rd(at + 2 * i, &c) || !c) break;
        s += c < 128 ? static_cast<char>(c) : '?';
    }
    return s;
}
bool load_table(std::uint64_t file, std::uint16_t rows, std::size_t row_size, Table* t) {
    std::uint8_t kind[2] = {};  // format, flags
    if (!rd(file + 0x2d, &kind)) return false;
    const bool wide = kind[0] > 3 && (kind[1] & 2);
    const std::size_t from = kind[0] == 2 ? 0x34 : 0x40, stride = wide ? 0x18 : 0xc;
    std::vector<std::uint8_t> raw(rows * stride);
    if (!read_mem(file + from, raw.data(), raw.size())) return false;
    t->file = file;
    t->rows = rows;
    t->copies.clear();
    t->index.clear();
    t->index.reserve(rows);
    for (std::size_t i = 0; i < rows; ++i) {
        std::uint32_t id = 0, near = 0;
        std::uint64_t off = 0;
        std::memcpy(&id, &raw[i * stride], 4);
        if (wide) std::memcpy(&off, &raw[i * stride + 8], 8);
        else std::memcpy(&near, &raw[i * stride + 4], 4), off = near;
        t->index.emplace_back(id, file + off);
    }
    t->row_size = row_size;
    return rows < 2 || t->index[1].second - t->index[0].second == row_size;  // laid out as expected
}
// Looks for tables that are new or were loaded again. Only between two frames: it drops the rows handed out.
void find_tables() {
    const std::uint64_t repository = slot(0x5940340);
    if (!repository) return;
    for (unsigned s = 0; s < 63; ++s) {
        struct { std::int32_t count, pad; std::uint64_t cap[8]; } caps{};
        if (!rd(repository + 0x70 + s * 0x48, &caps) || caps.count <= 0) continue;
        for (int k = 0; k < std::min(caps.count, 8); ++k) {
            const std::uint64_t cap = caps.cap[k], file = cap ? ptr(ptr(cap + 0x70) + 0x70) : 0;
            std::uint16_t rows = 0;
            if (!file || !rd(file + 0xa, &rows) || !rows) continue;
            const std::string name = cap_name(cap);
            const auto* want = std::find_if(std::begin(kWanted), std::end(kWanted), [&](const Wanted& w) { return name == w.name; });
            if (want == std::end(kWanted)) continue;
            Table& t = g_tables[name];
            if (t.file == file && t.rows == rows) continue;
            if (!load_table(file, rows, want->row_size, &t)) {
                if (!t.rows) continue;  // unreadable just now
                std::printf("Enemy: %s has rows of another size\n", name.c_str());
                t.index.clear();
                continue;
            }
            std::printf("Enemy: %s, %u rows of %zu bytes\n", name.c_str(), rows, t.row_size);
            std::fflush(stdout);
        }
    }
}
std::uint64_t row_at(const char* table, std::uint32_t id, Table** in) {
    const auto it = g_tables.find(table ? table : "");
    if (it == g_tables.end()) return 0;
    Table& t = it->second;
    const auto r = std::lower_bound(t.index.begin(), t.index.end(), id, [](const auto& x, std::uint32_t v) { return x.first < v; });
    if (r == t.index.end() || r->first != id) return 0;
    if (in) *in = &t;
    return r->second;
}

// ---- What the panel asks ------------------------------------------------------------

std::map<std::string, std::string> g_options;
void (*g_frame)(void*) = nullptr;
void* g_frame_user = nullptr;
void (*g_on_option)(const char*, const char*, void*) = nullptr;
void* g_option_user = nullptr;

void api_log(const char* format, ...) {
    char line[1100];
    va_list ap;
    va_start(ap, format);
    std::vsnprintf(line, sizeof(line), format, ap);
    va_end(ap);
    const char* said = std::strncmp(line, "enemy_stats: ", 13) ? line : line + 13;
    std::printf("Enemy: %s\n", said);
    std::fflush(stdout);
}
const char* api_config(const char* key) {
    const char* name = key && !std::strncmp(key, "enemy_stats.", 12) ? key + 12 : "";
    const auto it = g_options.find(name);
    return it == g_options.end() ? "" : it->second.c_str();
}
int api_read(std::uint64_t at, void* out, std::size_t n) {
    if (at >= kBn && at < kBnEnd) at = guest(at, n);
    return at && read_mem(at, out, n) ? 0 : 1;
}
void* api_param_row(const char* table, std::uint32_t id, std::size_t* bytes) {
    Table* t = nullptr;
    const std::uint64_t at = row_at(table, id, &t);
    if (!at) return nullptr;
    if (bytes) *bytes = t->row_size;
    auto it = t->copies.find(id);
    if (it == t->copies.end()) {
        std::vector<std::uint8_t> row(t->row_size);
        if (!read_mem(at, row.data(), row.size())) return nullptr;
        it = t->copies.emplace(id, std::move(row)).first;
    }
    return it->second.data();
}
int api_param_ids(const char* table, std::uint32_t* ids, std::size_t max, std::size_t* count) {
    const auto it = g_tables.find(table ? table : "");
    if (it == g_tables.end()) return 1;
    const auto& index = it->second.index;
    for (std::size_t i = 0; ids && i < max && i < index.size(); ++i) ids[i] = index[i].first;
    if (count) *count = index.size();
    return 0;
}

// SprjEventFlagMan: ids split into blocks of [+0x1c] flags; a block is in an ordered map (head node [+0x38]: left +0, right +0x10,
// is-nil +0x19, block +0x20, kind +0x28, storage +0x30). Kind 2 is a pointer, kind 1 an index into the pool [+0x28] of [+0x20] bytes.
int api_event_flag_get(std::uint32_t id, int* value) {
    const std::uint64_t man = slot(0x593b100);
    std::uint32_t size = 0, stride = 0;
    if (!man || !rd(man + 0x1c, &size) || !size || !rd(man + 0x20, &stride)) return 1;
    const std::uint32_t block = id / size, bit = id % size;
    std::uint64_t node = ptr(ptr(man + 0x38) + 8), data = 0;
    std::uint8_t found[0x38] = {};
    bool have = false;
    for (int depth = 0; depth < 64 && node; ++depth) {
        std::uint8_t n[0x38];
        std::uint32_t key = 0;
        if (!rd(node, &n) || n[0x19]) break;
        std::memcpy(&key, n + 0x20, 4);
        if (key >= block) std::memcpy(found, n, sizeof(n)), have = true;
        std::memcpy(&node, key < block ? n + 0x10 : n, 8);
    }
    std::uint32_t key = 0, kind = 0, index = 0;
    std::memcpy(&key, found + 0x20, 4), std::memcpy(&kind, found + 0x28, 4), std::memcpy(&index, found + 0x30, 4);
    if (!have || key != block) return 1;
    if (kind == 2) std::memcpy(&data, found + 0x30, 8);
    else if (kind == 1) {
        const std::uint64_t pool = ptr(man + 0x28);
        data = pool ? pool + static_cast<std::uint32_t>(stride * index) : 0;
    }
    std::uint8_t byte = 0;
    if (!data || !rd(data + (bit >> 3), &byte)) return 1;
    if (value) *value = (byte & (0x80u >> (bit & 7))) != 0;
    return 0;
}
int api_player_stat_get(const char* name, std::int64_t* value) {
    std::int32_t v = 0;
    const std::uint64_t record = ptr(slot(0x593b130) + 8);  // GameDataMan: the player's record
    if (std::strcmp(name, "arcane") || !record || !rd(record + 0x70, &v)) return 1;
    *value = v;
    return 0;
}

std::uint64_t world() { return slot(0x593e878); }  // WorldChrMan
std::uint64_t player() {
    const std::uint64_t man = world();
    return man ? ptr(man + 0x60) : 0;
}
int api_player_block(std::uint32_t* block) {
    const std::uint64_t me = player();
    std::uint32_t b = 0;
    if (!me || !rd(me + 0x3f8, &b) || b == 0xffffffffu) return 1;
    if (block) *block = b;
    return 0;
}
bool fill(std::uint64_t ins, std::uint64_t player_class, BbChr* c) {
    std::uint8_t head[0x90], data[0x80];
    if (!rd(ins, &head)) return false;
    *c = BbChr{};
    c->ins = reinterpret_cast<void*>(static_cast<std::uintptr_t>(ins));
    std::uint64_t vtable = 0;
    std::memcpy(&vtable, head, 8);
    std::memcpy(&c->handle, head + 0x08, 4), std::memcpy(&c->chr_type, head + 0x78, 4), std::memcpy(&c->team_type, head + 0x88, 4);
    if (!vtable) return false;
    c->npc_param = -1;
    if (vtable != player_class) {
        std::int32_t id = -1;
        if (const std::uint64_t ref = ptr(ins + 0x3c8); ref && rd(ref, &id)) c->npc_param = id;
    }
    const std::uint64_t modules = ptr(ins + 0x3b0), stats = modules ? ptr(modules + 0x20) : 0;
    if (!stats || !rd(stats + 0xf8, &data)) return true;
    std::memcpy(&c->hp, data, 4), std::memcpy(&c->max_hp, data + 4, 4);
    // The character's id ("c2560"), a std::wstring at +0x158.
    std::uint64_t length = 0, capacity = 0, far = 0;
    std::uint16_t w[16] = {};
    std::memcpy(&length, data + 0x70, 8), std::memcpy(&capacity, data + 0x78, 8), std::memcpy(&far, data + 0x60, 8);
    if (!length || length > 16) return true;
    if (capacity <= 7) std::memcpy(w, data + 0x60, 16);
    else if (!read_mem(far, w, static_cast<std::size_t>(length) * 2)) return true;
    if (w[0] == 'c')
        for (std::size_t i = 1; i < length && w[i] >= '0' && w[i] <= '9'; ++i) c->model = c->model * 10 + (w[i] - '0');
    return true;
}
std::vector<BbChr> g_chars;  // this frame's
bool g_listed = false;
// The player and the characters around: a world has hundreds, and lock-on does not reach 60 metres. The panel asks only while locked on.
void list_characters() {
    g_listed = true;
    g_chars.clear();
    const std::uint64_t man = world(), me = man ? ptr(man + 0x60) : 0, player_class = me ? ptr(me) : 0;
    BbChr c;
    if (!me || !fill(me, player_class, &c)) return;
    c.is_player = 1;
    g_chars.push_back(c);
    float here[3] = {};
    std::uint64_t sets[0x3e] = {};
    const std::uint64_t my_modules = ptr(me + 0x3b0), my_physics = my_modules ? ptr(my_modules + 0x68) : 0;
    if (!my_physics || !rd(my_physics + 0x1e0, &here) || !rd(man + 0x850, &sets)) return;
    std::memcpy(g_chars[0].pos, here, sizeof(here));
    std::unordered_set<std::uint64_t> seen{me};
    std::vector<std::uint8_t> entries;
    for (const std::uint64_t set : sets) {
        struct { std::uint32_t count, pad; std::uint64_t entries; } head{};
        if (!set || !rd(set, &head) || !head.entries || !head.count || head.count > 4096) continue;
        entries.assign(head.count * 0x38ull, 0);
        if (!read_mem(head.entries, entries.data(), entries.size())) continue;
        for (std::uint32_t k = 0; k < head.count; ++k) {
            std::uint64_t ins = 0;
            std::memcpy(&ins, &entries[k * 0x38ull], 8);
            if (!ins || !seen.insert(ins).second) continue;
            float pos[3] = {};
            const std::uint64_t modules = ptr(ins + 0x3b0), physics = modules ? ptr(modules + 0x68) : 0;
            if (!physics || !rd(physics + 0x1e0, &pos)) continue;
            if (!(std::hypot(pos[0] - here[0], pos[1] - here[1], pos[2] - here[2]) < 60.0f)) continue;
            if (!fill(ins, player_class, &c)) continue;
            std::memcpy(c.pos, pos, sizeof(pos));
            g_chars.push_back(c);
        }
    }
}
int api_chr_list(BbChr* out, std::size_t max, std::size_t* count) {
    if (!g_listed) list_characters();
    if (g_chars.empty()) return 1;
    if (out) std::copy_n(g_chars.begin(), std::min(max, g_chars.size()), out);
    if (count) *count = g_chars.size();
    return 0;
}
int api_world_state(BbWorldState* out) {
    BbWorldState w{};
    std::uint8_t requested = 0, in_game[2] = {}, front = 0;
    const std::uint64_t helper = slot(0x593e8b8), me = player();  // CSNowLoadingHelper
    if (helper && rd(helper + 0x50, &in_game) && (in_game[0] || in_game[1]) && me) w.flags |= BB_WORLD_IN;
    else if (const std::uint64_t at = guest(0x596286b); at && rd(at, &requested) && requested) w.flags |= BB_WORLD_LOADING;
    if (const std::uint64_t remo = ptr(slot(0x5940058) + 8)) {  // SprjRemo's manager: a cutscene runs, or one is queued
        std::uint32_t running = 0;
        std::uint64_t queued = 0;
        if ((rd(remo + 0x168, &running) && (running & 1)) || (rd(remo + 0xf8, &queued) && queued)) w.flags |= BB_WORLD_CUTSCENE;
    }
    if (const std::uint64_t flow = slot(0x5980e38); flow && ((rd(flow + 0xb11, &front) && !front) || ptr(flow + 0xa88))) w.flags |= BB_WORLD_MENU;
    if (const std::uint64_t man = world()) {  // other players: the set at +0x30
        struct { std::uint32_t count, pad; std::uint64_t entries; } set{};
        if (rd(man + 0x30, &set) && set.entries && set.count <= 16)
            for (std::uint32_t k = 0; k < set.count; ++k)
                if (const std::uint64_t ins = ptr(set.entries + k * 0x38ull); ins && ins != me && ptr(ins)) ++w.others;
    }
    if (const std::uint64_t session = slot(0x5940290)) {
        std::int32_t role = 0;
        if (rd(session + 0x124, &role) && (role == BB_SESSION_JOINING || role == BB_SESSION_GUEST)) w.flags |= BB_WORLD_VISITING;
    }
    w.size = std::min<std::uint32_t>(out->size, sizeof(w));
    std::memcpy(out, &w, w.size);
    return 0;
}
int option(const char* key, int otherwise) {
    const auto it = g_options.find(key);
    const int v = it == g_options.end() ? 0 : std::atoi(it->second.c_str());
    return v > 0 && v < 20000 ? v : otherwise;
}
int api_frame_info(BbFrameInfo* f) {
    f->output_width = static_cast<std::uint32_t>(option("width", 864));
    f->output_height = static_cast<std::uint32_t>(option("height", 1048));
    return 0;
}

// ---- The shared file ----------------------------------------------------------------

std::uint8_t* g_map = nullptr;
std::uint32_t g_seq = 0;
std::vector<std::uint8_t> g_sent, g_next;

void publish(std::uint32_t state, const BbScreenTri* tris, std::size_t n) {
    const float w = static_cast<float>(option("width", 864)), h = static_cast<float>(option("height", 1048));
    float wide = 0.0f, high = 0.0f;
    g_next.assign(kTrisAt + n * kTriSize, 0);
    for (std::size_t i = 0; i < n; ++i) {  // the panel is at 0, 0 of its room
        BbScreenTri t = tris[i];
        for (int k = 0; k < 3; ++k) t.x[k] *= w, t.y[k] *= h, wide = std::max(wide, t.x[k]), high = std::max(high, t.y[k]);
        std::memcpy(&g_next[kTrisAt + i * kTriSize], &t, kTriSize);
    }
    const std::uint32_t count = static_cast<std::uint32_t>(n), head[2] = {0x4e454242u, 3u};
    std::memcpy(&g_next[0], head, 8), std::memcpy(&g_next[12], &state, 4), std::memcpy(&g_next[16], &count, 4);
    std::memcpy(&g_next[20], &wide, 4), std::memcpy(&g_next[24], &high, 4);
    if (g_next == g_sent) return;
    auto* seq = reinterpret_cast<std::uint32_t*>(g_map + 8);
    __atomic_store_n(seq, g_seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    std::memcpy(g_map, &g_next[0], 8);
    std::memcpy(g_map + 12, &g_next[12], g_next.size() - 12);
    __atomic_store_n(seq, g_seq + 2, __ATOMIC_RELEASE);
    g_seq += 2;
    g_sent.swap(g_next);
}
int api_screen_shapes(const char*, const BbScreenTri* tris, std::size_t n) {
    if (n > kMaxTris) return 1;
    publish(1, tris, n);
    return 0;
}
bool open_file(const char* path) {
    const int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    struct stat st {};
    if (fstat(fd, &st) || (st.st_size < static_cast<off_t>(kFileSize) && ftruncate(fd, kFileSize))) {
        close(fd);
        return false;
    }
    void* m = mmap(nullptr, kFileSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return false;
    g_map = static_cast<std::uint8_t*>(m);
    std::memcpy(&g_seq, g_map + 8, 4);
    g_seq &= ~1u;  // a file left by an earlier run keeps its sequence moving forward
    return true;
}

// ---- The options -----------------------------------------------------------------------

std::string g_options_path, g_options_text;
// True when they changed.
bool read_options_file() {
    if (g_options_path.empty()) return false;
    const int fd = open(g_options_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char text[2048];
    const ssize_t n = ::read(fd, text, sizeof(text));
    close(fd);
    if (n <= 0 || g_options_text.compare(0, std::string::npos, text, static_cast<std::size_t>(n)) == 0) return false;
    g_options_text.assign(text, static_cast<std::size_t>(n));
    g_options.clear();
    for (std::size_t at = 0; at < g_options_text.size();) {
        const std::size_t end = std::min(g_options_text.find('\n', at), g_options_text.size()), equals = g_options_text.find('=', at);
        if (equals < end) g_options[g_options_text.substr(at, equals - at)] = g_options_text.substr(equals + 1, end - equals - 1);
        at = end + 1;
    }
    return true;
}

// ---- The thread -----------------------------------------------------------------------

// The same two fingerprints runtime_atlas.c checks: the executable, and the event flag lookup.
const std::uint8_t kBuild[] = {0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x53, 0x48, 0x83, 0xec, 0x38,
                               0x89, 0x55, 0xd4, 0x41, 0x89, 0xf7, 0x48, 0x89, 0xfb, 0x4c, 0x8d, 0x35, 0x97, 0x34, 0xc6, 0x03};
const std::uint8_t kFlags[] = {0x53, 0x49, 0x89, 0xd0, 0x8b, 0x4f, 0x1c, 0x31, 0xd2, 0x89, 0xf0, 0xf7,
                               0xf1, 0x41, 0x89, 0xc2, 0x44, 0x0f, 0xaf, 0xd1, 0x48, 0x8b, 0x5f, 0x38};
template <std::size_t N>
bool has(std::uint64_t offset, const std::uint8_t (&bytes)[N]) {
    std::uint8_t got[N];
    return offset + N <= g_image_size && read_mem(g_image + offset, got, N) && !std::memcmp(got, bytes, N);
}
bool bind(void* image, std::uint64_t size) {
    g_image = reinterpret_cast<std::uint64_t>(image);
    g_image_size = size;
    return image && size > 0x5550000 && has(0x18db3c0, kBuild) && has(0x13cfc00, kFlags);
}
const BbHostApi* host() {
    static BbHostApi a{};
    a.version = BB_PLUGIN_API_VERSION;
    a.size = sizeof(a);
    a.log = &api_log;
    a.config = &api_config;
    a.eboot_is_109 = [] { return 1; };  // bind
    a.guest_addr = [](std::uint64_t bn) { return guest(bn); };
    a.read = &api_read;
    a.on_frame = [](void (*fn)(void*), void* user) { g_frame = fn, g_frame_user = user; return 0; };
    a.on_option = [](const char*, void (*fn)(const char*, const char*, void*), void* user) { g_on_option = fn, g_option_user = user; return 0; };
    a.param_row = &api_param_row;
    a.param_ids = &api_param_ids;
    a.event_flag_get = &api_event_flag_get;
    a.player_stat_get = &api_player_stat_get;
    a.player_block = &api_player_block;
    a.chr_list = &api_chr_list;
    a.world_state = &api_world_state;
    a.frame_info = &api_frame_info;
    a.screen_shapes = &api_screen_shapes;
    return &a;
}
void step(int tick) {
    if (tick % (g_tables.size() < std::size(kWanted) ? kTicksPerSecond : 5 * kTicksPerSecond) == 0) find_tables();
    if (tick % 5 == 0 && read_options_file() && g_on_option) g_on_option("", "", g_option_user);
    g_listed = false;
    if (g_frame) g_frame(g_frame_user);
}

struct Args {
    void* image;
    std::uint64_t size;
};
void* run(void* argument) {
    const Args args = *static_cast<Args*>(argument);
    delete static_cast<Args*>(argument);
    prctl(PR_SET_NAME, "bb-enemy");
    try {
        if (!bind(args.image, args.size)) {
            publish(0, nullptr, 0);
            api_log("executable layout mismatch; the enemy panel stays off");
            return nullptr;
        }
        publish(1, nullptr, 0);
        read_options_file();
        if (bb_plugin_image(host())) return nullptr;
        struct timespec next, now;
        clock_gettime(CLOCK_MONOTONIC, &next);
        for (int tick = 0;; tick = (tick + 1) % (1 << 30)) {
            step(tick);
            next.tv_nsec += kTickNs;
            if (next.tv_nsec >= 1000000000L) next.tv_nsec -= 1000000000L, ++next.tv_sec;
            clock_gettime(CLOCK_MONOTONIC, &now);
            if (now.tv_sec > next.tv_sec + 1) next = now;  // far behind (suspended): do not burst
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        }
    } catch (const std::exception& e) {  // the game goes on without the panel
        api_log("the enemy panel stopped: %s", e.what());
        g_sent.clear();
        try { publish(1, nullptr, 0); } catch (...) {}
    }
    return nullptr;
}

}  // namespace

extern "C" std::uint64_t enemy_stats_row_address(const char* table, std::uint32_t id) { return row_at(table, id, nullptr); }

// With BB_ENEMY_FILE set, starts the thread. `image`: the game's executable as it is loaded, `size` bytes.
extern "C" void runtime_enemy_start(void* image, std::uint64_t size) {
    const char* file = std::getenv("BB_ENEMY_FILE");
    const char* options = std::getenv("BB_ENEMY_OPTIONS_FILE");
    if (!file || !*file) return;
    if (!open_file(file)) return api_log("cannot open %s", file);
    if (pipe2(g_pipe, O_NONBLOCK | O_CLOEXEC)) return api_log("no safe way to read game memory");
    if (options) g_options_path = options;
    auto* args = new Args{image, size};
    pthread_t thread;
    if (pthread_create(&thread, nullptr, &run, args) == 0) pthread_detach(thread);
    else delete args;
}
