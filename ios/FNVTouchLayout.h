#pragma once
#include <stdint.h>

// Skyrim's own gamepad bindings, read from interface/controls/360/controlmap.txt inside
// Skyrim - Interface.bsa.
//
//   LT 0x0009 Left Attack/Block      RT 0x000a Right Attack/Block
//   A  0x1000 Activate / Accept      X  0x4000 Ready Weapon
//   B  0x2000 Tween Menu / Cancel    Y  0x8000 Jump
//   LB 0x0100 Sprint                 RB 0x0200 Shout
//   L3 0x0040 Sneak                  R3 0x0080 Toggle POV
//   Start 0x0010 Journal             Back 0x0020 Wait
//   D-pad up/down 0x0001/0x0002 Favorites, left/right 0x0004/0x0008 Hotkey 1/2
//
// The same file's Menu Mode section binds the LEFT STICK to menu navigation, with A as Accept
// and B as Cancel. Menus therefore need no d-pad on screen: the movement stick already drives
// them, and Interact and Stats double as Accept and Cancel.

typedef enum {
    FNVControlButton = 0,
    FNVControlTriggerLeft,
    FNVControlTriggerRight,
    FNVControlPrimary,        // Attack when the weapon is out, Interact when it is away
    FNVControlDPad,           // one disc, four directions, slide between them
} FNVControlKind;

// A conversation gets a set of its own, and it is two buttons: the one that picks a reply and
// the one that ends it. Everything else -- jump, sneak, the weapon, the journal -- does nothing
// while an NPC is talking, and a row of dead buttons over somebody's face is worse than no
// buttons. The game agrees: its own prompt in that screen is "Exit" and nothing more.
//
// The overlay thins out when the weapon is away, which is most of the time spent exploring;
// that is driven by the Weapon button, which the overlay owns. Menu mode is driven by the
// game itself: fnv_menu_depth() reads Skyrim's own count of menus holding input, so the
// overlay swaps to the menu set on the exact frame a menu opens and back when it closes.
enum {
    FNVModeSheathed = 1,
    FNVModeDrawn    = 2,
    FNVModeMenu     = 4,   // a menu is open over a loaded game
    FNVModeFrontend = 8,   // intro videos, main menu, the load that follows: no world yet
    FNVModeJournal  = 16,  // that menu is the journal, the only one with LT/RT tabs
    FNVModeDialogue = 32,  // talking to somebody: no menu is open, but nothing else works
    FNVModePlay     = FNVModeSheathed | FNVModeDrawn,   // any time a menu is not up
    FNVModeInGame   = FNVModePlay | FNVModeMenu,        // a world is loaded, menu or not
    FNVModeAlways   = FNVModeInGame | FNVModeFrontend,
};

typedef struct {
    const char *id;
    const char *label;
    FNVControlKind kind;
    uint16_t mask;
    float radius;
    float ax, ay;             // points from the bottom-right of the safe area
    int camera_drag;
    uint8_t modes;
    // Controls that have to line up with something the game itself draws are placed as a
    // fraction of the view instead, measured from the top-left, so they stay on their mark at
    // any resolution. Zero means "use ax/ay".
    float fx, fy;
    // Sprint latches: a tap turns it on and the next tap turns it off. Holding a finger on a
    // button for a long sprint costs a finger that the camera needs.
    uint8_t toggle;
} FNVControl;

static const FNVControl kFNVControls[] = {
    // --- the primary action, everywhere -------------------------------------------------------
    // Right hand: attack with the weapon out, Interact with it away, Accept inside a menu.
    // Skyrim's own Menu Mode bindings make A the Accept key, so this is the same button
    // throughout. It is the frontend's Accept too: on the main menu the stick moves the
    // selection and this takes it, and during the intro videos it skips them. Journal and the
    // tab arrows have nothing to act on before a world is loaded, so those two are the only
    // things hidden there.
    { "primary", "Interact", FNVControlPrimary,      0,      58, 190, 150, 1, FNVModeAlways | FNVModeDialogue },

    // --- left hand, always out ------------------------------------------------------------------
    // LT is not "block": it is whatever is in the left hand. A shield or a two-hander blocks,
    // a spell casts, a one-hander swings. So the label follows the hand, and the button is up
    // the whole time rather than only with a weapon drawn -- a spell in the left hand is just
    // as useful with the right hand empty. It takes the slot the Draw button used to have,
    // which is the easiest reach after the primary.
    { "lhand",   "LHand",    FNVControlTriggerLeft,  0,      44, 326, 120, 1, FNVModePlay },

    // --- gameplay only ----------------------------------------------------------------------
    { "weapon",  "Draw",     FNVControlButton, 0x4000,       36, 438, 212, 0, FNVModePlay },
    { "jump",    "Jump",     FNVControlButton, 0x8000,       36, 190, 300, 0, FNVModePlay },
    { "sneak",   "Sneak",    FNVControlButton, 0x0040,       36, 326, 262, 0, FNVModePlay },
    { "pov",     "View",     FNVControlButton, 0x0080,       26, 356, 650, 0, FNVModePlay },

    // --- combat only --------------------------------------------------------------------------
    { "shout",   "Shout",    FNVControlButton, 0x0200,       36, 452,  80, 0, FNVModeDrawn },
    { "sprint",  "Sprint",   FNVControlButton, 0x0100,       30, 560,  80, 0, FNVModeDrawn, 0, 0, 1 },

    // --- menu only ----------------------------------------------------------------------------
    // Only the journal has top-level tabs, so these two are the only controls keyed to a
    // particular menu rather than to menus in general: in the Tween menu and the skill tree
    // there is nothing for LT and RT to switch, and a button that does nothing is worse than
    // no button. Menus switch their top-level tabs with LT and RT, and a menu header draws those two
    // glyphs itself at the far ends of the tab row, so each button sits just outside its own
    // glyph and the pair reads as one control. The fractions are of the game's picture, not of
    // the view -- the picture is letterboxed inside the view when the two differ in shape --
    // and they were measured off a journal capture: the glyphs land at 15.4% and 85.1% across
    // and 9.4% down. They say L and R rather than arrows, to match the glyphs they
    // stand next to. The left stick already drives list and sub-tab navigation, so there is no
    // d-pad: it would only duplicate the stick.
    { "tabl",    "L",        FNVControlTriggerLeft,  0,      28, 0, 0, 0, FNVModeJournal, 0.106f, 0.094f },
    { "tabr",    "R",        FNVControlTriggerRight, 0,      28, 0, 0, 0, FNVModeJournal, 0.899f, 0.094f },

    // --- both: open a menu, and close it again ------------------------------------------------
    // Journal is Start, which both opens and closes the journal; it needs a loaded game, so it
    // is hidden on the main menu. Menu is B: Skyrim's Tween menu in play, its Cancel key inside
    // a menu, and the way back out of the main menu's own sub-screens -- Load, Credits, the
    // quit confirmation -- so it has to be there in the frontend too, reading "Back".
    { "journal", "Journal",  FNVControlButton, 0x0010,       30, 180, 650, 0, FNVModeInGame },
    { "stats",   "Menu",     FNVControlButton, 0x2000,       30, 268, 650, 0, FNVModeAlways | FNVModeDialogue },
};
#define kFNVControlCount (sizeof(kFNVControls) / sizeof(kFNVControls[0]))
