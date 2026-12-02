// world_state.h against the readings the device actually produced, and against the cases the rule
// must not break. The recorded traces are the [probe] lines of build/capture-ios/<run>/fnv.log
// (FNV_MENU_PROBE=0x012de6b4,0x01b3e428,...), reduced to the frames where either value moved:
// {frame, menu depth, world flag}. A frame is taken as 1/60 s, which is what the logs show for
// every stretch that matters here (60.0 fps from about 1736 on).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "world_state.h"

#define HOLD 1500u
#define MAXF 4000

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { int frame, depth, flag; } Row;
typedef struct {
    int world[MAXF + 1];
    int inferred_frame, rose_frame, rose_assumed, lag_known;
    uint64_t lag_ms;
} Run;

static uint64_t ms_of(int frame) { return (uint64_t)frame * 50u / 3u; }

static void replay(const Row *rows, int n, int last, uint32_t hold, Run *out) {
    FNVWorldState st; memset(&st, 0, sizeof st);
    memset(out, 0, sizeof *out);
    out->inferred_frame = out->rose_frame = -1;
    int r = 0;
    for (int f = 1; f <= last; f++) {
        while (r + 1 < n && rows[r + 1].frame <= f) r++;
        int w = fnv_world_step(&st, rows[r].depth, rows[r].flag, ms_of(f), hold);
        out->world[f] = w;
        if (st.ev_inferred) out->inferred_frame = f;
        if (st.ev_rose) { out->rose_frame = f; out->rose_assumed = st.ev_rose_assumed; out->lag_known = st.ev_lag_known; out->lag_ms = st.ev_lag_ms; }
    }
}

static int first_world(const Run *run, int from, int to) {
    for (int f = from; f <= to; f++) if (run->world[f] == 1) return f;
    return -1;
}

// combat1-cachefix: the run in which the flag came by itself, the earliest of any. The menu count
// reaches 0 at 1614 and the overlay, keyed to the flag, stayed on the frontend layout until 2230.
static const Row combat1[] = {
    {1,1,0},{268,2,0},{269,1,0},{1614,0,0},{2230,0,1},{2863,1,1},{2949,2,1},{2951,1,1},{3060,0,1},
};
// eff-cpu2 (fix-check is the same): the flag had not risen when the script opened the console and
// teleported; it rose on the frame the loading menu appeared, 2949. Between 1617 and 2949 the
// overlay showed the frontend layout, through the console opening at 2863.
static const Row effcpu2[] = {
    {1,1,0},{281,2,0},{282,1,0},{1617,0,0},{2863,1,0},{2949,2,1},
};
// io-asbuilt: the flag was still clear when the loading menu opened at 2949 and rose 75 frames
// later; on frame 3023 the dword read 0x8001 (32769), which fnv_world_loaded() reports as
// unreadable, and it was 1 on the frame after.
static const Row ioasbuilt[] = {
    {1,1,0},{273,2,0},{274,1,0},{1618,0,0},{2863,1,0},{2949,2,0},{2951,1,0},{3023,1,-1},{3024,1,1},
};

static void recorded(void) {
    static Run run;

    replay(combat1, sizeof combat1 / sizeof *combat1, 3100, HOLD, &run);
    int up = first_world(&run, 1, 3100);
    CHECK(up >= 1614 + 85 && up <= 1614 + 95, "combat1: world taken as up at frame %d, expected about 90 frames after the count reached 0 at 1614", up);
    CHECK(first_world(&run, 1, 1613) < 0, "combat1: world reported up before the load ended");
    CHECK(run.inferred_frame == up, "combat1: inference event at %d, first world at %d", run.inferred_frame, up);
    CHECK(run.rose_frame == 2230, "combat1: flag rose event at %d, expected 2230", run.rose_frame);
    CHECK(run.rose_assumed, "combat1: flag rose but not reported as after the assumption");
    CHECK(run.lag_known && run.lag_ms > 10100 && run.lag_ms < 10400, "combat1: lag %llu ms, expected 10.3 s (616 frames)", (unsigned long long)run.lag_ms);
    int stays = 1; for (int f = up; f <= 3100; f++) if (run.world[f] != 1) stays = 0;
    CHECK(stays, "combat1: world dropped out after it was up");

    replay(effcpu2, sizeof effcpu2 / sizeof *effcpu2, 3100, HOLD, &run);
    up = first_world(&run, 1, 3100);
    CHECK(up >= 1617 + 85 && up <= 1617 + 95, "eff-cpu2: world taken as up at frame %d, expected about 1707", up);
    CHECK(run.world[2863] == 1 && run.world[2900] == 1, "eff-cpu2: the console opened at 2863 with the world flag clear and the overlay had no world");
    CHECK(run.rose_frame == 2949 && run.rose_assumed, "eff-cpu2: flag rose at %d", run.rose_frame);

    replay(ioasbuilt, sizeof ioasbuilt / sizeof *ioasbuilt, 3100, HOLD, &run);
    CHECK(run.world[3022] == 1, "io-asbuilt: world %d just before the unreadable frame", run.world[3022]);
    CHECK(run.world[3023] == -1, "io-asbuilt: 0x8001 on the flag gave %d, expected unreadable (-1)", run.world[3023]);
    CHECK(run.world[3024] == 1 && run.world[3030] == 1, "io-asbuilt: world %d after the flag settled at 1", run.world[3024]);

    // The same traces with the inference off are the old behaviour: the flag alone, late.
    replay(combat1, sizeof combat1 / sizeof *combat1, 3100, 0, &run);
    CHECK(first_world(&run, 1, 3100) == 2230, "combat1 with the inference off: first world at %d, the flag rose at 2230", first_world(&run, 1, 3100));
    CHECK(run.inferred_frame < 0, "combat1 with the inference off: an inference happened");
    replay(effcpu2, sizeof effcpu2 / sizeof *effcpu2, 3100, 0, &run);
    CHECK(first_world(&run, 1, 3100) == 2949 && run.world[2863] == 0, "eff-cpu2 with the inference off: first world at %d", first_world(&run, 1, 3100));
}

static void must_not_break(void) {
    static Run run;

    // Boot: the count is 0 for twenty seconds before the first menu exists. Nothing has been seen
    // yet, so no world; and the first menu does not make one either.
    static const Row boot[] = {{1,0,0},{1200,1,0}};
    replay(boot, 2, 3000, HOLD, &run);
    CHECK(first_world(&run, 1, 3000) < 0, "boot: a world taken as up at frame %d before any load", first_world(&run, 1, 3000));

    // The dip the flag was introduced for: the count reads 0 for a frame or two while the main menu
    // is built. Five frames, and then eighty-nine, which is a hair under the hold.
    static const Row dip5[] = {{1,1,0},{600,0,0},{605,1,0}};
    replay(dip5, 3, 1500, HOLD, &run);
    CHECK(first_world(&run, 1, 1500) < 0, "dip of 5 frames made a world at %d", first_world(&run, 1, 1500));
    static const Row dip89[] = {{1,1,0},{600,0,0},{689,1,0}};
    replay(dip89, 3, 1500, HOLD, &run);
    CHECK(first_world(&run, 1, 1500) < 0, "dip of 89 frames made a world at %d", first_world(&run, 1, 1500));

    // Dips do not add up: each restarts the clock.
    static Row chatter[128];
    int n = 0; chatter[n++] = (Row){1,1,0};
    for (int f = 100; f < 3000; f += 80) { chatter[n++] = (Row){f,0,0}; chatter[n++] = (Row){f + 79,1,0}; }
    replay(chatter, n, 3000, HOLD, &run);
    CHECK(first_world(&run, 1, 3000) < 0, "repeated 79-frame dips made a world at %d", first_world(&run, 1, 3000));

    // The boundary itself, in milliseconds.
    FNVWorldState st; memset(&st, 0, sizeof st);
    fnv_world_step(&st, 1, 0, 1000, HOLD);
    CHECK(fnv_world_step(&st, 0, 0, 5000, HOLD) == 0, "world at the instant the count reached 0");
    CHECK(fnv_world_step(&st, 0, 0, 5000 + HOLD - 1, HOLD) == 0, "world 1 ms short of the hold");
    CHECK(fnv_world_step(&st, 0, 0, 5000 + HOLD, HOLD) == 1, "no world at the hold");

    // A flag that behaves as it was believed to is believed at once, with no wait for the hold.
    memset(&st, 0, sizeof st);
    fnv_world_step(&st, 1, 0, 1000, HOLD);
    CHECK(fnv_world_step(&st, 0, 1, 2000, HOLD) == 1, "the flag at 1 was not believed");
    CHECK(st.ev_rose && !st.ev_rose_assumed, "flag rose with no assumption in force, reported otherwise");

    // Once the flag has been 1 it is the authority again: it falling is the main menu, and a menu
    // open beside a clear flag is not a world, however long the count was 0 before.
    memset(&st, 0, sizeof st);
    fnv_world_step(&st, 1, 0, 0, HOLD);
    fnv_world_step(&st, 0, 0, 100, HOLD);
    CHECK(fnv_world_step(&st, 0, 0, 100 + HOLD, HOLD) == 1, "setup: no inference");
    CHECK(fnv_world_step(&st, 0, 1, 20000, HOLD) == 1, "setup: flag not believed");
    CHECK(fnv_world_step(&st, 1, 0, 20100, HOLD) == 0, "flag fell with a menu up and a world was still reported");

    // A menu opened in the window before the flag rises is a menu in a world, not the frontend.
    memset(&st, 0, sizeof st);
    fnv_world_step(&st, 1, 0, 0, HOLD);
    fnv_world_step(&st, 0, 0, 100, HOLD);
    fnv_world_step(&st, 0, 0, 100 + HOLD, HOLD);
    CHECK(fnv_world_step(&st, 1, 0, 100 + HOLD + 5000, HOLD) == 1, "a menu in the window before the flag read as no world");

    // An unreadable reading is passed up as unknown and restarts the clock on a run of zeros.
    memset(&st, 0, sizeof st);
    fnv_world_step(&st, 1, 0, 0, HOLD);
    fnv_world_step(&st, 0, 0, 100, HOLD);
    CHECK(fnv_world_step(&st, -1, 0, 1100, HOLD) == -1, "unreadable depth was not passed up");
    CHECK(fnv_world_step(&st, 0, -1, 1150, HOLD) == -1, "unreadable flag was not passed up");
    CHECK(fnv_world_step(&st, 0, 0, 1200, HOLD) == 0, "an unreadable gap did not restart the clock");
    CHECK(fnv_world_step(&st, 0, 0, 1200 + HOLD - 1, HOLD) == 0, "world before a full hold after the gap");
    CHECK(fnv_world_step(&st, 0, 0, 1200 + HOLD, HOLD) == 1, "no world a full hold after the gap");
}

int main(void) {
    recorded();
    must_not_break();
    if (failures) { printf("%d check(s) failed\n", failures); return 1; }
    puts("PASS: world taken as up 1.5 s after the menu count reaches 0, not 10-26 s after, on three recorded device loads; boot, main-menu dips, flag fall, unreadable readings and the off switch unchanged");
    return 0;
}
