# Work plan, 29 November 2026

Everything below came out of one play session on the iPad against the build that first carried
the asynchronous pipeline change (`36fd23f`). The items are in the order they should be done:
the blockers first, then the thing that makes the next measurement trustworthy, then the rest.

---

## 0. Take the diagnostic switches off the device — before anything is measured again

`Documents/fnv.env` in the app container currently reads:

```
FNV_SLOW_FRAME_MS=100
FNV_PIPELINE_SYNC=1
FNV_PREWARM_DISCARD=1
```

The last two were put there to answer one question — whether the asynchronous pipeline change
caused a crash — and they restore the **old** renderer behaviour inside the new binary: pipelines
built on the frame's own thread, the prewarm throwing away everything it compiles.

So every observation made while they were in place describes the renderer as it was before the
fix, not after it. That very likely includes the report below that the first fire spell still
hitches. **Delete those two lines, keep `FNV_SLOW_FRAME_MS`, and only then judge anything about
hitches.** Nothing else in this plan can be measured honestly until that is done.

**Done, 30 November, and the suspicion was correct.** `scripts/capture-ios.sh` now writes
`fnv.env` fresh for every run, so neither switch can survive into a measurement by accident.
With them gone, five runs on the device reported **zero shader compiles on the frame's thread
and zero pipeline waits** — and the first fire spell does not hitch. Item 4 below was indeed
written about the old renderer; see the correction at the end of it.

---

## 1. Character creation cannot be completed — blocker

Reported from the device: in the race and appearance menu the **L and R buttons are not drawn**,
and **X cannot be pressed**, which makes it impossible to finish creating a character and so
impossible to start a new game by hand.

This is almost certainly the same shape of problem as the menus that were already given their own
treatment: the overlay has a gameplay layout and a menu layout, and character creation needs
neither of them. It wants a state of its own — L and R for the tab strip, X for the action the
menu puts on X, and whatever else the RaceSex menu binds — rather than the generic menu layout.

Done looks like: a new character can be created end to end with a finger, with no gamepad.

**Done in the code on 2 December 2026. Not yet seen on the device, and four things below are
open -- read them before calling it fixed.**

**What the controlmap says: nothing about this menu.** `interface/controls/360/controlmap.txt`,
read out of `Skyrim - Interface.bsa`, has no context for the race menu. "Menu Mode" is Accept
(A), Cancel (B), the d-pad and the left stick. 0x4000 is Ready Weapon in play, `XButton` under
"Item menus" and "Journal", and Local Map in the map menu; `TabSwitch` (LT, RT) exists only
under "Journal". Nothing in the file says that character creation has tabs and a Done, which
is why the overlay had neither.

**What the menu says about itself.** `racesex_menu.gfx`, from `Update.bsa` (the copy that
overrides the one in `Skyrim - Interface.bsa`, which differs by an easter-egg handler on the root
timeline and nothing that touches a button), read as ActionScript 2 with a small disassembler:

| button | what the race menu does with it | where |
|---|---|---|
| LT, RT | step the category strip along the top: Race, Body, Head and so on | `RaceSexPanels.handleInput`: `GAMEPAD_R2` calls `moveCategoriesUp`, `GAMEPAD_L2` `moveCategoriesDown`; only when its `iPlatform` is not 0 (a gamepad) and `UpdateInterval` is -1. The same two triggers as the journal's `TabSwitch` |
| X | **Done** -- finishes character creation | the bottom bar's one live button is `XButtonInstance`, registered as `DoneButton`; a click on it calls `ConfirmDone`. The ActionScript never reads `GAMEPAD_X`, so how a pad's X becomes that click is the engine's: inferred, not seen |
| B | nothing visible | `BackInstance` exists and is set to alpha 0. Back is still Cancel in Menu Mode |
| left stick, d-pad | lists and sliders; sliders also step on LB/RB | the movement stick already does this |

**What was done.** The overlay has no signal that tells the race menu from another menu, and
this could not be got from a desk: the menu counter, the journal bit and the dialogue byte are
the only state it reads, and none is known to move for character creation. A new flag is a
`.data` diff on the device. The option of showing the pair only while no world is loaded is
wrong in principle -- the menu opens in the world, over the opening scene (`TriggerRaceMenuScript`
in `Skyrim - Misc.bsa` is an object whose `OnLoad` reaches `Game.ShowRaceMenu`, read off its
string table) -- so the overlay should be in menu mode for it. So `tabl` and `tabr` are keyed to
**every menu** instead of the journal alone, and an **X** button (`xbutton`, the pad's 0x4000)
joins them, in the Menus layout only. That reverses the earlier decision that a button which does
nothing in the Tween menu is worse than no button, on the argument that a blocker which stops a
new game being started is stronger than a dead button. The cost is real: L and R do nothing in
the Tween menu or the skill tree, and X does whatever each menu binds it to. It is kept out of
the main menu and conversations, sits where Draw does in play rather than beside Accept, and can
be hidden per layout in the editor. The reasoning is in `FNVTouchLayout.h`, "menu only".

**Placement.** The tab fractions were measured off a journal capture (glyphs at 15.4% and 85.1%
across, 9.4% down). The race menu's header, worked out from its movie (1280x720 stage, strip
centred on 640 at y=66, hints at -428 and +454 from that, 26 px of art drawn left of each), puts
its glyphs at about 15.6% and 84.5% across and 9.3% down, so the same fractions serve both. That
is arithmetic on the movie, not a measurement of a capture of the race menu. The iPad (A16)
profile moves both buttons anyway, to (0.147, 0.144) and (0.855, 0.143) of the safe area. X
has no profile entry for the Menus layout and starts at the table's offset.

**Open, because it cannot be known from here:**

1. **That a pad's X completes the menu.** Inferred from the instance's name and wiring; the
   script never handles it.
2. **That the race menu arrives as `menu layout (menu depth N, world 1)`.** The report that X
   is missing rules out the gameplay layout, which has Draw on that very button, so the overlay
   is in menu or frontend mode -- and only the log says which. The world flag has only ever
   been watched rising for a save load, never for a new game. If the log says
   `frontend layout (menu depth 0, world 0)` while the race menu is up, nothing in this change
   reaches it: the pair and X would have to be offered in the frontend too, which puts X on
   the Load list (Delete on the console) -- or the real flag found. Seen on the Mac while doing
   item 11: with the race menu opened by `showracemenu` over a loaded save, the log read
   `menu layout (menu depth 1, world 1)` (depth 2 under its confirmation box), alternating with
   `journal layout` at the same depth -- the journal bit's known flicker, harmless to L, R and X,
   which are keyed to every menu. That is the console route, not a new game; a new game is still
   unseen.
3. **That the header fractions land on the glyphs** (above), and where X is comfortable.
4. **Name entry.** Looked at in item 11: there was no `input_text_wanted` path to reach -- nothing
   on the iOS side read it -- and the keyboard now follows the game's own text-field count.

**The check.** On the iPad, from the main menu: New. When the race menu is up, the `[overlay]`
line in `fnv.log` must read `menu layout (menu depth 1, world 1)` (or a deeper depth, world 1);
L and R must be drawn at the top beside the game's own LT/RT icons and X on the right; L/R must
step Race, Body, Head...; X must finish the menu (if the game asks first, Accept answers it).
The same menu can be had on the Mac with no new game: load a save, open the console, run
`showracemenu` (not run here), with `FNV_MENU_PROBE=0x01b3e428,0x012de6b4,0x01b3911c,0x01b3e438` set -- the four
values the overlay reads, logged on every change. That answers item 2 without the iPad, and a
`.data` diff between play and that menu (`scripts/capture/states.script` and `menuid2.py` are the
recipe used for the journal) is how a flag that is the race menu's alone would be found, so that
`tabl`, `tabr` and `xbutton` can go back to being keyed to it.

## 2. After loading a save, the overlay stays in menu mode for about thirty seconds

The interface does not switch to the gameplay layout when the save finishes loading; it keeps the
menu layout and only corrects itself roughly half a minute later.

The overlay already knows which menu is open (roadmap item 1, done) and logs
`[overlay] frontend layout (menu depth 0, world 0)`, so the signal exists; what it does with it
during a load is wrong — either the world flag is read before the load has set it, or the
transition is only re-evaluated on an event that does not arrive until much later. Worth logging
the two flags across a load before changing anything.

**Measured on 2 December, from logs already on disk — the first guess is nearly right and the
second is wrong.** The flag is read before anything has set it, but the load never sets it; and
the transition is re-evaluated on every display tick. No new device run was needed: twelve logs
under `build/capture-ios/` were captured with `FNV_MENU_PROBE=0x012de6b4,0x01b3e428,0x01b39a72`
and every one tries to load a save (the script presses A at frames 1020 and 1400). Ten get
through the load; `rev-spin` and `rev-yield` never leave the loading screen and say nothing here.
In all ten the menu count (`0x01b3e428`) returns to 0 and the world is drawn, and the world flag
(`0x012de6b4`) does not move until much later:

| run | count reaches 0 | world drawn | flag rises | gap |
|---|---|---|---|---|
| combat1-cachefix | 1614 | 828 draws, f=1736 | 2230 | 616 frames, 10.3 s |
| eff-cpu4 | 1614 | 831, f=1694 | 2472 | 858 frames, 15.0 s |
| eff1 | 1615 | 831, f=1694 | 2537 | 922 frames, 16.0 s |
| verify | 1613 | 825, f=1671 | 2525 | 912 frames, 16.2 s |
| lp-cpu4 | 1606 | 972, f=1681 | 2544 | 938 frames, 16.4 s |
| lp-yield | 1622 | 1005, f=1730 | 2573 | 951 frames, 16.1 s |
| eff-cpu2, fix-check | 1617 | 836, f=1742 | 2949 | 1332 frames, 23.6 s |
| lp-spin | 1608 | 977, f=1681 | 3015 | 1407 frames, 25.6 s |
| io-asbuilt | 1618 | 977, f=1691 | 3024 | 1406 frames, 26.0 s |

(Seconds are summed from the `[perf]` windows, so they are good to a few tenths.) The script does
nothing between the load and frame 2800, so the six runs at the top are the flag rising unaided.
In the other four it had still not risen when the script opened the console 1,245-1,255 frames
after the load, and it rose with the `coc riverwood` teleport that followed: on the very frame its
loading menu opened in `eff-cpu2` and `fix-check` (2949), 66 and 75 frames later in `lp-spin` and
`io-asbuilt`. So the flag is not "set once a save is loaded" — the load never sets it. It is
something that is set some seconds after, or when the next load begins. The report's half minute
is a player's estimate and these are scripted runs, but 10-26 s is the same order and no other
cause turned up, so this is taken to be the same thing; no log from the session that produced the
report is on disk to say so directly.

The overlay did exactly what it was told throughout. Its own lines in every one of those logs
read `frontend layout (menu depth 0, world 0)` at start-up, and the next `[overlay]` line follows
the flag's rise in the log, with nothing between: `gameplay layout` in the six unaided runs,
`menu layout` in the four that waited for the teleport — those four spent the whole of a play
stretch, console and all, on the frontend layout. Note that it is the *frontend* layout, the
primary button alone, and not the menu layout this item calls it. The roadmap's reading of the flag
("steps 0 to 1 on the frame the save finishes loading") came from a `.data` diff between the main
menu and a world that had been up for a while, and nobody had watched it across the load.

The five candidates, against that:

- **The world flag rises long after the load visibly ends** — true, above.
- **The menu count stays above zero** — false: it is 0 at frames 1606-1622, which is the load's own
  last hitch (the 0.3-1.3 s `[slow]` frames just before it in every log), in all ten runs.
- **`-onTick` is not called until much later** — false as far as a log can say. It is a
  `CADisplayLink` on the main run loop, which the guest's loading does not block, and the overlay's
  line follows every probe line that should provoke one (all 37 journal opens in
  `combat1-cachefix` included). The log carries no timestamps, so "follows at once" is read off
  adjacency, not measured; the new lines below carry a frame number to make it measurable.
- **The three-tick debounce is reset by an oscillating value** — false: the probe logs every change of
  any of the three addresses, and in all ten runs none moves between the count reaching 0 and the
  flag's rise (checked line by line, up to the console at frame 2863).
- **A reading of -1 holds the old layout** — not in the stretch that matters. It does happen once:
  `io-asbuilt` frame 3023 reads the flag dword as `0x8001`, which `fnv_world_loaded()` calls
  implausible, for one frame, at the rise itself.

**What was changed, and a first version that was wrong.** `fnv_world_loaded()`
(`upstream/recomp/host/input.c`) no longer returns the game's flag. The first version took a
world to be up once the menu count had read 0 for 1.5 s, and nothing ever gave it up again: load
a save, quit to the main menu in the 10-26 s before the flag rose, and the main menu's count of
1 could never clear it, so the main menu kept the menu layout, Journal and tab buttons included,
until another world loaded and the flag rose. That was the second item on its own list of
unverified cases and it was a real bug. The signal that settles it was already in the host: the
number of draw calls in the last frame, which `input_frame_draws()` stores for the `waitdraws`
script command. Read off the same logs:

| screen | draws a frame |
|---|---|
| intro movie / main menu / load list | 15 / 2-11 / 25-26 |
| loading screens (the load, and a teleport inside a world) | 29-45 (36 in the teleport) |
| "Start a new game?" confirmation | 40 (the comment in `tools/bench/cart_intro.script`; not in these logs) |
| the last loading frame, then the first world frame | 33-42, then 164-174 — in nine and in all ten runs |
| the next one to eight frames | 673-892 |
| the world | 843-1,046 at the save; 1,658-2,325 after the teleport |
| a menu held over the world | no visible change: windows with 95-100% of their frames inside the journal draw 1,667-1,713, with none 1,712-1,765, in the same stretch of `combat1-cachefix` |

So at the end of a load it is a jump, not a ramp (the first world frame is the frame the menu count
reaches 0), the lowest in-world value in these runs is that first frame's 164, and nothing in the
frontend comes within a factor of two of it. What the logs do not cover is any interior cell, the
race menu, the map, or the skill screen.

The rule (`world_state.h`, a pure step that a test can feed recorded rows): a world is taken to be
up once frames draw **100 or more for 0.1 s**, or when the flag says so; it is given up only on the
main menu's own signature, **under 20 draws for 2 s with a menu holding input**. 100 is 2.2 times
the busiest frontend frame and under the first world frame; 20 is above the main menu and below the
load list and every loading screen, so a loading screen inside a world does not give it up. The
asymmetry is on purpose: wrongly giving the world up inside a menu takes away Back, and the race
menu's L, R and X; wrongly keeping it on the main menu gives it buttons it does not use. While the
flag reads 1 it is the answer, as before. The gameplay layout now appears about 0.1 s after the
first world frame, plus the overlay's own 50 ms, instead of 10-26 s after it. `-onTick` is
untouched. The menu count survives only as the "with a menu up" in the drop.

**A new game depends on this and must keep working.** The race and appearance menu opens *in the
world*, during the cart ride (`TriggerRaceMenuScript` in `Skyrim - Misc.bsa` is an in-world
object that reaches `Game.ShowRaceMenu`, as the item 1 work found), and the L, R and X buttons it
gets are keyed to the menu layout. The overlay reaches the menu layout only with a world taken to
be up, and the flag has never been seen to rise on a new game at all, so on a new game it is this
inference, on the cart ride's 1,000-2,000 draws (`tools/bench/README.md`; no log here has one),
that makes those buttons reachable. `tests/world_state_test.c` has a new-game trace for it, with
the race menu open for five minutes at 300 draws and at 25. Any change to the thresholds has to
keep that.

Knobs, in the style of the rest of `input.c`: `FNV_WORLD_INFER_MS` (the 0.1 s; `0` turns the
inference off, which is the old behaviour in the same binary, for an A/B), `FNV_WORLD_DRAWS_UP`
(100), `FNV_WORLD_DRAWS_DOWN` (20), `FNV_WORLD_DROP_MS` (2000).

The logging the item asked for stays in, change-only and capped at six lines a second, in the
overlay's style and with the frame number so it lines up with `[slow]` and `[probe]`; the draw
count at each change is on the line so the next device run shows what the thresholds were up
against:

```
[overlay] f=1614 menu depth 1 -> 0, world flag 0, draws 164
[overlay] f=1620 world taken as up: 775 draws a frame (>= 100) for 0.1 s and the world flag still 0
[overlay] f=2230 menu depth 0, world flag 0 -> 1, draws 848
[overlay] f=2230 world flag rose 10.2 s after the world was taken as up
[overlay] f=4100 world given up: 11 draws a frame (< 20) for 2.0 s with a menu up and the world flag still 0
```

(The first four are `combat1-cachefix`'s own frames with the new lines in place; the last is only
the format, since no log has a world being given up.) A reading that is not a plausible depth or
flag is logged as such, with the raw value. Nothing here needs `FNV_MENU_PROBE`, which keeps its
own `[probe]` lines for the raw dwords.

**What is still unverified.** Every threshold comes from the logs above and none has been tried
on the device. A menu that draws under 20 for two seconds over a world would be misread as the
main menu, the overlay would drop to the frontend layout, and Back (or the race menu's L, R and
X) would disappear; no menu in the logs does, but the race menu, the map, the skill screen,
lockpicking and books are not in them, and nor is an interior cell. An interior that draws under
100 is never taken as up by the draw count and falls back to the flag, 10-26 s late, as before.
While the flag reads 1 the draw count is not consulted, so if the flag is not cleared on the main
menu, quitting after it has risen still leaves the main menu on the menu layout; the roadmap says
it is cleared, and nothing here has watched it happen. The quit-to-main-menu path is exercised by
a synthetic trace only. And what the dword at `0x012de6b4` actually is remains unknown: the 32-bit
value does not occur anywhere in the bytes of `TESV.exe` (nor does the menu count's), so both are
fields of something larger reached through a base register, and I did not find the base.

**The check on the iPad**, which is the human's. Cold-launch, load a save, then read
`Documents/fnv.log`:

1. Gameplay controls appear within a fraction of a second of the world appearing, not tens of
   seconds. In the log: `menu depth 1 -> 0, world flag 0, draws ~165`, then `world taken as up`
   about six to ten frames later, then `gameplay layout (menu depth 0, world 1)` straight behind
   it. `world flag rose N s after the world was taken as up` later is the flag's real lag on the
   device: these logs say 10-26 s, the player said thirty.
2. Nothing before the load: no `world taken as up` and no `gameplay layout` line between launch
   and the load, through the intro movie, the main menu, the load list and the confirmation.
3. Quit to the main menu within the first ten seconds of a loaded game, before the flag rises:
   `world given up: ~11 draws a frame ... with a menu up` about two seconds after the main menu
   appears, then `frontend layout`. If the main menu keeps the menu layout instead, read the draws
   figure on the `[overlay] ... menu depth` lines to see where it sits against 20.
4. In the same ten seconds open the inventory, the map, the skill screen and the console and hold
   each for ten seconds: no `world given up` line. If one appears, its draws figure is the
   number to move `FNV_WORLD_DRAWS_DOWN` under.
5. A new game: `world taken as up` during the cart ride, no `frontend layout` after it, and when
   the race menu opens a `menu layout` line with its L, R and X present and no `world given up`.
6. `FNV_WORLD_INFER_MS=0` in `fnv.env` restores the old behaviour for the same binary.

## 3. Graphics settings: move them out of the launcher and into ours

There is no way for the player to change graphics at all right now. Skyrim's own in-game menus
have no graphics section — on Windows that lives in the launcher, which we do not have — and our
settings screen does not cover graphics either.

What the launcher would normally write, and what our settings screen should therefore offer:

- the quality preset (`low.ini`, `medium.ini`, `high.ini`, `VeryHigh.ini` are all present in the
  container already, so the presets can be applied as whole files);
- shadow resolution and distance, anisotropy, tree and grass detail, draw distance;
- `iTexMipMapSkip` — the one that halves texture memory, and the one that fixed the early crashes;
- render scale, upscaler and anti-aliasing, which our layer already owns.

Note while doing this: the application's own default render scale is 65 % (`ios/FNVSettings.m:45`).

**Corrected 30 November:** the device is no longer at 100 %. Every combat run that day reported
`[settings] render scale 60%, upscaler=metalfx, aa=off; iSize 1416x984`, so the setting has been
lowered since this item was written and the "2360×1640, 2.7× the pixels" reading of it is stale.
What follows from the correction is that the device is **not** GPU-bound any more: across the
three scenarios the GPU median was 18.8-23.3 ms against a main-thread CPU median of 20.6-25.1 ms,
which is balanced, so dropping the scale further buys little and the lever has mostly been spent.
It should still be visible and adjustable in the settings screen; it is simply no longer the
largest thing available.

**Which preset is in effect today: none of them.** Comparing the device's `SkyrimPrefs.ini`
against the four preset files line by line:

| setting | on the device | low | medium | high | VeryHigh |
|---|---|---|---|---|---|
| `iTexMipMapSkip` | **1** | 1 | 0 | 0 | 0 |
| `fShadowDistance` | **2500** | 2000 | 2500 | 4000 | 8000 |
| `iMaxAnisotropy` | **4** | 1 | 1 | 8 | 16 |
| `iBlurDeferredShadowMask` | **5** | 0 | 1 | 3 | 3 |
| `bTreesReceiveShadows` | **0** | 0 | — | — | — |

So it is a hand-made mixture: texture detail from Low, shadow distance from Medium, anisotropy
between Medium and High, and a shadow-blur value higher than even VeryHigh asks for. Nothing in
the game or in our settings tells the player any of this, which is the point of this item. When
the settings screen lands it should show which preset is active, and "Custom" when none is.

**Built 2 December 2026; not yet seen on the device.** The settings screen now has a *Game
graphics* section (quality preset, and under it the sentence that says which preset the file is or
"Custom" and what differs), a *Detail* section (texture detail, anisotropy, shadow resolution and
distance, draw distance, trees, grass, water reflections) and *Rendering* (render scale, upscaler,
anti-aliasing, unchanged apart from its note). Code in `ios/FNVGameGraphics.*`, behaviour,
decisions and the iPad check in `TOUCH-SETTINGS.md`, "Game graphics". Everything the game reads from the
INI is a next-launch setting and the screen says so, including what the running game started with.

**Corrected 2 December -- five things the item above got wrong or left out:**

* **The presets cannot be "applied as whole files".** `low.ini` and its siblings are fragments of 43
  keys in eight sections; they hold no `[MAIN]`, `[Controls]`, `[AudioMenu]` or `iSize`. Copied over
  `SkyrimPrefs.ini` one would erase the player's controls, volumes, gamepad switch and the render size,
  and every hand-set value. A preset is merged key by key instead, which keeps everything else.
* **Two rows of the table are not hand edits.** `iBlurDeferredShadowMask=5`, `fShadowDistance=2500` and
  `bTreesReceiveShadows=0` are the shipped default file's own values, and `bTreesReceiveShadows` is in none of the
  four preset files (the "low: 0" above is the default's, not Low's). Going by the table, what someone chose
  is `iTexMipMapSkip=1` and `iMaxAnisotropy=4`. The file is still Custom, and not near any preset: the default
  file lacks 15 of the 39 settings a preset applies (its file states 43; the screen does not apply the three
  anti-aliasing keys or, since item 9, texture detail), so it is 24 to 39 settings from each of the four. **The
  iPad's own file has since been read** -- pulled off the device with `afcclient` rather than reconstructed --
  and it agrees: its nearest preset is Medium and it is 27 of Medium's 43 keys away from it (15 hold another
  value, 12 are absent from the file altogether), so the screen will say Custom and name no nearest preset.
  The five rows of the table are as the table has them: `iTexMipMapSkip=1`, `iMaxAnisotropy=4`,
  `iBlurDeferredShadowMask=5`, `fShadowDistance=2500`, `bTreesReceiveShadows=0`, with `iSize W/H` at
  1416x984 -- the 60 % render scale.
* **The macOS launcher's presets are not these presets.** Its table is hand-tuned and benchmarked and
  differs from the shipped files (its Low: anisotropy 0, shadow distance 1500; `low.ini`: 1 and 2000). The screen follows
  the shipped files. Whether the Mac should too is open.
* **Three of the preset's keys are deliberately not taken: `iMultiSample`, `iWaterMultisamples`,
  `bFXAAEnabled`.** The D3D9 layer hands the game's multisample type to Metal as a real multisample target at
  the render size, so Medium's 4x or High's 8x would multiply render-target memory; anti-aliasing is the
  app's own setting.
* **A file with Primary/Secondary shadow resolution but no `iShadowMapResolution` crashed the Mac**
  (SESSION-REPORT-2026-11-19, section 8), and the shipped default is exactly that file. Every preset and every
  shadow-resolution change now writes all three keys, and so does a new install's first launch (item 9), since it
  applies Low.
  The iPad's own file does have all three (`iShadowMapResolution`, Primary and Secondary, each 1024), so this
  device is not in the crashing state; a fresh install seeded from the shipped default was, until
  item 9's first launch started writing them. That file also ends in a newline, so the Mac's missing-newline
  bug below has not touched it.

**Still open in this item.** Seeing it on the iPad (the checklist is in `TOUCH-SETTINGS.md`), above all whether the
game writes its own graphics values back over a change made while it runs, which would make the screen look
as if it did nothing and was not verified. High and Very High on the A16 have never been run, and neither has
anything in them that the macOS launcher does not write (`b30GrassVS`, HDR, the decal block, mesh and terrain
LOD distances). A preset no longer changes texture detail (item 9), so the first run of either is at
the player's own texture detail, Half unless they chose otherwise; texture skip 0 is tried on the iPad only if the
player chooses Full. No preset is recommended as a default: there is no measurement
yet to say which one the A16 can hold.

## 4. The first use of an effect costs a hitch — and it is not the shader

Reported: the first fire spell hitches every time — after reinstalling, after quitting and
reopening, and even after loading a save; after that first time it is free. The reasonable guess
was that shaders are compiled again on every launch.

**Measured, and that guess is wrong.** The log of that session says:

```
[env] FNV_PIPELINE_SYNC=1              <- the old behaviour, from the A/B switches
compiles=346+0, 347 on the frame's thread, 61 ms in total
compiles over 20 ms: 0
pipelines.metallib: 5,421,888 bytes on disk, written 6 times this session
```

So shaders *are* being kept. Three hundred and forty-seven compiles cost 61 ms between them —
about a fifth of a millisecond each, which is what a cache hit costs, not a compile. And the
twelve slow frames of that whole session each spent between 0.0 and 13.4 ms compiling; all the
rest of their time was the game's own work and the frame's thread blocking:

```
[slow] frame 1398 1115 ms = ... compile 13.4 ... + guest 1115.2 (this thread ran 216.6)
[slow] frame 4215  573 ms = ... compile  0.6 ... + guest  572.8 (this thread ran  45.4)
[slow] frame 1397  698 ms = ... compile  3.7 ... + guest  697.9 (this thread ran   0.0)
```

The hitch on first use is therefore **the one-time asset load for that effect** — its meshes,
textures and sounds — not its pipeline. That matches the weapon-draw measurement taken on the
Mac, where the 121 ms frame held 48 MB of heap growth, 5,569 page faults, 2 MB of upload and
72 ms of waiting, and no compiling at all. It recurs after quitting because the game's asset
cache starts empty in a new process, and after loading a save because the load flushes it.

Which puts the fix in a different place than expected: those assets come out of the BSA archives
through the game's own zlib, which the profile already sizes at about a fifth of the CPU in a
loading burst. **Native zlib at guest `0x91d870`, and the BSA question, are the work that bears
on this** — not the shader cache.

Two smaller things stay true and are still worth doing:

- Five of the eleven cache writes in that session failed with `expecting 'fragment' stage in
  pipeline no. 27 / 28 / 44 / 55`. Something reaches the `MTLBinaryArchive` without a fragment
  stage. Six writes did succeed, so the archive is not lost — but half the writes are being
  thrown away.
- The asynchronous pipeline change has still never been measured on the device the way it was
  meant to be: that session ran with it switched off, and the device's Metal cache is warm, so a
  fresh install is the only state where it can show. Judge it there, not in day-to-day play.

---

### Settled on 30 November, by the combat scenarios — read this before acting on the above

The heading of this item is right and most of the reasoning under it is now confirmed, but two
of its sentences are not, and the last bullet has been done.

**Confirmed.** First use costs, it is the asset load, and it is paid once per thing per process.
Three scenarios on the iPad, each running identical content twice:

| | pass 1, everything new | pass 2, nothing new |
|---|---|---|
| combat1, 8 creature kinds + 8 spells | 11 hitches, 3134 ms | 1 hitch, 320 ms |
| combat2, 15 spells + 2 shouts | 4 hitches, 915 ms | 0 |
| combat3, 12 creature kinds | 17 hitches, 5569 ms | 0 |

After combat3's twelfth creature had arrived, the same twelve attacked the player for nearly
three minutes with the entity count held constant and produced **no hitch at all**.

**And it is the asset, not the shader — now proved rather than inferred.** Running combat2 a
second time leaves the process-fresh asset cache empty exactly as before but gives Metal a warm
shader cache. Compiling fell from 1512 ms to 115 ms over the run, thirteen times cheaper, and
the pass-1 hitches did not move: 3 (976 ms) against 4 (915 ms).

**What is no longer true.** The report that the first fire spell always hitches was made with
`FNV_PIPELINE_SYNC=1` and `FNV_PREWARM_DISCARD=1` set, which is the old renderer inside the new
binary. With them absent, across five runs: **zero shader compiles on the frame's thread and
zero pipeline waits**, every time. Item 0's warning was right and this item is its first
casualty; the asynchronous pipeline change has now been measured on the device and is working.

**Where this leaves native zlib — lower than this item puts it.** The two hitch classes have
different shapes and only one is zlib's. The save-load and cell-load hitches are one thread at
full tilt (combat2 frame 1476: the frame's thread ran 0.0 ms, every thread together 498.8 ms of
a 502 ms frame, 59,508 page faults), which is the serial decompression the profile named. The
first-sight hitches are not: the process uses about a third of one core and the frame's thread
sits in `WaitForSingleObject` on one object, so there is no decompression to speed up there.

And zlib is about a fifth of the loading CPU, so replacing it **shrinks the load hitch by at
most a fifth — it does not remove it**. The rest is spread over dozens of functions at 1-5% each
and has no single fix. Worth doing; worth not expecting a cure from.

**Corrected 1 December 2026 -- it was neither the asset nor the shader.** The in-play hitch is
our own Metal binary archive being serialised: every 25 new pipelines, on a pipeline thread,
holding the lock the frame's thread takes when a draw meets a pipeline the session has never
built. One hitch per write attempt, in every run on the device, and the write count is what did
not change between the two combat2 runs that this item reads as proof of the asset load. See
PERFORMANCE-INVESTIGATION.md, "The in-play hitch is our own pipeline cache being written". The
archive now has its own lock and is written only when the game leaves the screen; what is below
still stands for the save and cell loads.

**The thing that would actually remove the in-play hitch** is the one pass 2 demonstrates
twenty-one times over: touch the asset once before the player can see it. The hitch is not
recurring and not avoidable work — it is work landing at the worst moment. Paying it during the
loading screen, for the creatures and effects the cell is about to need, moves it out of play
entirely. That is the same idea as item 4's last bullet about draining the prewarm queue at
launch, generalised from shaders to assets, and it is now the better-evidenced of the two.

## 5. The crash on loading a save — watch, do not chase

One save crashed during loading with `TerminateProcess(0xc0000417)`, the game's own C runtime
aborting, with its memory manager on the stack and the footprint at 2048 MiB. It has not happened
since; other saves load, and a new game plays through the prologue without one. The suspicion is
a damaged autosave.

Nothing to fix until it comes back. If it does: keep the save that did it, pull `Documents/fnv.log`
before launching again, and note whether the two switches from item 0 were in place at the time.

## 6. Carried over, unchanged -- both done 3 December, see item 10

The two layout-editor bugs from the phone (roadmap item 5): the movement stick cannot be moved
because it is a zone rather than a control, and the editor's own top bar covers the buttons
underneath it on a small screen. Both are fixed in the code and neither has been seen on a device;
item 10 is the record.

## 7. The iPad froze in play, and it was one SSE instruction the translator never lowered

**2 December, found in `Documents/fnv.log` after the freeze.** Not a crash. The last frame line is
`[metal] frame 18762` at a steady 60 fps and 1,133 draws, nothing was ever presented after it, and the
process stayed alive long enough to take the move to the background and try to save its pipeline cache
(that write failed with `expecting 'fragment' stage in pipeline no. '104'`, which is item 4's old
half-of-the-writes-are-thrown-away bullet and not the freeze). One line earlier:

```
[host] TRAP (thread 11): unsupported/not emitted at 0xaf9b90 (EIP~0x63152a, stack_return=0xaf9f96)
[thread] completed tid=11 start=0xa4b4a0 exit=0x42b
```

A worker thread -- the same kind that had already come and gone twice in that session, as tids 9 and 14 --
called `0xaf9b90` from `0xaf9f30`, landed on a trap stub and exited. Whatever waited on its result waited
for ever: that is the freeze, and it is why the game hangs rather than dies.

**Why a stub was there at all.** The static recompilation emitted 78,501 functions and skipped six, and
`emit_report.json` names the reason for each: four contain `sqrtps`, one `psllw`, one `packssdw`. Ghidra
models those three as CALLOTHER, which `emit.py` has to lower by hand and did not, and a skipped function
that anything calls still has to link -- so it became
`void g_af9b90(CPU *c){rt_trap(c,TRAP_UNSUPPORTED,0xaf9b90u);}`. On the Mac that is survivable, because
`fallback.c` interprets such a function under Unicorn. iOS grants no JIT memory, so `tools/build_ios.py`
leaves Unicorn out and `rt_dispatch.c`'s weak `rt_fallback` traps instead. The same scene plays on the Mac
and freezes on the iPad, and nothing in the log says which scene it was.

**Fixed, and the whole class with it.** `SQRTPS`, `PSLLW` and `PACKSSDW` are lowered in `rt.h` beside the
`MINPS`/`DIVPS`/`RSQRTPS` helpers that were already there, one line each in `emit.py`'s table. After
re-emitting from the cached `all.jsonl` (no Ghidra needed): **78,507 emitted, 0 skipped**, and `stubs.c` is
down to `0x727004` and `0x864a10`, which are not instructions -- they are entries declared callable that
were never an instruction start in their function. `emit.py` writes a file only when its text changes, so
eight files moved: `table.c`, `stubs.c` and five translation units, which is what the object cache then
recompiled.

`tests/sse_callother_test.py` feeds `emit.py` one synthetic function per operation in the exact CALLOTHER
shape Ghidra's dump gives for them, compiles the result and runs it. The expected values are the
instructions' own: the exact root of each lane (`sqrtps` is not the approximation `rsqrtps` is), a 16-bit
shift whose count *clears* the lane past 15 rather than wrapping or being undefined as C's would, and a
signed saturating pack that takes the destination's dwords as the low four words and the source's as the
high four. Each input register is seeded so that a lowering reading the wrong operand fails the test; that
is the mistake worth guarding against here, since all three take the destination as their first p-code input.

**Unverified.** Which code path reached that function, and so whether the Low preset applied minutes
earlier opened it: nothing in the log says, and no TRAP appears in any of the twelve earlier device logs.
The fix removes the stub either way. Not yet seen on the device.

---

---

# From the device, 2 December -- items 8 to 14

Everything below was reported from an iPad session played against the build that carried items 1-3
and before the `sqrtps` fix of item 7 was installed, which matters for two of them. In rough order
of how much they cost the player.

## 8. An autosave sent the game into a boot that never ended -- seen once, not being chased

Reported and set aside the same day by the owner: it happened once, the next launch was normal, and
a one-off that recovered by itself is not worth hunting. Written down for the next time it is seen,
not for now.

If it does come back, the order is the only thing that matters: pull `Documents/fnv.log` **before
launching again**. The game truncates it at startup, so a relaunch destroys the evidence -- which is
what became of this one. Then read it for `[host] TRAP ... unsupported/not emitted` (item 7's freeze
was a worker thread dying on an untranslated function, and a thread that dies during a load is a
load that never finishes; that fix was not on the device when this happened) and for
`TerminateProcess(0xc0000417)` with the footprint near 2048 MiB, which is item 5's crash and was
also last seen on a save load.

## 9. The presets must not touch texture detail, and a fresh install starts at Low

Decided 2 December, from using the screen that landed that morning. Four changes, all to the
graphics settings:

* **`iTexMipMapSkip` is not a preset's to write.** Every preset above Low sets it to 0, which
  multiplies texture memory on a device that has already been pushed to 2 GB, and this is the
  setting whose value fixed the early crashes. It belongs to the player alone: a preset writes its
  other settings and leaves this one exactly as it stands. The "apply, but keep my texture detail"
  question then has nothing to ask and goes with it.
* **Its default is Half** (`iTexMipMapSkip=1`), which is also what Low asks for, so the two agree.
* **A fresh install starts at Low.** The first launch on a device with no recorded choice applies
  the Low preset -- texture detail excepted, per the first point -- so nobody meets this port at
  VeryHigh by accident.
* **The settings screen says nothing about crashes.** The reasoning belongs in the code comments
  and in these documents, not in front of a player who only wants to pick a quality level.

One consequence that is easy to miss: "which preset is in effect" is now a comparison over the
preset's settings **minus** texture detail. Without that, a file holding Low with texture detail at
Half would read as Custom, which is the opposite of what this change is for.

**Done 2 December; not yet seen on the device.** Code in `ios/FNVGameGraphics.*`, `ios/FNVSettings.*` and
`ios/FNVSettingsViewController.m`; the behaviour, the reasons, what was not taken and the iPad check are in
`TOUCH-SETTINGS.md` ("Which preset is in effect", "A new install starts at Low", "Not verified, and the check on the iPad").

* **A preset never writes `iTexMipMapSkip`.** The key is dropped from every list built from a preset, with the three
  anti-aliasing keys, so a preset applies 39 of the 43 keys its file states (and the three shadow-resolution keys as
  before), and after any preset the file's own line for it is byte-identical: tested over every value the control
  offers, a value off the scale, odd spellings, a comment where the key would be, and no key at all. "Apply, but keep
  my texture detail" is gone with the plan object that fed it. The other confirmations and warnings were each
  checked: the Custom-to-preset confirmation, the group row's "choosing one replaces them", the restart notes and
  "Could not save" all still have a case that reaches them. One is nearly dead and kept: "A copy of your file as it is
  now is kept first" can now be seen only if the copy was deleted or the first launch could not make it, and it is
  true when shown.
* **Its default is Half**, written by the first launch and nowhere else; `low.ini` states the same value, so the
  default and the preset the install starts at agree.
* **A fresh install starts at Low.** The first launch with no record applies Low's 39 settings and texture detail
  Half in one merge and records that in a file beside the prefs, `SkyrimPrefs.ini.ios-started-at-low`. It is not
  applied over a choice: `SkyrimPrefs.ini.before-ios-graphics` exists once the screen has changed the file, and with it
  the step is skipped and recorded, which is the iPad's case. The graphics are written before `iSize`, so that copy
  is the file as it was seeded. A failed write records nothing and is tried again.
* **The screen says nothing about crashes.** Two strings carried it and are changed: the Texture detail note ("...
  skipping one level is what stopped the early out-of-memory crashes on the iPad") and the preset confirmation (the
  paragraph "It also loads full-size textures instead of smaller ones ... Smaller textures are what stopped the early
  out-of-memory crashes, so this uses more memory", which went with the question it belonged to). The reasoning now
  lives in `FNVGameGraphics.h` and in these documents. The note says what the setting does, that presets leave it as
  the player set it and that a new install starts at Half; the confirmation says "Texture detail stays as it is." The
  wording about what takes effect at the next launch is as it was. `tests/ios_layout_test.py` reads the two source files
  for the words, and the running test reads every string and alert the screen can show.

**Detection.** "Which preset" compares 39 settings: the 43 a preset file states, less the three anti-aliasing keys and
texture detail. A file holding Low with texture detail at Half, Full or Quarter is Low, and so is Medium over Half. The
preset's sentence says once, "Texture detail is not part of a preset; it is set under Detail", and never lists it as a
difference; the Texture detail row shows the value and carries its own restart note, and the preset row says "restart"
only for what a preset is made of. The alternatives (judge it; say nothing) and why they were not taken are in
`TOUCH-SETTINGS.md`.

**One thing that does not add up, and what is not verified.** The reading that prompted the first point, `custom,
closest Low with 1 of 40 settings differing` after Low was applied, was attributed to texture detail kept at 1. But
Low states 1 (this Mac's `low.ini`), so a file holding 1 does not differ from Low there, and applying Low over the
reconstructed iPad file leaves 0 differences in the tests (and did before this change, when Low wrote texture detail
too). So excluding texture detail from the comparison does not, on these files, explain that reading, and it is not
shown that it makes the device's file read as Low. The launch log now names the settings that differ; if it names one,
the suspects are the game writing a graphics key back (the open question in item 3) and a `low.ini` on the device that is
not this Mac's. The first launch has run only against fixtures and the real preset files, never on a device. The
two-part check is in `TOUCH-SETTINGS.md`.

**Answered on the device, 3 December, by the launch line it now prints.** From the owner's own run on
`96925ef`:

```
[settings] game graphics at launch: custom, closest Low with 1 of 39 settings differing or missing
(iShadowMaskQuarter 4 (Low: 3)); iTexMipMapSkip=1 iMaxAnisotropy=1 iShadowMapResolution=512 fShadowDistance=2000.0000
```

It was never texture detail. The four keys printed beside the verdict hold Low's own values, and the single
setting that differs is `iShadowMaskQuarter`, at 4 against Low's 3. Of the two suspects named above it is the
first, and the second is excluded by measurement: the device's own `low.ini` was pulled and reads
`iShadowMaskQuarter=3`, the same as this Mac's, so the preset file is not the odd one out. The value sitting in
the device's `SkyrimPrefs.ini` is 4, which is what `high.ini` and `VeryHigh.ini` state and what no preset the
player applied would have written -- so something wrote it back after the preset was applied, which is item 3's
open question with a name on it at last. One key, not texture detail, nothing the player can see hanging on it:
worth half an hour next time someone is in the write path, not a session of its own.

## 10. The movement stick still cannot be moved -- third time of asking

Roadmap item 5, carried through WORK-PLAN item 6, reported again from the device. The stick is a
zone rather than an entry in `kFNVControls`, so the layout editor has nothing to pick up and no
inspector row to show; the editor's own top bar covering the controls beneath it on a small screen
is the other half of that item.

**Done in the code, 3 December; not yet seen on a device.** The stick is an entry in `kFNVControls`
(`FNVControlStick`), first in the table so it sits under everything in the editor: a position, where the
ring rests; a size that multiplies the Movement stick radius setting between 0.7x and 1.6x; and no way to
hide it. Where a touch takes hold of it is now one definition, `FNVLayoutStickZone` in
`ios/FNVLayoutStore.m`, which the overlay's `touchesBegan`, `touchesMoved` and `layoutSubviews` and the
editor all ask; the editor shades that zone behind the controls and carries it with the disc. Untouched
it is exactly the old behaviour, and that is tested rather than asserted: the zone is compared against the
old `p.x < 0.40 * width` for every point of five screens a pixel apart, and the ring against the old home
position at three control sizes and three radius settings. A layout stored before this has no `stick` key
and gets the table's default, so there is nothing to migrate and no version bump.

The editor's chrome is the other half of the item. The bar and the inspector are now placed where they
overlap no control, step aside during a drag, and are drawn and hit beneath the controls. Measured on five
screens in both layouts: the bar covers nothing anywhere, and the inspector never covers its own control
or the bar -- on a phone it does cover others, because there is no free 400 pt spot, which is what the
z-order is for. The old fixed bar covered four controls on a 852x393 phone.

**One design call for the owner.** Moving the stick up moves its zone up with it, so the bottom of the
left strip becomes camera. The alternative is a full-height strip that follows horizontally only.

## 11. The keyboard does not come up for the character's name

Character creation cannot be finished even with item 1's L, R and X in place, because the name
cannot be typed: the system keyboard does not come up for it.

**Done in the code on 2 December 2026. Not yet seen on the iPad -- read "Not verified" below
before calling it fixed.**

**Which half was missing: the signal. The characters were never the problem.** Run on the Mac
build (`scripts/capture/racename.script`: load a save, `showracemenu` from the console, X for Done,
A on "Finish and name your character?", then `key` events for `Aria` and Enter -- the same
`input_key()` the overlay's `tapKey:` calls, with the game in gamepad mode, its hints reading A and
B), the name box shows `Aria` (frame 3650 of the run) and Enter accepts it. So a typed character
reaches the field by the path the console already used: `input_key()` queues a DirectInput event,
the keyboard's `Poll` (guest `0x00a6b110`) takes it from `GetDeviceData`, turns it into a character
with `MapVirtualKeyA` and `ToUnicode`, and posts a character event. `GetAsyncKeyState` is not on the
path (its one caller, `0x0069cbd0`, is Alt+Tab in the main loop). Whether the `WM_CHAR` that
`input_key()` also posts to the window procedure does anything was not looked at.

**What this item said, and where it was wrong.** It said the keyboard is raised from
`input_text_wanted()` and that this is how the console and the save-name field raise it. Neither is
true:

- **Nothing on the iOS side ever called it.** `_keyboardUp` was declared in `FNVGameplayTouchView.m`
  and never used, in the first commit as in this one, and `input_text_wanted()` appears nowhere in
  `ios/`. The three-finger tap was the only way the keyboard has ever come up, for the console too.
  (There is no save-name field either: Skyrim names saves itself, and no caller of the count
  below is one. That was Fallout's.)
- **It could not have worked if it had been called.** The premise, that Skyrim reads the keyboard
  buffered only while a text field is open, is false here. `Poll` takes the buffered data every
  frame, in every state; `FNV_TRACE_INPUT` counts `kbd data` going up by one a frame on the main
  menu (1,308 reads in the first 22 s) and in play (3,495, then 3,600 and 3,669 across the end of
  the race menu). `input_text_wanted()` was true all the time, and a keyboard raised from it would
  have sat over every fight. That is also what the comment in `onTick` about an earlier attempt
  flipping the whole overlay mid-stride was recording.

**How the name box opens, from the translated code and `racesex_menu.gfx`.** Done (X) is the
native `ConfirmDone` (`0x00881440`), which does nothing while a field is already open and otherwise
queues the message box "Finish and name your character?". Its Ok callback (`0x00885cf0`, inferred
from the disassembly, and borne out by the run) invokes the menu script's `ShowTextEntry(true)` and
`ShowTextEntryField()`; the script, with `bShowTextEntry` true, clears and focuses
`NameEntryInstance.TextInputInstance` and calls the native `SetAllowTextInput`. The other branch,
`ShowVirtualKeyboard`, lands on a bare `ret` (`0x006c50e0`), and the engine only ever sends
`ShowTextEntry(true)`, so a gamepad does not change this. `SetAllowTextInput` is
`InputManager::AllowTextInput(true)` (`0x00a66b40`): a counter in the byte at offset `0x98` of the
InputManager (global `0x012e7458`, the object at `0x01b37fb0`, so the byte is `0x01b38048`). The
console (`Console.Show`/`Console.Hide`) and the item rename (`EditItemName`/`EndItemRename`) are its
only other callers, and the race menu's `ChangeName` (`0x008873d0`) takes it off again. While it is
above zero the input dispatcher (`0x00a66ec0`) stops binding keyboard buttons to game actions, so
it is the engine's own "the keys are text now".

**What was done.**

- **`fnv_text_input_wanted()` in `upstream/recomp/host/input.c`** reads that counter: 1 while any
  field is open, 0 while none is, -1 if the pointer or the value is not what it should be.
  `input_text_wanted()` and `input_note_text_read()` are gone. On the Mac run (the dword at
  `0x01b38048` under `FNV_MENU_PROBE`, low byte) it went 0 to 1 when the console opened (frame
  2662), back at 2800, 0 to 1 when the name box opened (3399) and back on Enter (3691), and read 0 on
  the main menu, through the load, in play, in the race menu's lists and under its confirmation box.
  It is the game's count of text fields, not "a menu is open": nothing else adds to it, so the
  inventory, the map and the journal have no way to raise the keyboard. They were not opened in that
  run; that is argued from the callers, not measured. `FNV_TEXT_FLAG=<address>` names the byte for a
  differently patched executable.
- **`ios/FNVTextEntry.h`** is the rule that turns the reading into raising and lowering the
  keyboard, free of UIKit so it can be tested. It follows edges, not levels: rising raises, falling
  puts it away, and in between it does nothing -- so a keyboard dismissed by hand stays dismissed over
  an open field, and a counter stuck at 1 raises it once. (It read "in between the three-finger tap is
  left alone" until the tap was removed; the reason that survives it is iPadOS's own dismiss key.) A reading must hold three ticks (50 ms, the figure the layout switch uses), and
  an unreadable one changes nothing.
- **`FNVGameplayTouchView.m`** calls it from the display-link tick, logs every change of the reading
  and every raise and lower in the `[overlay]` style. It carried the three-finger tap when this was
  written; the tap is gone (below). Lowering hands focus back to the view controller (see the code for
  why: the Mac's hardware-keyboard path lives there). **Seen working end to end on the Mac:** a
  Catalyst build of this branch, driven by the same script, logged `text field open (keyboard
  down)` and `keyboard raised for the text field` at frames 2662 and 3399, and `text field closed
  (keyboard up)` and `keyboard put away` at 2800 and 3691, with `Aria` in the box as before, no
  `could not take the keyboard`, and no other line of either kind in the whole run -- so
  `becomeFirstResponder` is accepted by the view there, and nothing opened the keyboard in play.
- **`tests/text_entry_test.c`** replays the recorded readings (the keyboard goes up at frame 2664,
  down at 2802, up at 3401 and down at 3693, and is never up otherwise), the cases it must not break
  (one- and two-tick blips, flicker, unreadable readings, a manual dismissal, a manual raise, a stuck
  counter, a raise the view could not take), and the host reading against a fake image, including
  the pointer being zero or out of the image. `FNV_TEXT_ENTRY_HOLD` set to 1 turns three of them red.

**Not verified.** None of this has been on the iPad.

1. **That the soft keyboard shows and its keys land.** Everything from `insertText:` on is the path
   the Mac run took with scripted keys, but `insertText:` itself, the on-screen keyboard's Shift for
   a capital and its delete key are the iPad's own and were not exercised.
2. **That the signal reads on the device.** The address is a build property, found in the
   `TESV.exe` the Mac runs; it is the same executable the iPad is checked against at launch, so it
   should, but the iPad log is the proof (below). A reading of -1 for ever would show as
   `text field state unreadable`.
3. **That a new game reaches it the same way.** The run opened the race menu from the console over
   an existing save. A new game opens it from a script (`TriggerRaceMenuScript`), and `ConfirmDone`
   picks one of two message-box callbacks on a flag at `0x01b3fd2c` (0 in every reading of the run;
   what sets it was not worked out); the other callback, `0x008873a0`, calls `0x00886e20` instead
   of showing the box.
4. **The controls set to Never.** The overlay is hidden then, and a hidden view is probably not
   given focus, as for a text field. If so the field opens and no keyboard comes up; the log says
   `could not take the keyboard`, and with the overlay hidden there is nothing on the glass to raise
   it by hand either. Untested.
5. **The Mac debug build with a hardware keyboard.** Taking focus for the field means keys the view
   controller maps to the pad (WASD, E, R, F, C, V, Q, X, Space, Tab, Return, Escape) never reach
   `insertText:`, so on the Mac those letters cannot be typed into a field. They never could.
6. **Whether the race menu's overlay layout is what item 1 assumed, on a new game.** On the Mac run
   it was `menu layout (menu depth 1, world 1)` for the whole menu, so L, R and X were in place --
   with the layout flapping between that and `journal layout` a dozen times, the journal bit's
   known flicker; harmless here, as all three are keyed to every menu.
7. **The manual gesture can fire in a fight.** It is `touchesBegan` with three touches in the
   event, so a third finger landing while two are down: the movement stick, a camera swipe and one
   button are three contacts. It was like that before this item, the task kept it as the manual
   way up, and it was not changed -- but it is the one route by which the keyboard can still come up
   over play, and putting a hold time on it (or asking for a menu) is the fix if a fight ever does.

**The check.** On the iPad, from the main menu: New, and through to the race menu. Pick a race, press
X (Done) and Accept on "Finish and name your character?". `fnv.log` must then read, in order,

```
[overlay] text field open (keyboard down)
[overlay] keyboard raised for the text field
```

with the system keyboard up over the name box. (At launch the log carries one `text field state
unreadable` line, then `text field closed`, before the guest is mapped; that is normal and, on the
Mac, was the only such pair.) Type a name with a capital: it must appear in the box
as typed; delete must remove a character; Return must accept it, and the log must then read

```
[overlay] text field closed (keyboard up)
[overlay] keyboard put away, the text field closed
```

with the keyboard gone. Then check that it stays gone: the rest of character creation and the first
minutes of play must produce no further `text field open` line. The console is the second test where
there is still a way to open one -- a hardware keyboard's backtick, now that the tap is gone: the reading
goes to 1 and the keyboard follows it up and down. If the name box opens and the log has no `text field
open`, the signal is wrong for the device: read `[overlay] text field state unreadable` and set
`FNV_TEXT_FLAG`. There is no tap to fall back on any more, so a wrong address now means no keyboard at
all until the flag is set.

**Confirmed on the device, 3 December: the keyboard comes up for the name and the name can be typed.** The
report was "клавиатура работает", and it is a report from the screen rather than from the log -- the game
truncates `Documents/fnv.log` at startup and the device was launched again before the log was pulled, so the
run that proved it is gone. The run that was pulled afterwards never opened a text field, and its two lines are
the change log doing exactly what it was written to do: `text field state unreadable (keyboard down)` at
startup, before the guest is mapped, and `text field closed (keyboard down)` once the reading becomes readable.

**The three-finger tap is gone, 3 December, on the owner's instruction ("убери совсем жесты").** It was
the manual way to the keyboard, redundant once the automatic one works -- and it was never only a
keyboard gesture: it ran on `touchesBegan` with three touches, so with the stick, the camera and a button
down the third touch was swallowed and the button never fired. A test reproduces that on the old overlay
and passes on this one, and `tests/ios_layout_test.py` now refuses an overlay whose source mentions
`allTouches`, `GestureRecognizer`, `tapCount` or `numberOfTouches`. `tests/text_entry_test.c` is reframed
on the reason the edge rule survives the tap: iPadOS's own dismiss key. What stays is the editor's own pan
and tap recognisers, which are how a control is dragged and selected.

`TOUCH-CONTROLS.md` also promised a "double-tap with three fingers" standard-controller overlay and a
four-finger hold to recover the editor, and the README repeated the latter. Neither exists in this app:
they are inherited text from the Fallout New Vegas shim this touch layer came from (`d2899f2`), the same
section naming Fire, Aim, VATS, Pip-Boy and two test files that appear in no commit. Both are struck.

## 12. The control layout changes during a load between locations

A loading screen holds input, so the menu count is above zero, so the overlay switches to the menu
layout for the length of the load and back afterwards. Nothing is broken by the rule as written --
it is the rule that is wrong here: a load is not a menu the player can act in, and swapping the
controls under them twice per doorway is worse than leaving them alone. The signal to tell the two
apart is in hand after item 2: a loading screen draws 29-45 a frame against a menu over a world at
800-2,300, and `world_state.h` already takes a draw count.

**Done in the code, 3 December; not yet seen on a device.** Ten recorded teleports were read first, and
they changed the shape of the problem twice. A doorway was **three** layout changes, not two: every log
prints `dialogue layout` between the menu layout and the gameplay one, because the dialogue byte reads 1
with the menu count at 0 for at least 67 ms inside the last loading hitch. And neither signal alone would
have done it -- at the start of a load the count leads the draws by up to a third of a second (the hitch
frame still presents 842-1,079 world draws), and at the end the draws trail the count (the last loading
frame presents 36 draws with the count already 0). A plain draw threshold would have got the end wrong.

The rule is `upstream/recomp/host/load_screen.h`, a plain header beside `world_state.h`: a change in the
menu count is believed only once the world has been drawn for 4 presented frames and 100 ms in a row since
the count last changed. It holds when the count rises over a world, and when it falls to 0 while what is on
screen is not a world (that case is "load game" from the pause menu). A frame under 100 draws restarts the
counts, so a hitch inside a loading screen is not mistaken for the world coming back. It lets go after 15 s
so a menu that never draws a world cannot be frozen out, and it holds only over a world that `world_state.h`
says is up, so the main menu and the first load from it are untouched. `FNV_LOAD_HOLD_FRAMES=0` restores the
old behaviour in the same binary; `FNV_LOAD_HOLD_MS`, `FNV_LOAD_DRAWS` and `FNV_LOAD_MAX_MS` are the rest,
and all four defaults are untuned.

The cost, and the thing to watch: every menu is believed about 0.1 s later than before, and a menu that
draws under 100 a frame would keep the previous layout for 15 s. Only the journal (1,667-1,713 draws) and
the console (847) are measured; the map, the skill screen and the race menu are assumed to clear 100.

**What to look for on the device.** Walking through a door from play should print

```
[overlay] f=N load screen: 36 draws a frame (< 100) with menu depth 1, layout held
[overlay] f=M load screen over after ~4 s: a world drawn for 4 frames and 0.1 s again, layout released
```

with no `menu layout`, `dialogue layout` or `gameplay layout` line between them -- the old build printed
all three, once each, per load. Opening the journal, inventory, map or skill screen from play should print
its layout line within about 0.2 s and no `load screen:` line at all, and neither the first load from the
main menu nor a new game's race menu should print one. Doors themselves are the assumption: only console
teleports are in the logs.

## 13. Gamepad support

Nothing on iOS calls `fnv_pad_physical_state`, so `fnv_pad_connected()` is always 0 and the
settings screen's **Automatic** for on-screen controls behaves exactly like **Always** --
`TOUCH-SETTINGS.md` says so in writing and promises this item. The work is the GameController
framework wired to `ios/FNVPad.c`, which already models the pad the game reads; when it lands,
Automatic starts working with no change to the settings screen, and
`FNVSettingsControllerDetectionWired` flips so the wording follows.

## 14. The player's face is black, and it was one draw the renderer dropped

Reported from the device: the player's own face is black and NPC faces are correct. That is the whole
report; nothing was said about the body or about which menu it was seen in.

**Reproduced on the Mac, 3 December -- the first thing to know, because it means this is the port and
not the iPad.** The iPad's save for that character ("qqq", level 1) was copied into the Mac's save
folder and loaded with `scripts/capture/face3p.script` (generated by `mkface.py`: load, press the right
stick to go third person, sweep the camera round). In the world the head is black where the skin is --
hair, eyes and the shape of the beard are drawn -- with the pre-fix binary. Opening the race menu
(`face.script`, `showracemenu`) on the same load shows the same head with a correct skin tint.

**The cause, measured.** `FNV_RT_DIAG=2` (below) on that run printed, among the passes into textures:

```
[d3d9] CreateTexture (render target #30) 256x256 lv1 fmt 0x15 usage 0x1 pool 0 -> 0x730cf0b0
[metal] pipeline build 10.1 ms on a pipeline thread
[rt] frame 1628 texture 0x730cf0b0: 256x256 fmt=21 level=0/1 ... not cleared, issued 1 encoded 0 skipped-for-pipeline 1
```

A square A8R8G8B8 render target is created and exactly one draw is aimed at it. Its pipeline was not
built yet, so the asynchronous path (item 4) **skipped the draw** and asked for the pipeline in the
background. The renderer is right to do that for anything drawn to the screen, because the same draw
comes round next frame. Nothing comes round for a texture the game fills once: this one was drawn into
by one pass in the whole 3,350-frame run, the texture stayed as it was allocated (zeroed, which is black
and transparent), and the head sampled it for the rest of the session.

What singles this texture out is in the same log, not argued: thirteen textures had a pass with a
skipped draw; the other twelve (the scene target, the tonemap chain, a 512x512 and a 512x1024 target)
were drawn into again, 3 to 6,876 passes each, and recovered within a frame. This one has one pass.
The device log taken with `FNV_RT_DIAG=1` has the same shape: one `[rt]` line for `256x256 fmt=21`, in
a window of frames where the `[perf]` lines' `skipped_draws` went from 10 to 11 -- one draw, which is
what the Mac's line says -- and the load screen's draw rate (35 draws a frame) rather than the world's.

**The device log's line meant something other than it said, and the reason is a bug in the diagnostic
that is now fixed.** Its `256x256 ... 0 draw(s)  <- nothing was drawn into it` was the difference of
`s->draws` between the start and the end of the pass. That counter moves *before* a draw is checked, so
it counts draws that were refused, and a pass opened by a draw begins after that draw was counted, so
the opener is left out unless the pass ends because the next pass's first draw arrived. The tonemap
chain's `1 draw(s)` lines were exact, by that cancellation; the face's pass ended on something else, and
"nothing was drawn" was one draw, dropped. `FNV_RT_DIAG` now prints three numbers per pass -- issued (reached a pass), encoded (reached the encoder), skipped for
pipeline -- and `FNV_RT_DIAG=2` prints a pass whenever it differs from the last pass into the same
texture, with the count of identical ones before it, instead of the first pass of each shape (a face
and a shadow cascade can share a shape; a texture drawn every frame floods a line per pass).

**The fix** is in `setup_draw` (`d3d9_metal.m`, "A draw into an auxiliary texture is not skipped"). A
draw whose colour target is a texture smaller than half the back buffer's area builds its pipeline on
the frame's thread when there is none and waits (up to a second, not charged to the frame's budget) for
one already being built. Everything else is as before. After it, the same pass reads
`issued 1 encoded 1 skipped-for-pipeline 0` and the face has its skin in third person
(`build/capture/face3p.black` before, `face3p.fixed` after: frames 3202 and 3247 are the same camera
position). `FNV_PIPELINE_SKIP_TEXTURE=1` puts the old behaviour back; on the fixed binary it restores
`issued 1 encoded 0 skipped-for-pipeline 1` for that pass.

Why not every texture: the scene is drawn into a texture the size of the back buffer, and that is where
nearly every pipeline of a save load is first asked for (the device's `skipped_draws` went from 11 to
143 in the frames around its world load). A first
version of this change exempted every texture, and its log showed 1830x1144 draws building on the
frame's thread in the first frames of the world -- exactly the stall the asynchronous path was written
to remove, on a cold install. It gave the same face. The scene is redrawn every frame, so nothing is
lost by skipping there; what is left (shadow maps, reflections, the tonemap chain, a face) is a handful
of pipelines. A size is the one property of a target known before its first draw.

**Tests.** `tests/async_pipeline_test.m`, which drives the real Metal path with authored shaders, has a
new section 8: a draw into a quarter-size texture whose pipeline is not built renders in the frame that
wanted it, not skipped and not asked for; the same draw into a texture the size of the screen is still
skipped; a draw into the small texture whose pipeline is already being built waits for it with the
frame's budget spent, and renders; and the switch brings the dropped draw back. Checked to fail both ways
it can be wrong: with the exemption removed the small-texture checks fail, with it applied to every
texture the screen-size check fails.

**Not isolated.** The change covers every auxiliary texture target, not the 256x256 one alone, and I
did not run it on that pass alone. That this texture is the face rests on the data above -- the only
texture whose single draw was dropped, created just before it, and the face turning from black to correct
in the one change that made that draw land -- and **not on having seen the head's draw sample it**. If a
run ever shows the face black with that line reading `encoded 1`, this is the wrong texture and the next
step is `FNV_FIND_DRAW` on the head's draw to see which texture it binds. The second run of the
`FNV_PIPELINE_SKIP_TEXTURE=1` comparison ended at frame 1249, before its screenshots, so the switch is
shown by the `[rt]` line and not by a frame.

**Ruled out on the way.** `D3DXLoadSurfaceFromSurface` (zero calls in a black-face session on the
device and none on the Mac); `GenerateMipSubLevels`, which was a silent stub and is now logged (never
called in any of these runs); fixed-function draws (`ff-skipped 0`); copies (`StretchRect` is called once
per run, the depth buffer to an INTZ texture, whole surface to whole surface, and `GetRenderTargetData`
not at all); any `[d3dx]` line at all.

**Left.**

* **Not run on the iPad.** The Mac showed the pass dropped on a Mac timeline; the iPad's is different --
  a cold compile costs 180-384 ms there (item 4), so a draw is no less likely to be dropped --
  and iOS has no interpreter fallback. The fix does not depend on the timing, because it builds or waits
  rather than racing, but its cost there is unmeasured: the first draw into each small texture builds
  its pipeline on the frame's thread, and on a cold install that is 180-384 ms each. Read `[metal] a draw
  into a ... texture needed a pipeline that was not built` lines (the first 16 are logged) and the `[slow]`
  lines of the first load.
* **A one-shot target at half the screen or more** would still be dropped. None is known.
* The race menu's re-composites (the player changing tint) were seen correct before the fix, on a warm
  Mac; whether one can land on a not-yet-built pipeline on a cold install is not known, and with the fix
  it would wait rather than drop.
* The `FNV_RT_DIAG` copy notes, `GenerateMipSubLevels` and render-target `CreateTexture` lines stay: free
  when idle, and each answered a question here.

---

## Loose ends from the tooling, worth half an hour

The `iTexMipMapSkip` 0-versus-1 measurement left the Mac's `SkyrimPrefs.ini` at `1` although its
own backup recorded `0`: the restore on exit did not fire. The value it was left at is the right
one, which is luck rather than design. Any script that edits the player's configuration should be
checked for the same hole.

**Checked 2 December for the settings screen's write path** (`ios/FNVGameGraphics.*`): it has no restore
step to forget, because it never writes a value temporarily; every change is one complete file, written
atomically, read back, idempotent, with a copy of the original taken once before the first change and never
replaced (`TOUCH-SETTINGS.md`, "Where it is written, and why it cannot leave the file wrong"). The
scripts under `scripts/` and `tools/` were not audited.
**Found by re-emitting the translation, and fixed: `quick-install.sh` could not have linked a fresh
install.** `shims_gamealloc.c` is compiled into every build and always declares `g_orig_a48d60` and
`g_orig_a487b0`, which only exist when `emit.py` is given `--native a48d60,a487b0` -- and neither of the
installer's two emit invocations passed it. Whoever ran the allocator experiment re-emitted by hand and
never put the flag back. The failure is as late as it can be: every translation unit compiles, then the
link fails on two undefined symbols, which is an hour of CPU to find out. Both invocations now pass it,
with the reason beside them, and `tools/translate/README.md` says it too. The shim stays off unless
`FNV_GAME_ALLOC=1`; the flag is about how the two functions are named, not about using it.

**Found there while looking, not fixed:** `macos/FNVApp.m`'s `applyIniSettings` writes the last section
without a final newline and splits CRLF text on both characters, and the host's `WritePrivateProfileStringA`
append to an unterminated last line without a terminator. The Mac's own `SkyrimPrefs.ini` shows both: a blank
line after most lines, and `bReflectSky=0iWaterReflectHeight=512` where two lines belong.

---

## 15. RaceMenu (`NiOverride` & `CharGen`) — deferred past v0.2

**Status:** Excluded from the shipping `v0.2` build while keeping the clean-room source code on disk.

**What is already built (retained in repo):**
- `upstream/recomp/host/skse/skse_plugin_nioverride.{c,h}` and `upstream/recomp/host/skse/skse_plugin_chargen.{c,h}`: clean-room `NiOverride` v6 (157 Papyrus natives, node/armor/weapon/skin overrides, overlays, body morphs, transforms, extra data, dye colors, Scaleform plugin) and `CharGen` v6 (`.jslot`/`.slot` presets, Scaleform plugin).
- Cosave hooks (`skse_cosave.c`), plugin pack generator helpers (`tools/build_skse_plugin_pack.py`), and headless unit tests (`tests/skse_test.c`, `#ifdef SKSE_ENABLE_RACEMENU`).

**Why it was deferred from v0.2:**
- On-device testing with real RaceMenu (`RaceMenu.esp` / `RaceMenuPlugin.esp` + `SkyUI`) hit runtime errors/compat gaps that need focused debugging in the real `RaceSex Menu` environment before bundling as supported.

**What remains for a follow-up release:**
1. Diagnose and fix the device RaceMenu runtime error(s) (Scaleform `RaceMenuBase` / `RaceMenu.swf` lifecycle, `NiOverride`/`CharGen` init order, `NiNode` / `NiAVObject` / `FaceGen` guest struct bindings, and `CharGen` preset/slider integration).
2. Verify end-to-end with real RaceMenu 3.4.5 installed on Mac and iOS without warnings or missing features.
3. Re-enable `skse_plugin_nioverride.c` and `skse_plugin_chargen.c` in `tools/build_ios.py`, `skse_plugins.c`, `skse_cosave.c`, `tools/build_skse_plugin_pack.py`, `ios/mods/FNVModManager.m`, `ios/mods/FNVModOrganizerViewController.m`, and `tests/`.
