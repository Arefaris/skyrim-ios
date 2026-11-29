# Skyrim on iPad and iPhone

A native `arm64` iOS/iPadOS port of **The Elder Scrolls V: Skyrim** (32-bit DirectX 9 "Oldrim",
build `1.9.32.0.8`), built by **static recompilation**: the game's x86 machine code is translated
to C ahead of time and compiled into the app, so nothing is emulated or JIT-compiled at runtime.
Direct3D 9 is translated straight to **Metal** — no Wine, no DXVK, no MoltenVK, one layer.

Bring your own game: this repository holds the port, never the game.

---

## What this is based on, and who wrote it

The port is an intersection of three projects. Almost none of the machinery here is mine; what is
mine is joining them and what is listed under "What was added here".

| Project | Author | What it provides |
|---|---|---|
| **[Fallout-NV-MacOS](https://github.com/thetheoryofR/Fallout-NV-MacOS)** | **thetheoryofR** | The static recompiler itself — a bring-your-own-game x86→C/ARM64 translator — plus the Win32/COM host, the first D3D9→Metal renderer and the Unicorn-based fallback interpreter. **MIT**, kept verbatim in [`upstream/LICENSE`](upstream/LICENSE). |
| **[FNV-iOS-Shim](https://github.com/arjuk95-dot/FNV-iOS-Shim)** | **arjuk95-dot** | The iOS layer: the UIKit application, the touch overlay and its gesture model, the floating movement stick, the layout editor, `AVAudioEngine` mixing, the Ogg/Vorbis bridge, `AVFoundation` video and the DirectShow pull source. |
| **[Skyrim-macOS-Port](https://github.com/pedroh77/Skyrim-macOS-Port)** | **pedroh77** | Everything Skyrim-specific: the renderer grown to Skyrim's scale, the XAudio2 implementation, the Steam shims, the Ghidra analysis scripts and the symbol tables for `TESV.exe` (78,497 functions). The base this repository was forked from. |
| **[macIV](https://github.com/tanmayisdumb/macIV)** | **tanmayisdumb** | App bundle packaging and the shape of `quick-install.sh`. |

Also relied on: **[Ghidra](https://ghidra-sre.org/)** for the disassembly and p-code the translator
consumes, **[Steamless](https://github.com/atom0s/Steamless)** by **atom0s** for removing SteamStub
from the player's own executable, **Unicorn**, **libogg/libvorbis** and **FFmpeg**.

**On licensing, plainly.** This repository is a fork of Skyrim-macOS-Port with FNV-iOS-Shim's iOS
layer merged back into it, so most of the code here is theirs and it is here in full. The
recompiler core carries thetheoryofR's MIT license, which permits that. The other two ship no
license file at all, which means no terms are stated and no permission is granted in writing --
not to me and not to anyone else. This copy exists so one person can run a game they own on their
own devices. If you want to use, fork or publish any part of it, ask those authors first; I cannot
give you permission I was never given.

### What was added here

- The iOS layer brought back onto the Skyrim base, which had replaced it with a macOS one.
- Touch controls reworked for Skyrim: a contextual main button, per-layout placement for gameplay
  and menus, a conversation state read out of the game, and control layouts shipped per device
  model (`ios/FNVLayoutProfiles.m`).
- A settings screen (render scale, upscaler, anti-aliasing, shadows, FOV, controls).
- Interlocked imports translated into native ARM64 atomics instead of host calls — 11,011 call
  sites (`tools/translate/emit.py`, `rt.h`).
- A guest heap that stops zeroing memory the kernel already zeroed, which took about 700 MB off
  the resident footprint on the device.
- The frame diagnostics the performance work needed: per-frame page faults, heap growth, host
  import counts, and whether the frame's thread was computing or waiting.

---

## Where it stands

Verified on the author's own hardware, not promised for anyone else's.

| | |
|---|---|
| iPad (`iPad15,7`, A16) | runs; 28-29 fps median at 100% render scale, 2360×1640 |
| iPhone 15 (`iPhone15,4`, A16) | the app runs; game data not yet copied to it |
| Mac (Apple Silicon) | runs as a Mac Catalyst build, which is the development loop |
| What limits the frame | the GPU: median 31-38 ms against a 35 ms frame, 14 ms of it waiting for the drawable |
| Resident memory | ~1.9 GB on the device |
| Known problem | hitches of 200-850 ms, while loading and occasionally in play. Measured, not guessed: the frame's thread is not computing during them but waiting on the game's own worker threads. Shader compilation is **not** the cause — it costs 2.9 s on the first launch after an install and 62 ms on every launch after. See [`docs/PERFORMANCE-INVESTIGATION.md`](docs/PERFORMANCE-INVESTIGATION.md). |

---

## What you need

- An **Apple Silicon Mac** with **Xcode** (the iOS SDK; a beta is fine) — the build happens here.
- **Your own PC copy of Skyrim LE**, patch `1.9.32.0.8` (Steam AppID `72850`). Not Special or
  Anniversary Edition: those are 64-bit DirectX 11 and nothing here applies to them.
- An **iPhone or iPad on iOS/iPadOS 18 or later** with about 10 GB free.
- A way to install an unsigned app on your own device — a free Apple ID with a sideloading tool, or
  a container app. Signing and installing is yours to do; this repository produces an unsigned IPA.

## Building

The translation of `TESV.exe` is shared with the macOS build and is what `quick-install.sh`
produces, so that runs once first:

```sh
./quick-install.sh
```

It walks through the Command Line Tools, Homebrew, the Ghidra analysis, SteamStub removal and the
macOS app, and leaves the translated C in `~/Library/Caches/skyrim-macos/translate-<sha>/generated`.
That directory is what the iOS build consumes. Details and flags: [`docs/MACOS-PORT.md`](docs/MACOS-PORT.md).

Then, for the device and for the window on the Mac:

```sh
scripts/build-ios.sh      # unsigned build/FNVGame.ipa for the device
scripts/build-mac.sh      # the same app as a Mac Catalyst build, in a window
scripts/run-mac.sh        # run the Catalyst build
python3 tools/verify_ipa.py build/FNVGame.ipa --target game
```

Both scripts read the translated sources, your `TESV.exe` and the prebuilt codec prefixes from
`deps/`; every path can be overridden from the environment (see the top of each script). Objects
are cached per unit against the headers they actually include, so an ordinary edit rebuilds in
seconds rather than minutes.

## Getting the game onto the device

Install the IPA, launch it once so the container exists, then put the game's files in the app's
`Documents/Skyrim`:

```
Documents/Skyrim/
  TESV.exe
  Data/            (Skyrim.esm, Update.esm, the BSAs, any DLC)
  *.ini
```

The app declares `UIFileSharingEnabled`, so the folder is visible in Finder under the device's
Files tab and the data can be dragged straight in. Over USB, `afcclient --container <bundle-id>`
from libimobiledevice does the same thing from a terminal. The container survives reinstalling the
app, so the ~9 GB of data is copied once.

## Touch controls

Every control can be moved, resized and hidden, with separate arrangements for gameplay and for
menus; a four-finger hold opens the editor. An arrangement read off one device can be compiled in
as the default for that model, which is how the iPad layout in `ios/FNVLayoutProfiles.m` got there.
See [`docs/TOUCH-CONTROLS.md`](docs/TOUCH-CONTROLS.md), [`docs/TOUCH-SETTINGS.md`](docs/TOUCH-SETTINGS.md),
[`docs/TOUCH-DESIGN.md`](docs/TOUCH-DESIGN.md) and what is left in
[`docs/TOUCH-ROADMAP.md`](docs/TOUCH-ROADMAP.md).

## Tests

```sh
bash tests/run.sh                          # host probe: guest map, D3D COM, input
python3 tests/ios_layout_test.py           # touch layout, profiles, settings
python3 tests/inline_atomics_test.py       # the translator's native atomics, end to end
python3 tests/sync_shims_test.py           # wait/event behaviour against a recorded baseline
python3 tests/virtual_alloc_test.py        # guest allocator
```

`tests/` holds a driver per subsystem; each compiles the real source and checks behaviour rather
than mocks. Nothing in the suite needs the game's files.

## Documentation

| | |
|---|---|
| [`docs/DEVELOPMENT.md`](docs/DEVELOPMENT.md) | build entry points and the working loop |
| [`docs/INSTALL.md`](docs/INSTALL.md) | installing on a device |
| [`docs/PERFORMANCE-INVESTIGATION.md`](docs/PERFORMANCE-INVESTIGATION.md) | what the frame time is made of, and every measurement that settled it |
| [`docs/PORT-MAP.md`](docs/PORT-MAP.md) | which symbols came from where when the iOS layer was brought back |
| [`docs/HANDOVER-COLOUR-BUG.md`](docs/HANDOVER-COLOUR-BUG.md) | a solved bug, kept for how it was found |
| [`docs/MACOS-PORT.md`](docs/MACOS-PORT.md) | the macOS build this one is grown from |

## Bring your own game

No asset, executable or byte of Skyrim is in this repository, and `.gitignore` is written to keep
it that way. You need your own legally obtained copy of the game, and the port is useless without
it.

The same rule covers what is derived from the executable. The function table Ghidra found in
`TESV.exe` (78,497 boundaries), the jump tables and the hashes that identify the build are **not**
in this repository and are ignored by git. `quick-install.sh` uses them when they are present in
`symbols/skyrim/`, which turns hours of auto-analysis into a couple of minutes; with no such files
it runs the full analysis against your own executable and reaches the same place unaided. Nothing
in the build requires them to be published.
