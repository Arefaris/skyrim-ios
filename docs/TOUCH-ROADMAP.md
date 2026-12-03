# Touch overlay: what is left

The overlay reads the game's own state rather than guessing. Two values are wired up, found
by diffing the `.data` section of `TESV.exe` 1.9.32.0.8 between known states and then confirmed
live, frame by frame:

| value | guest address | meaning |
|---|---|---|
| menu depth | `0x01b3e428` | count of menus holding input; 0 during normal play |
| world flag | `0x012de6b4` | 0 on the main menu, 1 for a world that has been up a while -- **not** the moment a save finishes loading: it rises 10-26 s after it (WORK-PLAN item 2), so the overlay asks `fnv_world_loaded()`, which adds the frame's draw count |
| journal open | `0x01b3911c` | bit 0; the rest of the dword is a busy bitfield |
| weapon away | `0x01b39a72` | one byte: 0 with a weapon or spell out, 1 with it away |
| in conversation | `0x01b3e438` | one byte: 1 while a dialogue is on screen (also 1 on the main menu) |

The interface colour swap is fixed; docs/HANDOVER-COLOUR-BUG.md records what it was.

Two of those three were missed on the first pass and found on the second, for the same reason
both times: the search was too eager to discard. The journal flag was thrown out as noise
because only bit 0 means anything and the other bits move constantly. The weapon byte was
thrown out because the scan compared whole dwords and this one shares its dword with unrelated
data, so it read as a large number rather than a flag. Scan at byte granularity, and mask
before judging whether a value is stable.

Everything below needs the same treatment.

## 1. ~~Which menu is open~~ (done)

The arrows stand for LT and RT, which switch a menu's top-level tabs. Only the journal has
those tabs. The Tween menu and the skill tree have none, so the arrows are noise there, but the
overlay cannot tell them apart yet -- the menu counter says how many menus are open, not which.

Done, though not the way this said. There are no menu-name pointers in `.data` -- the menu
objects live on the heap, and a dump of `.data` cannot follow a pointer into it. What `.data`
does hold is a per-menu flag, and that is enough: only the journal has tabs, so the arrows are
keyed to the journal flag and stay hidden everywhere else.

**Reversed on 2 December 2026, for character creation.** "Only the journal has tabs" held for
the menus that had been looked at. The race menu has them too -- LT and RT step its category
strip -- and a Done on X, and the overlay has no flag that is the race menu's alone, so L and R
are now keyed to every menu and an X sits with them. The journal flag is still read, for the log
and as the way back to a narrower rule once a flag for the race menu is found. What the menu's
ActionScript says, what is still unverified and the iPad check are in WORK-PLAN item 1; the
argument for the trade is in `FNVTouchLayout.h`, "menu only".

## 2. ~~Layout editor: two bugs reported from the device~~ (done)

Both were the editor working as designed, and the design was wrong.

**The L and R buttons could not be moved.** They are anchored to glyphs the game draws at
fixed fractions of its picture, and the editor refused to move them. That reasoning holds for
the default position and not for the player: a thumb that cannot reach the top corners needs
them somewhere else. They move now. Until one is moved it is still placed off the picture, so
it tracks the LT/RT icons through a resize or a change of render scale; a drag stores a
safe-area fraction like any other control and Reset puts it back on the glyph. The narrower
size range (0.7-1.4x, there so the button could not swallow the glyph it sat on) is gone with
the reason for it: everything is 0.5-2x.

**Moving Back in a menu also moved Menu in gameplay.** Controls in both layouts shared one
position, on the argument that a control should not jump when a menu opens. Back and Menu are
the same button doing different jobs in places with different crowding. Position and size are
now per layout, like hiding already was: the stored entry is keyed by control `id` and then by
layout (`fnv.layout.overrides.v2`). The old single-position form is read once, folded into both
layouts and removed, so an existing arrangement survives the change. For a control in both
layouts the editor's reset button names the copy it resets.

Both are covered in `tests/ios_layout_test.py`, and both checks were run against the old
behaviour first to see them fail -- `TestPlacementPerSet` fails with "moving Back in menus
moved Menu in play", which is the report it came from.

## 3. ~~Talking to somebody~~ (done)

A conversation leaves the menu counter at 0 -- the game runs on behind it, the player can
still turn -- so the overlay read it as ordinary play and drew the whole gameplay set over the
NPC's face. None of those buttons do anything while someone is talking.

The flag is the byte at `0x01b3e438`, 16 bytes past the menu counter. Found by dumping `.data`
in play, twice inside a conversation and again after backing out, and keeping the bytes equal
within each pair and different between them: 188 survived, and this one sits in the menu state
the overlay already reads. It is also 1 on the main menu, so the overlay only consults it with
a world loaded and no menu holding input, where the two cannot be confused.

`FNVModeDialogue` is on exactly two controls, Accept and Back ("Exit", which is what the game
calls it there); everything else is hidden, the Settings button included. Placement comes from
the Menus layout, since those two buttons are what that layout is for.

Getting there under a script needed two things that were missing. Skyrim ignores mouse
movement while `bGamepadEnable` is set, which it always is here, so `mouse` could not turn the
camera and scripts had no way to look around at all; `look` and `move` drive the sticks
instead, and a look stays deflected until set back to `0 0`. And the NPC has a schedule: Alvor
walks out of the crosshair within a few hundred frames of the load, so anything that needs him
happens first in the script, before the menus.

## 4. Control layouts per device

A layout that falls under the thumbs of an 11-inch iPad is not the one for a 13-inch, and the
table is one set of numbers for every screen there is. A profile is somebody's arrangement for
one model, compiled in and used as the default for that model (`ios/FNVLayoutProfiles.m`).

It is a default, not stored changes: the player's own entry wins field by field, Reset lands on
the profile, and what gets written is the difference from it. So a profile that improves later
reaches everybody who never touched that button, and nobody's arrangement is overwritten.

`tools/device_layout.py` reads the layout off a connected device over USB -- it lives in the
app's own preferences inside the container -- and prints an entry to paste into the table. The
app has no button for this: the person playing should not have to do anything, and what is
worth shipping is the arrangement they arrived at by playing, which is already there.
`FNV_LAYOUT_PROFILE=<file.json>` loads a profile without a rebuild, which is how one gets tried
before it ships.

The iPad (A16) profile ships, read off the device it was arranged on (`iPad15,7`, and
`iPad15,8` for the cellular half of the same machine).

## 5. Layout editor: two more from the phone (done in the code, not yet seen on a device)

Reported from the iPhone, where the screen is small enough that both actually bite, and then
from the iPad, three times (WORK-PLAN items 6 and 10).

**The movement stick could not be moved.** Every button was editable and the stick was not,
because it was a zone in the overlay's touch handling (`p.x < width * 0.40`) and not a control:
no entry in the table, so the editor had nothing to pick up. It is an entry now (`stick`,
`FNVControlStick`, first in `FNVTouchLayout.h`), with a position, a size and the same per-layout
storage as the rest, and both the overlay and the editor read where it is, how big it is and
which part of the screen takes hold of it from one place, `FNVLayoutStickZone` in
`FNVLayoutStore.m`. In the editor it is a disc at the ring's resting place, labelled Stick, with
the zone shaded behind everything; dragging the disc carries the zone with it. Untouched, it is
exactly what the overlay did before: the ring 150 pt in and 170 pt up from the safe area's
bottom-left corner, and the left 40% of the view for the zone. Size multiplies the Movement
stick radius setting (0.7-1.6x, so the product stays between 28 and 176 pt) and the ring is
that big in play, and full speed is a ring's radius away from where the finger landed. It cannot
be hidden. A layout stored before this is read as it was: the stick has no key in it, and a
control with no key is the table's default; the key is still `fnv.layout.overrides.v2`.

**The editor's own bar hid the buttons under it.** Gameplay / Menus, Reset to Defaults and
Done sat across the top, and on a phone the table's own top-row buttons (View, Menu, Journal are
clamped to the top edge there) were under them; the sentence beneath was a second strip as wide
as the screen. The bar and the inspector are now put where they cover no control, searched for
rather than fixed (`PlacePanel` in `FNVLayoutEditorController.m`): the sentence is inside the
bar, the bar has a shorter form that is tried when the long one has nowhere free, the inspector
is two columns on a short screen and never sits on the control it is editing, both step aside
while a control is being dragged and come back around where it landed, and the controls are
drawn above both, so where nothing is free a panel's corner is hidden and not a control.

Covered by `tests/ios_layout_test.py`, which builds the real overlay and the real editor and
drives them without a window: fake touches into the overlay's own `touchesBegan`/`Moved`/`Ended`,
the editor on a view of five screen sizes (11- and 13-inch iPad, a Mac window, a phone held
sideways at two sizes) with its own safe-area insets, and the editor's own pan handler handed a
recogniser that says where a finger went. Both halves were run against the old behaviour and fail
against it (the old bar covers at least three controls on the phone; the old 40% test takes the
stick after it has been moved away).

**Not verified on a device, and not verifiable here:** that a thumb finds the shaded area where
the editor draws it; how the panels look when they cannot find a free place on a phone; that
the layout stored on the owner's iPad comes out as it went in, which `TestStickMigration`
shows for a layout of the same shape and not for that file; and `tools/device_layout.py`
reading the stick off a real device, which needs one on USB (its handling of the stick, its
merge and its print order are checked).

## 6. What is in the left hand

The LT button should say what it will do, because LT is not "block" -- it is the left hand.

| left hand | label |
|---|---|
| shield | Block |
| two-handed weapon | Block |
| a spell | the spell's name, e.g. Flames |
| one-handed weapon | LHand |
| empty | LHand |

This is the deepest of the three: it needs the equipped form in the left hand and its type, not
a flag. Equipping different things from a script is awkward, so the console (`player.equipitem`)
is likely the way to drive the capture.

## 7. Mods: a manager and a browser

Planned, and worth writing down now because it already constrains decisions being made for
performance.

**What can work.** Plugins and assets: `.esp`/`.esm`, loose files under `Data/`, replacement
textures and meshes, `.bsa` archives. Those are read by the game itself, so the port does not have
to understand them -- it has to put them in the right place and write a load order the engine
reads (`plugins.txt`, and the archive list in the INI).

**What cannot.** Anything that needs SKSE. SKSE is a DLL injected into a Windows process; there is
no DLL loading here and nothing to inject into -- the game is compiled into the app. A mod browser
has to say so plainly rather than offer a download that will not run. The useful consequence is
that the fixes SKSE plugins exist to apply (the memory patch, Crash Fixes, Stutter Remover) are
ours to apply directly in the host, where they are cheaper and always on.

**Why it changes today's work.** A heavy mod list is exactly what overflows Skyrim's 256 MB memory
block, which is the documented cause of its freezes and the thing `UseOSAllocators` in Crash Fixes
replaces with plain `malloc`. Routing the game's allocator to ours is therefore not only today's
hitch fix: it is what makes a modded install survive at all. Any work on the allocator should be
sized for a modded game, not for vanilla.

**What the manager needs from the app.** The container's `Documents/Skyrim/Data` is already visible
in Finder and over USB, so installation can start as "drop a folder in". A manager on top of that
needs: a list of what is installed, enable/disable without deleting, the load order, and conflict
reporting by file path. A browser needs network access and a source's terms respected; Nexus has an
API and rules about automated downloads, so that is a decision to take deliberately, not a feature
to bolt on.

## 8. Icons instead of text

Every control is a circle with a word in it. They should become icons -- a round shield for
block, a sword for attack, and so on. Text first, while the layout is still moving; icons once
it has settled, since an icon that means the wrong thing is worse than a word.
