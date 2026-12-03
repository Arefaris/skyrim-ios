# Touch controls for Skyrim on iPad — the design

## The central problem: the camera against the buttons

In Diablo Immortal the camera is isometric and does not rotate, so the whole right half of the
screen can be given to buttons. In Skyrim the camera rotates constantly, and that changes
everything.

[Microsoft's guide to touch layouts](https://learn.microsoft.com/en-us/gaming/gdk/docs/features/common/game-streaming/building-touch-layouts/game-streaming-tak-designers-guide?view=gdk-2604)
names exactly this trap: the attack button must not sit at the edge of the screen, because the
player is then **left with no room to swipe** -- the thumb runs into the button and the camera
stops turning. Their recommendation is to move combat buttons towards the centre and leave the
edge free.

From the same guide: **the preferred way to drive the camera is the gyroscope**, because it frees
the right thumb entirely. A swipe, or a right stick, is the fallback.

And a third point, which matters for the implementation as it stands: the camera must not be built
on drag deltas. The finger stops, the deltas stop, the camera stops -- while the player is still
holding the finger out and waiting for the turn. The correct model is **continuous**: the deflection
holds for as long as the finger is held away from where it touched down. What exists today is
deltas with a 60 ms hold, and that has to be rebuilt.

## The proposed layout

```
┌──────────────────────────────────────────────────────────────┐
│ [compass, health — the game's own interface]                 │
│                                                              │
│              CAMERA AREA (swipe anywhere except              │
│              on an active element)                           │
│                                                              │
│                                       [shout]  [magic]       │
│                                  [block]    ⬤ ATTACK         │
│   ◎ movement                       [jump]  [favourites]      │
│   (floating)                 [sneak]  [activate]             │
└──────────────────────────────────────────────────────────────┘
```

**The left thumb moves.** A floating stick: it appears wherever the thumb touches the left half.
Diablo Immortal does this, and for movement it is plainly better than a fixed one.

**The right thumb has two jobs.** The large attack button (⬤, about 90 pt across) does not sit in
the corner but about 110 pt in from the right edge -- exactly as Microsoft recommends, so that room
is left for a camera swipe. Smaller 56 pt buttons arc around it.

**The free area above and to the right of the arc is the camera.** A swipe anywhere without an
active element rotates it. The buttons act as islands: a touch on a button does not begin a camera
turn, a touch beside one does.

**Drag-from-attack.** Holding attack and dragging turns the camera without releasing the blow. The
gesture already exists in the original FNV layer and matters in Skyrim: without it you cannot
strike and turn at the same time.

## A contextual main button

The large button changes with the state of the game:

| State | Button |
|---|---|
| ordinary | attack with the right hand |
| something is there to interact with | activate (talk, open, pick up) |
| a menu or dialogue is open | confirm |
| a video is playing | skip |

Technically this comes from the game's own state: Skyrim shows its activation prompt when the
crosshair is on an object. What has to be found is where that state is visible to the host layer.

## The gyroscope

Worth having as an option: by Microsoft's recommendation it is the best way to drive a camera on a
touch device. The FNV layer mentions a gyroscope in its documentation but has none in its code, so
this is written from scratch through CoreMotion. Modes: off, only while blocking or aiming, always.

## Settings

A settings screen over the game. **This proposed a gesture to open it; what was built is a button**
-- a Settings pill shown only while the game is in a menu, because a gesture is invisible and collides
with a fight, and the four-finger hold named here belonged to the original project and never existed in
this app. The overlay has no gestures at all (WORK-PLAN item 11).

**Controls:** button size, opacity, position (by dragging), the stick's radius and zone, camera
sensitivity per axis, inversion, dead zone, gyroscope mode, show or hide individual buttons.

**Graphics:** render scale (65% today), the upscaler (MetalFX or bilinear), anti-aliasing, shadow
quality, draw distance, `iTexMipMapSkip` -- the things currently edited by hand in the INI.

Everything is stored in `NSUserDefaults` and applied without a restart, except the render scale.

## The order to do this in

1. The continuous camera model instead of deltas -- a fix, not an improvement.
2. The layout: a large contextual button and an arc of small ones, held off the edge.
3. Control settings (size, position, opacity, sensitivity).
4. Graphics settings.
5. The gyroscope.

---

# Touch across the whole interface: menus, inventory, skills

The goal: put a finger on the list entry itself instead of walking to it with arrows.

## Why this is not just "add a handler"

Skyrim's menus behave differently depending on `bGamepadEnable`:

| `bGamepadEnable` | Menu behaviour | Input |
|---|---|---|
| `1` (what we run) | console style: a highlighted entry | D-pad and A/B |
| `0` | a mouse cursor | mouse and keyboard |

So **touching an entry directly is only possible in the second mode** -- in the first the engine has
no notion of a pointer coordinate inside a menu at all, only an index of what is highlighted.

## Four routes, of which two are real

**A. Move to mouse and keyboard entirely.** Set `bGamepadEnable=0`, drive the cursor with a finger,
tap as click.
*For:* the menus become genuinely touch-driven, inventory, skills, map and dialogue included.
*Against:* gameplay moves to the keyboard too, and all of the input has to be shifted from XInput to
scan codes.
*What it actually costs is less than it looks:* `fnv_move` already has a branch that synthesises
WASD for the non-analogue mode, and the key table can be obtained the same way the gamepad one was
-- from `interface/controls/pc/controlmap.txt` in the same BSA. The camera would have to move from
the right stick to relative mouse motion.

**B. Switch the mode on the fly.** Gamepad in combat, mouse in menus.
*Against:* the engine reads the setting at initialisation and has no provision for re-reading it.
Most likely impossible without patching memory.

**C. Turn a tap into arrow presses.** Work out how many times to press "down" to reach the entry.
*Against:* it needs the current highlight index, which means reading the game's state -- the very
thing `fnv_sample_game_context()` stubs out.

**D. Absolute cursor positioning by "slamming".** Drive the cursor into a corner with an enormous
delta, then move it by an exact amount.
*Against:* only works if a menu cursor exists at all, which requires A first.

## The proposed order

1. Pull `interface/controls/pc/controlmap.txt` out of the BSA -- learn the exact keys, as was
   already done for the gamepad.
2. Prototype mode A in a separate build: `bGamepadEnable=0`, cursor from the finger, tap as click.
   Confirm the menus really do respond to a cursor.
3. If they do, move combat input to scan codes and the camera to mouse deltas.
4. Gestures on top: drag to scroll lists, double tap for "take all", swipe to change inventory tabs.

Step 2 is cheap and answers the central question. Until it is done, the rest is supposition.

---

# A physical gamepad, and turning touch off

## Where this stands: the gamepad does not work at all

The receiving half is in place -- `fnv_pad_physical_state()` and `fnv_pad_connected()` were carried
over from the macOS layer, and `fnv_pad_snapshot()` mixes physical input with touch so that the
sticks override a finger only when they are actually deflected. But **nothing calls them**: the
`GameController` framework is not wired into the iOS layer by a single line, so a connected gamepad
does nothing today.

Everything needed is written in `macos/FNVApp.m`: walking `GCController.controllers`,
`startWirelessControllerDiscoveryWithCompletionHandler:`, and the
`GCControllerDidConnectNotification` / `GCControllerDidDisconnectNotification` notifications.

## What to do

1. Carry the `GameController` work over from the macOS layer and add the framework to the link.
2. Poll `GCExtendedGamepad` every frame in the same `CADisplayLink` tick that already forwards the
   camera deflection, and hand the state to `fnv_pad_physical_state()`.
3. An **"On-screen controls"** setting with three values:
   - *Always* -- as it is now;
   - *Never* -- the overlay is hidden, play with the gamepad only;
   - *Automatically* (the default) -- the overlay disappears when a gamepad connects and comes back
     when it disconnects.

The third should be the default: it asks the player to remember nothing, and connection and
disconnection already arrive as notifications.

What has to be hidden is the drawing and the hit testing, not movement and the camera: with a
gamepad those are filled by `fnv_pad_physical_state()`, and `fnv_analog_enabled()` already returns
`analog || connected`, so the analogue mode turns itself on.
