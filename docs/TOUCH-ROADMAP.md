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

## 2. What is in the left hand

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

## 3. Icons instead of text

Every control is a circle with a word in it. They should become icons -- a round shield for
block, a sword for attack, and so on. Text first, while the layout is still moving; icons once
it has settled, since an icon that means the wrong thing is worse than a word.
