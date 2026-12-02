#pragma once
// Whether a world is up, as the touch overlay has to know it. Kept apart from input.c, and free of
// any guest access, so that a test can feed it a recorded sequence of readings.
//
// The game's own flag for this (guest 0x012de6b4) was taken for "a save has finished loading" and
// is not. Twelve device logs under build/capture-ios were captured with it probed; ten of them get
// through the load (the other two never leave the loading screen). In all ten the menu count
// returns to 0 at frame 1606-1622 and the world is drawn while the flag still reads 0. It rises on
// its own 616 to 951 frames later (10.3 to 16.4 s) in six of them; in the other four it had not
// risen after 22 s and rose with the scripted `coc` teleport, which is the next load -- on the
// frame its loading menu opened in two runs, 66 and 75 frames later in the other two. On a new
// game it has never been seen to rise at all. The overlay was keyed to it, so it kept the
// frontend layout through all of that.
//
// What does not wait is the number of draw calls a frame. In the same logs:
//   intro movie, main menu, load list, loading screens   15, 2-11, 25-26, 29-45
//   the last loading frame, in nine of the ten runs      33-42
//   the first world frame, in all ten                    164-174
//   the next one to eight frames                         673-892
//   the world from then on                               843-1,046 at the save, 1,658-2,325 after
//                                                        the teleport (1,670-1,910 on the Mac)
//   a menu held over the world                           no visible change: windows with 95-100%
//                                                        of their frames inside the journal draw
//                                                        1,667-1,713, with none 1,712-1,765, in
//                                                        the same stretch of combat1-cachefix
// It is a jump, not a ramp, and nothing in the frontend comes within a factor of two of the first
// world frame. (The new-game cart ride is documented at 1,000-2,000 in tools/bench/README.md; no
// log here covers it, an interior cell, or the race menu.)
//
// So a world is taken to be up once the draw count has stayed at or above up_draws for hold_ms,
// and the flag raising it by itself is still honoured. It is given up again only on the main
// menu's own signature: under down_draws for drop_ms with a menu holding input. Both thresholds
// sit in gaps: 100 is 2.2 times the busiest frontend frame seen and under the first world frame;
// 20 is above the main menu (2-15) and below the load list and every loading screen (25-45), so a
// loading screen inside a world does not give it up. The asymmetry is deliberate. Wrongly giving
// the world up inside a menu takes away Back, and on a new game the race menu's L, R and X; wrongly
// keeping it on the main menu gives it a few buttons it does not use. A menu that draws nothing
// under 20 for two seconds over a world would be misread; none in the logs does, and what the
// race menu, the map and the skill screen draw is unverified.
//
// A new game is the case that needs the inference most: the race menu opens in the world, during
// the cart ride, and its buttons belong to the menu layout, which the overlay only reaches with a
// world taken to be up. The flag has never been seen to rise there, so without this it would not be.
//
// While the flag reads 1 it is the answer, as before; falling back to 0 means no world, and the
// assumption has to be earned again. Whether it falls on the main menu is not in any log.

#include <stdint.h>

typedef struct {
    uint32_t hold_ms;        // how long the draw count must stay high to take a world as up; 0 turns the inference off
    uint32_t drop_ms;        // how long it must stay under down_draws, with a menu up, to give the world up
    uint32_t up_draws;       // draws a frame at or above which a frame looks like a world
    uint32_t down_draws;     // draws a frame under which a frame looks like the main menu
} FNVWorldCfg;

#define FNV_WORLD_CFG_DEFAULT { 100u, 2000u, 100u, 20u }

typedef struct {
    int inferred;            // a world is assumed while the flag still reads 0
    uint64_t inferred_at;    // when it was; what the flag's lag is measured from
    int high, low;           // the draw count has been >= up_draws / < down_draws since high_since / low_since
    uint64_t high_since, low_since;
    int last_flag;           // the flag as of the previous readable step
    // What the last step did, for the caller to log; every step clears them first.
    int ev_up;               // the world was taken as up on this step
    int ev_down;             // ... or given up
    int ev_rose;             // the flag went 0 -> 1 on this step ...
    int ev_rose_assumed;     // ... after the world had already been taken as up
    uint64_t ev_lag_ms;      // ... this long after (meaningful when ev_rose_assumed)
} FNVWorldState;

// depth is the menu count, flag the game's world flag, draws the draw calls in the last frame,
// each -1 when unreadable (draws: when no frame has been presented yet). Returns 1 when a world
// is up, 0 when not, and -1 when depth or flag is unreadable, in which case the caller keeps
// whatever it was showing; that step also restarts the clocks. draws of -1 leaves the flag alone
// in charge, as does hold_ms of 0.
static inline int fnv_world_step(FNVWorldState *s, int depth, int flag, int64_t draws,
                                 uint64_t now_ms, const FNVWorldCfg *c) {
    s->ev_up = s->ev_down = s->ev_rose = s->ev_rose_assumed = 0;
    s->ev_lag_ms = 0;
    if (depth < 0 || flag < 0) { s->high = s->low = 0; return -1; }
    if (flag) {
        if (!s->last_flag) {
            s->ev_rose = 1;
            s->ev_rose_assumed = s->inferred;
            if (s->inferred) s->ev_lag_ms = now_ms - s->inferred_at;
        }
        s->last_flag = 1; s->inferred = 0; s->high = s->low = 0;
        return 1;
    }
    s->last_flag = 0;
    if (!c->hold_ms || draws < 0) return s->inferred;
    if (draws >= (int64_t)c->up_draws) { if (!s->high) { s->high = 1; s->high_since = now_ms; } } else s->high = 0;
    if (draws < (int64_t)c->down_draws) { if (!s->low) { s->low = 1; s->low_since = now_ms; } } else s->low = 0;
    if (!s->inferred) {
        if (s->high && now_ms - s->high_since >= c->hold_ms) {
            s->inferred = 1; s->inferred_at = now_ms; s->ev_up = 1;
        }
    } else if (s->low && depth > 0 && now_ms - s->low_since >= c->drop_ms) {
        s->inferred = 0; s->ev_down = 1;
    }
    return s->inferred;
}
