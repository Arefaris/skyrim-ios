# Touch overlay: what is left

The overlay reads the game's own state rather than guessing. Two values are wired up, found
by diffing the `.data` section of `TESV.exe` 1.9.32.0.8 between known states and then confirmed
live, frame by frame:

| value | guest address | meaning |
|---|---|---|
| menu depth | `0x01b3e428` | count of menus holding input; 0 during normal play |
| world loaded | `0x012de6b4` | 1 once a save is up, 0 on the main menu |
| journal open | `0x01b3911c` | bit 0; the rest of the dword is a busy bitfield |
| weapon away | `0x01b39a72` | one byte: 0 with a weapon or spell out, 1 with it away |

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

## 3. What is in the left hand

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

## 4. Icons instead of text

Every control is a circle with a word in it. They should become icons -- a round shield for
block, a sword for attack, and so on. Text first, while the layout is still moving; icons once
it has settled, since an icon that means the wrong thing is worse than a word.
