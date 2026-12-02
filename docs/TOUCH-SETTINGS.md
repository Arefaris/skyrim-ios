# Settings screen and layout editor

Code: `ios/FNVSettings.*` (model), `ios/FNVSettingsViewController.*` (screen),
`ios/FNVGameGraphics.*` (the game's own graphics settings in `SkyrimPrefs.ini`: which preset the
file is, merging into it, the backup), `ios/FNVLayoutStore.*` (override layer and the shared
placement resolver), `ios/FNVLayoutEditorController.*` (editor), `ios/FNVSettingsCoordinator.m`
(the button, the glue). Tests: `tests/ios_layout_test.py`.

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
| quality preset, texture detail, anisotropy, shadow resolution and distance, draw distance, trees, grass, water reflections | next launch | everything the game itself reads out of `SkyrimPrefs.ini` it reads once, when it starts. The screen writes the file at once; the control shows what the file now says and an orange note says what the running game started with |
| control size, opacity, camera sensitivity, stick radius, visibility | immediately | properties on the overlay |

At 100% render scale the picture is already output-sized, the renderer skips the upscaler,
and the upscaler setting does nothing; the screen says so.

Before this work the iOS app never wrote `iSize W/H` (the macOS launcher does), so the 65%
it configured reached the output size but not the guest's own resolution. The first launch
after this change rewrites those two keys; a one-time backup is kept beside the file as
`SkyrimPrefs.ini.before-ios-settings`.

## Game graphics: the part of the Windows launcher we did not have

Skyrim has no graphics menu of its own. On Windows the launcher writes the values of `low.ini`,
`medium.ini`, `high.ini` or `VeryHigh.ini` into `SkyrimPrefs.ini`; here nothing did, so the player
could change no graphics setting at all (WORK-PLAN item 3). `ios/FNVGameGraphics.*` is that part of
the launcher, and the screen is its face. Source of the behaviour below: the four preset files
themselves, `macos/FNVApp.m` (the launcher this was brought over from), and the Mac's own
`SkyrimPrefs.ini`; the iPad's file was **not** read for this work.

### The screen

*Game graphics* opens with the **quality preset**: Low, Medium, High, Very High, and under it the
sentence this feature exists for, which says which preset the file is or **Custom**, and what
about it is custom. *Detail* has the settings the preset is made of that a player can reason
about: **texture detail** (`iTexMipMapSkip`: full, half, quarter), **anisotropic filtering**,
**shadow resolution**, **shadow distance**, and four rows that take their value from a preset's
own grouping, so no new scale is invented: **draw distance** (the `[LOD]` fade multipliers, the
`[TerrainManager]` block distances, mesh LOD fade), **trees** (`fTreeLoadDistance`,
`fTreesMidLODSwitchDist`), **grass** (`[Grass]`) and **water reflections** (`[Water]`). Each of
those four reads Low / Medium / High / Very High, or Custom with nothing selected when its keys match
none of them. *Rendering* keeps render scale, upscaler and anti-aliasing, where they were.

What is deliberately not on it: decal counts, specular and light fade, actor shadow counts, shadow
bias and mask, radial blur, HDR, `iTexMipMapMinimum`. They are not things a player can judge from a
menu opened in the middle of a game, and they still travel with a preset and count towards "which
preset" (below); they just have no control of their own. The macOS launcher's other popups
(display mode, FOV, mouse acceleration) are not graphics presets and stay out of this item.

Render scale is still adjustable and visible, but no longer presented as the lever it was: its
note says that lowering it costs sharpness and now buys little speed, because on the iPad the
game's own processing takes about as long per frame as the drawing does (GPU median 18.8-23.3 ms
against a main-thread CPU median of 20.6-25.1 ms, WORK-PLAN item 3, 30 November).

Everything in *Game graphics* and *Detail* is **next launch**. A change is written to the file at
once, and the screen then says both things: the control shows what the file holds, and an orange
note says "Restart the game to apply. It is running with X now." for as long as the running game
and the file disagree. Put a setting back and the note goes. A key that the *game* adds to the file
by itself while it runs is not counted as a change made here; only what this screen wrote is.
Sliders that write the file (shadow distance) commit when the finger lifts, so a drag is one
rewrite, not dozens.

### Which preset is in effect

The file is compared with each preset on **40 settings**: the 43 keys that all four preset files
set, less three (below). A preset is *in effect* when the file holds every one of its settings.
Numbers compare as numbers, so the player's `fShadowDistance=2500` equals the preset's `2500.0000`;
anything else compares case-insensitively; and a key the file **lacks** counts as different, because
the game then uses a built-in value we cannot see and a match cannot be claimed.

Otherwise it is **Custom**, and the sentence says how far from a preset it is. Close (eight
differences or fewer, a fifth of the file) it names the preset and the differences, as the file spells
them: "Custom: none of the presets, but close to High. It differs in iMaxAnisotropy 4 (High: 8)."
Far, it says so and how many settings are missing from the file, because naming a nearest preset 24 of
40 settings away would mislead. Measured on the real files:

| file | against Low / Medium / High / Very High (differing or missing, of 40) | reads as |
|---|---|---|
| the shipped default `Skyrim/SkyrimPrefs.ini` | 36 / 24 / 37 / 39 | Custom, nowhere near |
| that file with `iTexMipMapSkip=1`, `iMaxAnisotropy=4` (the iPad's, as WORK-PLAN item 3 describes it; reconstructed) | 35 / 25 / 39 / 40 | Custom, nowhere near |
| this Mac's own file, after the launcher and the game have both written to it | 32 / 24 / 39 / 39 | Custom, nowhere near |
| any preset applied over any of them | 0 for that preset | that preset |

The comparison in WORK-PLAN item 3 listed five settings. It undercounts: the shipped default file lacks
15 of the 40 outright (`iShadowMapResolution`, `iActorShadowCountInt`/`Ext`, `fShadowBiasScale`,
`iShadowMaskQuarter`, `iRadialBlurLevel`, all four `[Water]` switches, `bDoHighDynamicRange`, four of the
five `[Decals]` keys), which is itself a reason it cannot be called a preset. And two of its rows are not the hand edits they
look like: `iBlurDeferredShadowMask=5`, `fShadowDistance=2500` and `bTreesReceiveShadows=0` are the
shipped default file's own values, and `bTreesReceiveShadows` is in none of the four preset files.
What a person chose by hand, going by the table, is `iTexMipMapSkip=1` and `iMaxAnisotropy=4`.

**Three of the preset's keys are not taken from it and not judged: `iMultiSample`,
`iWaterMultisamples`, `bFXAAEnabled`.** Anti-aliasing is this app's own setting (Rendering). And the
D3D9 layer passes the game's multisample type straight to Metal: `d3d9.c` creates the backbuffer and
depth surface with it and `d3d9_metal.m` makes real `MTLTextureType2DMultisample` targets at the render
size. Medium's 4 or High's 8 would multiply the memory of the main target and its depth buffer on a
device that already runs near a memory ceiling. Very High's 16 is refused by `CheckDeviceMultiSampleType`
(it accepts up to 8), and what the game does after a refusal is not verified. The macOS launcher never
writes them either.

### Applying a preset: merged into the file, not copied over it

The four preset files are **fragments**: `[Display]`, `[LOD]`, `[TerrainManager]`, `[Grass]`,
`[Imagespace]`, `[Water]`, `[BlurShaderHDR]`, `[Decals]` and nothing else. No `[MAIN]`
(`bGamepadEnable`), no `[Controls]`, no `[AudioMenu]`, no `iSize W`/`iSize H`. Copied over
`SkyrimPrefs.ini` as "whole files", WORK-PLAN item 3's wording, a preset would reset the player's
controls, volumes and gamepad switch and the render size this app wrote, and would discard whatever
the player set by hand: the iPad's own mixture is the proof that such values exist. So a preset is
**merged**: its 40 settings are written over the player's file and every other line, comment, key the
game added and line ending is left exactly as it was. That is what `macos/FNVApp.m`'s
`applyIniSettings` does too.

Its preset *table* is another matter. The macOS launcher's mapping is its own, hand-tuned and
benchmarked, and does not match the shipped files:

| | macOS launcher | the shipped file |
|---|---|---|
| Low anisotropy / shadow distance / blur mask | 0 / 1500 / 2 | `low.ini`: 1 / 2000 / 0 |
| Medium anisotropy / texture skip | 4 / 1 | `medium.ini`: 1 / 0 |
| High blur mask | 5 | `high.ini`: 3 |
| Low grass fade distance | 2000 | `low.ini`: 0 |

This screen follows the shipped files, because "which preset is in effect" has to be something the
player can check against the files they have. Unifying the two tables is a separate decision.

Written with a preset, besides its 40 settings:

* **The three shadow-resolution keys move together.** The preset files set only
  `iShadowMapResolution`; the shipped default has `iShadowMapResolutionPrimary` 2048 / `Secondary` 1024
  and *no* `iShadowMapResolution`, and a file in that state crashed the Mac (SESSION-REPORT-2026-11-19,
  section 8: Metal "depthAttachmentPixelFormat ... is not depth renderable"). So every preset and every
  shadow-resolution change writes all three, Secondary half of Primary with a floor of 512, which is the
  macOS launcher's own pairing (512/512/512, 1024/1024/512, 2048/2048/1024, 4096/4096/2048). Which of the
  three the engine reads in which situation is not verified; making them agree is the safe reading. The
  launch-time code does **not** add the missing key to a file seeded from the shipped default: that
  would change what a fresh install renders, unasked, so it is reported here instead (see the check below).
* **Texture detail is part of a preset, and the one thing a preset can make worse.** Low says
  `iTexMipMapSkip=1`; Medium, High and Very High say 0. Skipping one mip level is what stopped the
  early out-of-memory crashes, so choosing High on a device running skip 1 asks first, names the two
  numbers, and offers **Apply, keep my texture detail**, which writes the preset's other 39 settings and
  leaves the skip alone (the preset row then reads Custom, close to that preset, differing in
  `iTexMipMapSkip` only, which is accurate). Moving from a clean preset to another that does not raise texture memory
  applies at once, with no dialog; moving from Custom to any preset always asks, with the number of
  settings it would change, because that is where hand-set values are lost.

### Where it is written, and why it cannot leave the file wrong

On the iPad, in the app container: the file is
`Documents/Skyrim/UserDocuments/My Games/Skyrim/SkyrimPrefs.ini` (seeded from `Skyrim/SkyrimPrefs.ini`
if missing, `ios/FNVApp.m`), the presets are `Documents/Skyrim/low.ini` ... `VeryHigh.ini`, found
case-insensitively. With `SKYRIM_ROOT` set (the Mac Catalyst build) the root is that. If the file is
not there the graphics rows are replaced by a sentence saying so; if a preset file is missing or has
no usable settings the preset and group rows are replaced by the name of the file and the rest of
*Detail* still works. Nothing is ever created from nothing.

The WORK-PLAN's loose end is a measurement script that edited the Mac's `SkyrimPrefs.ini` and left it
wrong because its restore-on-exit never ran. This write path has no restore step at all: no value is
ever written temporarily, so there is nothing to forget to undo. In particular:

* Each change is **one complete, valid file**, written atomically (a temporary file renamed over the
  original), so a kill part-way leaves the old file, not half of one; and then read back and compared.
  The screen re-reads the file after every attempt, so a write that failed shows as the control
  snapping back, with an alert, rather than as a setting that looks applied.
* It is **idempotent**: a value that already equals the edit (numerically) is not touched, an edit that
  changes nothing writes no byte and takes no backup, and applying the same preset twice is the same file.
* **Backups, kept beside the file and never overwritten:** `SkyrimPrefs.ini.before-ios-settings`, from
  before the app first wrote `iSize` (older: on a device that has run for weeks it predates the player's
  own edits), and `SkyrimPrefs.ini.before-ios-graphics`, from before this screen **first** changed
  anything, which is the file the player actually had when they first tapped. If the second cannot be
  made, nothing is written. Only the first change is backed up: a hand edit made later, then a preset
  tap, is not recoverable; the confirmation says which of the two situations applies (the copy is
  about to be made, or the older one is kept as it is) rather than implying a fresh copy each time.
* Only the keys being changed are rewritten, keeping the key's own spelling and the line's own ending
  (CRLF in the files Skyrim ships), and the file is left ending in a newline. That last point is a
  fix for something seen on the Mac: the guest appends keys to this file without checking the last line
  has a terminator, and the Mac's file shows `bReflectSky=0iWaterReflectHeight=512` where two lines
  should be (the macOS launcher writes without a final newline, and the host's `WritePrivateProfileStringA`
  appends straight after it). Found, not fixed: neither `macos/FNVApp.m` nor the shim is part of this work.
  The same Mac file also has a blank line after most lines, from `applyIniSettings` splitting
  CRLF text on both characters.
* **One writer this cannot control.** The guest has its own `WritePrivateProfileStringA`, and the Mac's
  file shows it adding keys of its own (`iShadowFilter`, `bDeferredShadows`, a `[water]` block). Whether
  it writes the *graphics* keys back, with the values it loaded, when its own Settings menu is closed or the
  game exits, which would undo a change made here, is **not verified**. If it does, the screen shows the
  reverted value the next time it opens (it reads the file, not its memory), and the fix is to remember
  the player's choice and re-assert it before the guest starts; that was not built without evidence it is
  needed. On iOS the process is normally killed rather than exited, which helps, but the in-game Settings
  menu does not. The check below settles it.

### What the tests cover

`python3 tests/ios_layout_test.py` builds the screen's model and the real `FNVSettingsViewController`
for Mac Catalyst with no window. The INI primitives: in-place edit, insert at the end of the right
section, new section, duplicates, CRLF, comments, a missing final newline, Latin-1 bytes, no file
created. Preset detection against the fixtures and, when a game root is found (`SKYRIM_ROOT`, or
`~/Downloads/Skyrim`), against the real preset files, copied into a temporary directory and only read
from: each preset applied over the shipped default reads back as itself, with every other line
byte-identical and the three anti-aliasing keys untouched; the shipped default and the reconstructed
iPad file read as Custom and not near; High with one value changed reads as Custom, close to High,
differing in exactly that key; a missing key is a difference; ties go to the lowest preset; the
shadow-resolution trio; keep-texture-detail; groups; the backup written once from the original bytes
and not replaced; what changed since launch, including that a key the guest adds is not ours and that a
reverted file is shown as reverted; and the screen itself, driven through its cells' own actions:
the rows exist, the value and note say High and then Low with "running with High now", a custom value
selects no segment, a slider writes only when released, and a tap on a preset from Custom writes nothing.
Ten deliberate breakages of the implementation were each caught by at least one check.

### Not verified, and the check on the iPad

Not verified from here: whether the guest writes graphics keys back (above); that the keys the macOS
launcher has never written work on this port, which are all that a preset adds to what it benchmarked
(`b30GrassVS`, `bDoHighDynamicRange`, the `[Decals]` block, the mesh LOD fade distances, the terrain block
distances, `iActorShadowCount*`, `iShadowMaskQuarter`, `fShadowBiasScale`, `iRadialBlurLevel`,
`iTexMipMapMinimum`; applying High or Very High on the iPad is their first use); the memory footprint
of High or Very High on the A16 with texture skip 0 and 2048-4096 shadow maps (the one crash on record,
WORK-PLAN item 5, had the footprint at 2048 MiB); and what the player's file on the iPad actually holds.

The check, which is the human's: (1) pull `SkyrimPrefs.ini` from the container and keep it; (2) launch,
and in `fnv.log` find `[settings] game graphics at launch: custom, closest Medium with N of 40 settings
differing or missing; iTexMipMapSkip=1 iMaxAnisotropy=4 ...`, which is the device's real file read as
Custom (or, if it says `preset X`, the reconstruction was wrong, and X is what to look at); (3) from the
main menu open Settings: *Quality preset* reads Custom with the sentence naming what differs, and no
segment is selected; (4) tap **Low**, confirm: the row reads Low, in orange "Restart the game to apply. It is
running with Custom settings now.", `SkyrimPrefs.ini.before-ios-graphics` exists and is byte-identical to the
file from (1), and `SkyrimPrefs.ini` has `iShadowMapResolution`, `...Primary`, `...Secondary` and the preset's
keys while `[Controls]`, `[AudioMenu]`, `bGamepadEnable` and `iSize W/H` are as they were; (5) **settle the write-back
question** before quitting: open the game's own Settings menu, change anything small, back out, reopen ours;
it must still say Low; (6) force-quit, relaunch: `fnv.log` says `preset Low`, the row says Low with no orange
note. Only now is the setting known to take effect; whether the picture or the frame time changed is
a separate measurement. (7) While there: if the seeded file has no `iShadowMapResolution` (check the file
from (1)), a fresh install is exposed to the Mac's crash, and launch should add the key.

## On-screen controls: Always / Automatic / Never

Never hides the overlay and it stops taking touches. Automatic means "unless a gamepad is
connected" and reads `fnv_pad_connected()`. Nothing on iOS calls `fnv_pad_physical_state`
yet, so that is always 0 and **Automatic currently behaves like Always**; the screen says
so. When the GameController wiring lands Automatic starts working with no change here; flip
`FNVSettingsControllerDetectionWired` so the wording follows.

With the overlay hidden the three-finger keyboard gesture is gone too (it lives on the
overlay), and the keyboard that comes up by itself for a text field probably is as well: a hidden
view is not given focus, which is how UIKit treats a hidden text field and has not been tried
here. See "System keyboard" in `TOUCH-CONTROLS.md`. A hardware keyboard is unaffected.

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
