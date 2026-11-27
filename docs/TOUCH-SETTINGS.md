# Settings screen and layout editor

Code: `ios/FNVSettings.*` (model), `ios/FNVSettingsViewController.*` (screen),
`ios/FNVLayoutStore.*` (override layer and the shared placement resolver),
`ios/FNVLayoutEditorController.*` (editor), `ios/FNVSettingsCoordinator.m` (the button, the
glue). Tests: `tests/ios_layout_test.py`.

## Opening it

A **Settings** button, top right, appears only while the game is in a menu or on the main
menu (the overlay's own game-driven state, `-isMenuOpen`). It is never on screen in play, so
it cannot be hit in a fight. Press Menu in play to open the Tween menu and it is there. It
stays available when the on-screen controls are set to Never.

Not a gesture: three fingers is the keyboard's, more fingers collide with a real fight
(stick, camera, attack and block are four contacts already), and a gesture cannot be found
by someone who has not read this.

## What takes effect when

| setting | when | why |
|---|---|---|
| upscaler, anti-aliasing | immediately | `d3d_backend_present_impl` reads both every frame |
| render scale | next launch | the guest creates its D3D9 device once, at the size Skyrim reads from `iSize W`/`iSize H` in `SkyrimPrefs.ini`. `FNVSettingsConfigureDisplay` writes those before the guest starts |
| control size, opacity, camera sensitivity, stick radius, visibility | immediately | properties on the overlay |

At 100% render scale the picture is already output-sized, the renderer skips the upscaler,
and the upscaler setting does nothing; the screen says so.

Before this work the iOS app never wrote `iSize W/H` (the macOS launcher does), so the 65%
it configured reached the output size but not the guest's own resolution. The first launch
after this change rewrites those two keys; a one-time backup is kept beside the file as
`SkyrimPrefs.ini.before-ios-settings`.

## On-screen controls: Always / Automatic / Never

Never hides the overlay and it stops taking touches. Automatic means "unless a gamepad is
connected" and reads `fnv_pad_connected()`. Nothing on iOS calls `fnv_pad_physical_state`
yet, so that is always 0 and **Automatic currently behaves like Always**; the screen says
so. When the GameController wiring lands Automatic starts working with no change here; flip
`FNVSettingsControllerDetectionWired` so the wording follows.

With the overlay hidden the three-finger keyboard gesture is gone too (it lives on the
overlay). A hardware keyboard is unaffected.

## Layout overrides

`kFNVControls` stays the source of truth. Overrides are a separate dictionary in
`NSUserDefaults` (`fnv.layout.overrides.v1`), keyed by control `id`, holding only what
differs: `x`/`y` (centre as a fraction of the safe area), `size` (multiplier on the table's
radius), `hidePlay`/`hideMenu`. Reset removes entries; an entry equal to the defaults is
deleted rather than stored.

* **Position is a fraction of the safe area**, not points from a corner. The table's offsets
  are tuned for one iPad; the same points put controls off a smaller Mac window, and a
  fraction survives rotation (the safe-area insets swap sides) and any screen size. The
  resolver also clamps every control inside the safe area, which fixes a latent problem:
  at control size 1.6 on an 11-inch iPad, Journal, Menu and View were placed above the top
  edge by the table's own 650 pt offset.
* **`fx`/`fy` controls (the journal's L and R) cannot be moved.** They exist to sit beside
  glyphs the game draws at fixed fractions of its picture. They can be resized (0.7 to 1.4x,
  about their own centre) and hidden.
* **Controls the main menu shows cannot be hidden** (Interact/Accept and Menu/Back): they
  are the only way through the intro and out of the menu's sub-screens.
* **Two layouts, shared controls.** Gameplay and Menus are different sets. A control in both
  (Interact/Accept, Menu/Back, Journal) has one position and size: it is the same thumb target
  either side of a menu opening. Hiding is per layout.
