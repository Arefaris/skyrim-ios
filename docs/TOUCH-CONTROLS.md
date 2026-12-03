# iPhone touch controls

The gameplay overlay has Fire, Aim, Interact, Jump, VATS and Pip-Boy. Movement
always floats: a new left-region touch establishes a new origin; releasing it
hides the stick and returns movement to neutral. Swipe the open right region
to look, or drag from Fire while firing. Background swipes cannot acquire Fire.

Aim defaults to toggle. Start on Aim and slide onto Fire to shoot while aiming;
lifting releases Fire and keeps toggle Aim active. Customize Controls offers
hold mode for melee blocking. Automatic weapon-type detection is not available,
so select that mode explicitly when needed.

Tap Pip-Boy for a normal press. Hold it for the local utility radial; this consumes
the gesture without sending a Pip-Boy/light hold to the game. Slide and release
on a sector to select it; the center and outside cancel. Weapons and More remain
open for a subsequent touch. Local radials and the editor do not pause the game.

The seven weapon directions use the game's existing hotkey assignments. Pure
D-pad Up stays reserved for changing ammunition. More includes holster/ready,
light, grab/drop, wait, pause and customization. Gameplay action bindings are
sampled from the game's current controller mapping.

## Customization and gyro

Choose **More → Customize Controls**. Select Gameplay or Pip-Boy, then a control
or region. Preview lets you drag it. Size, opacity, visibility and labels can be
changed independently. Movement/look regions, stick response, swipe sensitivity,
ADS multiplier, Fire-drag sensitivity and radial placement/order are adjustable.
Apply saves; Cancel restores the settings present when the editor opened.
Reset Selected and Reset Layout recover defaults. Hidden controls stay in the
selection list. Holding four fingers for 1.2 seconds recovers the editor even
if the Pip-Boy button has been hidden.

Gyro starts disabled when no preference exists. Its radial toggle and preferences
persist. The editor offers aiming-only or always-in-gameplay behavior, horizontal
and vertical sensitivity/inversion, and calibration/recentering. Keep the phone
still during calibration. Gyro and touch are combined before relative-count
quantization in Direct mode. Controller response combines them before stick
clamping and discards overflow rather than queuing unwanted rotation.

Settings use the versioned `FNVTouchControls.v5` preference and safe-area-relative
positions. They do not edit game INIs or saves.

## Move actions between Radial and More

Choose **Customize Controls → Utilities**. Each of the seven radial sectors and
six More entries has an action chooser. Choosing an action swaps it with the
selected slot, including across the two menus. You can put Holster, Light, Wait,
Pause or Customize Controls on the radial, or move Reload, Change Ammo, Camera,
Gyro and Weapons into More. Reorder either list the same way. Apply saves both
lists; Cancel restores both. **Reset Utilities** restores only utility assignments,
placement and hold timing.

The default radial is Reload, Crouch, Weapons, **Holster / Ready**, Camera View,
Gyro and More. Change Ammo is in More. Existing pre-v5 radial ordering is retained
with Holster replacing Change Ammo in its previous sector. Other control positions
and sensitivities are retained, and earlier preference versions remain available
for rollback.

More's navigation entry stays on the radial and can move between radial sectors.
Its popup always has Back. This keeps every action reachable while rearranging.
Hold durations and native gamepad bindings belong to the action and follow it
between menus. Gyro's visible state and the persistent Weapons submenu work from
either location. The Utilities tab's Preview shows the current radial and lets you
drag it into position without executing game actions.

## Classic swipe and gyro baseline

Direct swipe look defaults to the previous **Aim 3x** response: each UIKit point
produces three relative mouse counts. This retains the full distance of a fast
swipe instead of imposing the original game's controller turn-rate limit.
Movement, actions, menu controls and physical controllers continue to use XInput.
The four existing verified camera-only compatibility sites select the relative
path for touch; an active physical controller retains its original camera path.

Gyro defaults to a 3x camera/device rotation ratio before the game's own zoom.
Its counts are calibrated from the live original mouse sensitivity. The common
Look multiplier and the Aiming multiplier affect both swipe and gyro; per-axis
gyro multipliers extend to 20x. Existing custom gyro values, inversion, layouts
and controller calibration are preserved on migration. Old default smoothing is
removed; optional direction smoothing preserves distance and stops immediately.

Direct swipe can be disabled for controller-style response. Its calibration
controls are grouped separately. Touch camera motion has independent ownership;
menus, cancellation, backgrounding and controller takeover clear its pending
state and buffered events while retaining input from other sources.

## Context controls

### Standard controller fallback

**Double-tap with three fingers** anywhere on the game view to switch to a
standard XInput overlay. Repeat the gesture to return to the normal touch layout.
This works in gameplay, menus, utility wheels and the editor, even when custom
controls are hidden. In the editor it cancels uncommitted changes.

The fallback exposes both floating analog sticks, D-pad, A/B/X/Y, LT/RT, LB/RB,
L3/R3, Start and Back. These send raw controller inputs independently of menu
detection and gameplay remapping. Hold a button to hold its controller input;
release it to stop. The right stick is a held analog stick rather than swipe look.
Gyro and gameplay aim toggles are suspended. A visible Standard XInput label shows
the active mode. Menu changes and backgrounding retain that mode while releasing
old touch inputs. A cold launch starts with the normal layout.

Switching modes releases touch-owned buttons, both sticks and pending camera
motion. Saved layouts, sensitivity settings and physical-controller input are
preserved. The normal generic menu layout also exposes LT and RT for screens such
as the Vigor Tester that use additional controller navigation.

### Automatic layouts

Actual guest menu visibility selects the layout, including when a physical
controller opens a menu. Entering a menu releases touch-owned combat and camera
state before returning its first input snapshot. Existing fingers are quarantined
until a fresh touch. Physical-controller contributions have separate ownership.

**Which layout, and when it changes** (`onTick` in `ios/FNVGameplayTouchView.m`, once per display
tick). Five modes, from the game's own state: *frontend* while no world is up (intro videos, the main
menu, the load list, the load of a save), *gameplay* with a world and nothing holding input, *menu*
with a world and a menu holding input (the *journal* is a menu with one more bit), and *dialogue*
for a conversation, which holds no menu. The readings are `fnv_menu_depth()` (the game's count of
menus holding input), `fnv_world_loaded()` (a world is up: the game's flag, or draws a frame
holding at 100 or more for 0.1 s, `world_state.h`), `fnv_journal_open()` and `fnv_dialogue_open()`.
A mode has to hold for 3 display ticks (50 ms) before the overlay acts on it (`fnv_layout_settle()`
in `load_screen.h`), so that a bit the game sets for a moment part-way through a frame changes
nothing.

**A load between locations is not a menu.** A loading screen holds input, so the menu count is above
0 for the whole of one, and the overlay used to swap to the menu layout for it, show the dialogue
layout in the last hitch (the dialogue byte reads 1 there), and swap back: three changes under the
player's thumbs per doorway. `fnv_load_screen()` now says when what holds input is a load, and the
layout then stays exactly as it was. The signal is the draw count, which tells a load from a menu
over a world (a loading screen draws 36 a frame, 29-45 in every log; a menu over a world draws what
the world does behind it, the journal 1,667-1,713 and the console 847, the rest not measured) and
which `world_state.h` already used: a change in the menu count is
believed only once the world has been drawn, for 4 presented frames and 100 ms in a row, since the
count last changed. The count leads the draws at the start of a load, by the one hitch frame (190-360
ms on the device) that still presents the world, and trails them at the end, by the last hitch
(140-430 ms) that still presents the loading screen; the rule holds across both, at both ends, and
gives up after 15 s so that a menu which draws no world is not held for ever. Everything is in
`upstream/recomp/host/load_screen.h`, with the logs it comes from, and tested by
`tests/world_state_test.py`. What it costs: every menu is believed about 0.1 s after it opens, so its
layout arrives that much later than the 50 ms settle alone; and a menu that draws under 100 a frame
(nothing measured does; the map, the skill screen and the race menu are the ones not yet measured)
keeps the previous layout for 15 s before it gets its own, which on a new game would be the race
menu without its L, R and X.

The overlay's own lines in `Documents/fnv.log` say what it did. During a load from play, these
appear and the layout lines do not:

```
[overlay] f=2949 load screen: 36 draws a frame (< 100) with menu depth 1, layout held
[overlay] f=3071 load screen over after 4.1 s: a world drawn for 4 frames and 0.1 s again, layout released (menu depth 0, 2033 draws a frame)
```

and no `menu layout`, `dialogue layout` or `gameplay layout` line between them. A `load screen held
15.0 s and no world drawn (N draws a frame ...)` line means a menu drew N under 100: if N is above the
loading screen's 45, `FNV_LOAD_DRAWS` set above 45 and at or below N in `fnv.env` takes it for a
world, and `FNV_LOAD_HOLD_FRAMES=0` turns the hold off (the old behaviour in the same binary). `FNV_LOAD_HOLD_MS` and `FNV_LOAD_MAX_MS` set the 100 ms and the 15 s.

| Context | Inputs |
| --- | --- |
| Pip-Boy | LT/RT previous/next section; navigation, A confirm/use, B back/close, X/Y item actions |
| VATS | Left stick body parts; right stick targets; RT queue, A confirm, B cancel, X/Y special actions |
| Lockpick | Left horizontal axis pin angle; right horizontal axis cylinder; X force, B exit |
| Hacking/terminal | Direction buttons, A select, B exit |

On Local and World Map pages, the right region is a floating **map pan stick**:
touch it, drag from that origin, and hold to keep moving the map. Release to stop.
The left region is vertical-only zoom; dragging sideways cannot switch Data tabs.
The on-screen Zoom + / Zoom − buttons send native RB / LB. Previous/Next Tab uses
D-pad left/right to cycle Local Map, World Map, Quests, Notes and Radio.

Use **Select / Travel** on a highlighted discovered World Map destination, then
confirm with a fresh Confirm press. Back cancels. The original game's fast-travel
restrictions still apply. Place Marker sends X. The fast-travel confirmation takes
priority over the map context and releases both sticks before accepting new input.
Stats/Items and the other Data pages keep normal Pip-Boy navigation and section controls.

Landscape changes, backgrounding, cancellation, modal transitions and controller
takeover clear this overlay's transient inputs. Maximum-turn-rate, dead-zone and
response calibration account for the game's controller camera behavior; actual
touch and gyro feel still needs a phone test.

## System keyboard

Skyrim has three places that take typed text: the console, an item rename, and the race menu's
name box at the end of character creation (X for Done, Ok on "Finish and name your character?",
and the box opens). The iOS keyboard comes up by itself for each of them and goes away when the
field does. It does not come up for anything else, and not in play.

The signal is the game's own count of open text fields (`fnv_text_input_wanted()`,
`upstream/recomp/host/input.c`), which those three raise and no other menu does, so the inventory,
the map and the journal leave the keyboard alone. It is not "a menu is open", and it is not "the
game read the keyboard": Skyrim does that every frame, in play too.

**A third finger landing on the glass** while two are down (there is no hold: it acts the moment
the third touch begins) raises the keyboard by hand, and the same again puts it away. It does not
depend on the signal, so it is there for a field the game does not count and for the signal being
wrong. In play it is also what the stick, the camera and one button make, so a fight can trigger
it; that is as it was before the automatic keyboard, and has not been changed. The automatic keyboard acts only when a field opens or closes, never in
between: a keyboard put away by hand stays away until the next field, and one raised by hand is
taken down only when a field closes or by another tap.

Typed characters are fed to the game as the DirectInput keys a hardware keyboard would press, with
Shift held for a capital, so what the field receives is what a PC would send it. Return accepts;
the on-screen keyboard's delete key is Backspace.

With the on-screen controls set to Never the overlay is hidden and cannot take the keyboard, by hand
or automatically -- stated as how a hidden text field behaves in UIKit, not tested here. The
overlay says so in `fnv.log` ("could not take the keyboard") when a field opens and it cannot.

## Validation boundary

`tests/touch_controls_test.py` runs production input ownership and gesture/math
policy; `tests/input_display_test.py` exercises the actual XInput shim with native
menu-memory and binding fixtures. These do not establish UIKit, sensor or physical
controller acceptance. Apple compilation, screenshots and phone checks are tracked
in the project work-order receipts and must be reported separately.
