#pragma once
// When the system keyboard goes up and down, as a function of what the game reports. Kept apart
// from the view, and free of UIKit and of any guest access, so a test can feed it a recorded
// sequence of readings (tests/text_entry_test.c does).
//
// The reading is fnv_text_input_wanted() in the host: 1 while any text field is open, 0 while
// none is, -1 when it cannot be read. It is the game's own counter, not a guess from which menu is
// up, so it is 1 for the console, an item rename and the race menu's name box and for nothing
// else -- the inventory, the map and the journal leave it at 0, which is the whole point.
//
// What the keyboard does with it is three rules, and each is there for a reason:
//
//   * It follows the reading's EDGES, not its level. Rising raises the keyboard, falling puts it
//     away, and in between it does nothing. The reason is the player's own dismiss key: iPadOS
//     lets them put the keyboard away with the key on it while the field is still open, and the
//     reading stays at 1 for as long as the field does (the recorded run: the whole of the
//     console's window). A rule that followed the level would put the keyboard back within three
//     ticks, every time, and a keyboard that cannot be dismissed is worse than one that has to be
//     asked for again by the next field. So a keyboard put away by hand stays away until then.
//     It also means the rule never acts on the keyboard's state by itself: a keyboard that is up
//     with no field open -- put there by something other than this rule, which nothing in this
//     app does today, but iPadOS has its own ideas about focus -- is left alone, because nothing
//     the game reported has changed. The rule is a function of what the game says, and does not
//     enforce a view of where the keyboard ought to be.
//     If the reading is stuck at 1 the keyboard comes up once, can be put away, and stays away;
//     if it is stuck at 0 it never comes up on its own and nothing on the glass brings it up
//     (there used to be a three-finger tap for that; it fired on any third touch, in a fight
//     too, and is gone), which for a hardware keyboard does not matter.
//   * A reading has to hold for FNV_TEXT_ENTRY_HOLD ticks before it counts. This is a guard, not
//     something the recorded run needed: its counter never blipped. But the game writes the byte
//     from its own thread while the overlay reads it from the display link, the journal bit next
//     door does flicker (FNVGameplayTouchView.m, onTick), and a keyboard that flashed up for a
//     frame over a fight would be worse than none. Three ticks at 60 Hz is 50 ms, the figure the
//     layout switch uses for the same reason.
//   * An unreadable reading (-1: the guest is not mapped yet, or the pointer is not what it
//     should be) changes nothing, and does not count towards a hold either way.
//
// The caller tells it whether the keyboard is up, because only the view knows: iPadOS lets the
// player put it away with its own key, and a hardware keyboard keeps it from showing at all.

#define FNV_TEXT_ENTRY_HOLD 3

typedef enum {
    FNVTextKeep = 0,   // leave the keyboard as it is
    FNVTextRaise,      // a field has opened: bring the keyboard up
    FNVTextLower,      // the field has closed: put it away
} FNVTextAction;

typedef struct {
    int shown;         // the reading the keyboard is following: 0 no field, 1 a field is open
    int cand;          // the reading being counted towards replacing it
    int run;           // how many readable ticks in a row `cand` has been seen
} FNVTextEntry;

static inline FNVTextAction fnv_text_entry_step(FNVTextEntry *s, int wanted, int keyboard_up) {
    if (wanted < 0) return FNVTextKeep;
    wanted = wanted ? 1 : 0;
    if (wanted != s->cand) { s->cand = wanted; s->run = 1; }
    else if (s->run < FNV_TEXT_ENTRY_HOLD) s->run++;
    if (s->run < FNV_TEXT_ENTRY_HOLD || s->cand == s->shown) return FNVTextKeep;
    s->shown = s->cand;
    if (s->shown) return keyboard_up ? FNVTextKeep : FNVTextRaise;
    return keyboard_up ? FNVTextLower : FNVTextKeep;
}

// The view could not become first responder (hidden, or the app not active), so the keyboard did
// not come up for a field that is still open. Forget that it was raised, and the next hold of the
// reading raises it again.
static inline void fnv_text_entry_raise_failed(FNVTextEntry *s) {
    s->shown = 0; s->cand = 0; s->run = 0;
}
