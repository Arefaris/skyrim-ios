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

// The overlay thins out when the weapon is away, which is most of the time spent exploring;
// that is driven by the Weapon button, which the overlay owns. Menu mode is driven by the
// game itself: fnv_menu_depth() reads Skyrim's own count of menus holding input, so the
// overlay swaps to the menu set on the exact frame a menu opens and back when it closes.
enum {
    FNVModeSheathed = 1,
    FNVModeDrawn    = 2,
    FNVModeMenu     = 4,   // a menu is open over a loaded game
    FNVModeFrontend = 8,   // intro videos, main menu, the load that follows: no world yet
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
} FNVControl;

static const FNVControl kFNVControls[] = {
    // --- the primary action, everywhere -------------------------------------------------------
    // Attack with the weapon out, Interact with it away, Accept inside a menu. Skyrim's own
    // Menu Mode bindings make A the Accept key, so this is the same button throughout. It is
    // the frontend's Accept: on the main menu the stick moves the selection and this takes it,
    // and during the intro videos it skips them. Journal and the tab arrows have nothing to act
    // on before a world is loaded, so those two are the only things hidden there.
    { "primary", "Interact", FNVControlPrimary,      0,      58, 190, 150, 1, FNVModeAlways },

    // --- gameplay only ----------------------------------------------------------------------
    { "weapon",  "Draw",     FNVControlButton, 0x4000,       40, 326, 120, 0, FNVModePlay },
    { "jump",    "Jump",     FNVControlButton, 0x8000,       36, 190, 300, 0, FNVModePlay },
    { "sneak",   "Sneak",    FNVControlButton, 0x0040,       36, 326, 262, 0, FNVModePlay },
    { "pov",     "View",     FNVControlButton, 0x0080,       26, 356, 650, 0, FNVModePlay },

    // --- combat only --------------------------------------------------------------------------
    { "block",   "Block",    FNVControlTriggerLeft,  0,      44, 438, 212, 1, FNVModeDrawn },
    { "shout",   "Shout",    FNVControlButton, 0x0200,       36, 452,  80, 0, FNVModeDrawn },
    { "sprint",  "Sprint",   FNVControlButton, 0x0100,       30, 560,  80, 0, FNVModeDrawn },

    // --- menu only ----------------------------------------------------------------------------
    // Menus switch their top-level tabs with LT and RT. A menu header draws those two glyphs
    // itself, at the far ends of the tab row -- measured from the journal, at 15.4% and 85.1%
    // of the width and 9.4% of the height -- so each arrow sits just outside its own glyph,
    // and the player reads the pair as one control. Fractions, not fixed offsets, so they keep
    // that alignment on any screen. The left stick already drives list and sub-tab navigation,
    // so there is no d-pad: it would only duplicate the stick. Both appear when a menu opens
    // and vanish when it closes.
    { "tabl",    "\u25C0",   FNVControlTriggerLeft,  0,      28, 0, 0, 0, FNVModeMenu, 0.106f, 0.094f },
    { "tabr",    "\u25B6",   FNVControlTriggerRight, 0,      28, 0, 0, 0, FNVModeMenu, 0.899f, 0.094f },

    // --- both: open a menu, and close it again ------------------------------------------------
    // Journal is Start, which both opens and closes the journal; it needs a loaded game, so it
    // is hidden on the main menu. Menu is B: Skyrim's Tween menu in play, its Cancel key inside
    // a menu, and the way back out of the main menu's own sub-screens -- Load, Credits, the
    // quit confirmation -- so it has to be there in the frontend too, reading "Back".
    { "journal", "Journal",  FNVControlButton, 0x0010,       30, 180, 650, 0, FNVModeInGame },
    { "stats",   "Menu",     FNVControlButton, 0x2000,       30, 268, 650, 0, FNVModeAlways },
};
#define kFNVControlCount (sizeof(kFNVControls) / sizeof(kFNVControls[0]))
