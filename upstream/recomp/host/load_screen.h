#pragma once
// Whether what is holding input over a world is a menu the player can act in or a load between
// locations, as the touch overlay has to know it. Kept apart from input.c and the view, and free of
// any guest access, so that a test can feed it a recorded sequence of readings. world_state.h is
// its neighbour: that one says whether a world is up, this one says whether the screen over it is
// one to change the controls for.
//
// The overlay picks its layout from the game's count of menus holding input (fnv_menu_depth()).
// A loading screen holds input, so the count is above zero for the whole of a load and the overlay
// swapped to the menu layout for it and back after it. That is the bug: nothing was broken by the
// rule as written, the rule counted a load as a menu.
//
// MEASURED, in the ten device logs under build/capture-ios that get through the scripted teleport
// inside a world (`coc riverwood`, typed in the console at frame 2863; the count and the flag were
// probed, the draw count is the [metal] window averages and the [slow] per-frame lines):
//   * The count reads 2 at frame 2949 (the console and the loading menu) and 1 from frame 2951 to the
//     end of the load, which it leaves for 0 at frame 3060-3088, so a load is 109-137 presented
//     frames, about 4 s. It read 1 at the end of frame 2948: the count rose inside the hitch below.
//   * A loading screen draws 36 a frame, at 28.4-29.1 fps. Every [metal] window that lies inside it
//     reads 36; the ones that straddle an end of it read something between that and the world's.
//   * The frame in flight when the count rises is a hitch that presents the world's own count:
//     `[slow] frame 2948` is 193-360 ms and draws 842-1,079. The window averages leave room for no
//     other world frame after it: 2 frames at 847 and 53 at 36 give the 65 that the combat1-cachefix
//     window reads (3 world frames would give 80). So for as much as a third of a second the count
//     says "a menu" and the draws still say "a world".
//   * The last loading frame is a hitch as well: `[slow]` 143-431 ms, still 36 draws, with the count
//     already 0 in it (the probe reads 0 at the start of the next frame). Where a `[slow]` line
//     follows two frames on (nine of the ten), that frame draws 1,971-2,033.
//   * Each of those ten logs has exactly one `[overlay] dialogue layout (menu depth 0, world 1)`
//     line, after the menu layout of the load and before the probe line that first reads depth 0,
//     and the gameplay layout line follows that probe line directly. The dialogue byte (guest
//     0x01b3e438) reads 1 with the count at 0 for at least the four display ticks of the view's
//     settle (67 ms), inside that last hitch, with 36 draws on screen.
// So at the start of a load the count leads the draws, and at the end the draws trail the count.
// A rule that follows either one alone gets the start or the end wrong.
//
// The rule: a screen is a menu over a world only once the world has been drawn, steadily, since
// the count last changed; until then the overlay keeps the layout it has.
//   * It holds when the count rises from 0 over a world, and when it falls to 0 while the frame
//     on screen does not draw a world (a load that began inside a menu: load game from the pause
//     menu has the count above 0 for the whole of it, and still ends with the hitch above).
//   * It lets go when `confirm_frames` presented frames in a row, and `confirm_ms`, have drawn
//     `world_draws` or more since the last thing that was not that: a frame that did not draw a
//     world, or the count rising or falling again. The frames guard the start: a hitch is one
//     frame however long it lasts, and its draws are the world's. The milliseconds guard a loading
//     screen that takes a few fast frames to appear, which nothing here has measured but a fade
//     would do.
//   * A real menu is therefore believed about 0.1 s after it opens (4 frames and 100 ms from the
//     first tick that sees the count), plus the view's own 50 ms settle. The journal draws
//     1,667-1,713 over the world, so it passes at once.
//   * It lets go at `max_ms` whatever the screen shows, so a menu that does not draw a world cannot
//     keep the layout frozen for ever; a load longer than that goes back to being a menu to the
//     overlay, which is how it was.
//   * It holds only over a world that world_state.h says is up. The main menu, the load list and a
//     save being loaded from the main menu are not worlds yet, and are the frontend layout as before.
//
// INFERRED, not measured: a door (as opposed to a console teleport) opens its loading menu the way
// the teleport does, with a hitch and then 29-45 draws; every menu the player opens over a world
// draws 100 or more -- the journal (1,667-1,713) and the console (847) are in the logs, the map, the
// skill screen, the race menu and an interior cell are not; the dialogue byte clears with the first
// world frame. If a menu draws under 100 it is held for max_ms and then shown the menu layout, and
// the log says so, with its draws.
//
// Nothing here looks at the dialogue byte or the journal bit. While it holds, the view does not
// consult them either, which is what keeps the dialogue layout from flashing at the end of a load.

#include <stdint.h>

typedef struct {
    uint32_t world_draws;      // draws a frame at or above which a frame shows a world; under it the frame is a load screen's
    uint32_t confirm_frames;   // presented frames in a row that must draw a world before a change in the count is believed; 0 turns the hold off
    uint32_t confirm_ms;       // and this long as well
    uint32_t max_ms;           // the longest a hold lasts; after it the screen is taken to be a menu
} FNVLoadCfg;

// 100 is world_state.h's up_draws: 2.2 times the busiest loading screen read (45) and under the
// first world frame (164). 4 frames and 100 ms see off the one stale frame the hitch leaves with two
// frames to spare (and a loading screen that shows itself 5 fast frames late, which nothing here has
// measured), and 15 s is three times the longest load in the logs (4.8 s).
#define FNV_LOAD_CFG_DEFAULT { 100u, 4u, 100u, 15000u }

typedef struct {
    int held;                  // the answer
    int known;                 // the previous step could read the count ...
    int was_up;                // ... and it was above 0
    uint64_t held_at;
    uint64_t mark_frames;      // when the world last stopped being steady: the frame count and the time
    uint64_t mark_ms;
    int poor;                  // the hold has seen a frame that does not draw a world: it is a load, not a menu opening
    int64_t lowest;            // the fewest draws in this hold
    // What the last step did, for the caller to log; every step clears them first.
    int ev_load;               // the first frame in this hold that does not draw a world
    int ev_over;               // the hold ended with the world drawn again, after such a frame
    int ev_timeout;            // the hold ended at max_ms with no world drawn, after such a frame
    uint64_t ev_ms;            // how long the hold lasted (ev_over, ev_timeout)
} FNVLoadState;

// depth is the menu count, world what world_state.h says (1 up, 0 not), each -1 when unreadable;
// draws the draw calls in the last presented frame, -1 when none has been; frames how many frames
// have been presented, so that a frame in flight is not mistaken for a new one. Returns 1 while the
// layout is to be left as it is, 0 when the count is to be believed, and -1 when depth or world is
// unreadable (the caller keeps its layout then, as it always has; no hold starts or ends on it).
// draws of -1, a world that is not up, and confirm_frames of 0 are all "believe the count", which
// is what the overlay did before this existed.
static inline int fnv_load_step(FNVLoadState *s, int depth, int world, int64_t draws,
                                uint64_t frames, uint64_t now_ms, const FNVLoadCfg *c) {
    s->ev_load = s->ev_over = s->ev_timeout = 0;
    s->ev_ms = 0;
    if (depth < 0 || world < 0) { s->known = 0; return -1; }
    int up = depth > 0;
    int rise = s->known && up && !s->was_up;
    int fall = s->known && !up && s->was_up;
    s->known = 1; s->was_up = up;
    if (!c->confirm_frames || !world || draws < 0) { s->held = 0; return 0; }
    int shows_world = draws >= (int64_t)c->world_draws;
    if (!shows_world || rise || fall) { s->mark_frames = frames; s->mark_ms = now_ms; }
    if (!s->held) {
        if (!rise && !(fall && !shows_world)) return 0;
        s->held = 1; s->held_at = now_ms; s->poor = 0; s->lowest = draws;
    }
    if (!shows_world) {
        if (!s->poor) { s->poor = 1; s->ev_load = 1; }
        if (draws < s->lowest) s->lowest = draws;
    }
    // (A frame that does not draw a world has just restarted both counts, so this is never true on one.)
    if (frames - s->mark_frames >= c->confirm_frames && now_ms - s->mark_ms >= c->confirm_ms) {
        s->held = 0; s->ev_over = s->poor; s->ev_ms = now_ms - s->held_at;
        return 0;
    }
    if (now_ms - s->held_at >= c->max_ms) {
        s->held = 0; s->ev_timeout = s->poor; s->ev_ms = now_ms - s->held_at;
        return 0;
    }
    return 1;
}

// How long a mode has to hold, in display ticks, before the overlay acts on it. The game writes
// the menu count and the journal bit from its own thread while the display link reads them part
// way through a frame, and the journal bit in particular is briefly set in menus that are not the
// journal; three ticks at 60 Hz is 50 ms, too short to notice and longer than any transient seen.
#define FNV_LAYOUT_SETTLE 3

// The view's own rule for taking a new mode, moved here so that it is the same code the test
// replays. game is the mode on screen, pending the one being counted towards it, ticks how many
// ticks it has been seen; mode is what this tick's readings say. While hold is set nothing is acted
// on, and whatever was being counted is dropped, so that a reading from before the hold cannot
// finish after it. Returns 1 when game changed.
static inline int fnv_layout_settle(uint8_t *game, uint8_t *pending, int *ticks, uint8_t mode, int hold) {
    if (hold) { *pending = *game; *ticks = 0; return 0; }
    if (mode != *pending) { *pending = mode; *ticks = 0; }
    else if (*ticks < FNV_LAYOUT_SETTLE) (*ticks)++;
    if (*ticks >= FNV_LAYOUT_SETTLE && mode != *game) { *game = mode; return 1; }
    return 0;
}
