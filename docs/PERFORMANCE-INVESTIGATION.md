# Frame timing investigation

This diagnostic records one `[perf]` line beside the existing two-second Metal
summary. It preserves the compiler optimization level, crash tracing, settings,
rendering, shader math, audio and number of frames in flight for comparison.

| Metric | Meaning |
| --- | --- |
| `interval_ms`, `max_interval_ms` | Average and maximum elapsed time between calls to Present. Includes game logic, rendering submission and waits. |
| `main_cpu_ms` | Actual CPU time consumed by the thread running the game's frame, averaged over those intervals. Excludes time that thread sleeps or waits. Does not include worker threads. |
| `cpu_intervals`, `cpu_rejected` | Accepted CPU intervals and rejected samples. A changed presenter thread, missing clock, or CPU duration exceeding the wall interval cannot be combined into the CPU average. |
| `present_ms` | CPU wall time spent in Present, including drawable acquisition and the in-flight buffer wait. |
| `drawable_wait_ms` | Time spent acquiring a drawable; may include display or GPU backpressure. |
| `inflight_wait_ms` | Time spent waiting for an upload ring slot after submission. |
| `gpu_ms` | Average GPU execution duration of completed present command buffers, from Metal's GPU timestamps. These asynchronously completed buffers can belong to earlier frames. |
| `gpu_completed`, `gpu_unknown` | Valid and unavailable GPU timing samples. `gpu_ms=-1` means unknown, never zero-cost rendering. |
| `compile_ms_total` | Total shader/pipeline compilation time accumulated in this reporting window. It is a total, not a per-frame average. |
| `upload_peak_kib` | Maximum per-frame usage of the existing vertex/index/constant upload ring in this window. |
| `footprint_mib` | Current physical footprint of the host process, including the loaded game. `-1` means unavailable. |
| `thermal`, `low_power` | ProcessInfo thermal state (0 nominal, 1 fair, 2 serious, 3 critical), and Low Power Mode. |

Compare stable gameplay windows in the same view. Loading, menus, backgrounding,
resuming and pipeline creation must be identified separately. A large frame gap
remains visible in `max_interval_ms`; it is not silently removed from the mean.
GPU timestamps cover normal Present submissions; an explicit screenshot dump has
an additional synchronous command buffer and should be excluded from a benchmark.
Core Animation FPS may count the independent touch overlay rather than game frames.

The actual offscreen Metal pixel fixture also checks interval arithmetic, window
reset, missing/invalid GPU timestamps, the native thread CPU clock and the
production command-buffer completion handler. Successful fixture execution is
validation of the measurement path, not proof of gameplay performance.

The next controlled comparison uses `tools/build.py --no-call-trace`, exposed as
`call_trace=false` in the private build workflow. It keeps `-O1`, x86 arithmetic,
all bounded state probes, trap reporting, graphics and user settings. Only the
per-function `RT_ENTER` ring writes are omitted. The IPA records the selected
mode in `FNVGuestCallTraceEnabled`. This is a candidate until a matched phone
comparison measures its effect; the thermal state must be considered separately.

## What the hitches are made of (28 November 2026)

Measured on the Catalyst build, A18 Pro, render scale 65%, the same scripted run each time
(`probe2.script`: boot, load a save, walk, open menus), `FNV_SLOW_FRAME_MS=50`. Seven runs,
before and after the change interleaved so a thermal trend cannot be mistaken for an effect.

### Native atomics instead of import calls

The translator now emits the ARM64 atomic for the five interlocked imports where the game calls
them through the IAT directly (`rt.h` `rt_il`, `emit.py` `emit_il`, 11,011 call sites).

| | host import calls in slow frames | hitch total | worst frame | main cpu |
|---|---|---|---|---|
| before | 18.7 / 23.8 / 25.8 M | 3.0-4.6 s | 626-1887 ms | 9.7-10.4 ms |
| after | 10.9 / 11.0 / 12.4 / 14.5 M | 2.7-3.9 s | 545-665 ms | 9.6-11.1 ms |

Host boundaries roughly halved; frame time unchanged within a spread the harness cannot resolve.
The reasoning that predicted otherwise was wrong in one specific way: the per-import counter is
summed across threads, so a frame reporting 7.25 million interlocked calls in 75 ms of wall time
is not a critical path -- it is several worker threads spinning on a lock at around 10 ns a call.
The remaining half comes from the other call form, `mov ebx,[slot]` once and `call ebx` in a loop
(about 1,500 sites), which needs dataflow across blocks to recognise and was left alone.

### Shader prewarm is not the cause, and is worth keeping

The largest hitch in the first runs (1.76 s) landed in a window with `compile_ms_total=1030`, so
the background prewarm looked like the culprit: four threads translating and compiling shaders at
`QOS_CLASS_UTILITY` while the game loads a cell. `FNV_NO_PREWARM=1` falsified it. With prewarm
off there were **more** hitches, not fewer (57 and 31 slow frames against 25 and 25), because the
compiles move into the frames that need the pipelines. The 1.76 s frame was a cold Metal shader
cache after a fresh build: by the third run compile time in that window was 55 ms and the frame
was 665 ms. A new build, or a new install on the device, pays this once.

### What is left: pages, not calls

Every warm hitch is memory being touched for the first time.

| frame | duration | imports | page faults | footprint |
|---|---|---|---|---|
| 1 (boot) | 300-370 ms | 3-8 M | +66,000 (895 MiB of new pages) | 1143 MiB |
| 1476 (save loads) | 490-630 ms | 1,200 | +4,300-25,000 | 1830 MiB (+198) |
| 1659 | 416 ms | 106,000 | +75,219 (1150 MiB of new pages) | 2418 MiB (+568) |
| 1667 | 494 ms | 537,000 | +7,748 | 2295 MiB (+136) |

75,219 faults in one 416 ms frame, at a few microseconds each for the zero-fill and the VM work,
is a large part of that frame on its own, and the footprint climbs to ~2.5 GB over the run. The
next thing to try is therefore the guest allocator rather than the import boundary: fault the
pages in ahead of the guest's first touch, in larger chunks, off the frame's thread -- and find
out why 2.5 GB is needed for a 1830x1144 picture of Skyrim LE at all.

### Not zeroing memory that is already zero

The guest heap took 1089 MB off its bump pointer over a run, 949 MB of it through `VirtualAlloc`,
and zeroed every byte of it on the way out. The guest space is one anonymous mapping, so those
pages were already zero and, more to the point, not yet resident: the `memset` wrote zeros over
zeros and made the whole allocation resident, including the part the game never touches. The
fixed-address reservation path had always relied on fresh pages reading as zero -- a commit inside
a reservation is handed over untouched -- so this only makes the rest agree with it. A block
coming back off a free list is dirty and is still zeroed; `VirtualFree` keeps the reservation and
never returns pages to the bump pointer, so nothing `gpages` hands out can be dirty.

Five interleaved runs, against the build immediately before:

| | peak footprint | page faults in slow frames | new pages | hitch total |
|---|---|---|---|---|
| before | 2422 / 2509 MiB | 165,000 / 225,000 | 2322 / 3245 MiB | 3.3 s |
| after | 1818 / 1865 / 1821 MiB | 108,000 / 126,000 / 180,000 | 1432 / 1691 / 2387 MiB | 3.0 / 3.4 s |

**About 600 MB less resident memory**, a third fewer page faults, and a gigabyte of zeroing per run
that no longer happens. The run reports it directly: `skipped 1043 MB that was already zero`.
Frame time again did not move -- the faults are spread across the frames that allocate rather than
concentrated -- but on a 6 GB phone that was sitting at 2.56 GB, headroom is the scarcer resource,
and it is what decides whether iOS keeps the app alive.

### On the device (iPad15,7, 28 November 2026)

Same device, same 100% render scale at 2360x1640, thermal state nominal in both, `FNV_SLOW_FRAME_MS`
left at 100 so the two sessions' slow-frame counts mean the same thing. Played by hand, so the
route is not identical -- which is what the per-draw-count bands below are for.

| | before (`931a08c`, 348 s) | after (`7cc59a9`, 388 s) |
|---|---|---|
| peak footprint | 2673 MiB | **1946 MiB** |
| frame median | 35.2 ms | 35.4 ms |
| GPU median | 37.8 ms | 31.4 ms |
| main cpu median | 12.0 ms | 10.5 ms |
| drawable wait | 14.0 ms | 13.7 ms |
| shader compile, total | 1491 ms | 2893 ms |
| slow frames | 16, together 5790 ms | 26, together 9165 ms |

The 727 MiB is the result, and it is larger than on the Mac. The hitches are not attributable
either way from this pair: the new session is 40 s longer, rendered about 37% more frames, and paid
twice the shader compilation because installing the IPA wipes Metal's on-disk shader cache -- the
same cold-cache effect that produced the one 1.76 s hitch on the Mac. That question needs one more
session with the cache warm.

Windows grouped by draw count, which is the closest thing to comparing the same scene:

| draws/frame | before: frame / GPU / cpu | after: frame / GPU / cpu |
|---|---|---|
| 700-1200 | 28.2 / 37.7 / 11.9 ms | 26.4 / 33.5 / 10.7 ms |
| 1200-1700 | 29.4 / 38.0 / 12.7 ms | 28.3 / 36.1 / 14.1 ms |

What the session says plainly is that the iPad is GPU-bound and the player is running at 100%:
GPU median 31-38 ms against a 35 ms frame, with 13.7 ms of every frame spent waiting for the
drawable. The largest lever available on this device is therefore the render scale, which is a
setting rather than a change -- 65% on the Mac left the GPU median where it was but halved the
worst frame. Nothing measured today touches the GPU.

### What the hitches actually are: the game's own zlib, translated

Three measurements in sequence, each answering the question the last one raised.

**One: the frame's thread is not computing.** The slow-frame line now prints the presenting
thread's own CPU clock. In a 665 ms frame it advanced by 0.0 ms, in a 559 ms frame by 135. So the
hitch is not translated code grinding on the frame thread; that thread is blocked.

**Two: the process is not idle either, and it is not parallel.** Adding every thread's CPU over
the frame separates a wakeup that never arrived from work that genuinely takes that long:

| frame | wall | the frame's thread | every thread together |
|---|---|---|---|
| 1477 | 665 ms | 0.0 ms | 557 ms |
| 1660 | 559 ms | 135 ms | 307 ms |
| 1659 | 377 ms | 0.0 ms | 141 ms |
| 3161 | 285 ms | 92 ms | 297 ms |

On eight cores, busy workers would burn several times the wall clock. This is about *one* core's
worth: a single thread works and the rest wait on it. The hitch is serial work, not latency and not
contention -- the per-primitive wait accounting confirms the frame thread sits in
`WaitForSingleObject` on one event while that happens.

**Three: which work.** Sampling the load window, 95% of samples are threads waiting, and among the
rest one function dominates everything: guest `0x91d870`, 1374 samples, 3.4x the next and about a
sixth of all busy samples; with its three neighbours in the same module, a fifth.

That function is **zlib's `inflate_fast`**. Its prologue reads a `z_stream` at the standard offsets
(`avail_in` 0x0, `next_in` 0x4, `next_out` 0xc, `avail_out` 0x10, `state` 0x1c) and computes
`in + (avail_in - 5)` and `out + (avail_out - 257)`, which are that function's two signature
bounds; `TESV.exe` carries zlib's own error strings ("invalid distance too far back", "incorrect
header check", "need dictionary"), so zlib is statically linked into the game. Loading a cell
decompresses the BSA archives, and that decompression is running as translated x86.

**So the hitches are the game decompressing its archives on one thread, in our translation of
zlib.** There is no bug to fix and nothing is waiting on nothing; the work is real and single-file.

What follows from it:

- The lever is not the translation's per-access overhead. Removing the memory barriers left the
  load hitch at 543 ms against 572-641 with them -- inside the noise. It is the instruction count,
  not the ordering.
- The one large single-purpose fix is to stop translating the decompression and do it natively:
  zlib ships with the OS. A shim at the public `inflate` boundary keeps a host `z_stream` beside
  the guest's and runs on the guest's own buffers, which are in our address space already. Worth
  about a fifth of the loading CPU on the evidence above.
- Beyond that, no single function stands out: the remaining busy samples spread across dozens
  (mesh parsing, physics, the interface) at 1-5% each. That part is the broad cost of translated
  code being several times slower than native, and it has no shortcut.

### -O2, which nobody had tried

The translated units were compiled at `-O1` from the beginning, and the level had never been
measured -- the build script had no way to pass another one. Six interleaved runs:

| | `-O1` | `-O2` |
|---|---|---|
| frame median | 30.6 ms | **28.1 ms** |
| hitch total | 4465 ms | 3663 ms |
| the save-load frame | 1314 ms | 1125 ms |

About 9% of frame time for a build flag, and nothing outside the noise on the hitches, which fits
everything else measured here: the hitches are not instruction throughput. `-O2` is the default
now. Compile time roughly doubles, which the per-unit object cache absorbs after the first build.

### What the community already knew, and what of it applies

Skyrim LE's stutter has been worked on for fourteen years, and one of its documented causes is
exactly what the frame reports show from the inside. Sheson's memory patch (in SKSE 1.7+, and SSME
before it) exists because the engine allocates two 256 MB blocks at startup and, when the first
fills, allocates more -- which produces freezes, infinite loading screens and crashes. A 377 ms
frame here grew the guest heap by 273 MB and took 40,000 page faults doing it.

Two things follow, and the second is the stronger:

- **Enlarging the first block**, which is what the patch does, cannot be applied the way the mods
  apply it: SKSE injects a DLL and SSME edits the running process, while here the constant is
  already compiled into the translated C, so patching the PE image would change nothing.
- **Replacing the allocator outright**, which is what Crash Fixes' `UseOSAllocators=1` does ("it
  completely disables Skyrim's memory allocator and uses regular C malloc, so memory blocks will
  not exist anymore"), fits this port better than it fits Windows: `HeapAlloc` is already our own
  heap, so routing the engine's manager to the same place leaves one allocator and no blocks to
  overflow. `emit.py --native` leaves a chosen guest function to the host while keeping its
  translation as `g_orig_<addr>`, so the shim can hand back anything it does not mean to take over.

`MemoryManager::Allocate` and `::Deallocate` were identified from our own translation rather than
from a published address: all six of the game's `VirtualAlloc` calls are in one module
(0xa4c534-0xa4f870), `0xa48d60` is its most-called function (5,598 call sites; it reads the TLS
array and indexes per-thread bins) and `0xa487b0` its second (4,900 sites; it takes a pointer and
compares it against a block's bounds). `RET 0xc` and `RET 0x8` give the argument counts.

A correction worth recording: the "Skyrim Stutter Remover" on Nexus is not what its name suggests
to someone who knows the Fallout tool of the same family. The Skyrim one is a `d3d9.dll` frame
limiter for the 64 Hz physics bug, which is irrelevant at the 28-40 fps this runs at. The
critical-section and frame-pacing work belongs to the Fallout/New Vegas version, and whether any of
it transfers to Skyrim is unverified. Our own measurements are the better guide.

### Two fixes taken from the community, both measured, both rejected

**Replacing the game's allocator with ours** -- the port's version of Crash Fixes'
`UseOSAllocators=1`. It works: the game runs to the end of a scripted session with
`MemoryManager::Allocate` and `::Deallocate` routed to this heap, and the heap report shows the
traffic arrive (79 MB in size classes where there had been 3). It just does not pay:

| | the game's own | ours |
|---|---|---|
| frame median | 38.8 ms | 39.8 ms |
| hitch total | 4323 ms | 5100 ms |
| peak footprint | 1845 MiB | 2090 MiB |

The mods fix a Windows problem this port does not have. There, overflowing the first block means
the engine asking the OS for more memory on the frame's thread; here `VirtualAlloc` is a bump
pointer and nothing is zeroed, so the allocation was never the cost. The extra 245 MiB is this
heap's power-of-two size classes rounding requests up further than the engine's own pools. The
shim stays in the tree, off, because the mechanism (`emit.py --native`) is what a native zlib will
need too.

**Faulting pages in ahead of the guest**, to move 40,000 zero-fill faults off the thread the frame
waits on. Two attempts, both unsafe, and the second one subtly so. Preparing the region just
handed out means writing zeros behind a guest that has already started using it: the memory
manager's block headers were erased and the game killed itself (`TerminateProcess 0xc0000417`,
with 0xa4e9a3 and 0xa4ec70 on the stack -- its own allocator). Preparing the space *above* the bump
pointer instead looks safe and is not: the allocator hands that space out while the helper thread
is still writing in it, and it crashed two runs in three. Doing it properly needs a watermark the
allocator honours before handing out memory, and the single surviving run gave 3532 ms of hitches
against 3761 without it -- inside the noise, for 364 MiB more resident memory. Removed; the lesson
is in `gheap.c` where the next person will look.

So of the levers tried against the hitches -- native atomics, no redundant zeroing, no memory
barriers, no shader prewarm, -O2, the game's allocator, prefaulting -- only `-O2` moved the frame
and only the zeroing moved the memory. The hitches themselves are what the profile said they are:
real, serial work, with zlib the largest single piece of it.

## The hitch at the weapon draw: a shader compile on the frame's thread (29 November 2026)

The user's complaint was precise: in `scripts/capture/weapdraw.script` the frame drops exactly when
the character draws a weapon while holding magic in the left hand, and in play on the iPad the
hitches arrive with magic, explosions and shouts -- effects being seen for the first time. The
device log had already said what that was: eleven pixel-shader compilations of 180-384 ms spread
through one session, none in a warm re-run.

### The number that was wrong

Every frame report printed `compile 0.0` for those frames, which is why the compiles had never
been caught in the act. The field was real and about the wrong interval:

```c
uint64_t frame_stall0 = stall_ns;        // at the top of Present
...
last_frame.compile = stall_ns - frame_stall0;   // fifteen lines later, still inside Present
```

A frame's compiling happens in its draws, and its draws are over by the time Present is entered.
That window measured the inside of Present, where nothing compiles. The baseline is now taken
against the previous Present's reading, so the window is the frame; and every compile that happens
on the frame's thread is logged whatever it cost, because that is the event that should not exist.

With the window corrected, the weapon-draw frame says it plainly. `FNV_SHADER_COLD=1` gives each
translated shader a unique tail comment so Metal's on-disk source cache cannot serve it, which
reproduces a freshly installed build without touching any cache on disk:

```
[probe] f=2580 0x1b39a72=256                                        <- weapon drawn
[slow] frame 2583 1221 ms = ... compile 1031.8 ... + guest 1220.4
[metal] shader compile 552.2 ms on THE FRAME'S THREAD (ps 0x6bb451b0)
[metal] shader compile 629.6 ms on THE FRAME'S THREAD (ps 0x6cb52110)
```

Over the whole scripted run: **239 shader compiles on the frame's own thread, 13,965 ms of them,
the worst single one 885 ms.** That is the hitch, named. It is not the translation, not the
allocator, not page faults: it is `newLibraryWithSource` called from a draw.

### What was changed

**Pipelines are built off the frame's thread, and the draw is skipped until one exists.** A miss in
the pipeline table means this exact combination of shaders, vertex layout, target formats and blend
state has never been drawn in this session, so whatever it would draw is new -- which is what makes
skipping it safe. Nothing that was on screen last frame is taken away, because a different pipeline
drew that. The draw reappears when the compile lands, a few frames later.

Three things bound it. A pipeline that has been missing for 90 presented frames is waited for
rather than skipped again; a frame will spend at most 10 ms waiting; and a wait that times out
gives up, backs off, and leaves the entry to be retried later rather than holding the frame.

**The prewarm keeps what it compiles.** It used to throw the compiled library away and rely on
having warmed Metal's on-disk cache, so the draw that needed that variant compiled it a second time
and merely hit the cache -- still a compile on the frame's thread, and on a cold cache the whole
cost, because the draw usually arrives before the prewarm has reached that shader. The function is
now published into the shader's variant cache, so the draw finds it already made and takes the
cheap path: when both stages are already compiled the only work left is the back-end build, and
that measured 9-30 ms for a whole run.

**The variant cache holds 32 instead of 16.** Past the end of that array a variant was translated
and compiled again on every pipeline miss that wanted it, silently.

### Before and after, cold cache

Seven runs of `scripts/capture/weapdraw.script` with `FNV_SLOW_FRAME_MS=60` and
`FNV_SHADER_COLD=1`. "Old" is the same binary with `FNV_PIPELINE_SYNC=1 FNV_PREWARM_DISCARD=1`,
which restores both behaviours exactly.

| | old | with the change |
|---|---|---|
| shader compiles on the frame's thread | 239, together 13,965 ms | **0, together 0 ms** |
| worst single compile on the frame's thread | 885 ms | -- |
| the weapon-draw frame | **1221 ms** (1032 ms of it compiling) | **no frame over 60 ms, any of the three draws** |
| frames over 60 ms | 66, together 27,795 ms | **24, together 3,556 ms** |
| worst frame in the run | 7,452 ms | 644 ms |
| peak footprint | 1712 MiB | 1713 MiB |

The 644 ms that is left is the save load, and it contains no compiling at all: `compile 7.3`, and
the frame's own thread ran 0.0 ms of it. That is the other hitch class, the one the November
profile named -- one thread doing serial work while the frame waits on an event -- and nothing here
touches it.

### And with the cache warm, which is a second launch

| | old | with the change |
|---|---|---|
| shader compiles on the frame's thread | 236, together 41 ms | 0 |
| the weapon-draw frame | 218 ms | 140 ms |
| frames over 60 ms | 36, together 5,524 ms | 34, together 5,453 ms |

So the warm case was never a shader problem: 236 compiles costing 0.17 ms each are cache hits.
The hitch is entirely a cold-cache phenomenon, which is what the device meets after every install
and what a player meets the first time each effect appears. The two are a wash warm, which is the
result wanted -- the change is not paid for by anything.

### Two wrong turns, with their numbers

**Making the prewarm wait for the queue to drain.** The prewarm compiles every shader the game
creates, about three times as many as a session draws, and it was drowning the compiles a draw was
waiting for: pipelines missed their deadline and the frame waited for them after all, 2441 ms over
23 frames. Gating the prewarm on "nothing pending" starved it completely -- during a load the game
asks for new pipelines continuously, so there is no such moment -- and produced **twenty-five
shaders prewarmed in five minutes and a game that never reached its first frame**. It now gives way
for 200 ms and no longer.

**Blocking dispatch blocks.** Worse, and worth recording because it looks like nothing. The prewarm
dispatched one block per shader onto a global queue and let each block wait on a semaphore. GCD
gives a thread to every block that blocks, so six hundred queued compiles became six hundred
blocked worker threads, the global pool was exhausted, and everything else that shares it stopped:
the game hung with `AVAssetReaderTrackOutput copyNextSampleBuffer` and every CoreMedia thread
waiting for a worker that was never coming, five minutes without a frame. Both kinds of compiling
now run from two work lists drained by at most five pumps, which cannot do that -- and the lists
are also the priority, since a draw waiting for a pipeline is served from the first.

**Counting the deadline in milliseconds.** A save load asks for dozens of pipelines at once; two
seconds of wall time pass while the game presents almost nothing, and the frame then stopped to
wait for a pipeline whose absence nobody could have seen. All of the waiting landed in single
frames -- 1838 ms in one of them, the hitch again by another route. Counted in presented frames
instead, and capped at 10 ms of waiting per frame, the same burst drains over the following second:
70 waits, median 11 ms, none of them visible.

### What the binary archive is not

`MTLBinaryArchive` holds the *pipeline*, which is the back-end compile of already-compiled
functions. Getting an `MTLFunction` still means `newLibraryWithSource` on the shader's MSL, and
that is the 180-384 ms. Metal's own on-disk source cache is what makes that fast on a second
launch, and it is per installation, which is why reinstalling the IPA brings the hitches back. The
archive's broken writes were a live lead and they are not the fix: the whole back-end cost measured
9-30 ms for a run. The writes are still broken; the comment in `d3d9_metal.m` says so.

### The test

`tests/async_pipeline_test.py` drives the real D3D9 layer against a real Metal device with shader
bytecode authored in the fixture -- a pass-through `vs_3_0` and three one-instruction `ps_3_0`s --
and checks the six things that have to hold: the prewarm leaves a findable compiled variant; a draw
whose pipeline is not ready is skipped and costs the frame's thread nothing; that draw renders once
the pipeline lands; past the deadline the frame waits, and that wait is bounded and gives up rather
than hold the frame; `FNV_PIPELINE_SYNC` still builds in the draw; and a ready pipeline is not asked
for twice. It is in `media.yml` beside the movie fixture.

`tests/movie_draw_test.py` could not link at all before this and nobody had noticed: `host_import_tick`
moved into the present path and that fixture does not build `host.c`. Four stubs, and it passes.

### What still needs checking on the device

The Mac cannot answer two questions. Run the IPA on the iPad from a fresh install, play until magic,
an explosion and a shout have each been seen once, and look for:

- `[metal] shader compile ... on THE FRAME'S THREAD` in the log. There should be none. Every compile
  line should say "on a pipeline thread".
- `skipped_draws` and `pipe_waits=n/ms` on the `[perf]` line. Waits should be few and each under
  10 ms; a large `pipe_waits` total would mean the A16 cannot drain its compile queue inside 90
  frames, and `FNV_PIPELINE_JOBS` is the dial for that.
- whether anything is visibly late. A new effect may be missing for a handful of frames the first
  time it appears. If that is noticeable, `FNV_PIPELINE_DEADLINE_FRAMES` lowers the bound at the
  cost of a short wait.

## The combat scenarios on the iPad (30 November 2026)

Three scenarios were built to answer the question the device had never been asked directly:
what the frame rate is in a fight, and what the hitches in a fight are made of. They share one
preamble -- same save, `coc riverwood`, `tgm`, `fw 81a`, `set timescale to 0` -- so the ground,
the sky, the hour and the camera are the same in all three and two runs can be subtracted.

### The scenarios were measuring one spell, and the proof was already on the device

The first version of these scripts claimed to cast eight spells from five schools. It did not.
A screenshot the earlier probe run had already written into the container, and which nobody had
opened, shows the player holding a **two-handed weapon** a hundred frames after
`player.equipspell 12fcd left` -- no magic in either hand, the trigger held, nothing happening.
A two-hander occupies both hands, so a one-hand equip has nowhere to put the spell. The console
answers into a window no script can read, so the run looked exactly like a successful one.

`spellswitch.script` settles it with pictures rather than argument: five spells, each equipped
into **both** hands and then cast, photographed idle and mid-cast. The palms go orange, then
white-blue, then violet, then conjuration purple, and a summoning effect appears in the scene.
So `equipspell` does switch -- but only after something has displaced the weapon, and equipping
into both hands is what does that. Every scenario now does it before casting anything.

This matters beyond the bug. The hitch being chased is the cost of an effect the process has
never seen, so *variety* is the instrument and repetition measures nothing: twenty different
effects cast once each are twenty data points, and one effect cast twenty times is one. Each
scenario now runs two passes with identical content and identical timing, pass 1 where
everything is new and pass 2 where nothing is, which makes the first-sight explanation
falsifiable instead of merely illustrated.

### Five novel effects, one hitch: the first-sight explanation does not survive

`spellswitch.script` is a probe and contains screenshots, so its frame rate means nothing. Its
hitches still do, and they are the first clean test of first sight on the device: a fresh
process, `coc` having flushed the asset cache, and five effects -- a fire stream, a frost cloud,
a lightning arc, a thrown light, and a conjuration that brings a whole creature with it -- none
of which had been produced before in that process.

The prediction was five hitches, one per effect. What happened was **one**, of 230 ms, and it
was in the IceStorm stretch; Flames, ChainLightning, Candlelight and the Flame Atronach summon
each cost nothing visible at all.

Where the hitches actually were:

| frames | what it is | hitches |
|---|---|---|
| 61-2861 | main menu, then the save loading | 4, together 2017 ms |
| 2861-4089 | `coc riverwood`, a cell load | 4, together 1159 ms |
| 4089-5019 | fifteen `addspell` console visits | 0 |
| 5019-8779 | **five effects, each for the first time** | **1, 230 ms** |
| 8779-end | the shout | 0 |

Eight of the ten hitches, and 3176 ms of the 3520 ms, are the save load and the cell load. The
four biggest (719, 526, 482, 389 ms) all have the same shape, and it is the one the November
profile described: the frame's own thread ran **0.0 ms**, every thread together ran a third to
two thirds of the wall time, the footprint jumped 100-353 MiB in the single frame, and 50,000
page faults landed in it. That is one thread doing serial work while the frame waits on it.

The gameplay hitch is a different animal. Frame 6448, 230 ms: the frame thread ran 24.7 ms,
every thread together 74.1 ms, `present 0.1`, `drawable 0.0`, 1626 page faults and no heap
growth at all. Two thirds of that frame, nobody in the process was running and the frame was
not in Present.

### What is no longer true: the first fire spell does not hitch any more

The work plan records the user's complaint that the first fire spell hitches every time, and
reasons from there to the asset load. That observation was made with `FNV_PIPELINE_SYNC=1` and
`FNV_PREWARM_DISCARD=1` in `fnv.env` -- the two switches that restore the **old** renderer
inside the new binary. So it describes the port as it was before `36fd23f`, not after it.

With those switches absent, on the device, over a whole run: **zero shader compiles on the
frame's thread** (`compiles=0+1270`), `pipe_waits=0`, and the first cast of each of five new
effects costing nothing. The asynchronous pipeline change had never been measured on the device
with it switched on; measured now, it is doing exactly what it was built to do.

The price it pays is visible in the same line: `skipped_draws=1266`. A draw whose pipeline is
not ready is skipped, so a new effect can be absent for a few frames the first time it appears
rather than freezing the frame. That is the trade, and on this evidence it is the right one.

### A trap in the diagnostic, recorded so the next person does not fall in it

`host_wait_report` returns deltas since the **last call on that thread**, and the only caller is
the slow-frame report. So a slow frame's "this thread waited in" line covers everything since
the previous slow frame on that thread, not the frame it is printed under. A line reading
`WaitForSingleObject 6523.2 ms over 8745 call(s)` inside a 286 ms frame is not a contradiction
and not a finding; it is roughly 1800 frames of ordinary waiting. The `longest` figure is the
only part of that line that describes one event.

### The three scenarios, measured on the iPad

All three at render scale **60%** (1416x984, MetalFX upscaling), thermal nominal throughout, run
back to back on the same afternoon. Note that 60% corrects the work plan, which records the
device as being at 100%: the setting has been lowered since that was written, so the GPU figures
below are already from a conservative setting rather than a wide-open one.

| | combat1 | combat2 | combat3 |
|---|---|---|---|
| what it is | varied enemies and the player casting into them | the player alone, seventeen effects, twice | a dozen kinds of enemy casting at the player |
| frame interval, median | 28.41 ms (**35.2 fps**) | 22.76 ms (**43.9 fps**) | 27.59 ms (**36.2 fps**) |
| GPU, median | 22.80 ms | 18.75 ms | 23.30 ms |
| main CPU, median | 25.14 ms | 20.56 ms | 22.61 ms |
| peak footprint | 1800 MiB | 1836 MiB | 1980 MiB |
| hitches over the run | 21, together 6553 ms | 12, together 4229 ms | 26, together 8749 ms |
| compiles on the frame's thread | **0** | **0** | **0** |
| pipeline waits | **0** | **0** | **0** |
| compiling elsewhere, whole run | 15,111 ms | 1,512 ms | 15,218 ms |
| draws skipped for a missing pipeline | 1942 | 1233 | 2183 |

CPU and GPU are within a few milliseconds of each other in all three, so this is not the
GPU-bound picture the November session described at 100% scale; at 60% the two are balanced and
lowering the scale further would buy little.

### Pass 1 against pass 2: the result the scenarios were built for

Every scenario runs the same content twice, with identical timing, the second time warm.

| | pass 1 (everything new) | pass 2 (nothing new) |
|---|---|---|
| combat1 -- 8 creature kinds + 8 spells | **11 hitches, 3134 ms** | **1 hitch, 320 ms** |
| combat2 -- 15 spells + 2 shouts | **4 hitches, 915 ms** | **0 hitches, 0 ms** |
| combat3 -- 12 creature kinds | **17 hitches, 5569 ms** | **0 hitches, 0 ms** |

combat3 is the one to read twice. After the twelfth creature had arrived, the same twelve went
on attacking the player for **4,560 frames at 35.9 fps -- two and a half minutes** -- with the
entity count held deliberately constant so that the warm half is the same scene and not a
lighter one. It produced **no hitch at all**, and neither did the 600-frame tail after it.

So first sight is real, it is the gameplay hitch, and it is paid exactly once per thing per
process. What it is *not* is uniform: in combat2 only four of seventeen effects cost anything
(Flames 139 ms, Fireball 259, IceStorm 193, Paralyze 324) and thirteen cost nothing measurable.
Creatures are far more expensive than effects, which is what one would expect from the amount of
new material a creature drags in -- skeleton, animations, behaviour, meshes, textures, sounds --
against a particle effect. The dearest arrivals in combat3 were the flame atronach (1433 ms over
three frames), the necromancer warlock (1085 over four), the spriggan (658) and the ice warlock
(550); the frost atronach, the draugr boss and the chaurus reaper cost nothing, having arrived
after relatives that had already paid for the shared parts.

The same split shows in the compile totals: combat1 and combat3, which introduce creatures, each
did about 15 seconds of background shader compilation over the run, while combat2, which only
introduces effects, did 1.5 seconds.

### What the loads cost, which is the other half of the answer

The preamble is identical in all three and costs almost exactly the same every time: **9 hitches
and 3099 / 3314 / 3180 ms**, split between the save load and the `coc riverwood` cell load. That
is between a third and three quarters of each run's entire hitch budget, and in combat2 -- the
scenario with the least novelty -- it is 78% of it.

These have a different shape from the first-sight hitches, and it is the shape the November
profile described. combat2's frame 1476, 502 ms: the frame's own thread ran **0.0 ms**, every
thread together ran **498.8 ms**, and 59,508 page faults landed in it. One thread doing half a
second of serial work while the frame waits on it, which is what the sampling profile named as
the game's own zlib inflating its archives.

The first-sight hitches look nothing like that. combat3's frame 8065, 342 ms: 131.7 ms of CPU
across every thread in the process, no heap growth, 2.6 MB of upload, and the frame's thread
blocked in `WaitForSingleObject` on one object (`0x230`) over about a thousand short waits, the
longest 19.3 ms, while every worker thread sat parked on the idle job queue. Two thirds of that
frame, nobody in the process was running at all.

### Which of the two is it: the shader, or the asset?

Pass 1 differs from pass 2 in two ways at once, not one. The effect's assets have never been
loaded in this process, *and* its shaders have never been compiled on this installation. Both
are first-time costs and both fall away in pass 2, so the contrast on its own cannot separate
them. One more run does.

**combat2 run again, unchanged.** The process is fresh, so the game's own asset cache is empty
exactly as before; but Metal's on-disk cache now holds every shader the first run compiled. If
the hitch were the compile, it should go.

| | run A (first ever) | run B (same scenario, repeated) |
|---|---|---|
| compiling elsewhere, whole run | 1,512 ms | **115 ms** |
| pass 1 hitches | 4, together 915 ms | **3, together 976 ms** |
| pass 2 hitches | 0 | **0** |

**Compilation got thirteen times cheaper and the hitches did not move.** That is as clean a
refutation as this harness can produce: the first-sight hitch is the **asset load**, not the
shader. The individual effects even shuffle -- Flames, Fireball and Healing in run B against
Flames, Fireball, IceStorm and Paralyze in run A -- which is what one expects of a cost that
depends on what else the loader happens to be doing at that moment rather than on the effect.

One caveat on run B's absolute numbers, which is why only the comparison above is quoted: after
an hour of back-to-back runs the device reported `thermal=2` (serious) for the first time, and
the frame rate fell from 43.9 to 39.2 fps. The hitch counts are the robust part; the frame rate
in that run is not, and is excluded from the headline table.

The shapes in the frame reports say the same thing from the other end. The two most expensive
creature arrivals in combat3 *did* carry heavy compiling beside them -- frame 8375, 796 ms, with
763 ms of compiling elsewhere -- but the typical first-sight hitch carries none at all: frame
8065, 342 ms, `compile 0.1 (elsewhere 0.3)`, 131.7 ms of CPU across every thread in the process,
no heap growth, and 2.6 MB of upload. The compiling rides along with the loading because both
are triggered by the same new thing appearing; it is not what the frame is waiting for.

### And from the other direction: shaders made as cold as they can be

`FNV_SHADER_COLD=1` gives every translated shader a unique tail comment so Metal's on-disk source
cache cannot serve it. That reproduces a freshly installed build without touching any cache on
disk -- which is the state the device is in after every Sideloadly install, and the state the
"first fire spell hitches" complaint was made in. combat2 again, a third time, with the assets
by now as warm as repeated runs make them:

| | run A (first ever) | run B (repeat) | run C (`FNV_SHADER_COLD=1`) |
|---|---|---|---|
| compiling elsewhere, whole run | 1,512 ms | 115 ms | **51,052 ms** |
| compiles on the frame's thread | 0 | 0 | **0** |
| pipeline waits | 0 | 0 | 25 |
| draws skipped for a missing pipeline | 1,233 | 1,156 | **73,509** |
| pass 1 hitches | 4, 915 ms | 3, 976 ms | **1, 322 ms** |
| pass 2 hitches | 0 | 0 | **0** |

Fifty-one seconds of shader compilation over one run -- thirty-four times run A's -- and it
produced **one** hitch of 322 ms. Laid out as the two things that vary:

| | shaders cold | shaders warm |
|---|---|---|
| **assets cold** | 4 hitches (A) | 3 hitches (B) |
| **assets warm** | 1 hitch (C) | 0 hitches (every pass 2) |

The hitches follow the assets down the left-hand column and ignore the shaders across the rows.

Two things follow that are worth stating separately, because they are different claims.

**The asynchronous pipeline change is doing its job on the device, under the worst cache state
there is.** Fifty-one seconds of compiling, none of it on the frame's thread, twenty-five waits
in a twenty-eight-thousand-frame run. The November work has never had this confirmation before
and now has it.

**It is not free, and the price is visible.** 73,509 skipped draws against 1,233 warm. A draw
whose pipeline is not ready is not drawn, so on a fresh install a great many effects are missing
for some frames the first time they appear. That is the right trade against freezing the frame,
but it is a real cost and a player would see it as effects popping in late rather than as
stutter. `FNV_PIPELINE_DEADLINE_FRAMES` is the dial if it is ever judged too much.

### The one before/after that could be run on the device

The asynchronous pipeline change (`36fd23f`) had never been measured on the iPad with it
switched on. Both halves of it can be put back inside the same binary --
`FNV_PIPELINE_SYNC=1 FNV_PREWARM_DISCARD=1` -- so the comparison needs no install. With
`FNV_SHADER_COLD=1` on both sides, which is the state a freshly installed IPA is in:

| combat2, cold shader cache | old behaviour (sync + discard) | with the change |
|---|---|---|
| shader compiles on the frame's thread | **358, together 20,638 ms** | **0** |
| worst single compile on the frame's thread | 325 ms | -- |
| worst frame in the run | **3,501 ms** | 520 ms |
| of which compiling on the frame's thread | **2,893 ms** | 0.3 ms |
| hitches | 35, together 25,654 ms | 12, together 3,099 ms |
| frames covered | **10,665 (partial)** | 28,145 (whole run) |

The old-behaviour run is **partial and was stopped deliberately**, so its figures cover only the
first 10,665 frames against the other column's 28,145. That makes the comparison worse than it
looks on paper, not better: 35 hitches and 25.6 seconds of them were reached in 38% of the run.

The worst frame on each side says what the difference is made of. Old: frame 1606, 3501 ms, of
which **2893 ms compiling on the frame's own thread**. New: frame 1477, 520 ms, `compile 0.3`,
the frame's thread ran 0.0 ms while every thread together ran 522.6 ms, with 57,414 page faults
and 77 MiB of heap growth -- the save load, doing real serial work, with no shader in it.

So on the device the change removes the compile-on-the-frame's-thread hitch completely, and what
it leaves behind is the loading, which it was never meant to touch.

## The in-play hitch is our own pipeline cache being written (1 December 2026)

The user's complaint stayed the same through all of the above: casting a spell the process has
not produced before drops the frame. The asset load was the standing answer and it is wrong.
**It is `serializeToURL` on the Metal binary archive, under `pipe_lock`, on a pipeline thread.**

### The pairing

Every `[slow]` frame of every device run was matched against the lines printed just before it.
In the effect probe and the three combat scenarios, the only hitches that are *not* in the same
frame as a pipeline-cache write are the boot frame, the save load (f1476/1477) and the
`coc riverwood` cell load (f2948):

| run | hitches in a frame with a cache write | everything else |
|---|---|---|
| effectprobe (eff1) | 13, together 4582 ms | 3, together 831 ms |
| effectprobe, FNV_CPU_COUNT=4 | 13, together 4604 ms | 3, 837 ms |
| combat1 | 18, together 5765 ms | 4, 955 ms |
| combat2 | 10, together 3536 ms | 3, 820 ms |
| combat3 | 24, together 8088 ms | 3, 825 ms |

The counts are the part that convinces. Write attempts against hitches, per run: 12/13, 12/12,
13/12, 23/22, 28/27. A write happens once per 25 new pipelines, and there is one hitch per write.

**That also explains the experiment that produced the asset-load conclusion.** combat2 run twice
gave "compiling thirteen times cheaper, hitches unmoved" -- because the write count did not
move either: 12 attempts in run A and 12 in run B. A write is triggered by new *pipelines*, not
by the state of Metal's shader cache, so warming the cache could never have changed it.

### What a write costs, measured

A standalone fixture against a real `MTLBinaryArchive` on this Mac -- faster than the iPad --
adds 25 pipelines at a time and times the serialisation:

| pipelines in the archive | add (25) | serializeToURL | file |
|---|---|---|---|
| 25 | 174 ms | **52 ms** | 119 KiB |
| 100 | 85 ms | **119 ms** | 409 KiB |
| 250 | 41 ms | **226 ms** | 756 KiB |
| 360 | ~43 ms | **~330 ms** | ~990 KiB |
| 500 | 49 ms | **491 ms** | 1298 KiB |

It rewrites the whole archive, so the cost grows with what the archive holds -- straight line,
about a millisecond per pipeline. eff1 reaches 360 pipelines by frame 7677 and its two hitches
there are 364 and 369 ms. The archive is also *loaded from disk at startup*, so it carries every
pipeline from every earlier session: the file on the device is 5.4 MB, and the longer an
installation is played the longer the hitch. Which is exactly the shape of the original report --
the first fire spell hitches every time.

### Why nothing in the frame report could see it

`serializeToURL` does its work in **MTLCompilerService**, another process. So the hitching frame
burned no CPU of its own, waited in no shim, read no file, compiled nothing on its thread and
grew no heap -- the one combination the report had no name for:

```
[slow] frame 4969 285 ms = present 0.1 compile 0.2 (elsewhere 4.5, skipped 26 draws)
       + guest 284.5 (this thread ran 25.9, every thread together 98.9)
       this thread waited in: WaitForSingleObject 4.2 ms over 5 call(s)
```

The other end is the lock. `setup_draw` takes `pipe_lock` three times when a draw meets a
pipeline the session has never built -- `shader_var_find` for each stage and `pipe_post` -- and
the archive was being added to and serialised under that same lock. A new effect asks for a new
pipeline at the same moment the archiver is writing, so the two met by construction. It looked
like first sight because it *is* triggered by first sight; it was never the asset load. A real
load hitch looks nothing like it: combat2's frame 1476 ran 498.8 ms of CPU across its threads
out of 502 ms of wall time, with 59,508 page faults.

### What was changed

- **The archive has its own mutex.** Adding and serialising no longer touch `pipe_lock`, so
  neither can stop a draw even if it happens during play.
- **It is not written during play at all.** `d3d_save_pipeline_cache` is called from
  `sceneDidEnterBackground` on iOS and `applicationWillResignActive` on the Mac. It existed and
  had never been called from anywhere.
- **`FNV_PIPELINE_CACHE_BATCH=25` restores the old behaviour** inside the same binary, and
  `FNV_PIPELINE_CACHE=off` drops the archive entirely, so the before and after need one install.
- **The write is timed and says so**: `pipeline cache written (+n) in N ms`, and a failure
  reports what the failed attempt cost. Half of them fail on iOS with
  `expecting 'fragment' stage in pipeline no. N`, and a failed attempt costs the frame the same.

`tests/async_pipeline_test.py` (19 checks) and `tests/movie_draw_test.py` pass. The latter had
not linked since `b9ab11b` -- `host_io_totals` in the present path, same story as the four stubs
above it -- and has one more stub now. `tests/texture_residency_test.py` does not link for its
own unrelated reason (`host_path`, from `d3dx9.c`), before this change as after it.

### What to look for on the device

A fresh install, then play until magic, an explosion and a shout have each been seen once:

- `[metal] pipeline cache written ... in N ms` should appear only after backgrounding the app,
  never between two gameplay frames.
- the in-play `[slow]` frames should be gone, leaving the save load and the cell load. Expected
  from eff1: 16 hitches and 5413 ms become 3 and about 830 ms.
- the comparison in one install: `FNV_PIPELINE_CACHE_BATCH=25` is the old behaviour,
  no variable is the new one, `FNV_PIPELINE_CACHE=off` is neither.

### What this does not touch

The frame rate *while* an effect is on screen. From eff1's windows, the same scene quiet and
then casting: 17.2 ms (58 fps) against 23.8-25.4 ms (39-42 fps), main-thread CPU 16.8 -> 22.5 ms
and GPU 15.6 -> 20.5 ms, with **the draw count unchanged** (1674-1739 either way) and present,
drawable and upload flat. So it is not draw submission and not our renderer: it is the game's
own per-frame work plus the fill of a screenful of blended particles, in both halves at once.
That is a separate question from the hitch and nothing here addresses it.
