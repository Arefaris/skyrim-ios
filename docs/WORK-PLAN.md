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
  file lacks 15 of the 40 settings a preset states, so it is 24 to 39 settings from each of the four. (The
  iPad's file was not read; this is the table's five rows laid over the shipped default.)
* **The macOS launcher's presets are not these presets.** Its table is hand-tuned and benchmarked and
  differs from the shipped files (its Low: anisotropy 0, shadow distance 1500; `low.ini`: 1 and 2000). The screen follows
  the shipped files. Whether the Mac should too is open.
* **Three of the preset's keys are deliberately not taken: `iMultiSample`, `iWaterMultisamples`,
  `bFXAAEnabled`.** The D3D9 layer hands the game's multisample type to Metal as a real multisample target at
  the render size, so Medium's 4x or High's 8x would multiply render-target memory; anti-aliasing is the
  app's own setting.
* **A file with Primary/Secondary shadow resolution but no `iShadowMapResolution` crashed the Mac**
  (SESSION-REPORT-2026-11-19, section 8), and the shipped default is exactly that file. Every preset and every
  shadow-resolution change now writes all three keys. The launch code does not add the key to a fresh seed;
  whether the iPad's own file has it is the first thing to look at in the device check.

**Still open in this item.** Seeing it on the iPad (the checklist is in `TOUCH-SETTINGS.md`), above all whether the
game writes its own graphics values back over a change made while it runs, which would make the screen look
as if it did nothing and was not verified. High and Very High on the A16 have never been run, and neither has
anything in them that the macOS launcher does not write (`b30GrassVS`, HDR, the decal block, mesh and terrain
LOD distances). Applying either is also the first time texture skip 0 is tried on the iPad since the early
crashes; the screen asks before raising texture memory. No preset is recommended as a default: there is no measurement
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

**Checked 2 December for the settings screen's write path** (`ios/FNVGameGraphics.*`): it has no restore
step to forget, because it never writes a value temporarily; every change is one complete file, written
atomically, read back, idempotent, with a copy of the original taken once before the first change and never
replaced (`TOUCH-SETTINGS.md`, "Where it is written, and why it cannot leave the file wrong"). The
scripts under `scripts/` and `tools/` were not audited.
**Found there while looking, not fixed:** `macos/FNVApp.m`'s `applyIniSettings` writes the last section
without a final newline and splits CRLF text on both characters, and the host's `WritePrivateProfileStringA`
appends to an unterminated last line without a terminator. The Mac's own `SkyrimPrefs.ini` shows both: a blank
line after most lines, and `bReflectSky=0iWaterReflectHeight=512` where two lines belong.
