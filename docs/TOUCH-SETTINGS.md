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
`NSUserDefaults` (`fnv.layout.overrides.v2`), keyed by control `id` and then by layout
(`play`, `menu`), holding only what differs: `x`/`y` (centre as a fraction of the safe area),
`size` (multiplier on the table's radius), `hide`. Reset removes entries; an entry equal to
the defaults is deleted rather than stored, at either level.

`v1` kept one position and size per control, shared by both layouts, with only `hidePlay`/
`hideMenu` apart. It is read once if it is the only key present, folded into both layouts, and
removed, so a player who had already arranged their controls keeps them exactly where they
were.

* **Position is a fraction of the safe area**, not points from a corner. The table's offsets
  are tuned for one iPad; the same points put controls off a smaller Mac window, and a
  fraction survives rotation (the safe-area insets swap sides) and any screen size. The
  resolver also clamps every control inside the safe area, which fixes a latent problem:
  at control size 1.6 on an 11-inch iPad, Journal, Menu and View were placed above the top
  edge by the table's own 650 pt offset.
* **`fx`/`fy` controls (the L and R tab buttons) start on the game's own glyphs.** While they
  have no stored position they are placed at a fixed fraction of the picture, so they stay on
  the LT/RT tab icons the journal and the race menu draw, through any window size or render
  scale. That is a default, not a cage:
  dragging one stores a safe-area fraction like any other control, and Reset puts it back on
  the glyph. Size is 0.5 to 2x, same as everything else.
* **Controls the main menu shows cannot be hidden** (Interact/Accept and Menu/Back): they
  are the only way through the intro and out of the menu's sub-screens.
* **A device profile underneath, where there is one.** `ios/FNVLayoutProfiles.m` holds
  layouts arranged by hand for particular models, matched on the model identifier
  (`iPad15,7`). A profile is a default, not stored changes: it sits between the table and the
  player's overrides, the player's field wins, Reset lands on the profile, and what is written
  to defaults is the difference from it -- so dragging a button back onto the profile's mark
  stops overriding it, and showing a button the profile hides stores an explicit `hide: false`
  rather than being overruled by an absent key. `tools/device_layout.py` reads a layout off a
  connected device and prints an entry for the table; `FNV_LAYOUT_PROFILE=<file.json>` loads
  one without a rebuild.
* **Two layouts, nothing shared.** Gameplay and Menus are different sets, and a control in
  both (Interact/Accept, Menu/Back, Journal) keeps its own position, size and visibility in
  each. Back is pressed while reading a menu and Menu while fighting, so one shared position
  meant dragging Back where you wanted it in a menu moved the Menu button in play. The editor
  edits the layout its picker shows, and for a control in both layouts the reset button says
  which copy it puts back ("Reset in Gameplay" / "Reset in Menus").
