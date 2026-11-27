# Touch overlay: what is left

The overlay reads the game's own state rather than guessing. Two values are wired up, found
by diffing the `.data` section of `TESV.exe` 1.9.32.0.8 between known states and then confirmed
live, frame by frame:

| value | guest address | meaning |
|---|---|---|
| menu depth | `0x01b3e428` | count of menus holding input; 0 during normal play |
| world loaded | `0x012de6b4` | 1 once a save is up, 0 on the main menu |

Everything below needs the same treatment.

## 1. Weapon drawn

The Draw/Sheathe button currently owns this state itself: the overlay flips a flag when the
player taps it. That desynchronises, because the game sheathes on its own -- entering a menu,
talking to someone, sitting down, a cutscene. The overlay then shows "Sheathe" while the
weapon is away, and the primary button sends an attack where Activate was wanted.

Find the flag the game keeps for it and read that instead. This is the easiest of the three to
capture: the script can press X (`pad 16384`) and diff two gameplay snapshots that differ in
nothing else.

## 2. Which menu is open

The arrows stand for LT and RT, which switch a menu's top-level tabs. Only the journal has
those tabs. The Tween menu and the skill tree have none, so the arrows are noise there, but the
overlay cannot tell them apart yet -- the menu counter says how many menus are open, not which.

Find the menu's identity. Skyrim's menu manager holds its open menus by name ("Journal Menu",
"TweenMenu", "StatsMenu"), so a pointer to one of those strings is the thing to look for: diff
a journal-open snapshot against a Tween-open one and see which dword points at a name.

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
