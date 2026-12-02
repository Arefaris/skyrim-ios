// world_state.h against the readings the device actually produced, and against the cases the rule
// must not break. The recorded traces are the [probe] lines of build/capture-ios/<run>/fnv.log
// (FNV_MENU_PROBE=0x012de6b4,0x01b3e428,...) with the draw count a frame taken from the same log's
// [metal] window averages and [slow] per-frame lines: {frame, menu depth, world flag, draws}. A
// frame is taken as 1/60 s, which is what the logs show for every stretch that matters here.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "world_state.h"

#define MAXF 4000

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const FNVWorldCfg DEFAULTS = FNV_WORLD_CFG_DEFAULT;
static const FNVWorldCfg OFF = { 0u, 2000u, 100u, 20u };   // FNV_WORLD_INFER_MS=0: the flag alone

typedef struct { int frame, depth, flag; int64_t draws; } Row;
typedef struct {
    int world[MAXF + 1];
    int up_frame, down_frame, rose_frame, rose_assumed;
    uint64_t lag_ms;
} Run;

static uint64_t ms_of(int frame) { return (uint64_t)frame * 50u / 3u; }

static void replay(const Row *rows, int n, int last, const FNVWorldCfg *cfg, int zero_flag, Run *out) {
    FNVWorldState st; memset(&st, 0, sizeof st);
    memset(out, 0, sizeof *out);
    out->up_frame = out->down_frame = out->rose_frame = -1;
    int r = 0;
    for (int f = 1; f <= last; f++) {
        while (r + 1 < n && rows[r + 1].frame <= f) r++;
        int flag = zero_flag && rows[r].flag == 1 ? 0 : rows[r].flag;
        int w = fnv_world_step(&st, rows[r].depth, flag, rows[r].draws, ms_of(f), cfg);
        out->world[f] = w;
        if (st.ev_up) out->up_frame = f;
        if (st.ev_down) out->down_frame = f;
        if (st.ev_rose) { out->rose_frame = f; out->rose_assumed = st.ev_rose_assumed; out->lag_ms = st.ev_lag_ms; }
    }
}

static int first_world(const Run *run, int from, int to) {
    for (int f = from; f <= to; f++) if (run->world[f] == 1) return f;
    return -1;
}
static int all_world(const Run *run, int from, int to, int want) {
    for (int f = from; f <= to; f++) if (run->world[f] != want) return 0;
    return 1;
}

// combat1-cachefix. Frontend draws are its [metal] windows (movie 15, 8, 2, menu 10-11, load list
// 26, loading 29-36); frame 1614 is its own [slow] line (164 draws, the first world frame). The
// frames after it up to the first full window are eff-cpu4's [slow] lines (1615: 673, 1617: 775),
// which combat1 does not have; the window from 1616 averages 828. The depth rows are its probe;
// from 2949 the scripted teleport's loading screen draws 36 and the cell after it 2325.
static const Row combat1[] = {
    {1,1,0,15},{141,1,0,8},{195,1,0,2},{252,1,0,10},{268,2,0,10},{269,1,0,10},{353,1,0,11},
    {1085,1,0,26},{1441,1,0,29},{1505,1,0,34},{1563,1,0,36},
    {1614,0,0,164},{1615,0,0,673},{1617,0,0,775},{1618,0,0,828},{1737,0,0,848},
    {2230,0,1,848},{2863,1,1,847},{2949,2,1,848},{2952,1,1,36},{3060,0,1,2325},
};
// eff-cpu2 (fix-check is the same): loading screen at 35 draws, then 165 and 774 on the [slow]
// lines for frames 1617 and 1620, 836 from the window after; the flag had not risen when the
// script opened the console at 2863 and rose on the frame the teleport's loading menu opened.
static const Row effcpu2[] = {
    {1,1,0,15},{142,1,0,8},{197,1,0,2},{255,1,0,9},{282,1,0,11},{1071,1,0,25},{1191,1,0,26},
    {1433,1,0,29},{1500,1,0,35},
    {1617,0,0,165},{1620,0,0,774},{1621,0,0,836},{1742,0,0,848},
    {2863,1,0,848},{2949,2,1,848},
};
// io-asbuilt: the flag was still clear when the loading menu opened at 2949 and rose 75 frames
// later; on frame 3023 the dword read 0x8001 (32769), which fnv_world_loaded() reports as
// unreadable (-1), and it was 1 on the frame after. Draws: 33 and 44 in the loading screen, 42 on
// the last loading frame, then 174, 892 ([slow] lines) and 1046 (the windows).
static const Row ioasbuilt[] = {
    {1,1,0,33},{1561,1,0,44},{1617,1,0,42},{1618,0,0,174},{1622,0,0,892},{1692,0,0,1046},
    {2863,1,0,1071},{2949,2,0,742},{2951,1,0,36},{3023,1,-1,166},{3024,1,1,166},
};

static void recorded(void) {
    static Run run;

    replay(combat1, sizeof combat1 / sizeof *combat1, 3100, &DEFAULTS, 0, &run);
    int up = first_world(&run, 1, 3100);
    CHECK(up >= 1614 + 5 && up <= 1614 + 8, "combat1: world taken as up at frame %d, expected within a few frames of the first world frame (1614)", up);
    CHECK(all_world(&run, 1, 1613, 0), "combat1: a world reported before the load ended");
    CHECK(run.up_frame == up, "combat1: up event at %d, first world at %d", run.up_frame, up);
    CHECK(run.rose_frame == 2230 && run.rose_assumed, "combat1: flag rose event at %d (assumed %d)", run.rose_frame, run.rose_assumed);
    CHECK(run.lag_ms > 10000 && run.lag_ms < 10300, "combat1: flag lag %llu ms from the world being taken as up, expected 10.2 s", (unsigned long long)run.lag_ms);
    CHECK(all_world(&run, up, 3100, 1), "combat1: the world dropped out after it was up");

    // The same load with the flag never rising, which is what a new game is: the console held open
    // at 2863 over 847 draws, and the teleport's loading screen at 36 draws for 107 frames, give
    // nothing away.
    replay(combat1, sizeof combat1 / sizeof *combat1, 3100, &DEFAULTS, 1, &run);
    CHECK(first_world(&run, 1, 3100) == up, "combat1 with the flag never rising: first world at %d, expected %d", first_world(&run, 1, 3100), up);
    CHECK(all_world(&run, up, 3100, 1), "combat1 with the flag never rising: the world dropped out");
    CHECK(run.down_frame < 0, "combat1 with the flag never rising: the world was given up at %d", run.down_frame);

    replay(effcpu2, sizeof effcpu2 / sizeof *effcpu2, 3100, &DEFAULTS, 0, &run);
    up = first_world(&run, 1, 3100);
    CHECK(up >= 1617 + 5 && up <= 1617 + 8, "eff-cpu2: world taken as up at frame %d, expected about 1623", up);
    CHECK(all_world(&run, 2863, 3100, 1), "eff-cpu2: the console opened at 2863 with the flag clear and the overlay had no world");
    CHECK(run.rose_frame == 2949 && run.rose_assumed, "eff-cpu2: flag rose at %d", run.rose_frame);

    replay(ioasbuilt, sizeof ioasbuilt / sizeof *ioasbuilt, 3100, &DEFAULTS, 0, &run);
    up = first_world(&run, 1, 3100);
    CHECK(up >= 1618 + 5 && up <= 1618 + 8, "io-asbuilt: world taken as up at frame %d, expected about 1624", up);
    CHECK(all_world(&run, 1, 1617, 0), "io-asbuilt: a world reported in the loading screen");
    CHECK(run.world[3022] == 1, "io-asbuilt: world %d just before the unreadable frame", run.world[3022]);
    CHECK(run.world[3023] == -1, "io-asbuilt: 0x8001 on the flag gave %d, expected unreadable (-1)", run.world[3023]);
    CHECK(run.world[3024] == 1 && run.world[3030] == 1, "io-asbuilt: world %d after the flag settled at 1", run.world[3024]);

    // With the inference off (FNV_WORLD_INFER_MS=0) it is the old behaviour: the flag alone, late.
    replay(combat1, sizeof combat1 / sizeof *combat1, 3100, &OFF, 0, &run);
    CHECK(first_world(&run, 1, 3100) == 2230, "combat1 with the inference off: first world at %d, the flag rose at 2230", first_world(&run, 1, 3100));
    CHECK(run.up_frame < 0 && run.down_frame < 0, "combat1 with the inference off: an inference happened");
    replay(effcpu2, sizeof effcpu2 / sizeof *effcpu2, 3100, &OFF, 0, &run);
    CHECK(first_world(&run, 1, 3100) == 2949 && run.world[2863] == 0, "eff-cpu2 with the inference off: first world at %d", first_world(&run, 1, 3100));
}

// ---- synthetic cases, stepped every 16 ms ------------------------------------------------------

static int seen_lo, seen_hi;   // the lowest and highest answer during the last phase()

// Hold one set of readings for dur ms, advancing *t; returns the answer on the last step.
static int phase(FNVWorldState *s, uint64_t *t, uint64_t dur, int depth, int flag, int64_t draws) {
    uint64_t end = *t + dur; int w = -2;
    seen_lo = 9; seen_hi = -9;
    while (*t < end) {
        w = fnv_world_step(s, depth, flag, draws, *t, &DEFAULTS);
        if (w < seen_lo) seen_lo = w;
        if (w > seen_hi) seen_hi = w;
        *t += 16;
    }
    return w;
}

// A world taken as up by the draw count, the flag never rising, from a state that has seen
// nothing: a loading screen and then 800 draws a frame with nothing holding input.
static void bring_up(FNVWorldState *s, uint64_t *t) {
    memset(s, 0, sizeof *s);
    phase(s, t, 3000, 1, 0, 36);
    phase(s, t, 1000, 0, 0, 800);
}

static void must_not_break(void) {
    FNVWorldState st; uint64_t t;

    // Boot: no frame has been presented yet, so the draw count is unknown (-1), and then the
    // intro movie, the main menu, the load list and a loading screen. None of it is a world.
    memset(&st, 0, sizeof st); t = 1000;
    CHECK(phase(&st, &t, 20000, 0, 0, -1) == 0, "boot: a world before any frame");
    static const int64_t frontend[] = { 15, 8, 2, 11, 26, 29, 33, 36, 40, 42, 45 };   // every figure the logs and bench script give
    for (unsigned i = 0; i < sizeof frontend / sizeof *frontend; i++) {
        phase(&st, &t, 10000, 1, 0, frontend[i]);
        CHECK(seen_hi == 0, "frontend at %lld draws made a world", (long long)frontend[i]);
    }

    // The boundary, in draws and in milliseconds.
    memset(&st, 0, sizeof st); t = 1000;
    phase(&st, &t, 10000, 0, 0, 99);
    CHECK(seen_hi == 0, "99 draws made a world");
    phase(&st, &t, 80, 0, 0, 100);      // five 16 ms steps: 0, 16, 32, 48, 64 -- under the 100 ms hold
    CHECK(seen_hi == 0, "100 draws made a world before the hold");
    phase(&st, &t, 80, 0, 0, 100);
    CHECK(seen_hi == 1 && st.inferred, "100 draws for the hold did not make a world");

    // A dip: the draw count falls for a moment and comes back; the hold has to start again.
    memset(&st, 0, sizeof st); t = 1000;
    for (int i = 0; i < 50; i++) { phase(&st, &t, 80, 0, 0, 800); phase(&st, &t, 16, 0, 0, 40); }
    CHECK(!st.inferred, "a world made of runs of 80 ms of draws broken by 16 ms of none");

    // Quitting to the main menu inside the 10-26 s before the flag rises. The overlay has to go
    // back to no world, and not keep a world that the main menu's count of 1 could never clear.
    bring_up(&st, &t);
    CHECK(st.inferred, "setup: no world");
    phase(&st, &t, 30000, 1, 0, 848);                    // the pause menu over the world
    CHECK(seen_lo == 1, "quit: the pause menu over a world dropped the world");
    phase(&st, &t, 8000, 1, 0, 36);                      // the loading screen out of the game
    CHECK(seen_lo == 1, "quit: the loading screen out of the game dropped the world");
    phase(&st, &t, 1984, 1, 0, 11);                      // the main menu, a little under the 2 s
    CHECK(seen_lo == 1, "quit: the world was given up before the main menu had held for 2 s");
    CHECK(phase(&st, &t, 100, 1, 0, 11) == 0 && !st.inferred, "quit: the main menu did not read as no world after 2 s");
    phase(&st, &t, 10000, 1, 0, 26);                     // and the load list on it
    CHECK(seen_hi == 0, "quit: the load list on the main menu made a world");
    phase(&st, &t, 5000, 1, 0, 36);                      // loading the next save
    CHECK(seen_hi == 0, "quit: loading the next save made a world");
    phase(&st, &t, 3000, 0, 0, 800);                     // and in it
    CHECK(seen_hi == 1 && st.inferred, "quit: the next world was not taken as up");

    // A menu held open over a world, for ten minutes, before the flag has risen. The world is
    // still drawn behind it, which is what the logs show of the journal and the console.
    bring_up(&st, &t);
    phase(&st, &t, 600000, 1, 0, 1700);
    CHECK(seen_lo == 1 && seen_hi == 1, "a menu held for ten minutes dropped the world");
    // And a draw-poor one: a loading screen's worth for a minute, a main menu's worth for under
    // the drop time, a main menu's worth with nothing holding input.
    phase(&st, &t, 60000, 1, 0, 25);
    CHECK(seen_lo == 1, "a menu at 25 draws for a minute dropped the world");
    phase(&st, &t, 1984, 1, 0, 15);
    CHECK(seen_lo == 1, "1.98 s at 15 draws dropped the world");
    phase(&st, &t, 16, 1, 0, 800);
    phase(&st, &t, 1984, 1, 0, 15);
    CHECK(seen_lo == 1, "a second run of 1.98 s at 15 draws added to the first");
    phase(&st, &t, 20000, 0, 0, 15);
    CHECK(seen_lo == 1, "15 draws with nothing holding input dropped the world");

    // A new game: the main menu, the confirmation, the loading screen, the cart ride at 1,500
    // draws with nothing holding input and the flag never rising, then the race menu, which
    // opens in the world and holds input. Its L, R and X belong to the menu layout, which needs a
    // world; so the world has to be up before it opens and has to survive it, at 300 draws or at 25.
    memset(&st, 0, sizeof st); t = 1000;
    phase(&st, &t, 5000, 1, 0, 11);
    phase(&st, &t, 3000, 1, 0, 40);
    phase(&st, &t, 6000, 1, 0, 36);
    CHECK(!st.inferred, "new game: a world before the cart ride");
    phase(&st, &t, 2000, 0, 0, 1500);
    CHECK(st.inferred, "new game: no world taken as up during the cart ride");
    phase(&st, &t, 300000, 1, 0, 300);
    CHECK(seen_lo == 1 && seen_hi == 1, "new game: the race menu at 300 draws dropped the world");
    phase(&st, &t, 300000, 1, 0, 25);
    CHECK(seen_lo == 1 && seen_hi == 1, "new game: the race menu at 25 draws dropped the world");

    // The flag, once it does rise, is believed at once and with no wait for the hold.
    memset(&st, 0, sizeof st); t = 1000;
    phase(&st, &t, 3000, 1, 0, 36);
    CHECK(fnv_world_step(&st, 0, 1, 36, t, &DEFAULTS) == 1, "the flag at 1 was not believed");
    CHECK(st.ev_rose && !st.ev_rose_assumed, "flag rose with no assumption in force, reported otherwise");
    // And it falling is the main menu, as before: no world with a menu up, whatever was assumed.
    t += 16;
    CHECK(fnv_world_step(&st, 1, 0, 11, t, &DEFAULTS) == 0, "flag fell with the main menu up and a world was still reported");
    phase(&st, &t, 20000, 1, 0, 11);
    CHECK(seen_hi == 0, "the main menu after the flag fell made a world");
    // If the world is still being drawn when it falls, the assumption is earned again.
    memset(&st, 0, sizeof st); t = 1000;
    fnv_world_step(&st, 0, 1, 800, t, &DEFAULTS); t += 16;
    phase(&st, &t, 1000, 0, 0, 800);
    CHECK(seen_hi == 1 && st.inferred, "the flag fell with the world still drawn and no world was taken as up again");

    // An unreadable reading is passed up as unknown and restarts the clocks.
    memset(&st, 0, sizeof st); t = 1000;
    fnv_world_step(&st, 0, 0, 800, t, &DEFAULTS); t += 50;
    CHECK(fnv_world_step(&st, -1, 0, 800, t, &DEFAULTS) == -1, "unreadable depth was not passed up");
    t += 16;
    CHECK(fnv_world_step(&st, 0, -1, 800, t, &DEFAULTS) == -1, "unreadable flag was not passed up");
    t += 16;
    phase(&st, &t, 80, 0, 0, 800);
    CHECK(seen_hi == 0, "an unreadable gap did not restart the clock");
    phase(&st, &t, 80, 0, 0, 800);
    CHECK(seen_hi == 1, "no world a full hold after the gap");

    // No frame presented yet (-1) or the inference off: the flag alone, whatever the draws.
    memset(&st, 0, sizeof st); t = 1000;
    phase(&st, &t, 20000, 0, 0, -1);
    CHECK(seen_hi == 0 && fnv_world_step(&st, 0, 1, -1, t, &DEFAULTS) == 1, "with no draw count the flag was not the answer");
    memset(&st, 0, sizeof st); t = 1000;
    for (int i = 0; i < 1000; i++) { if (fnv_world_step(&st, 0, 0, 2000, t, &OFF) != 0) { CHECK(0, "inference off, yet a world"); break; } t += 16; }

    // The thresholds are the caller's: a world at 400 draws is not one when 500 is asked for.
    FNVWorldCfg strict = DEFAULTS; strict.up_draws = 500;
    memset(&st, 0, sizeof st); t = 1000;
    for (int i = 0; i < 1000; i++) fnv_world_step(&st, 0, 0, 400, t += 16, &strict);
    CHECK(!st.inferred, "up_draws of 500 was not honoured");
    for (int i = 0; i < 1000; i++) fnv_world_step(&st, 0, 0, 501, t += 16, &strict);
    CHECK(st.inferred, "501 draws against up_draws of 500 made no world");
    FNVWorldCfg quick = DEFAULTS; quick.down_draws = 30; quick.drop_ms = 500;
    for (int i = 0; i < 100; i++) fnv_world_step(&st, 1, 0, 25, t += 16, &quick);
    CHECK(!st.inferred, "down_draws of 30 with drop_ms of 500 was not honoured");
}

int main(void) {
    recorded();
    must_not_break();
    if (failures) { printf("%d check(s) failed\n", failures); return 1; }
    puts("PASS: world taken as up 0.1 s after the draw count jumps, not 10-26 s after, on three recorded device loads; given up on the main menu with the flag never risen; kept through menus held for minutes and through a new game's race menu; boot, frontend draw counts, flag fall, unreadable readings and the off switch unchanged");
    return 0;
}
