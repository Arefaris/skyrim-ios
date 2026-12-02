#pragma once
// Whether a world is up, as the touch overlay has to know it. Kept apart from input.c, and free of
// any guest access, so that a test can feed it a recorded sequence of readings.
//
// The game's own flag for this (guest 0x012de6b4) was taken for "a save has finished loading" and
// is not. Twelve device logs under build/capture-ios were captured with it probed; ten of them get
// through the load (the other two never leave the loading screen). In all ten the menu count
// returns to 0 at frame 1606-1622 and the world is drawn -- from about 35 draws a frame to 800-1,000,
// at 60 fps within a few seconds -- while the flag still reads 0. It rises on its own 616 to 951 frames later
// (10.3 to 16.4 s) in six of them; in the other four it had not risen after 23 s and rose with the
// scripted `coc` teleport, which is the next load -- on the frame its loading menu opened in two
// runs, 66 and 75 frames later in the other two. The overlay was keyed to it, so it kept the
// frontend layout through all of that.
//
// What does not wait for the flag is the menu count. The main menu holds it at 1 (2 for a moment
// at frame 268) from the first frame to the load; a world with nothing open holds it at 0 for as
// long as the player likes. So a world is taken to be up once the count has read 0 continuously
// for hold_ms, provided it has been above 0 at some point since launch. That proviso is what keeps
// boot out: before the first menu exists the count reads 0 as well (the overlay's first reading
// in every log is 0, ahead of the first Present).
//
// What this does not rule out is the case the flag was introduced for: the count dipping to 0 for
// a frame or two while the main menu is built. hold_ms is some forty times that. No log shows such
// a dip -- the count is 1 from frame 1 -- so its length is the previous author's word, not ours.
// Also unverified: leaving a world for the main menu before the flag has ever risen would leave
// the world assumed, and the main menu would then get the menu layout rather than the frontend one.
// While the flag reads 1 it is the answer; falling back to 0 means no world, as before, and the
// assumption has to be earned again by another hold_ms of the count at 0.

#include <stdint.h>

typedef struct {
    int saw_menu;            // the menu count has been above 0 since launch: the game is past booting
    int zero;                // the count has read 0 since zero_since
    uint64_t zero_since;
    int last_flag;           // the flag as of the previous readable step
    int inferred;            // a world has been assumed while the flag still read 0
    int quiet;               // saw_menu and the count at 0 with the flag clear, since quiet_since
    uint64_t quiet_since;    // when the count first reached 0 that way: what the flag's lag is measured from
    // What the last step did, for the caller to log; every step clears them first.
    int ev_inferred;         // the world was assumed on this step
    int ev_rose;             // the flag went 0 -> 1 on this step ...
    int ev_rose_assumed;     // ... after the world had already been assumed
    int ev_lag_known;        // ... and quiet_since was set, so ev_lag_ms means something
    uint64_t ev_lag_ms;      // ... this long after the count reached 0
} FNVWorldState;

// depth is the menu count and flag the game's world flag, each -1 when unreadable. Returns 1 when
// a world is up, 0 when not, and -1 when either reading is unreadable, in which case the caller
// keeps whatever it was showing; an unreadable step also restarts the clock on a run of zeros.
// hold_ms of 0 turns the inference off, which is the flag alone.
static inline int fnv_world_step(FNVWorldState *s, int depth, int flag, uint64_t now_ms, uint32_t hold_ms) {
    s->ev_inferred = s->ev_rose = s->ev_rose_assumed = s->ev_lag_known = 0;
    s->ev_lag_ms = 0;
    if (depth < 0 || flag < 0) { s->zero = 0; return -1; }
    if (depth > 0) { s->saw_menu = 1; s->zero = 0; }
    else if (!s->zero) { s->zero = 1; s->zero_since = now_ms; }
    if (flag) {
        if (!s->last_flag) {
            s->ev_rose = 1;
            s->ev_rose_assumed = s->inferred;
            if (s->quiet) { s->ev_lag_known = 1; s->ev_lag_ms = now_ms - s->quiet_since; }
        }
        s->last_flag = 1; s->inferred = 0; s->quiet = 0;
        return 1;
    }
    s->last_flag = 0;
    if (s->saw_menu && s->zero && !s->quiet) { s->quiet = 1; s->quiet_since = s->zero_since; }
    if (!s->inferred && hold_ms && s->saw_menu && s->zero && now_ms - s->zero_since >= hold_ms) {
        s->inferred = 1; s->ev_inferred = 1;
    }
    return s->inferred;
}
