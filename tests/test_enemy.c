/* SPDX-License-Identifier: GPL-2.0-or-later
 * Enemy publisher (src/runtime_enemy.c): a synthetic game with the 1.09 layout (characters, health, parameter tables, item
 * lots, texts, an event-flag tree), the search for the lock-on target against places that look like it, and the
 * thread against a temporary shared file. */
#define _GNU_SOURCE
#include "../src/runtime_enemy.c"
#include <assert.h>
#include <uchar.h>

uint32_t runtime_pad_r3_presses;
#ifndef _WIN32
enum { ImageSize = 0x5570000, Enemies = 90, LockField = 0xef0 };
static unsigned char *image, *world, *player, *enemy[Enemies], *stats[Enemies + 1], *moved[Enemies + 1], *lock_man, *menu, *flag_bytes;
static uint32_t handles[Enemies];

static void p64(void *at, uint64_t v) { memcpy(at, &v, 8); }
static void p32(void *at, uint32_t v) { memcpy(at, &v, 4); }
static void p16(void *at, uint16_t v) { memcpy(at, &v, 2); }
static void pf(void *at, float v) { memcpy(at, &v, 4); }
static void *zeroed(size_t n) { void *p = calloc(1, n); assert(p); return p; }

static unsigned char *character(int i, float x) {
    unsigned char *chr = zeroed(0x3000), *modules = zeroed(0x100);
    stats[i] = zeroed(0x200); moved[i] = zeroed(0x200);
    p64(chr + 0x3b0, (uintptr_t)modules);
    p64(modules + 0x20, (uintptr_t)stats[i]);
    p64(modules + 0x68, (uintptr_t)moved[i]);
    p32(stats[i] + 0xf8, 1000 + (uint32_t)i); p32(stats[i] + 0xfc, 1000 + (uint32_t)i);
    pf(moved[i] + 0x1e0, x);
    return chr;
}
/* A table with rows of `size` bytes; ids ascend. */
static unsigned char *table(const char *type, const uint32_t *ids, int n, unsigned size, int absolute) {
    unsigned char *t = zeroed(0x40 + (size_t)n * (0x18 + size) + 64);
    p16(t + 8, 4); p16(t + 0xa, (uint16_t)n); strcpy((char *)t + 0xc, type);
    for (int i = 0; i < n; ++i) {
        const uint64_t at = 0x40 + (uint64_t)n * 0x18 + (uint64_t)i * size;
        p32(t + 0x40 + i * 0x18, ids[i]);
        p64(t + 0x48 + i * 0x18, absolute ? (uintptr_t)t + at : at);
    }
    return t;
}
static void put_table(unsigned char *repository, unsigned slot, unsigned char *t) {
    unsigned char *resource = zeroed(0x80), *holder = zeroed(0x80);
    p64(resource + 0x70, (uintptr_t)holder); p64(holder + 0x70, (uintptr_t)t); p64(repository + slot, (uintptr_t)resource);
}
static unsigned char *row_at(unsigned char *t, int i) { uint64_t o; memcpy(&o, t + 0x48 + i * 0x18, 8); return o > 0x10000000 ? (unsigned char *)(uintptr_t)o : t + o; }
/* An FMG with one group per text. */
static void fmg(unsigned char *categories, unsigned category, int n, const uint32_t *ids, const char16_t *const *texts) {
    unsigned char *f = zeroed(0x28 + (size_t)n * (0x10 + 8 + 128));
    unsigned char *offsets = f + 0x28 + n * 0x10;
    p32(f + 0xc, (uint32_t)n); p64(f + 0x18, (uintptr_t)offsets);
    for (int i = 0; i < n; ++i) {
        p32(f + 0x28 + i * 0x10, (uint32_t)i); p32(f + 0x2c + i * 0x10, ids[i]); p32(f + 0x30 + i * 0x10, ids[i]);
        const uint64_t at = 0x28 + (uint64_t)n * 0x18 + (uint64_t)i * 128;
        p64(offsets + i * 8, at);
        for (int k = 0; texts[i][k]; ++k) p16(f + at + k * 2, texts[i][k]);
    }
    p64(categories + category * 8, (uintptr_t)f);
}
static void lot(unsigned char *r, int slot, int32_t item, int32_t category, uint16_t weight, int32_t flag, uint8_t count, int luck) {
    p32(r + slot * 4, (uint32_t)item); p32(r + 0x20 + slot * 4, (uint32_t)category); p16(r + 0x40 + slot * 2, weight);
    p32(r + 0x60 + slot * 4, (uint32_t)flag); r[0x8a + slot] = count;
    if (luck) p16(r + 0x92, (uint16_t)(le16(r + 0x92) | 1u << slot));
}
static unsigned char *npcs, *rows_of_npc[4];
static void make_game(void) {
    image = mmap(NULL, ImageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(image != MAP_FAILED);
    memcpy(image + 0x18db3c0, build_guard, sizeof(build_guard));
    memcpy(image + 0x13cfc00, flag_guard, sizeof(flag_guard));
    /* three getters as compilers write them, and one the reader does not know (the object is searched then) */
    static const unsigned char lea[] = {0x55,0x48,0x89,0xe5,0x48,0x8d,0x87,0x00,0x05,0,0,0x5d,0xc3},  /* return this+0x500 */
        mov[] = {0x48,0x8b,0x87,0x00,0x06,0,0,0xc3},                                              /* return [this+0x600] */
        far_[] = {0x55,0x48,0x89,0xe5,0x48,0x8b,0x47,0x58,0x48,0x05,0x40,0,0,0,0x5d,0xc3},              /* return [this+0x58]+0x40 */
        odd[] = {0x55,0x48,0x89,0xe5,0xe8,1,2,3,4,0x5d,0xc3};
    const unsigned char *code[4] = {lea, mov, far_, odd};
    const size_t length[4] = {sizeof(lea), sizeof(mov), sizeof(far_), sizeof(odd)};
    for (int i = 0; i < 4; ++i) {
        memcpy(image + 0x100000 + i * 0x100, code[i], length[i]);
        p64(image + 0x200000 + i * 0x400 + 0x168, (uintptr_t)image + 0x100000 + (unsigned)i * 0x100);
    }
    static const uint32_t ids[4] = {102000, 209000, 10200080, 500000};
    npcs = table("NPC_PARAM_ST", ids, 4, 0x184, 0);
    for (int i = 0; i < 4; ++i) {
        unsigned char *r = rows_of_npc[i] = row_at(npcs, i);
        p32(r + 8, i == 3 ? 500 : 0); p32(r + 0x28, 70 + (uint32_t)i);
        p16(r + 0xf4, (uint16_t)(100 + i)); p16(r + 0xf6, (uint16_t)-20); p16(r + 0xf8, 10); p16(r + 0xfa, 0);
        p16(r + 0xfc, 80); p16(r + 0xfe, 60); p16(r + 0x100, 90);
        for (int k = 0; k < 4; ++k) p16(r + 0x104 + k * 2, (uint16_t)(150 + k));
        p16(r + 0x118, 30);
    }
    rows_of_npc[3][0x149] = 0x10;
    p32(rows_of_npc[0] + 0x2c, 1000); p32(rows_of_npc[0] + 0x30, 2000); p32(rows_of_npc[0] + 0x34, 1000); p32(rows_of_npc[0] + 0x38, (uint32_t)-1);
    static const uint32_t lots[5] = {1000, 1001, 1003, 2000, 2500};
    unsigned char *items = table("ITEMLOT_PARAM_ST", lots, 5, 0x94, 1);
    lot(row_at(items, 0), 0, 0, -1, 850, 0, 0, 0);          /* nothing 85 % */
    lot(row_at(items, 0), 1, 900, 4, 100, 0, 2, 1);         /* 2 of a good 10 % */
    lot(row_at(items, 0), 2, 1010000 + 300, 0, 50, 0, 1, 0);/* a +3 weapon 5 % */
    lot(row_at(items, 1), 0, 901, 4, 100, 4017, 1, 0);      /* one time, flag set: taken */
    lot(row_at(items, 3), 0, 77, 8, 1, 4018, 1, 0);         /* a gem, one time, not taken */
    lot(row_at(items, 2), 0, 902, 4, 100, 0, 1, 0);         /* 1003: not consecutive to 1001, never shown */
    unsigned char *repository = zeroed(0x1000);
    p32(repository + 0x220, 1);
    put_table(repository, 0x228, npcs); put_table(repository, 0x6a8, items);
    p64(image + ParamRepository, (uintptr_t)repository);
    unsigned char *messages = zeroed(0x20), *versions = zeroed(8), *categories = zeroed(0x400);
    p64(image + MsgRepository, (uintptr_t)messages); p64(messages + 8, (uintptr_t)versions); p64(versions, (uintptr_t)categories);
    static const uint32_t goods[] = {900, 901}, weapons[] = {1010000}, names[] = {500};
    fmg(categories, TextGoods, 2, goods, (const char16_t *const[]){u"Blood Vial", u"Kos\u2014\u8840 \U0001F480"});
    fmg(categories, TextWeapon, 1, weapons, (const char16_t *const[]){u"Saw Cleaver"});
    fmg(categories, TextNpc, 1, names, (const char16_t *const[]){u"Cleric Beast"});
    /* event flags: one node for group 4 */
    unsigned char *man = zeroed(0x60), *sentinel = zeroed(0x40), *node = zeroed(0x40);
    flag_bytes = zeroed(128);
    sentinel[0x19] = 1; p64(sentinel + 8, (uintptr_t)node);
    p64(node, (uintptr_t)sentinel); p64(node + 0x10, (uintptr_t)sentinel); p32(node + 0x20, 4); p32(node + 0x28, 2); p64(node + 0x30, (uintptr_t)flag_bytes);
    p32(man + 0x1c, 1000); p32(man + 0x20, 125); p64(man + 0x38, (uintptr_t)sentinel);
    flag_bytes[17 >> 3] |= 0x80u >> (17 & 7);
    p64(image + FlagManager, (uintptr_t)man);
    /* the world: the player in block 0, enemies in block 2 (80 of them: more than one read) and 3 */
    world = zeroed(0x1000); p64(image + WorldChr, (uintptr_t)world);
    player = character(Enemies, 0); p64(world + 0x60, (uintptr_t)player);
    unsigned char *info = zeroed(0x20); p32(info + 0x18, 4); p64(world + 8, (uintptr_t)info);
    for (int b = 0; b < 4; ++b) {
        unsigned char *block = zeroed(16), *entries = zeroed(0x38 * 100);
        p64(world + 0x850 + b * 8, (uintptr_t)block); p64(block + 8, (uintptr_t)entries);
        const int from = b == 2 ? 0 : b == 3 ? 80 : 0, n = b == 0 ? 1 : b == 1 ? 0 : b == 2 ? 80 : 10;
        p32(block, (uint32_t)n);
        for (int i = 0; i < n; ++i) {
            if (b == 0) { p64(entries, (uintptr_t)player); continue; }
            const int e = from + i, kind = e % 4;
            enemy[e] = character(e, (float)e);
            handles[e] = 0x10000000u | (uint32_t)b << 14 | (uint32_t)i;
            p64(entries + i * 0x38, (uintptr_t)enemy[e]);
            p64(enemy[e], (uintptr_t)image + 0x200000 + (unsigned)kind * 0x400);
            unsigned char *holder = zeroed(0x300);
            if (kind == 0) p64(enemy[e] + 0x508, (uintptr_t)rows_of_npc[kind]);
            else if (kind == 1) { p64(enemy[e] + 0x600, (uintptr_t)holder); p64(holder + 8, (uintptr_t)rows_of_npc[kind]); }
            else if (kind == 2) { p64(enemy[e] + 0x58, (uintptr_t)holder); p64(holder + 0x48, (uintptr_t)rows_of_npc[kind]); }
            else { p64(enemy[e] + 0x780, (uintptr_t)holder); p64(holder + 0x1f0, (uintptr_t)rows_of_npc[kind]); }
        }
    }
    p32(player + LockField, 0xffffffffu);
    lock_man = zeroed(0x500); p64(image + 0x553f000, (uintptr_t)lock_man);
    menu = zeroed(0x2000); p64(image + MenuManager, (uintptr_t)menu);
    for (int i = 0; i < 3; ++i) p32(menu + 0x165c + i * 0x14, 0xffffffffu);
}

/* The player and what looks like a lock-on: places that always hold an enemy, take one on their own, or never let go. */
static int now_tick, locked = -1;
static char target_path[] = "/tmp/bb-enemy-target-XXXXXX";
static void lock(int e) {
    locked = e;
    p32(player + LockField, e < 0 ? 0xffffffffu : handles[e]);
    p64(lock_man + 0x30, e < 0 ? 0 : (uintptr_t)enemy[e]);
    if (e >= 0) p32(player + 0x120, handles[e]); /* the last one locked: never cleared */
}
static void run(int ticks) { while (ticks--) step(now_tick++, target_path); }
static void press(int e) { __atomic_add_fetch(&runtime_pad_r3_presses, 1, __ATOMIC_RELEASE); lock(e); run(20); }

static void check_reads(void) {
    unsigned char b[64];
    assert(!read_mem(0x1000, b, 1) && !read_mem(UINTPTR_MAX - 2, b, 4) && !read_mem(0x7ffff0000000, b, 8));
    bind_world();
    list_characters();
    assert(char_count == Enemies);
    for (int i = 0; i < Enemies; ++i) assert(chr_of_handle(handles[i]) == (uintptr_t)enemy[i] && handle_of((uintptr_t)enemy[i]) == handles[i]);
    assert(!chr_of_handle(0x10000000u) /* the player */ && !chr_of_handle(0xffffffffu) && !chr_of_handle(0) && !chr_of_handle(handles[79] + 1) &&
           !chr_of_handle(0x10004000u) /* an empty block */ && !chr_of_handle(0x100fc000u));
}
static void check_params(void) {
    static Enemy e;
    static const int32_t want[4] = {102000, 209000, 10200080, 500000};
    for (int kind = 0; kind < 4; ++kind) {
        memset(&e, 0, sizeof(e));
        e.chr = (uintptr_t)enemy[4 + kind];
        read_params(&e);
        assert(e.npc == want[kind] && e.physical == 100 + kind && e.slash == -20 && e.blunt == 10 && !e.thrust && e.arcane == 80 && e.fire == 60 && e.bolt == 90);
        assert(e.resist[0] == 150 && e.resist[3] == 153 && e.poise == 30 && e.echoes == 70u + (unsigned)kind);
        assert(!(e.flags & FlagBoss) == (kind != 3) && !strcmp(e.name, kind == 3 ? "Cleric Beast" : ""));
    }
    memset(&e, 0, sizeof(e));
    e.chr = (uintptr_t)enemy[0];
    read_params(&e);
    assert(e.flags == (FlagParams | FlagDrops) && e.drop_count == 4); /* lot 1000 is named twice, shown once */
    const Drop *d = e.drops;
    assert(d[0].item == 900 && d[0].chance == 100000 && d[0].count == 2 && d[0].flags == DropLuck && !strcmp(d[0].name, "Blood Vial"));
    assert(d[1].item == 1010300 && d[1].chance == 50000 && !strcmp(d[1].name, "Saw Cleaver"));
    assert(d[2].lot == 1001 && d[2].chance == 1000000 && d[2].flags == (DropOnce | DropTaken) && !strcmp(d[2].name, "Kos\u2014\u8840 \U0001F480"));
    assert(d[3].item == 77 && d[3].category == 8 && d[3].group == 1 && d[3].flags == DropOnce && !d[3].name[0]);
    memset(&e, 0, sizeof(e)); /* a hunter: no row */
    unsigned char *hunter = character(Enemies, 0);
    p64(hunter, (uintptr_t)image + 0x200000);
    e.chr = (uintptr_t)hunter;
    read_params(&e);
    assert(e.npc == -1 && !e.flags && !e.drop_count);
    char small[8];
    assert(text(TextGoods, 901, small, sizeof(small)) && !strcmp(small, "Kos\u2014")); /* cut at a whole character */
    assert(!text(TextGoods, 5, small, sizeof(small)) && !text(63, 1, small, sizeof(small)));
}
static void check_search(void) {
    p32(player + 0x100, handles[3]);                       /* always an enemy */
    p32(player + 0x140, 0);                                /* takes one on its own, below */
    run(40);
    assert(!target_known && !shown.source);
    /* before the lock is known: the enemy that is hit shows, one far away does not */
    p32(stats[5] + 0xf8, 700); run(4);
    assert(shown.source == SourceHit && shown.chr == (uintptr_t)enemy[5] && shown.hp == 700 && shown.max_hp == 1005 && shown.npc == 209000);
    p32(stats[60] + 0xf8, 1); run(4);
    assert(shown.chr == (uintptr_t)enemy[5]);
    p32(menu + 0x165c + 0x14, handles[7]);
    run(260); /* the hit is old: the boss whose bar is up */
    assert(shown.source == SourceBoss && shown.chr == (uintptr_t)enemy[7] && shown.flags & FlagBoss);
    p32(menu + 0x165c + 0x14, 0xffffffffu); run(4);
    assert(!shown.source);
    /* presses with nothing to lock teach nothing */
    press(-1); press(-1);
    assert(!target_known && !confirmed);
    press(2); assert(!target_known);
    p32(player + 0x140, handles[9]); run(60); p32(player + 0x140, 0); run(60);
    press(-1); assert(!target_known && confirmed == 1);
    p32(player + 0x140, handles[9]); run(60);
    press(6); assert(!target_known && confirmed == 2);
    press(-1);
    assert(target_known && !target.root && !target.address && target.first == -1 && target.field == LockField);
    run(30); assert(!shown.source); /* known: nothing without a lock */
    press(8); assert(shown.source == SourceLock && shown.chr == (uintptr_t)enemy[8] && shown.handle == handles[8] && shown.npc == 102000 && shown.drop_count == 4);
    lock(84); run(1); assert(shown.chr == (uintptr_t)enemy[84] && shown.hp == 1084); /* the stick moves the lock */
    p32(stats[84] + 0xf8, 0); run(1); assert(shown.hp == 0 && shown.source == SourceLock);
    flag_bytes[18 >> 3] |= 0x80u >> (18 & 7); run(20); assert(shown.drops[3].flags == (DropOnce | DropTaken));
    /* a double press is not judged */
    __atomic_add_fetch(&runtime_pad_r3_presses, 2, __ATOMIC_RELEASE); run(20);
    assert(target_known && !target_misses);
    /* the file brings it back */
    const Place kept = target;
    memset(&target, 0, sizeof(target));
    assert(load_target(target_path) && same_place(&kept, &target));
    /* deleting it starts over; so does a place that stops following R3 */
    unlink(target_path); run(25); assert(!target_known);
    lock(-1); run(60);
    press(2); press(-1); press(2); press(-1); assert(target_known && target.field == LockField && !access(target_path, F_OK));
    lock(4); run(20);
    for (int i = 0; i < 4; ++i) { assert(target_known); press(4); }
    assert(!target_known && access(target_path, F_OK));
    /* only the singleton follows (its address, not a handle) */
    p32(player + LockField, 0);
    lock(-1); run(60);
    for (int i = 0; i < 4; ++i) {
        __atomic_add_fetch(&runtime_pad_r3_presses, 1, __ATOMIC_RELEASE);
        p64(lock_man + 0x30, i & 1 ? 0 : (uintptr_t)enemy[11]); run(20);
    }
    assert(target_known && target.root == 1 && target.address == 1 && target.first == 0x553f000 && target.field == 0x30);
    /* a loading screen: the player is gone, then the world */
    p64(world + 0x60, 0); run(5); assert(!shown.source);
    p64(image + WorldChr, 0); run(5); assert(!shown.source);
    p64(image + WorldChr, (uintptr_t)world); p64(world + 0x60, (uintptr_t)player); run(2);
    unlink(target_path);
}
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static void check_bad_files(void) {
    static const char *const bad[] = {"", "bb109 lock-on v2\n0 0 -1 -1 16\n", "bb109 lock-on v1\n0 0 -1 -1\n", "bb109 lock-on v1\n2 0 -1 -1 16\n",
        "bb109 lock-on v1\n1 0 16 -1 16\n", "bb109 lock-on v1\n0 0 -1 -1 -4\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        FILE *f = fopen(target_path, "w"); assert(f); fputs(bad[i], f); fclose(f);
        assert(!load_target(target_path));
    }
    unlink(target_path);
}
/* The thread end to end, with the target of an earlier run. */
static void check_thread(void) {
    char path[] = "/tmp/bb-enemy-file-XXXXXX";
    const int fd = mkstemp(path);
    assert(fd >= 0); close(fd);
    FILE *f = fopen(target_path, "w"); assert(f);
    fprintf(f, "bb109 lock-on v1\n0 0 -1 -1 %d\n", LockField); fclose(f);
    forget_target(); memset(&shown, 0, sizeof(shown)); publish_tick = 0;
    lock(0);
    setenv("BB_ENEMY_FILE", path, 1); setenv("BB_ENEMY_TARGET_FILE", target_path, 1);
    runtime_enemy_start(image, ImageSize);
    nanosleep(&(struct timespec){0, 400 * 1000 * 1000}, NULL);
    unsigned char *m = open_file(path), b[FileSize];
    assert(m);
    uint32_t s;
    do { s = __atomic_load_n((uint32_t *)(m + 8), __ATOMIC_ACQUIRE); memcpy(b, m, FileSize); __atomic_thread_fence(__ATOMIC_ACQUIRE); }
    while ((s & 1) || s != *(volatile uint32_t *)(m + 8));
    assert(le32(b) == 0x4e454242u && le32(b + 4) == 1 && le32(b + 12) == SourceLock && le32(b + 16) >= 5 && le32(b + 20) == 2);
    assert(le32(b + 28) == 102000 && le32(b + 32) == 1000 && le32(b + 36) == 1000 && le32(b + 40) == handles[0] && le16(b + 48) == 100 && (int16_t)le16(b + 50) == -20);
    assert(le16(b + 60) == 90 && le16(b + 62) == 150 && le16(b + 68) == 153 && le16(b + 70) == 30 && le32(b + 72) == 70 && le32(b + 80) == 4);
    assert(le32(b + DropsAt) == 900 && le32(b + DropsAt + 8) == 100000 && b[DropsAt + 16] == 2 && !strcmp((char *)b + DropsAt + DropNameAt, "Blood Vial"));
    struct stat st;
    assert(!stat(path, &st) && st.st_size == FileSize && (st.st_mode & 0777) == 0600);
    const char *dump = getenv("BB_ENEMY_TEST_DUMP"); /* the Java reader's test reads this copy */
    if (dump && (f = fopen(dump, "wb"))) { fwrite(b, 1, FileSize, f); fclose(f); }
    unlink(path); unlink(target_path);
}
int main(void) {
    assert(DropsAt + MaxDrops * DropSize <= FileSize && DropNameAt + DropNameSize == DropSize);
    int fd = mkstemp(target_path); assert(fd >= 0); close(fd); unlink(target_path);
    make_game();
    assert(!pipe2(probe_pipe, O_NONBLOCK | O_CLOEXEC));
    assert(bind_image(image, ImageSize) && flags_supported);
    check_reads();
    check_params();
    static unsigned char file[FileSize];
    map = file;
    check_search();
    check_bad_files();
    double t = now_ms();
    for (int i = 0; i < 200; ++i) step(now_tick++, target_path);
    const double per = (now_ms() - t) / 200;
    ++current_tick; t = now_ms(); candidate_count = 0; scan_places();
    printf("enemy: %.3f ms per tick, %.1f ms per search pass\n", per, now_ms() - t);
    image[0x18db3c0 + 20] ^= 1; assert(!bind_image(image, ImageSize)); image[0x18db3c0 + 20] ^= 1;
    assert(!bind_image(image, 0x5562000) && !bind_image(NULL, ImageSize) && bind_image(image, ImageSize));
    close(probe_pipe[0]); close(probe_pipe[1]);
    check_thread();
    puts("enemy tests passed");
    return 0;
}
#else
int main(void) { return 0; }
#endif
