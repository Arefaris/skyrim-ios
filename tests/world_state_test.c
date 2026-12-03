// world_state.h against the readings the device actually produced, and against the cases the rule
// must not break. The recorded traces are the [probe] lines of build/capture-ios/<run>/fnv.log
// (FNV_MENU_PROBE=0x012de6b4,0x01b3e428,...) with the draw count a frame taken from the same log's
// [metal] window averages and [slow] per-frame lines: {frame, menu depth, world flag, draws}. A
// frame is taken as 1/60 s, which is what the logs show for every stretch that matters here.
//
// The second half is load_screen.h, which decides whether what holds input over a world is a load
// between locations (leave the layout alone) or a menu (change it). Its recorded cases are the
// scripted teleport of ten of those logs -- the hitch that opens the loading menu, 36 draws a frame
// at 28 fps for about 4 s, the hitch that ends it with the dialogue byte up -- played through the
// whole chain the overlay runs on every display tick (world_state.h, load_screen.h, and the view's
// own settle), at five phases of the display link against the guest's frames. The test compares
// layouts, not flags: the answer to "what did the player see" is the string of layouts that were
// switched to, P play, M menu, J journal, F frontend, D dialogue. Its mutants are in the driver.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "world_state.h"
#include "load_screen.h"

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

// ---- load_screen.h: the step on its own ---------------------------------------------------------------
// The expectations are literal -- 4 frames, 100 ms, 100 draws, 15 s -- and not read back out of the
// configuration, so that a changed default is a failure and not a changed test.

static const FNVLoadCfg LOAD = FNV_LOAD_CFG_DEFAULT;
static const FNVLoadCfg LOAD_OFF = { 100u, 0u, 100u, 15000u };   // FNV_LOAD_HOLD_FRAMES=0: the menu count believed, as before

// One step with the clock and the frame counter moved on as given since the last one.
typedef struct { FNVLoadState st; uint64_t t, frames; } LStep;
static int lstep(LStep *l, int depth, int world, int64_t draws, uint64_t dt, uint64_t dframes, const FNVLoadCfg *c) {
    l->t += dt; l->frames += dframes;
    return fnv_load_step(&l->st, depth, world, draws, l->frames, l->t, c);
}
// A world with nothing holding input and a few readings of it, so that the count has a previous one.
static void lsetup(LStep *l) {
    memset(l, 0, sizeof *l); l->t = 5000; l->frames = 300;
    for (int i = 0; i < 3; i++) lstep(l, 0, 1, 850, 16, 1, &LOAD);
}

static void load_step_alone(void) {
    LStep l; int r;

    // The count rising over a world holds, whatever the frame says.
    lsetup(&l);
    CHECK(lstep(&l, 1, 1, 850, 16, 1, &LOAD) == 1, "the count rising over a world did not hold");
    CHECK(l.st.held && !l.st.poor && !l.st.ev_load, "a menu opening is not a load screen, but the step said it was");

    // The frames boundary, with time out of the way (a second a step): 3 frames after the rise do not
    // release it, the 4th does.
    lsetup(&l); lstep(&l, 1, 1, 850, 1000, 1, &LOAD);
    for (int i = 1; i <= 3; i++) CHECK(lstep(&l, 1, 1, 850, 1000, 1, &LOAD) == 1, "%d frames drawing a world released the hold", i);
    CHECK(lstep(&l, 1, 1, 850, 1000, 1, &LOAD) == 0, "4 frames drawing a world did not release it");
    // Readings with no new frame between them are one frame: a hitch is one frame however long it lasts.
    lsetup(&l); lstep(&l, 1, 1, 850, 1000, 1, &LOAD);
    for (int i = 0; i < 14; i++) r = lstep(&l, 1, 1, 850, 1000, 0, &LOAD);
    CHECK(r == 1, "14 s with no frame presented released the hold: a stale reading was believed");
    // The milliseconds boundary, with frames out of the way: 100 ms releases it, 99 do not.
    lsetup(&l); lstep(&l, 1, 1, 850, 1, 1, &LOAD);
    for (int i = 0; i < 98; i++) lstep(&l, 1, 1, 850, 1, 1, &LOAD);
    CHECK(lstep(&l, 1, 1, 850, 1, 1, &LOAD) == 1, "99 ms of a drawn world released the hold");
    CHECK(lstep(&l, 1, 1, 850, 1, 1, &LOAD) == 0, "100 ms of a drawn world did not release the hold");

    // The draw threshold in both directions: 99 draws a frame is a load screen's, 100 a world's.
    lsetup(&l); lstep(&l, 1, 1, 99, 16, 1, &LOAD);
    for (int i = 0; i < 100; i++) r = lstep(&l, 1, 1, 99, 16, 1, &LOAD);
    CHECK(r == 1 && l.st.poor, "99 draws for 1.6 s released the hold");
    lsetup(&l); lstep(&l, 1, 1, 100, 16, 1, &LOAD);
    for (int i = 0; i < 10; i++) r = lstep(&l, 1, 1, 100, 16, 1, &LOAD);
    CHECK(r == 0 && !l.st.poor, "100 draws for 0.16 s did not release the hold");
    CHECK(fnv_load_step(&l.st, 1, 1, 36, l.frames + 1, l.t + 1, &LOAD) == 0, "a load screen after the hold ended, with no new edge, held again");

    // The longest a hold lasts: held at 1 ms short of it, let go at it, and not held again.
    lsetup(&l); lstep(&l, 1, 1, 36, 16, 1, &LOAD);
    uint64_t t0 = l.t;
    for (int i = 0; i < 14; i++) r = lstep(&l, 1, 1, 36, 1000, 1, &LOAD);
    CHECK(r == 1, "released 14 s into a hold");
    r = lstep(&l, 1, 1, 36, 999, 1, &LOAD);
    CHECK(r == 1, "released 1 ms before the longest hold: %llu ms in", (unsigned long long)(l.t - t0));
    r = lstep(&l, 1, 1, 36, 1, 1, &LOAD);
    CHECK(r == 0 && l.st.ev_timeout && l.st.ev_ms == 15000, "not released at the longest hold (%d, timeout %d, %llu ms)", r, l.st.ev_timeout, (unsigned long long)l.st.ev_ms);
    for (int i = 0; i < 100; i++) r = lstep(&l, 1, 1, 36, 16, 1, &LOAD);
    CHECK(r == 0, "held again after the longest hold with nothing new to start it");
    // Reached with a world on screen and no frame ever following it, it is let go of all the same, and
    // it is not reported as a load screen that was taken for a menu: none was seen.
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 14; i++) r = lstep(&l, 1, 1, 850, 1000, 0, &LOAD);
    CHECK(r == 1, "released 14 s into a hold with no frame presented");
    r = lstep(&l, 1, 1, 850, 1000, 0, &LOAD);
    CHECK(r == 0 && !l.st.ev_timeout && l.st.ev_ms == 15000, "15 s with no frame presented: %d, timeout reported %d, %llu ms", r, l.st.ev_timeout, (unsigned long long)l.st.ev_ms);

    // The count falling to 0 holds only while the frame on screen is not a world: the end of a load
    // that began inside a menu. With a world on screen it is a menu closing.
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 20; i++) lstep(&l, 1, 1, 850, 16, 1, &LOAD);      // the menu, believed
    CHECK(lstep(&l, 0, 1, 850, 16, 1, &LOAD) == 0, "a menu closing over a drawn world held");
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 20; i++) lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 20; i++) lstep(&l, 1, 1, 36, 35, 1, &LOAD);       // it became a loading screen under the menu
    CHECK(l.st.held == 0, "a menu turning into a loading screen with the count unchanged held");
    CHECK(lstep(&l, 0, 1, 36, 16, 0, &LOAD) == 1 && l.st.poor, "the count falling with a loading screen on screen did not hold");
    // The count going from 1 to 2 and back is no edge.
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 20; i++) lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    CHECK(lstep(&l, 2, 1, 36, 16, 1, &LOAD) == 0 && lstep(&l, 1, 1, 36, 16, 1, &LOAD) == 0, "1 -> 2 -> 1 over a believed menu held");

    // A frame that draws a world, inside a loading screen, once or twice or three times, is not one.
    lsetup(&l); lstep(&l, 1, 1, 36, 16, 1, &LOAD);
    for (int i = 0; i < 200; i++) lstep(&l, 1, 1, 36, 35, 1, &LOAD);
    CHECK(lstep(&l, 1, 1, 800, 1000, 1, &LOAD) == 1, "one frame of 800 draws in a loading screen released the hold");
    CHECK(lstep(&l, 1, 1, 800, 1000, 1, &LOAD) == 1, "two frames of 800 draws in a loading screen released the hold");
    lstep(&l, 1, 1, 36, 35, 1, &LOAD);                                      // and a loading frame between starts the count again
    for (int i = 1; i <= 3; i++) CHECK(lstep(&l, 1, 1, 800, 1000, 1, &LOAD) == 1, "%d frames of 800 draws after a loading frame released the hold", i);
    CHECK(lstep(&l, 1, 1, 800, 1000, 1, &LOAD) == 0, "four frames of 800 draws after a loading frame did not release it");

    // The count moving again inside the hold starts the count of frames again.
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    lstep(&l, 1, 1, 850, 1000, 1, &LOAD); lstep(&l, 1, 1, 850, 1000, 1, &LOAD);     // two frames in
    lstep(&l, 0, 1, 850, 1000, 1, &LOAD);                                            // a fall: the world is on screen, the hold stays, the count restarts
    CHECK(lstep(&l, 1, 1, 850, 1000, 1, &LOAD) == 1, "a rise straight after a fall did not hold");
    for (int i = 1; i <= 3; i++) CHECK(lstep(&l, 1, 1, 850, 1000, 1, &LOAD) == 1, "%d frames after the count moved again released the hold", i);
    CHECK(lstep(&l, 1, 1, 850, 1000, 1, &LOAD) == 0, "4 frames after the count moved again did not release it");

    // What it reports, for the log.
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    for (int i = 0; i < 30; i++) { lstep(&l, 1, 1, 850, 16, 1, &LOAD); CHECK(!l.st.ev_over && !l.st.ev_timeout && !l.st.ev_load, "a menu opening reported a load"); }
    lsetup(&l); lstep(&l, 1, 1, 850, 16, 1, &LOAD);
    int loads = 0, overs = 0;
    for (int i = 0; i < 100; i++) { lstep(&l, 1, 1, 36, 35, 1, &LOAD); loads += l.st.ev_load; }
    CHECK(loads == 1 && l.st.lowest == 36, "ev_load %d times in one loading screen, lowest %lld", loads, (long long)l.st.lowest);
    lstep(&l, 0, 1, 36, 143, 1, &LOAD);
    for (int i = 0; i < 20; i++) {
        lstep(&l, 0, 1, 2000, 17, 1, &LOAD); overs += l.st.ev_over;
        if (l.st.ev_over) CHECK(l.st.ev_ms > 3500 && l.st.ev_ms < 4000, "a load of about 3.7 s reported as %llu ms", (unsigned long long)l.st.ev_ms);
    }
    CHECK(overs == 1 && !l.st.held, "ev_over %d times, held %d", overs, l.st.held);

    // No world, no frame yet, the hold off: the count is believed.
    lsetup(&l);
    CHECK(lstep(&l, 1, 0, 11, 16, 1, &LOAD) == 0 && !l.st.held, "the count rising with no world held");
    lsetup(&l);
    CHECK(lstep(&l, 1, 1, -1, 16, 1, &LOAD) == 0 && !l.st.held, "the count rising with no frame presented held");
    lsetup(&l);
    CHECK(lstep(&l, 1, 1, 36, 16, 1, &LOAD_OFF) == 0 && !l.st.held, "the hold is off, and it held");
    // A hold that is on when the world is given up lets go: that is the main menu.
    lsetup(&l); lstep(&l, 1, 1, 36, 16, 1, &LOAD);
    CHECK(l.st.held && lstep(&l, 1, 0, 11, 16, 1, &LOAD) == 0 && !l.st.held, "the hold did not end when the world was given up");

    // An unreadable reading is passed up, changes nothing, and is no edge.
    lsetup(&l); lstep(&l, 1, 1, 36, 16, 1, &LOAD);
    CHECK(lstep(&l, -1, 1, 36, 16, 1, &LOAD) == -1 && l.st.held, "unreadable depth: not passed up, or the hold ended");
    CHECK(lstep(&l, 1, -1, 36, 16, 1, &LOAD) == -1 && l.st.held, "unreadable world: not passed up, or the hold ended");
    CHECK(lstep(&l, 1, 1, 36, 16, 1, &LOAD) == 1, "the hold did not carry on after unreadable readings");
    lsetup(&l);
    lstep(&l, -1, 1, 850, 16, 1, &LOAD);
    CHECK(lstep(&l, 1, 1, 850, 16, 1, &LOAD) == 0, "the first reading after an unreadable one was taken for the count rising");
}

// ---- the overlay as a whole: world_state.h, load_screen.h and the view's settle ---------------------
// The guest presents on its own clock and the display link ticks at 60 Hz on another. A tick is what
// FNVGameplayTouchView.m's onTick does with the readings: the world, the hold, the mode from the count
// and the two bytes, and the settle. The mode values are FNVTouchLayout.h's; the driver checks them.

enum { M_PLAY = 0, M_MENU = 4, M_FRONTEND = 8, M_JOURNAL = 16, M_DIALOGUE = 32 };

typedef struct {
    // the guest, as the overlay can read it
    int depth, flag, dialogue, journal;
    int64_t draws; uint64_t frames; int fed;
    uint64_t last_present;
    // the overlay
    FNVWorldState ws; FNVWorldCfg wcfg;
    FNVLoadState ls; FNVLoadCfg lcfg;
    uint8_t game, pending; int ticks;
    uint64_t base, clock; unsigned tick_no, phase;
    char hist[64]; uint64_t at[64]; int nhist;
    int held_ticks, loads, overs, timeouts;
} Sim;

static uint64_t tick_time(const Sim *s, unsigned n) { return s->base + s->phase + (uint64_t)n * 50u / 3u; }

static void sim_new(Sim *s, const FNVLoadCfg *lc, unsigned phase) {
    memset(s, 0, sizeof *s);
    s->wcfg = DEFAULTS; s->lcfg = *lc; s->phase = phase;
    s->base = s->clock = s->last_present = 100000;
    s->dialogue = 1;      // as on the main menu, where the byte reads 1
}

static int g_trace;     // set from a debugger or a scratch main to print what every tick saw

static void sim_tick(Sim *s, uint64_t t) {
    int64_t draws = s->fed ? s->draws : -1;
    int w = fnv_world_step(&s->ws, s->depth, s->flag, draws, t, &s->wcfg);
    if (s->depth < 0 || w < 0) return;
    int hold = fnv_load_step(&s->ls, s->depth, w, draws, s->frames, t, &s->lcfg) == 1;
    if (g_trace)
        printf("t=%7llu depth=%d world=%d frames=%llu draws=%lld hold=%d poor=%d since_mark=%llu frames/%llu ms game=%d\n",
               (unsigned long long)(t - s->base), s->depth, w, (unsigned long long)s->frames, (long long)draws, hold, s->ls.poor,
               (unsigned long long)(s->frames - s->ls.mark_frames), (unsigned long long)(t - s->ls.mark_ms), s->game);
    s->held_ticks += hold; s->loads += s->ls.ev_load; s->overs += s->ls.ev_over; s->timeouts += s->ls.ev_timeout;
    uint8_t mode = !w ? M_FRONTEND : (s->depth > 0 ? M_MENU : 0);
    if (mode == M_MENU && s->journal) mode |= M_JOURNAL;
    if (mode == 0 && s->dialogue) mode = M_DIALOGUE;
    if (fnv_layout_settle(&s->game, &s->pending, &s->ticks, mode, hold) && s->nhist < 60) {
        s->hist[s->nhist] = mode == M_FRONTEND ? 'F' : (mode & M_DIALOGUE) ? 'D' : (mode & M_JOURNAL) ? 'J' : mode ? 'M' : 'P';
        s->at[s->nhist++] = t;
        s->hist[s->nhist] = 0;
    }
}

// Run for dur ms with the guest presenting a frame of `draws` every `period` ms: a long period is a
// hitch, one frame however long it takes; 0 presents nothing.
static void advance(Sim *s, uint64_t dur, uint32_t period, int64_t draws) {
    uint64_t end = s->clock + dur;
    for (;;) {
        uint64_t t = tick_time(s, s->tick_no);
        if (t >= end) break;
        // A frame that was due when the last phase ended and a shorter period that begins now do not
        // present a burst to make up the difference: that would be a harness artefact, not a game.
        if (period && s->last_present + 2u * period < t) s->last_present = t - period;
        while (period && s->last_present + period <= t) { s->last_present += period; s->frames++; s->draws = draws; s->fed = 1; }
        sim_tick(s, t);
        s->tick_no++;
    }
    s->clock = end;
}

// A world that has been up a while and a layout that has settled on it, with nothing recorded yet.
static void in_world(Sim *s) {
    s->ws.inferred = 1; s->ws.inferred_at = s->base; s->dialogue = 0;
    advance(s, 600, 17, 850);
    s->nhist = 0; s->hist[0] = 0; s->held_ticks = s->loads = s->overs = s->timeouts = 0;
    s->game = M_PLAY;
}
static uint64_t t_of(const Sim *s) { return s->clock - s->base; }
static uint64_t since(const Sim *s, int i, uint64_t t0) { return s->at[i] - s->base - t0; }

// One load between locations as the logs show it. Every figure is one of the ten logs' or a sweep
// around them.
typedef struct {
    const char *name;
    int pre_draws;                       // the world's own count before it
    int start_hitch, rise_after;         // the frame in flight when the count rises, and how far into it the count does
    int stale;                           // further frames the world is still drawn for after that hitch (none measured)
    int load_draws, load_ms, load_period;
    int end_hitch, fall_after;           // the last loading frame, and how far into it the count falls
    int first_world, post_draws;
    int from;                            // the count was 1 before (the console or a menu), so it goes to 2 and back to 1
    int flag_rises;                      // the game's own world flag rises with the loading menu, as it did in four of the logs
    int first_gap;                       // ms from the last world frame to the first loading frame
} Door;

// The three recorded teleports and the iPad's worst: the hitches are the [slow] lines, the loads
// are the frame counts between the probe lines.
static const Door DOORS[] = {
    { "combat1",  848, 193, 0, 0, 36, 3850, 35, 143, 0, 164, 2325, 0, 0, 35 },
    { "eff-cpu2", 851, 216, 0, 0, 36, 4100, 35, 356, 0, 164, 2033, 0, 0, 35 },
    { "io",      1079, 360, 0, 0, 36, 4300, 35, 398, 0, 174, 1971, 0, 1, 35 },
    { "1.3 s",    850,1300, 0, 0, 36, 4000, 35,1300, 0, 164, 2000, 0, 0, 35 },
};

// Everything up to the end of the last hitch, with the dialogue byte cleared by the first world frame.
static uint64_t door_until_world(Sim *s, const Door *d) {
    s->last_present = s->clock;                     // the frame in flight starts now, and is presented when the hitch ends
    advance(s, (uint64_t)d->rise_after, (uint32_t)d->start_hitch, d->pre_draws);
    s->depth = d->from ? 2 : 1;
    if (d->flag_rises) s->flag = 1;
    advance(s, (uint64_t)(d->start_hitch - d->rise_after), (uint32_t)d->start_hitch, d->pre_draws);
    if (d->stale) advance(s, 17u * (uint64_t)d->stale, 17, d->pre_draws);
    advance(s, 33, (uint32_t)d->first_gap, d->load_draws);
    s->depth = 1;                                   // the console closes, or the loading menu is all that is left
    advance(s, (uint64_t)d->load_ms, (uint32_t)d->load_period, d->load_draws);
    s->last_present = s->clock;                     // and so does the last loading frame
    advance(s, (uint64_t)d->fall_after, (uint32_t)d->end_hitch, d->load_draws);
    s->depth = 0; s->dialogue = 1;                  // the count falls, and the dialogue byte is up with it
    advance(s, (uint64_t)(d->end_hitch - d->fall_after), (uint32_t)d->end_hitch, d->load_draws);
    s->dialogue = 0;
    return t_of(s);
}
static void door_world(Sim *s, const Door *d) {
    advance(s, 17, 17, d->first_world);
    advance(s, 51, 17, 700);
    advance(s, 3000, 17, d->post_draws);
}

static const unsigned PHASES[] = { 0, 4, 8, 12, 16 };
#define NPHASES (sizeof PHASES / sizeof *PHASES)

static void doors(void) {
    // The layout does not change for the length of a load from play, nor from the console beyond what
    // the console itself did (M before, P once the world is back), wherever in the hitches the count
    // moves and wherever the display link ticks.
    for (unsigned di = 0; di < sizeof DOORS / sizeof *DOORS; di++) for (int from = 0; from < 2; from++)
    for (int rise = 0; rise < 3; rise++) for (int fall = 0; fall < 3; fall++) for (unsigned p = 0; p < NPHASES; p++) {
        Door d = DOORS[di]; d.from = from;
        d.rise_after = rise == 0 ? 0 : rise == 1 ? d.start_hitch / 2 : d.start_hitch - 5;
        d.fall_after = fall == 0 ? 0 : fall == 1 ? d.end_hitch / 2 : d.end_hitch - 5;
        const char *want = from ? "MP" : "";
        Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
        if (from) { s.depth = 1; advance(&s, 2000, 17, d.pre_draws); }
        uint64_t world_at = door_until_world(&s, &d);
        door_world(&s, &d);
        CHECK(!strcmp(s.hist, want), "door %s from %s, count rises %d ms in and falls %d ms in, phase %u: layouts %s, expected %s",
              d.name, from ? "the console" : "play", d.rise_after, d.fall_after, PHASES[p], s.hist, want);
        if (from && s.nhist == 2) CHECK(since(&s, 1, world_at) < 400, "door %s: the gameplay layout came %llu ms after the last hitch, expected under 400", d.name, (unsigned long long)since(&s, 1, world_at));
        // Logged once, and ended once. From the console the count's fall can be first seen with the
        // first world frame already on screen (it falls in the last few ms of the hitch), and then
        // there is no load screen left to hold: nothing to report, and the layout is right anyway.
        CHECK(s.timeouts == 0 && s.loads == s.overs && s.loads <= 1 && (from || s.loads == 1),
              "door %s: %d loads, %d overs and %d timeouts reported, expected 1, 1, 0", d.name, s.loads, s.overs, s.timeouts);
    }

    // The bug itself is these same loads with the hold off: the menu layout for the length of it,
    // the dialogue layout in the last hitch, then gameplay, which is the order of the lines in the
    // ten logs. If this stops reproducing, the loop above is testing nothing.
    for (unsigned di = 0; di < sizeof DOORS / sizeof *DOORS; di++) {
        Sim s; sim_new(&s, &LOAD_OFF, 0); in_world(&s);
        door_until_world(&s, &DOORS[di]); door_world(&s, &DOORS[di]);
        CHECK(!strcmp(s.hist, "MDP"), "door %s with the hold off: layouts %s, expected MDP (the bug)", DOORS[di].name, s.hist);
        CHECK(s.held_ticks == 0, "door %s with the hold off was held for %d ticks", DOORS[di].name, s.held_ticks);
    }

    // A loading screen that takes frames to show itself. After a hitch, the one world frame it leaves
    // and two more are covered (the measured case is the one). With no hitch, 60 Hz frames are
    // covered for 100 ms: the loading screen's first frame comes 17 ms after the last world one, and
    // 4 world frames and 85 ms are as far as that goes.
    for (int stale = 0; stale <= 2; stale++) for (unsigned p = 0; p < NPHASES; p++) {
        Door d = DOORS[0]; d.stale = stale;
        Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
        door_until_world(&s, &d); door_world(&s, &d);
        CHECK(!s.nhist, "a loading screen %d frames after a hitch: layouts %s", stale, s.hist);
    }
    for (int stale = 0; stale <= 3; stale++) for (unsigned p = 0; p < NPHASES; p++) {
        Door d = DOORS[0]; d.stale = stale; d.start_hitch = 17; d.first_gap = 17;
        Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
        door_until_world(&s, &d); door_world(&s, &d);
        CHECK(!s.nhist, "a loading screen after %d world frames at 60 Hz: layouts %s", stale + 1, s.hist);
    }

    // Loading screens either side of the ones measured (29-45). Under 20 the world would be given up
    // by world_state.h, which is a different rule; 99 is still a load, 100 is the world.
    static const int load_draws[] = { 20, 29, 36, 45, 99 };
    for (unsigned i = 0; i < sizeof load_draws / sizeof *load_draws; i++) {
        Door d = DOORS[1]; d.load_draws = load_draws[i];
        Sim s; sim_new(&s, &LOAD, 0); in_world(&s);
        door_until_world(&s, &d); door_world(&s, &d);
        CHECK(!s.nhist, "a loading screen of %d draws: layouts %s", load_draws[i], s.hist);
    }

    // One frame inside a loading screen that draws a world does not let the hold go.
    { Sim s; sim_new(&s, &LOAD, 0); in_world(&s);
      s.depth = 1; advance(&s, 193, 193, 848);
      advance(&s, 2000, 35, 36);
      advance(&s, 35, 35, 800);
      advance(&s, 2000, 35, 36);
      s.depth = 0; s.dialogue = 1; advance(&s, 143, 143, 36); s.dialogue = 0;
      advance(&s, 17, 17, 164); advance(&s, 3051, 17, 2000);
      CHECK(!s.nhist, "a single frame of 800 draws inside a loading screen: layouts %s", s.hist); }
}

// The same loads at random, from a fixed seed: hitches of 17 ms to 1.4 s at either end with the count
// rising and falling anywhere inside them, loading screens of 20 to 99 draws at 17 to 60 ms a frame
// lasting 0.3 to 9 s, up to two more world frames before the loading screen shows itself, a world of
// 300 to 2,300 draws before and after, the flag rising with the loading menu or not, the display link
// at any phase. None of it may change the layout.
static uint32_t rng = 987654321u;
static int between(int lo, int hi) { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return lo + (int)(rng % (uint32_t)(hi - lo + 1)); }

static void fuzzed_doors(void) {
    int bad = 0;
    for (int i = 0; i < 4000 && bad < 5; i++) {
        Door d = { "random", between(300, 2300), between(17, 1400), 0, between(0, 2), between(20, 99), between(300, 9000), between(17, 60),
                   between(17, 1400), 0, between(100, 2500), between(300, 2500), i & 1, (i >> 1) & 1, 17 };
        d.rise_after = between(0, d.start_hitch);
        d.fall_after = between(0, d.end_hitch);
        d.first_gap = d.load_period;
        unsigned phase = (unsigned)between(0, 16);
        Sim s; sim_new(&s, &LOAD, phase); in_world(&s);
        if (d.from) { s.depth = 1; advance(&s, 2000, 17, d.pre_draws); }
        door_until_world(&s, &d); door_world(&s, &d);
        const char *want = d.from ? "MP" : "";
        if (strcmp(s.hist, want)) {
            bad++;
            CHECK(0, "random door %d from %s: layouts %s, expected %s: pre %d, hitch %d with the count at %d, %d late frames, loading %d draws for %d ms at %d ms, "
                     "end hitch %d with the count at %d, first world %d, post %d, flag %d, phase %u", i, d.from ? "the console" : "play", s.hist, want, d.pre_draws,
                  d.start_hitch, d.rise_after, d.stale, d.load_draws, d.load_ms, d.load_period, d.end_hitch, d.fall_after, d.first_world, d.post_draws, d.flag_rises, phase);
        }
    }
}

// ---- what a menu has to keep doing --------------------------------------------------------------------

static void menus(void) {
    for (unsigned p = 0; p < NPHASES; p++) {
        // A menu opened over the world: the journal (the world is still drawn behind it, 1,700), the
        // inventory, the map at the lowest count that is still a world, and the console.
        static const struct { const char *name; int draws, journal; char want; } menu[] = {
            { "journal", 1700, 1, 'J' }, { "inventory", 850, 0, 'M' }, { "map", 100, 0, 'M' }, { "console", 847, 0, 'M' },
        };
        for (unsigned i = 0; i < sizeof menu / sizeof *menu; i++) {
            Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
            advance(&s, 1000, 17, 850);
            uint64_t t0 = t_of(&s);
            s.depth = 1; s.journal = menu[i].journal;
            advance(&s, 1000, 17, menu[i].draws);
            CHECK(s.nhist == 1 && s.hist[0] == menu[i].want, "%s opened over the world: layouts %s, expected %c", menu[i].name, s.hist, menu[i].want);
            if (s.nhist == 1) CHECK(since(&s, 0, t0) < 250, "%s: the %c layout came %llu ms after the count rose, expected under 250", menu[i].name, menu[i].want, (unsigned long long)since(&s, 0, t0));
            advance(&s, 600000, 17, menu[i].draws);            // ten minutes with it open
            CHECK(s.nhist == 1, "%s held for ten minutes: layouts %s", menu[i].name, s.hist);
            uint64_t t1 = t_of(&s);
            s.depth = 0; s.journal = 0;
            advance(&s, 1000, 17, 850);
            CHECK(s.nhist == 2 && s.hist[1] == 'P', "%s closed: layouts %s, expected %cP", menu[i].name, s.hist, menu[i].want);
            if (s.nhist == 2) CHECK(since(&s, 1, t1) < 250, "%s closed: the gameplay layout came %llu ms after the count fell", menu[i].name, (unsigned long long)since(&s, 1, t1));
            CHECK(s.loads == 0, "%s was reported as a load screen", menu[i].name);
        }
        // A conversation holds no menu: the dialogue layout as before, with no hold in the way.
        Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
        s.dialogue = 1; advance(&s, 1000, 17, 1500);
        CHECK(!strcmp(s.hist, "D") && s.held_ticks == 0, "a conversation: layouts %s, held %d ticks", s.hist, s.held_ticks);
        s.dialogue = 0; advance(&s, 1000, 17, 1500);
        CHECK(!strcmp(s.hist, "DP"), "a conversation ended: layouts %s", s.hist);
    }

    // A menu opened as the load ends, before the hold has let go, and one opened soon after. The
    // layout has to end on the menu, and back on play when it closes: not stranded in either.
    static const int after[] = { 0, 20, 60, 150, 400, 2000 };
    for (unsigned di = 0; di < 2; di++) for (unsigned i = 0; i < sizeof after / sizeof *after; i++) for (unsigned p = 0; p < NPHASES; p++) {
        Door d = DOORS[di];
        Sim s; sim_new(&s, &LOAD, PHASES[p]); in_world(&s);
        door_until_world(&s, &d);
        advance(&s, 17, 17, d.first_world);
        advance(&s, (uint64_t)after[i], 17, 800);
        uint64_t t0 = t_of(&s);
        s.depth = 1; s.journal = 1;
        advance(&s, 1000, 17, 1700);
        CHECK(!strcmp(s.hist, "J"), "a menu %d ms after the load ended (phase %u): layouts %s, expected J", after[i], PHASES[p], s.hist);
        if (s.nhist == 1) CHECK(since(&s, 0, t0) < 400, "a menu %d ms after the load ended: the layout came %llu ms later", after[i], (unsigned long long)since(&s, 0, t0));
        s.depth = 0; s.journal = 0;
        advance(&s, 1000, 17, 1700);
        CHECK(!strcmp(s.hist, "JP"), "that menu closed (%d ms after the load): layouts %s, expected JP", after[i], s.hist);
    }

    // A menu that draws no world at all, opened from play, cannot be told from a load screen. It is
    // held for the longest hold and then shown the menu layout, once, and the log says so.
    { Sim s; sim_new(&s, &LOAD, 0); in_world(&s);
      advance(&s, 1000, 17, 850);
      uint64_t t0 = t_of(&s);
      s.depth = 1; advance(&s, 40000, 30, 60);
      CHECK(!strcmp(s.hist, "M"), "a menu drawing 60 a frame: layouts %s, expected M at the longest hold", s.hist);
      if (s.nhist == 1) CHECK(since(&s, 0, t0) >= 15000 && since(&s, 0, t0) < 15300, "a menu drawing 60 a frame was shown the menu layout after %llu ms, expected about 15000", (unsigned long long)since(&s, 0, t0));
      CHECK(s.loads == 1 && s.timeouts == 1, "a menu drawing 60 a frame: %d loads, %d timeouts reported, expected 1 and 1", s.loads, s.timeouts); }
}

// ---- what item 2 and the frontend must keep doing ----------------------------------------------------------

// The boot, the main menu, a save loaded from it, and the world: no hold at all.
static void first_load(Sim *s) {
    s->depth = 0;
    advance(s, 300, 0, 0);                           // the first ticks, before any frame and before the menu is built
    s->depth = 1;
    advance(s, 3000, 17, 15);                        // intro movie
    advance(s, 4000, 17, 11);                        // main menu
    advance(s, 3000, 17, 26);                        // load list
    advance(s, 5000, 35, 36);                        // loading
    s->depth = 0; advance(s, 143, 143, 36);          // the last hitch, the count falling inside it
    s->dialogue = 0;
    advance(s, 17, 17, 164);
    advance(s, 51, 17, 700);
    advance(s, 10000, 17, 848);
}
#define FIRST_WORLD_AT (300 + 3000 + 4000 + 3000 + 5000 + 143)

static void frontend_and_item_2(void) {
    Sim on, off;
    sim_new(&on, &LOAD, 0); first_load(&on);
    sim_new(&off, &LOAD_OFF, 0); first_load(&off);
    CHECK(!strcmp(on.hist, "FP"), "boot, main menu, load, world: layouts %s, expected FP", on.hist);
    CHECK(on.held_ticks == 0 && on.loads == 0, "the first load from the main menu was held for %d ticks", on.held_ticks);
    CHECK(!strcmp(on.hist, off.hist) && on.nhist == 2 && on.at[0] - on.base == off.at[0] - off.base && on.at[1] - on.base == off.at[1] - off.base,
          "the first load: layouts %s at %llu and %llu ms, with the hold off %s at %llu and %llu ms", on.hist,
          (unsigned long long)(on.at[0] - on.base), (unsigned long long)(on.at[1] - on.base), off.hist,
          (unsigned long long)(off.at[0] - off.base), (unsigned long long)(off.at[1] - off.base));
    // Item 2: the gameplay layout appears with the world and not with the flag, which never rises in
    // this trace: within 0.3 s of the first world frame (the world is taken as up 0.1 s after it, and
    // the view settles for 50 ms more).
    if (on.nhist == 2) CHECK(on.at[1] - on.base >= FIRST_WORLD_AT && on.at[1] - on.base < FIRST_WORLD_AT + 300,
                             "the gameplay layout appeared %lld ms after the first world frame, expected under 300", (long long)(on.at[1] - on.base) - FIRST_WORLD_AT);

    // Quit to the main menu from a world whose flag has not risen: the pause menu, the loading screen
    // out of the game, the main menu. The loading screen is not held (the count rose once, over a
    // world that was being drawn), and the frontend layout comes 2 s after the main menu, as before.
    for (int hold_off = 0; hold_off < 2; hold_off++) {
        Sim s; sim_new(&s, hold_off ? &LOAD_OFF : &LOAD, 0); in_world(&s);
        s.depth = 1; advance(&s, 5000, 17, 850);
        advance(&s, 5000, 35, 36);
        uint64_t t0 = t_of(&s);
        advance(&s, 5000, 17, 11);
        CHECK(!strcmp(s.hist, "MF"), "quit to the main menu (hold %s): layouts %s, expected MF", hold_off ? "off" : "on", s.hist);
        if (s.nhist == 2) CHECK(since(&s, 1, t0) >= 1900 && since(&s, 1, t0) < 2200, "the frontend layout came %llu ms after the main menu, expected about 2000", (unsigned long long)since(&s, 1, t0));
        if (!hold_off) CHECK(s.loads == 0, "the loading screen out of the game was reported as a load to hold");
    }

    // A hold that is on when the world is given up lets go of the layout: the main menu is not a load.
    { Sim s; sim_new(&s, &LOAD, 0); in_world(&s);
      s.depth = 1; advance(&s, 100, 17, 36);                   // a rise whose frames are a load's
      advance(&s, 1000, 35, 36);
      CHECK(s.ls.held, "setup: no hold");
      advance(&s, 3000, 17, 11);
      CHECK(!s.ls.held && s.hist[s.nhist - 1] == 'F', "the world was given up on the main menu and the hold did not let go: layouts %s", s.hist); }

    // A new game: the cart ride, then the race menu, which opens in the world and whose L, R and X
    // belong to the menu layout. At 300 draws it is a menu at once. At 25 it cannot be told from a load
    // screen, so it is held for the longest hold and then shown as a menu, which is the cost to look
    // for on the device (its log line carries the draws).
    for (int low = 0; low < 2; low++) {
        Sim s; sim_new(&s, &LOAD, 0);
        s.depth = 0; advance(&s, 300, 0, 0);
        s.depth = 1; advance(&s, 5000, 17, 11); advance(&s, 3000, 17, 40); advance(&s, 6000, 35, 36);
        s.depth = 0; s.dialogue = 0; advance(&s, 143, 143, 36);
        advance(&s, 5000, 17, 1500);
        CHECK(!strcmp(s.hist, "FP"), "new game, the cart ride: layouts %s, expected FP", s.hist);
        uint64_t t0 = t_of(&s);
        s.depth = 1; advance(&s, 40000, 17, low ? 25 : 300);
        CHECK(!strcmp(s.hist, "FPM"), "new game, race menu at %d draws: layouts %s, expected FPM", low ? 25 : 300, s.hist);
        if (s.nhist == 3) {
            uint64_t dt = since(&s, 2, t0);
            if (!low) CHECK(dt < 250, "race menu at 300 draws: the menu layout came %llu ms after it opened", (unsigned long long)dt);
            else CHECK(dt >= 15000 && dt < 15300, "race menu at 25 draws: the menu layout came %llu ms after it opened, expected about 15000", (unsigned long long)dt);
        }
    }
}

// Load game from the pause menu: the count never falls to 0 until the end, and the last hitch has the
// dialogue byte up, which showed as a dialogue layout.
static void pause_menu_load(void) {
    for (int hold_off = 0; hold_off < 2; hold_off++) for (unsigned p = 0; p < NPHASES; p++) {
        Sim s; sim_new(&s, hold_off ? &LOAD_OFF : &LOAD, PHASES[p]); in_world(&s);
        s.depth = 1; advance(&s, 3000, 17, 850);                // the pause menu: M
        advance(&s, 193, 193, 850);                             // a save chosen: a hitch, and the loading menu is what is up
        advance(&s, 4000, 35, 36);
        s.depth = 0; s.dialogue = 1; advance(&s, 143, 143, 36); s.dialogue = 0;
        advance(&s, 17, 17, 164); advance(&s, 51, 17, 700); advance(&s, 3000, 17, 1200);
        if (hold_off) CHECK(!strcmp(s.hist, "MDP"), "load game from the pause menu, hold off: layouts %s, expected MDP", s.hist);
        else CHECK(!strcmp(s.hist, "MP"), "load game from the pause menu: layouts %s, expected MP", s.hist);
    }
}

// ---- the settle, moved out of the view ------------------------------------------------------------------

// The view's own code before the move, verbatim.
static int old_settle(uint8_t *game, uint8_t *pending, int *ticks, uint8_t mode) {
    if (mode != *pending) { *pending = mode; *ticks = 0; }
    else if (*ticks < 3) (*ticks)++;
    if (*ticks >= 3 && mode != *game) { *game = mode; return 1; }
    return 0;
}

static void settle(void) {
    // With nothing held it is the code it replaced, on a long run of random modes.
    uint8_t g1 = 0, p1 = 0, g2 = 0, p2 = 0; int t1 = 0, t2 = 0; uint32_t x = 12345u; int changes = 0;
    static const uint8_t modes[] = { 0, M_MENU, M_MENU | M_JOURNAL, M_FRONTEND, M_DIALOGUE };
    uint8_t mode = 0;
    for (int i = 0; i < 200000; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        if ((x & 7) == 0) mode = modes[(x >> 8) % 5];       // mostly steady, so that a change sometimes settles
        int a = old_settle(&g1, &p1, &t1, mode), b = fnv_layout_settle(&g2, &p2, &t2, mode, 0);
        changes += b;
        if (a != b || g1 != g2 || p1 != p2 || t1 != t2) { CHECK(0, "settle diverged from the code it replaced at step %d", i); break; }
    }
    CHECK(changes > 1000, "settle: only %d changes in the random run, the comparison exercises nothing", changes);

    // 3 ticks of a new mode and nothing happens, the 4th acts: 50 ms at 60 Hz, as before.
    uint8_t g = 0, p = 0; int t = 0;
    CHECK(!fnv_layout_settle(&g, &p, &t, M_MENU, 0) && !fnv_layout_settle(&g, &p, &t, M_MENU, 0) && !fnv_layout_settle(&g, &p, &t, M_MENU, 0), "settle acted before the 4th tick");
    CHECK(fnv_layout_settle(&g, &p, &t, M_MENU, 0) && g == M_MENU, "settle did not act on the 4th tick");

    // A hold changes nothing and drops what was being counted, so that a reading from before the hold
    // cannot finish after it.
    g = 0; p = 0; t = 0;
    fnv_layout_settle(&g, &p, &t, M_MENU, 0); fnv_layout_settle(&g, &p, &t, M_MENU, 0); fnv_layout_settle(&g, &p, &t, M_MENU, 0);   // 3 of 4 ticks
    CHECK(!fnv_layout_settle(&g, &p, &t, M_MENU, 1) && g == 0, "a held tick changed the layout");
    for (int i = 0; i < 3; i++) CHECK(!fnv_layout_settle(&g, &p, &t, M_MENU, 0) && g == 0, "a mode counted before a hold finished %d ticks after it", i + 1);
    CHECK(fnv_layout_settle(&g, &p, &t, M_MENU, 0) && g == M_MENU, "the mode did not settle 4 ticks after the hold");
    // ... and a hold on a layout leaves it alone for as long as it lasts.
    for (int i = 0; i < 1000; i++) if (fnv_layout_settle(&g, &p, &t, M_PLAY, 1)) { CHECK(0, "a held tick changed the layout"); break; }
    CHECK(g == M_MENU && p == M_MENU, "a long hold left game %d pending %d", g, p);
}

int main(void) {
    recorded();
    must_not_break();
    load_step_alone();
    settle();
    doors();
    fuzzed_doors();
    menus();
    frontend_and_item_2();
    pause_menu_load();
    if (failures) { printf("%d check(s) failed\n", failures); return 1; }
    puts("PASS: world taken as up 0.1 s after the draw count jumps, not 10-26 s after, on three recorded device loads; given up on the main menu with the flag never risen; kept through menus held for minutes and through a new game's race menu; boot, frontend draw counts, flag fall, unreadable readings and the off switch unchanged; "
         "a load between locations leaves the layout as it was, from play and from the console, through hitches of up to 1.3 s at either end, at five phases of the display link and on 4,000 random loads, and a menu opened as it ends is not stranded; real menus still switch within 250 ms; the first load, quitting to the main menu and a new game are as they were");
    return 0;
}
