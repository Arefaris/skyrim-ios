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
   the Load list (Delete on the console) -- or the real flag found.
3. **That the header fractions land on the glyphs** (above), and where X is comfortable.
4. **Name entry.** The menu has a name field; whether selecting it raises the keyboard through
   the existing `input_text_wanted` path was not looked at.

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

## 6. Carried over, unchanged

The two layout-editor bugs from the phone (roadmap item 5): the movement stick cannot be moved
because it is a zone rather than a control, and the editor's own top bar covers the buttons
underneath it on a small screen.

---

## Loose ends from the tooling, worth half an hour

The `iTexMipMapSkip` 0-versus-1 measurement left the Mac's `SkyrimPrefs.ini` at `1` although its
own backup recorded `0`: the restore on exit did not fire. The value it was left at is the right
one, which is luck rather than design. Any script that edits the player's configuration should be
checked for the same hole.
