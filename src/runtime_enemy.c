/* SPDX-License-Identifier: GPL-2.0-or-later
 * Enemy publisher for the Android app's enemy panel (read only): the enemy the player is locked on to, its health,
 * its defenses, resistances and item drops from the game's own parameter tables.
 *
 * It works like the map's publisher (runtime_atlas.c): a thread reads the game's memory through a pipe (an unmapped
 * range gives EFAULT, never a fault), writes nothing to the game, calls none of its functions and hooks none of
 * its code. The 1.09 layout (image offsets, object fields) is what this repository's online module
 * (gpu/bbnet20/bbsc/core/bloodborne_re.cpp) and runtime_atlas.c already use; the columns of NpcParam and ItemLotParam
 * follow the community's param definitions (soulsmods/Paramdex, soulstruct).
 *
 * The lock-on target is in no public source, so it is learned from play: after a press of R3 the places that hold a
 * loaded enemy (its handle or its address) are listed, and the one that follows the next presses (locked, released, locked) is
 * the target. It is kept in BB_ENEMY_TARGET_FILE as a path from the player or the image, valid on every later run;
 * deleting the file starts the search again. Until then the last enemy the player's surroundings saw lose
 * health is shown, else the boss whose health bar is up.
 *
 * BB_ENEMY_FILE: a 4096-byte shared file, seqlock as in atlas.shm (little endian):
 *    0 u32 magic 0x4e454242 ("BBEN")   4 u32 version = 1   8 u32 seq (odd while being written)
 *   12 u32 source: 0 none, 1 lock-on, 2 last enemy hit, 3 boss bar
 *   16 u32 tick   20 u32 search: 0 layout mismatch, 1 searching, 2 target known   24 u32 confirmed presses (0..3)
 *   28 s32 NpcParam id   32 s32 hp   36 s32 max hp   40 u32 handle   44 u32 flags: 1 params read, 2 boss, 4 drops read
 *   48 u16 physical   50 s16 slash   52 s16 blunt   54 s16 thrust   56 u16 arcane   58 u16 fire   60 u16 bolt
 *   62 u16 resist poison   64 disease   66 blood   68 curse   70 s16 poise   72 u32 blood echoes   76 s32 name id
 *   80 u32 drop count   84..127 reserved   128 char name[96] (UTF-8, the game's own NPC name; empty for most enemies)
 *  256.. drops, 96 bytes each: s32 item, s32 category, u32 chance in millionths, u32 lot, u8 count, u8 flags (1 already
 *        taken, 2 Discovery raises it, 4 one time only), u8 lot group, u8 0, char name[76] (UTF-8, may be empty) */
#define _GNU_SOURCE
#include "runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#ifndef _WIN32
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>

enum { FileSize = 4096, NameAt = 128, NameSize = 96, DropsAt = 256, DropSize = 96, DropNameAt = 20, DropNameSize = 76,
       MaxDrops = (FileSize - DropsAt) / DropSize };
enum { TickNs = 50 * 1000 * 1000, TicksPerSecond = 20 };
enum { SourceNone, SourceLock, SourceHit, SourceBoss };
enum { FlagParams = 1, FlagBoss = 2, FlagDrops = 4 };
enum { DropTaken = 1, DropLuck = 2, DropOnce = 4 };

/* ---- reads of the game's memory ---- */
static int probe_pipe[2] = {-1, -1};
static int read_mem(uintptr_t at, void *out, size_t size) {
    if (at < 0x10000 || !size || size > 4096 || at + size < at) return 0;
    const ssize_t put = write(probe_pipe[1], (const void *)at, size);
    if (put <= 0) return 0;
    size_t got = 0;
    while (got < (size_t)put) { /* drain what went in, even a short write */
        const ssize_t n = read(probe_pipe[0], (unsigned char *)out + got, (size_t)put - got);
        if (n <= 0) break;
        got += (size_t)n;
    }
    return got == size;
}
static int read_big(uintptr_t at, void *out, size_t size) {
    for (size_t done = 0; done < size;) {
        const size_t n = size - done < 4096 ? size - done : 4096;
        if (!read_mem(at + done, (unsigned char *)out + done, n)) return 0;
        done += n;
    }
    return 1;
}
static uintptr_t ptr(uintptr_t at) { uintptr_t p = 0; return read_mem(at, &p, sizeof(p)) ? p : 0; }
static uint16_t le16(const unsigned char *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t le32(const unsigned char *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t le64(const unsigned char *p) { uint64_t v; memcpy(&v, p, 8); return v; }

/* ---- the image: offsets of the 1.09 build ---- */
enum { FlagManager = 0x553b100, MsgRepository = 0x5540300, ParamRepository = 0x5540340, WorldChr = 0x553e878,
       MenuManager = 0x5562878, SingletonsFrom = 0x5530000, SingletonsTo = 0x5570000 };
static uintptr_t base;
static uint64_t image_size;
/* The same two fingerprints runtime_atlas.c checks: the executable, and the event flag lookup. */
static const unsigned char build_guard[] = {0x55,0x48,0x89,0xe5,0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x53,0x48,0x83,0xec,0x38,0x89,0x55,0xd4,0x41,0x89,0xf7,0x48,0x89,0xfb,0x4c,0x8d,0x35,0x97,0x34,0xc6,0x03};
static const unsigned char flag_guard[] = {0x53,0x49,0x89,0xd0,0x8b,0x4f,0x1c,0x31,0xd2,0x89,0xf0,0xf7,0xf1,0x41,0x89,0xc2,0x44,0x0f,0xaf,0xd1,0x48,0x8b,0x5f,0x38};
static int flags_supported;
static int guard(uint64_t at, const unsigned char *bytes, size_t n) {
    unsigned char got[64];
    return n <= sizeof(got) && at + n <= image_size && read_mem(base + at, got, n) && !memcmp(got, bytes, n);
}
static int bind_image(void *image, uint64_t size) {
    base = (uintptr_t)image; image_size = size; flags_supported = 0;
    if (!image || size < MenuManager + 8 || !guard(0x18db3c0, build_guard, sizeof(build_guard))) return 0;
    flags_supported = guard(0x13cfc00, flag_guard, sizeof(flag_guard));
    return 1;
}

/* ---- characters ---- */
/* The loaded characters: handle 0x10000000 | block << 14 | index, block's struct [world+0x850+block*8] (count, entries of
 * 0x38 bytes with the character at +0). */
enum { MaxChars = 2048, MaxBlocks = 64 };
typedef struct { uintptr_t chr; uint32_t handle; int32_t hp; } Character;
static Character chars[MaxChars];
static unsigned char_count;
static uintptr_t world_at, player_at;
static int current_tick, listed_tick = -1; /* the list is made at most once per tick, when asked for */
static int chr_cmp(const void *a, const void *b) {
    const uintptr_t x = ((const Character *)a)->chr, y = ((const Character *)b)->chr;
    return x < y ? -1 : x > y;
}
static void bind_world(void) {
    world_at = ptr(base + WorldChr);
    player_at = world_at ? ptr(world_at + 0x60) : 0;
}
static void list_characters(void) {
    if (listed_tick == current_tick) return;
    listed_tick = current_tick;
    char_count = 0;
    if (!player_at) return;
    int32_t blocks = 0;
    const uintptr_t info = ptr(world_at + 8);
    uintptr_t table[MaxBlocks];
    if (!info || !read_mem(info + 0x18, &blocks, 4) || !read_mem(world_at + 0x850, table, sizeof(table))) return;
    blocks = blocks < -2 ? 0 : blocks > MaxBlocks - 2 ? MaxBlocks : blocks + 2;
    static unsigned char entries[0x38 * 73]; /* 73 entries: just under one read */
    for (int32_t b = 0; b < blocks; ++b) {
        unsigned char head[16];
        if (!table[b] || !read_mem(table[b], head, sizeof(head))) continue;
        const int32_t count = (int32_t)le32(head);
        const uintptr_t at = (uintptr_t)le64(head + 8);
        if (count <= 0 || count > 0x3fff || !at) continue;
        for (int32_t i = 0; i < count; i += 73) {
            const int32_t n = count - i < 73 ? count - i : 73;
            if (!read_mem(at + (uintptr_t)i * 0x38, entries, (size_t)n * 0x38)) break;
            for (int32_t k = 0; k < n; ++k) {
                const uintptr_t chr = (uintptr_t)le64(entries + k * 0x38);
                if (chr < 0x10000 || chr == player_at || char_count == MaxChars) continue;
                chars[char_count++] = (Character){chr, 0x10000000u | (uint32_t)b << 14 | (uint32_t)(i + k), 0};
            }
        }
    }
    qsort(chars, char_count, sizeof(chars[0]), chr_cmp);
}
/* The character of a handle, read now: 0 when it is not a loaded one (or the player). */
static uintptr_t chr_of_handle(uint32_t handle) {
    if (handle >> 20 != 0x100 || !world_at) return 0;
    unsigned char head[16];
    const uintptr_t block = ptr(world_at + 0x850 + (uintptr_t)(handle >> 14 & 0x3f) * 8);
    const int32_t index = (int32_t)(handle & 0x3fff);
    if (!block || !read_mem(block, head, sizeof(head)) || index >= (int32_t)le32(head)) return 0;
    const uintptr_t chr = ptr((uintptr_t)le64(head + 8) + (uintptr_t)index * 0x38);
    return chr == player_at ? 0 : chr;
}
static int health(uintptr_t chr, int32_t *hp, int32_t *max_hp) {
    const uintptr_t modules = ptr(chr + 0x3b0), data = modules ? ptr(modules + 0x20) : 0;
    int32_t v[2];
    if (!data || !read_mem(data + 0xf8, v, sizeof(v)) || v[1] <= 0 || v[1] > 10000000 || v[0] > v[1] * 20LL) return 0;
    *hp = v[0] < 0 ? 0 : v[0]; *max_hp = v[1];
    return 1;
}
static int place(uintptr_t chr, float out[3]) {
    const uintptr_t modules = ptr(chr + 0x3b0), t = modules ? ptr(modules + 0x68) : 0;
    return t && read_mem(t + 0x1e0, out, 12) && isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}
static int near_player(uintptr_t chr) {
    float a[3], b[3];
    if (!place(player_at, a) || !place(chr, b)) return 0;
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return x * x + y * y + z * z < 30.f * 30.f;
}

/* ---- parameter tables ---- */
/* A table: u16 version +8, u16 rows +0xa, the type's name +0xc, then per row from +0x40 (0x18 bytes) u32 id and u64 data
 * offset. The index is copied once per loaded file. */
typedef struct { uint32_t id; uint32_t offset; } Row;
typedef struct { uintptr_t file; unsigned count; Row *rows; const char *type; uint32_t slot; } Table;
static Table npc_table = {.type = "NPC_PARAM_ST", .slot = 0x228}, lot_table = {.type = "ITEMLOT_PARAM_ST"};
static uintptr_t table_file(uintptr_t repository, uint32_t slot, const char *type) {
    const uintptr_t resource = ptr(repository + slot), holder = resource ? ptr(resource + 0x70) : 0, file = holder ? ptr(holder + 0x70) : 0;
    unsigned char head[0x40];
    if (!file || !read_mem(file, head, sizeof(head)) || !le16(head + 0xa)) return 0;
    return strncmp((const char *)head + 0xc, type, 0x20) ? 0 : file;
}
static int load_table(Table *t) {
    const uintptr_t repository = ptr(base + ParamRepository);
    uint32_t loaded = 0;
    if (!repository || !read_mem(repository + 0x220, &loaded, 4) || !loaded) return 0;
    uintptr_t file = t->slot ? table_file(repository, t->slot, t->type) : 0;
    if (!file) { /* the repository's other tables: one slot after the other */
        for (uint32_t slot = 8; slot < 0x4000 && !file; slot += 8) if ((file = table_file(repository, slot, t->type))) t->slot = slot;
        if (!file) return 0;
    }
    if (file == t->file && t->rows) return 1;
    free(t->rows); t->rows = NULL; t->file = 0;
    uint16_t count = 0;
    if (!read_mem(file + 0xa, &count, 2) || !count) return 0;
    unsigned char *index = malloc((size_t)count * 0x18);
    Row *rows = malloc((size_t)count * sizeof(Row));
    if (index && rows && read_big(file + 0x40, index, (size_t)count * 0x18)) {
        unsigned n = 0;
        for (unsigned i = 0; i < count; ++i) {
            uint64_t offset = le64(index + i * 0x18 + 8);
            if (offset >= 0x10000000 && offset > file) offset -= file; /* an address already */
            if (offset < 0x40 + (uint64_t)count * 0x18 || offset > 0x4000000) continue;
            rows[n++] = (Row){le32(index + i * 0x18), (uint32_t)offset};
        }
        t->rows = rows; t->count = n; t->file = file; rows = NULL;
        printf("Enemy: %s at repository+0x%x, %u rows\n", t->type, t->slot, n); fflush(stdout);
    }
    free(index); free(rows);
    return t->rows != NULL;
}
static uintptr_t row_of(const Table *t, uint32_t id) { /* ids ascend in the game's files; a linear walk needs no such promise */
    for (unsigned i = 0; i < t->count; ++i) if (t->rows[i].id == id) return t->file + t->rows[i].offset;
    return 0;
}
static int id_of(const Table *t, uintptr_t row, uint32_t *id) {
    if (row <= t->file || row - t->file > 0x4000000) return 0;
    for (unsigned i = 0; i < t->count; ++i) if (t->file + t->rows[i].offset == row) { *id = t->rows[i].id; return 1; }
    return 0;
}

/* The NpcParam row of a character. The game asks chr->vtable[0x168](chr) for a small struct with the row's address at
 * +8. The function is a getter: its x86 code is in the image, so what it returns is worked out here without calling it.
 * When it is not a plain getter the character's object is searched for that struct or the row's address. */
static uintptr_t run_getter(uintptr_t function, uintptr_t self) {
    unsigned char c[48];
    if (function < base || function >= base + image_size || !read_mem(function, c, sizeof(c))) return 0;
    unsigned i = 0;
    uintptr_t rax = 0;
    int have = 0;
    if (c[0] == 0x55 && c[1] == 0x48 && c[2] == 0x89 && c[3] == 0xe5) i = 4;
    while (i < 40) {
        if (c[i] == 0x5d) { ++i; continue; }
        if (c[i] == 0xc3) return have ? rax : 0;
        if (c[i] != 0x48) return 0;
        const unsigned op = c[i + 1], m = c[i + 2], mod = m >> 6, reg = m >> 3 & 7, rm = m & 7;
        int32_t d = 0;
        if (op == 0x05) { d = (int32_t)le32(c + i + 2); if (!have) return 0; rax += (uintptr_t)(intptr_t)d; i += 6; continue; } /* add rax, imm32 */
        if ((op != 0x8b && op != 0x8d && op != 0x89) || (rm != 7 && rm != 0)) return 0; /* mov / lea, from rdi or rax */
        if (op == 0x89) { if (mod != 3 || reg != 7 || rm != 0) return 0; rax = self; have = 1; i += 3; continue; } /* mov rax, rdi */
        if (reg != 0 || mod == 3) return 0;
        if (mod == 1) { d = (int8_t)c[i + 3]; i += 4; } else if (mod == 2) { d = (int32_t)le32(c + i + 3); i += 7; } else i += 3;
        const uintptr_t from = rm == 7 ? self : rax;
        if (rm == 0 && !have) return 0;
        rax = op == 0x8d ? from + (uintptr_t)(intptr_t)d : ptr(from + (uintptr_t)(intptr_t)d);
        have = 1;
        if (!rax) return 0;
    }
    return 0;
}
static int32_t scan_first = -1, scan_second = -1; /* where the search found it last: chr+first (+second behind a pointer) */
static uintptr_t npc_row(uintptr_t chr, uint32_t *id) {
    const uintptr_t vtable = ptr(chr), function = vtable ? ptr(vtable + 0x168) : 0;
    uintptr_t info = function ? run_getter(function, chr) : 0, row = info ? ptr(info + 8) : 0;
    if (row && id_of(&npc_table, row, id)) return row;
    if (scan_first >= 0) {
        row = ptr(chr + (uintptr_t)scan_first);
        if (scan_second >= 0) row = row ? ptr(row + (uintptr_t)scan_second) : 0;
        if (row && id_of(&npc_table, row, id)) return row;
    }
    unsigned char own[0x1000], sub[0x200];
    size_t have = sizeof(own);
    while (have >= 0x200 && !read_mem(chr, own, have)) have -= 0x200;
    if (have < 0x200) return 0;
    for (size_t at = 0; at + 8 <= have; at += 8)
        if (id_of(&npc_table, (uintptr_t)le64(own + at), id)) { scan_first = (int32_t)at; scan_second = -1; return (uintptr_t)le64(own + at); }
    for (size_t at = 8; at + 8 <= have; at += 8) {
        const uintptr_t p = (uintptr_t)le64(own + at);
        if (p < 0x10000 || (p & 7) || p == player_at || (p >= base && p < base + image_size) || !read_mem(p, sub, sizeof(sub))) continue;
        for (size_t k = 0; k + 8 <= sizeof(sub); k += 8)
            if (id_of(&npc_table, (uintptr_t)le64(sub + k), id)) { scan_first = (int32_t)at; scan_second = (int32_t)k; return (uintptr_t)le64(sub + k); }
    }
    return 0;
}

/* ---- event flags: has a one-time drop been taken? (the lookup of runtime_atlas.c for one flag) ---- */
static int event_flag(uint32_t id) {
    const uintptr_t man = flags_supported ? ptr(base + FlagManager) : 0;
    unsigned char m[0x24], node[0x38], found[0x38] = {0};
    if (!man || !read_mem(man + 0x1c, m, sizeof(m)) || le32(m) != 1000) return -1;
    const uint32_t stride = le32(m + 4), group = id / 1000, bit = id % 1000;
    const uintptr_t pool = (uintptr_t)le64(m + 0xc), head = (uintptr_t)le64(m + 0x1c);
    uintptr_t at = head ? ptr(head + 8) : 0;
    int have = 0, end = 0;
    for (int depth = 0; depth < 64 && at; ++depth) {
        if (!read_mem(at, node, sizeof(node)) && (!read_mem(at, node, 0x1a) || !node[0x19])) return -1;
        if (node[0x19]) { end = 1; break; }
        if (le32(node + 0x20) < group) at = (uintptr_t)le64(node + 0x10);
        else { memcpy(found, node, sizeof(found)); have = 1; at = (uintptr_t)le64(node); }
    }
    if (!end || !have || le32(found + 0x20) != group) return -1;
    uintptr_t data = 0;
    if (le32(found + 0x28) == 2) data = (uintptr_t)le64(found + 0x30);
    else if (le32(found + 0x28) == 1 && pool && stride >= 125 && stride <= 4096) data = pool + (uintptr_t)stride * le32(found + 0x30);
    unsigned char byte;
    if (!data || !read_mem(data + (bit >> 3), &byte, 1)) return -1;
    return byte & 0x80u >> (bit & 7) ? 1 : 0;
}

/* ---- texts ---- */
/* [[MsgRepository]+8]+0 -> the category table; a category is an FMG: groups +0xc, string offsets +0x18, groups from +0x28
 * (first index, first id, last id); UTF-16. out gets UTF-8, cut at a whole character. */
enum { TextGoods = 10, TextWeapon = 11, TextArmor = 12, TextNpc = 18 };
static int text(uint32_t category, uint32_t id, char *out, size_t room) {
    out[0] = 0;
    const uintptr_t repository = ptr(base + MsgRepository), versions = repository ? ptr(repository + 8) : 0,
        categories = versions ? ptr(versions) : 0, fmg = categories ? ptr(categories + (uintptr_t)category * 8) : 0;
    unsigned char head[0x28], groups[0x10 * 128];
    if (!fmg || !read_mem(fmg, head, sizeof(head))) return 0;
    const int32_t count = (int32_t)le32(head + 0xc);
    uintptr_t table = (uintptr_t)le64(head + 0x18);
    if (table < 0x10000000) table += fmg;
    if (count <= 0 || count > 100000) return 0;
    for (int32_t i = 0; i < count; i += 128) {
        const int32_t n = count - i < 128 ? count - i : 128;
        if (!read_mem(fmg + 0x28 + (uintptr_t)i * 0x10, groups, (size_t)n * 0x10)) return 0;
        for (int32_t k = 0; k < n; ++k) {
            const unsigned char *g = groups + k * 0x10;
            if (id < le32(g + 4) || id > le32(g + 8)) continue;
            const uintptr_t offset = ptr(table + ((uintptr_t)le32(g) + (id - le32(g + 4))) * 8);
            if (!offset) return 0;
            uint16_t wide[121] = {0};
            size_t units = 120, to = 0;
            while (units && !read_mem(fmg + offset, wide, units * 2)) units /= 2; /* near the end of its memory */
            for (unsigned at = 0; at < units; ++at) {
                const uint16_t u = wide[at];
                if (!u || u == '\n') break;
                if (u < 0x20) continue;
                uint32_t c = u;
                if (u >= 0xd800 && u < 0xdc00) {
                    const uint16_t low = wide[++at];
                    if (low < 0xdc00 || low > 0xdfff) break;
                    c = 0x10000 + ((uint32_t)(u - 0xd800) << 10) + (low - 0xdc00);
                } else if (u >= 0xdc00 && u < 0xe000) break;
                const size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
                if (to + need >= room) break;
                if (need == 1) out[to] = (char)c;
                else {
                    for (size_t b = need - 1; b; --b) { out[to + b] = (char)(0x80 | (c & 0x3f)); c >>= 6; }
                    out[to] = (char)((need == 2 ? 0xc0 : need == 3 ? 0xe0 : 0xf0) | c);
                }
                to += need;
            }
            out[to] = 0;
            return to > 0;
        }
    }
    return 0;
}

/* ---- one enemy, ready to publish ---- */
typedef struct { int32_t item, category; uint32_t chance, lot; uint8_t count, flags, group; char name[DropNameSize]; } Drop;
typedef struct {
    uint32_t source, handle, flags; uintptr_t chr;
    int32_t npc, hp, max_hp, name_id;
    uint16_t physical, arcane, fire, bolt, resist[4];
    int16_t slash, blunt, thrust, poise;
    uint32_t echoes, drop_count;
    char name[NameSize];
    Drop drops[MaxDrops];
} Enemy;

/* An item lot: eight slots with weights (an empty slot is "nothing"); the rows after it with consecutive ids are rolled as well. */
static void read_lot(Enemy *e, uint32_t first, uint8_t group) {
    for (uint32_t lot = first; lot < first + 32 && e->drop_count < MaxDrops; ++lot) {
        unsigned char r[0x94];
        const uintptr_t at = row_of(&lot_table, lot);
        if (!at || !read_mem(at, r, sizeof(r))) break;
        uint32_t total = 0;
        for (int i = 0; i < 8; ++i) total += le16(r + 0x40 + i * 2);
        if (!total) continue;
        const uint16_t luck = le16(r + 0x92);
        const int32_t row_flag = (int32_t)le32(r + 0x80);
        for (int i = 0; i < 8 && e->drop_count < MaxDrops; ++i) {
            const int32_t item = (int32_t)le32(r + i * 4), category = (int32_t)le32(r + 0x20 + i * 4), own_flag = (int32_t)le32(r + 0x60 + i * 4);
            const uint32_t weight = le16(r + 0x40 + i * 2);
            if (!weight || category < 0 || item <= 0) continue;
            Drop *d = &e->drops[e->drop_count++];
            memset(d, 0, sizeof(*d));
            d->item = item; d->category = category; d->lot = lot; d->group = group;
            d->chance = (uint32_t)((uint64_t)weight * 1000000 / total);
            d->count = r[0x8a + i];
            const int32_t flag = own_flag > 0 ? own_flag : row_flag;
            if (luck >> i & 1) d->flags |= DropLuck;
            if (flag > 0) { d->flags |= DropOnce; if (event_flag((uint32_t)flag) == 1) d->flags |= DropTaken; }
            const uint32_t id = (uint32_t)item;
            if (category == 4) text(TextGoods, id, d->name, sizeof(d->name));
            else if (category == 1) text(TextArmor, id, d->name, sizeof(d->name));
            else if (category == 0 && !text(TextWeapon, id, d->name, sizeof(d->name)))
                text(TextWeapon, id / 10000 * 10000, d->name, sizeof(d->name)); /* an upgraded one has its base weapon's name */
        }
    }
}
static void read_params(Enemy *e) {
    unsigned char r[0x184];
    uint32_t id = 0;
    const uintptr_t row = load_table(&npc_table) ? npc_row(e->chr, &id) : 0;
    e->npc = -1;
    if (!row || !read_mem(row, r, sizeof(r))) return; /* another player has none */
    e->npc = (int32_t)id; e->flags |= FlagParams;
    if (r[0x149] >> 4 & 1) e->flags |= FlagBoss;
    e->name_id = (int32_t)le32(r + 8);
    e->echoes = le32(r + 0x28);
    e->physical = le16(r + 0xf4); e->slash = (int16_t)le16(r + 0xf6); e->blunt = (int16_t)le16(r + 0xf8); e->thrust = (int16_t)le16(r + 0xfa);
    e->arcane = le16(r + 0xfc); e->fire = le16(r + 0xfe); e->bolt = le16(r + 0x100);
    for (int i = 0; i < 4; ++i) e->resist[i] = le16(r + 0x104 + i * 2);
    e->poise = (int16_t)le16(r + 0x118);
    if (e->name_id > 0) text(TextNpc, (uint32_t)e->name_id, e->name, sizeof(e->name));
    if (!load_table(&lot_table)) return;
    e->flags |= FlagDrops;
    for (int i = 0; i < 6; ++i) {
        const int32_t lot = (int32_t)le32(r + 0x2c + i * 4);
        int again = 0;
        for (int k = 0; k < i; ++k) again |= (int32_t)le32(r + 0x2c + k * 4) == lot;
        if (lot > 0 && !again) read_lot(e, (uint32_t)lot, (uint8_t)i);
    }
}

/* ---- the lock-on target ---- */
/* A place: root (0 the player, 1 the image), up to two pointers to follow, the field, and what it holds. */
typedef struct { uint8_t root, address; int32_t first, second, field; } Place;
typedef struct { Place place; uint8_t on, good, bad; uint32_t acquired, released; int last_off; } Candidate;
enum { MaxCandidates = 2048, SettleTicks = 5, NeedPresses = 3 };
static Candidate candidates[MaxCandidates];
static unsigned candidate_count;
static Place target;
static int target_known, target_misses, target_on;
static uint32_t confirmed;
static uintptr_t place_at(const Place *p) {
    uintptr_t at = p->root ? base : player_at;
    if (!at) return 0;
    if (p->first >= 0 && !(at = ptr(at + (uintptr_t)p->first))) return 0;
    if (p->second >= 0 && !(at = ptr(at + (uintptr_t)p->second))) return 0;
    return at + (uintptr_t)p->field;
}
static const Character *listed(uintptr_t chr) {
    const Character key = {chr, 0, 0};
    return bsearch(&key, chars, char_count, sizeof(key), chr_cmp);
}
static uint32_t handle_of(uintptr_t chr) {
    const Character *c = listed(chr);
    if (!c || chr_of_handle(c->handle) != chr) { list_characters(); c = listed(chr); }
    return c && chr_of_handle(c->handle) == chr ? c->handle : 0;
}
/* The enemy a place holds now (0 none). */
static uintptr_t enemy_at(const Place *p) {
    const uintptr_t at = place_at(p);
    if (!at) return 0;
    if (!p->address) { uint32_t h = 0; return read_mem(at, &h, 4) ? chr_of_handle(h) : 0; }
    const uintptr_t chr = ptr(at);
    return chr && chr != player_at && handle_of(chr) ? chr : 0;
}
static int same_place(const Place *a, const Place *b) {
    return a->root == b->root && a->address == b->address && a->first == b->first && a->second == b->second && a->field == b->field;
}
static void add_candidate(Place p) {
    for (unsigned i = 0; i < candidate_count; ++i) if (same_place(&candidates[i].place, &p)) return;
    if (candidate_count < MaxCandidates) candidates[candidate_count++] = (Candidate){.place = p, .on = 1, .last_off = -1000000};
}
static void scan_object(uintptr_t at, size_t size, Place p) {
    unsigned char b[0x800];
    for (size_t from = 0; from < size; from += sizeof(b)) {
        size_t n = sizeof(b);
        while (n >= 0x100 && !read_mem(at + from, b, n)) n /= 2;
        if (n < 0x100) return;
        for (size_t k = 0; k + 4 <= n; k += 4) {
            const uint32_t v = le32(b + k);
            p.field = (int32_t)(from + k);
            if (v >> 20 == 0x100 && chr_of_handle(v)) { p.address = 0; add_candidate(p); }
            else if (!(k & 7) && k + 8 <= n && char_count) {
                const uint64_t q = le64(b + k);
                if (q < chars[0].chr || q > chars[char_count - 1].chr) continue;
                if (listed((uintptr_t)q)) { p.address = 1; add_candidate(p); }
            }
        }
        if (n < sizeof(b)) return;
    }
}
/* Every place near the player's object and the game's singletons that holds a loaded enemy now. The player's own object
 * first: the earlier a place is listed, the more it is preferred. */
static void scan_places(void) {
    list_characters();
    if (!player_at || !char_count) return;
    static unsigned char own[0x2000];
    static uint64_t seen[(SingletonsTo - SingletonsFrom) / 8];
    scan_object(player_at, 0x3000, (Place){0, 0, -1, -1, 0});
    size_t have = 0;
    while (have < sizeof(own) && read_mem(player_at + have, own + have, 0x400)) have += 0x400;
    const uintptr_t modules = ptr(player_at + 0x3b0);
    for (size_t k = 0; k < 0x100 && modules; k += 8) {
        const uintptr_t q = ptr(modules + k);
        if (q >= 0x10000 && !(q & 7)) scan_object(q, 0x800, (Place){0, 0, 0x3b0, (int32_t)k, 0});
    }
    for (size_t k = 8; k + 8 <= have; k += 8) {
        const uintptr_t q = (uintptr_t)le64(own + k);
        if (q < 0x10000 || (q & 7) || q == player_at || (q >= base && q < base + image_size)) continue;
        if (listed(q)) continue; /* another character: its fields are not the player's */
        scan_object(q, 0x800, (Place){0, 0, (int32_t)k, -1, 0});
    }
    size_t count = 0;
    const uint64_t to = image_size < SingletonsTo ? image_size & ~7ull : SingletonsTo;
    unsigned char chunk[0x1000];
    for (uint64_t at = SingletonsFrom; at + sizeof(chunk) <= to; at += sizeof(chunk)) {
        if (!read_mem(base + at, chunk, sizeof(chunk))) continue;
        for (size_t k = 0; k < sizeof(chunk); k += 8) {
            const uint64_t q = le64(chunk + k);
            if (q < 0x10000 || (q & 7) || q >> 47 || (q >= base && q < base + image_size) || q == player_at) continue;
            size_t dup = 0;
            while (dup < count && dup < 64 && seen[count - 1 - dup] != q) ++dup; /* neighbours repeat the same object */
            if (dup < count && dup < 64) continue;
            seen[count++] = q;
            scan_object((uintptr_t)q, 0x400, (Place){1, 0, (int32_t)(at + k), -1, 0});
        }
    }
}
static int save_target(const char *path) {
    if (!path) return 0;
    char tmp[600];
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp)) return 0;
    FILE *f = fopen(tmp, "w");
    if (!f) return 0;
    fprintf(f, "bb109 lock-on v1\n%u %u %d %d %d\n", target.root, target.address, target.first, target.second, target.field);
    return fclose(f) == 0 && rename(tmp, path) == 0;
}
static int load_target(const char *path) {
    FILE *f = path ? fopen(path, "r") : NULL;
    if (!f) return 0;
    unsigned root = 9, address = 9;
    int first, second, field;
    const int n = fscanf(f, "bb109 lock-on v1 %u %u %d %d %d", &root, &address, &first, &second, &field);
    fclose(f);
    if (n != 5 || root > 1 || address > 1 || first < -1 || first >= SingletonsTo || second < -1 || second > 0x4000 || field < 0 || field > 0x4000 ||
        (root && first < SingletonsFrom)) return 0;
    target = (Place){(uint8_t)root, (uint8_t)address, first, second, field};
    return 1;
}
static void describe(const Place *p, char *out, size_t room) {
    int n = snprintf(out, room, "%s", p->root ? "image" : "player");
    if (p->first >= 0) n += snprintf(out + n, room - (size_t)n, "+0x%x ->", p->first);
    if (p->second >= 0) n += snprintf(out + n, room - (size_t)n, " +0x%x ->", p->second);
    snprintf(out + n, room - (size_t)n, " +0x%x (%s)", p->field, p->address ? "address" : "handle");
}
static void forget_target(void) {
    target_known = target_misses = target_on = 0; candidate_count = 0; confirmed = 0;
}
/* The presses: runtime_pad.c counts R3 going down in the state the game gets. */
static uint32_t press_seen;
static int press_tick = -1000000;  /* the tick of a press that is settling, or the last one */
static int press_open;             /* a press waits to be judged */
static int press_dirty;            /* a second press came before the first settled: neither is judged */
static void drop_candidate(unsigned i) { memmove(&candidates[i], &candidates[i + 1], (--candidate_count - i) * sizeof(candidates[0])); }

/* One tick of the search. Between presses a candidate that takes an enemy on its own (not right after it let one go:
 * the game may move the lock to the next enemy after a kill) is not the lock; after a press the lock must have changed when it was on. */
static void search(int tick, const char *path) {
    const uint32_t now = __atomic_load_n(&runtime_pad_r3_presses, __ATOMIC_ACQUIRE);
    if (now != press_seen) {
        press_dirty = press_open || now - press_seen > 1;
        press_seen = now; press_tick = tick; press_open = 1;
    }
    const int quiet = !press_open && tick - press_tick > SettleTicks + 2;
    if (press_open && tick - press_tick < SettleTicks) return;
    const int judge = press_open && !press_dirty;
    const int skip = press_open && press_dirty;
    if (press_open) press_open = 0;
    if (!judge && !skip && (!quiet || tick & 1)) return;
    if (target_known) { /* still the lock? */
        const int on = enemy_at(&target) != 0;
        if (judge && target_on && on) ++target_misses; else if (judge && target_on != on) target_misses = 0;
        target_on = on;
        if (target_misses >= 4) {
            puts("Enemy: the lock-on place no longer follows R3; searching again"); fflush(stdout);
            forget_target();
            if (path) unlink(path);
        }
        return;
    }
    for (unsigned i = 0; i < candidate_count;) {
        Candidate *c = &candidates[i];
        const int on = enemy_at(&c->place) != 0;
        int drop = 0;
        if (judge) {
            if (c->on && on) drop = ++c->bad >= (c->good ? 2 : 1);
            else if (!c->on && on) { ++c->acquired; ++c->good; }
            else if (c->on && !on) { ++c->released; ++c->good; }
        } else if (!skip && !c->on && on && tick - c->last_off > 2 * TicksPerSecond) drop = ++c->bad >= 2 || !c->good;
        if (c->on && !on) c->last_off = tick;
        c->on = (uint8_t)on;
        if (drop) drop_candidate(i); else ++i;
    }
    if (!judge) return;
    confirmed = 0;
    const Candidate *best = NULL;
    for (unsigned i = 0; i < candidate_count; ++i) {
        const Candidate *c = &candidates[i];
        if (c->good > confirmed && !c->bad) confirmed = c->good;
        if (!best && !c->bad && c->acquired && c->released && c->good >= NeedPresses) best = c;
    }
    if (best) {
        char where[96];
        target = best->place; target_known = 1; target_misses = 0; target_on = best->on; confirmed = NeedPresses;
        describe(&target, where, sizeof(where));
        printf("Enemy: lock-on target found at %s (%u places agreed)%s\n", where, candidate_count, save_target(path) ? "" : ", not saved");
        fflush(stdout);
        candidate_count = 0;
        return;
    }
    scan_places();
    printf("Enemy: R3 judged, %u places hold an enemy, %u of %u presses confirmed\n", candidate_count, confirmed, NeedPresses);
    fflush(stdout);
}

/* ---- until the target is known: the enemy that lost health last, near the player ---- */
static uintptr_t hit_chr;
static uint32_t hit_handle;
static int hit_tick;
static void watch_hits(int tick) {
    static Character before[MaxChars]; /* as this function saw them the last time */
    static unsigned old;
    list_characters();
    int32_t max_hp;
    for (unsigned i = 0; i < char_count; ++i) {
        if (!health(chars[i].chr, &chars[i].hp, &max_hp)) { chars[i].hp = -1; continue; }
        const Character *was = bsearch(&chars[i], before, old, sizeof(before[0]), chr_cmp);
        if (was && was->handle == chars[i].handle && was->hp > 0 && chars[i].hp < was->hp && near_player(chars[i].chr)) {
            hit_chr = chars[i].chr; hit_handle = chars[i].handle; hit_tick = tick;
        }
    }
    old = char_count;
    memcpy(before, chars, old * sizeof(before[0]));
    if (hit_chr && (tick - hit_tick > 10 * TicksPerSecond || chr_of_handle(hit_handle) != hit_chr)) hit_chr = 0;
}
static uintptr_t boss_chr(uint32_t *handle) {
    const uintptr_t menu = ptr(base + MenuManager);
    unsigned char g[0x14 * 3];
    if (!menu || !read_mem(menu + 0x1658, g, sizeof(g))) return 0;
    for (int i = 0; i < 3; ++i) {
        const uintptr_t chr = chr_of_handle(le32(g + i * 0x14 + 4));
        if (chr) { *handle = le32(g + i * 0x14 + 4); return chr; }
    }
    return 0;
}

/* ---- the shared file ---- */
static unsigned char *map;
static uint32_t file_seq, publish_tick;
static void publish(const Enemy *e, uint32_t search_state) {
    static unsigned char b[FileSize];
    memset(b, 0, sizeof(b));
#define PUT(at, type, value) do { const type v_ = (type)(value); memcpy(b + (at), &v_, sizeof(v_)); } while (0)
    PUT(0, uint32_t, 0x4e454242u); PUT(4, uint32_t, 1);
    PUT(12, uint32_t, e->source); PUT(16, uint32_t, ++publish_tick); PUT(20, uint32_t, search_state); PUT(24, uint32_t, confirmed);
    if (e->source) {
        PUT(28, int32_t, e->npc); PUT(32, int32_t, e->hp); PUT(36, int32_t, e->max_hp); PUT(40, uint32_t, e->handle); PUT(44, uint32_t, e->flags);
        PUT(48, uint16_t, e->physical); PUT(50, int16_t, e->slash); PUT(52, int16_t, e->blunt); PUT(54, int16_t, e->thrust);
        PUT(56, uint16_t, e->arcane); PUT(58, uint16_t, e->fire); PUT(60, uint16_t, e->bolt);
        for (int i = 0; i < 4; ++i) PUT(62 + i * 2, uint16_t, e->resist[i]);
        PUT(70, int16_t, e->poise); PUT(72, uint32_t, e->echoes); PUT(76, int32_t, e->name_id); PUT(80, uint32_t, e->drop_count);
        memcpy(b + NameAt, e->name, NameSize);
        for (uint32_t i = 0; i < e->drop_count; ++i) {
            const Drop *d = &e->drops[i];
            const unsigned at = DropsAt + i * DropSize;
            PUT(at, int32_t, d->item); PUT(at + 4, int32_t, d->category); PUT(at + 8, uint32_t, d->chance); PUT(at + 12, uint32_t, d->lot);
            b[at + 16] = d->count; b[at + 17] = d->flags; b[at + 18] = d->group;
            memcpy(b + at + DropNameAt, d->name, DropNameSize);
        }
    }
#undef PUT
    __atomic_store_n((uint32_t *)(map + 8), file_seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    memcpy(map, b, 8);
    memcpy(map + 12, b + 12, FileSize - 12);
    __atomic_store_n((uint32_t *)(map + 8), file_seq + 2, __ATOMIC_RELEASE);
    file_seq += 2;
}
static unsigned char *open_file(const char *path) {
    const int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || (st.st_size < FileSize && ftruncate(fd, FileSize))) { close(fd); return NULL; }
    void *m = mmap(NULL, FileSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return NULL;
    uint32_t old;
    memcpy(&old, (unsigned char *)m + 8, 4);
    file_seq = old & ~1u; /* a file left by an earlier run keeps its sequence moving forward */
    return m;
}

/* ---- the thread ---- */
static Enemy shown;
/* Fills shown for this tick: who, then (when that changed, and once a second for the one-time drops) the tables. */
static void update(int tick) {
    uint32_t source = SourceNone, handle = 0;
    uintptr_t chr = 0;
    if (player_at) {
        if (target_known) { chr = enemy_at(&target); if (chr) { source = SourceLock; handle = handle_of(chr); } }
        else {
            if (tick % 2 == 0) watch_hits(tick);
            if (hit_chr) { chr = hit_chr; handle = hit_handle; source = SourceHit; }
            else if ((chr = boss_chr(&handle))) source = SourceBoss;
        }
    }
    int32_t hp = 0, max_hp = 0;
    if (!chr || !health(chr, &hp, &max_hp)) { memset(&shown, 0, sizeof(shown)); return; }
    if (chr != shown.chr || handle != shown.handle || max_hp != shown.max_hp || tick % TicksPerSecond == 0) {
        static Enemy next;
        memset(&next, 0, sizeof(next));
        next.chr = chr; next.handle = handle;
        read_params(&next);
        if (next.npc < 0 && !(handle >> 14 & 0x3f)) next.chr = 0; /* another player (block 0): not an enemy's stats to show */
        shown = next;
    }
    if (!shown.chr) { memset(&shown, 0, sizeof(shown)); return; }
    shown.source = source; shown.hp = hp; shown.max_hp = max_hp;
}
static void step(int tick, const char *target_file) {
    current_tick = tick;
    bind_world();
    if (tick % TicksPerSecond == 0 && target_file) { /* the app deletes the file to start the search again */
        if (target_known && access(target_file, F_OK)) { puts("Enemy: searching for the lock-on target again"); fflush(stdout); forget_target(); }
    }
    if (player_at) search(tick, target_file);
    update(tick);
    publish(&shown, target_known ? 2 : 1);
}
typedef struct { void *image; uint64_t size; const char *target_file; } EnemyArgs;
static void *enemy_thread(void *argument) {
    const EnemyArgs args = *(EnemyArgs *)argument;
    free(argument);
    prctl(PR_SET_NAME, "bb-enemy");
    if (!bind_image(args.image, args.size)) {
        publish(&shown, 0);
        puts("Enemy: executable layout mismatch; the enemy panel stays off"); fflush(stdout);
        return NULL;
    }
    press_seen = __atomic_load_n(&runtime_pad_r3_presses, __ATOMIC_ACQUIRE);
    if (load_target(args.target_file)) {
        char where[96];
        target_known = 1; confirmed = NeedPresses;
        describe(&target, where, sizeof(where));
        printf("Enemy: lock-on target at %s (from an earlier run)\n", where);
    } else puts("Enemy: the lock-on target is not known yet: lock on and off a few times");
    fflush(stdout);
    struct timespec next, now;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (int tick = 0;; ++tick) {
        step(tick, args.target_file);
        next.tv_nsec += TickNs;
        if (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; ++next.tv_sec; }
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec > next.tv_sec + 1) next = now; /* far behind (suspended): do not burst */
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
    }
    return NULL;
}
void runtime_enemy_start(void *image, uint64_t size) {
    const char *file = getenv("BB_ENEMY_FILE"), *target_file = getenv("BB_ENEMY_TARGET_FILE");
    if (!file || !*file) return;
    map = open_file(file);
    if (!map) { printf("Enemy: cannot open %s\n", file); fflush(stdout); return; }
    if (pipe2(probe_pipe, O_NONBLOCK | O_CLOEXEC)) { puts("Enemy: no safe way to read game memory"); fflush(stdout); return; }
    EnemyArgs *args = malloc(sizeof(*args));
    if (!args) return;
    *args = (EnemyArgs){image, size, target_file && *target_file ? target_file : NULL};
    pthread_t thread;
    if (pthread_create(&thread, NULL, enemy_thread, args) == 0) pthread_detach(thread);
    else free(args);
}
#else
void runtime_enemy_start(void *image, uint64_t size) { (void)image; (void)size; }
#endif
