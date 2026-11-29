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
