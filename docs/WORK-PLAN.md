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

Note while doing this: the stored render scale on the device is **100 %**, while the application's
own default is 65 % (`ios/FNVSettings.m:45`). At 100 % the game renders 2360×1640 instead of
1600×900 — 2.7× the pixels, and every render target with it. That is the largest single lever on
memory, and it is currently wide open; whatever the settings screen ends up looking like, this
should be visible and adjustable.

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

## 4. The first use of an effect still costs a hitch, on every launch

Reported: the first fire spell hitches every time — after reinstalling, after quitting and
reopening, and even after loading a save; after that first time it is free.

Judge this again after item 0, because the switches on the device were restoring exactly the
behaviour this describes. If it survives that, there are two known reasons it would:

**The pipeline cache never gets written.** The log shows the write failing three times with

```
[metal] pipeline cache write failed: Failed to generate machO: error: cannot pack ...
expecting 'fragment' stage in pipeline no. '28'
```

Something is being added to the `MTLBinaryArchive` without a fragment stage, and one bad entry
makes the whole archive unserialisable, so `pipelines.metallib` never lands and every launch
starts from nothing.

**And even a working archive would not be enough.** It holds the back-end pipeline build, not the
compile of the shader's MSL source, which is the expensive half. That half is served by Metal's
own on-disk cache, which is per installation and outside our control. If the first-use cost is to
go away across launches, we have to keep the compiled libraries ourselves — serialise them to a
`.metallib` we own and load it at startup — rather than hope the system cache survives.

Pair that with a preparation step at launch that drains the prewarm queue before the player gets
control, so what is left is paid once, in a place where waiting is acceptable.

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
