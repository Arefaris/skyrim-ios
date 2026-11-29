# Mapping the iOS layer onto Skyrim-macOS-Port (stage 3)

Established by comparing the `fnv_*` symbols implemented in `ios/` (FNV-iOS-Shim) against those
in `macos/` (Skyrim-macOS-Port).

## The shared host ABI — present in both, nothing to do

`fnv_audio_*` (14 functions), `fnv_video_*` (7), `fnv_client_width/height`,
`fnv_display_client/configure/width/height`, `fnv_dshow_all_active`, `fnv_media_active`,
`fnv_pad_reset`, `fnv_pad_snapshot`, `fnv_probe`, `fnv_reserve_guest`,
`fnv_resize_surface`, `fnv_run_game`, `fnv_surface`, `fnv_wait_active`,
`fnv_analog_enabled`.

## Group A — carried over from iOS to Skyrim (touch, 5 symbols)

Implemented in `ios/FNVPad.c` and `ios/FNVGameplayTouchView.m`, declared in `ios/FNVPad.h`:

| Symbol | Role |
|---|---|
| `fnv_move(float right, float forward)` | the floating movement stick |
| `fnv_pad_button(uint16_t mask, int down)` | a virtual button press |
| `fnv_pad_trigger(int right, int down)` | a virtual trigger |
| `fnv_pad_state(int16_t *x, int16_t *y, uint32_t *packet)` | stick state |
| `fnv_use_analog(int enabled)` | analogue versus tank controls |

The touch layer is decoupled: it speaks to the engine through these C functions and nothing else.

## Group B — written for the iOS layer, which has none of them (10 symbols)

### B1. Graphics and upscaling (6) — the bulk of the work, and what MetalFX/SMAA means here

| Symbol | Role |
|---|---|
| `fnv_graphics_configure` | overall render configuration |
| `fnv_graphics_upscaler` | which upscaler (MetalFX Spatial / bilinear) |
| `fnv_graphics_aa` | which anti-aliasing (off / SMAA / FXAA) |
| `fnv_display_configure_scaled` | render scale, 50-100% |
| `fnv_output_width`, `fnv_output_height` | the size of the final frame |

In the macOS version these are driven by the settings panel in `AppDelegate`. iOS needs the UIKit
equivalent: `shadowQuality` (26 references), `fovPreset` with its sliders (~60), `renderScale`
(14), MetalFX/SMAA/FXAA (5).

### B2. Display parameters (3) — nearly trivial

`fnv_display_adapter_description`, `fnv_display_refresh`, `fnv_display_set_refresh`.
The refresh rate is fixed on this iPad (60 Hz on A16), so these are constants.

### B3. A physical controller (2)

`fnv_pad_connected`, `fnv_pad_physical_state`, through GameController.framework. In the FNV version
the controller arrives through the XInput overlay, so the two have to be joined up.

## The engines barely differ

`input.h`: Skyrim adds exactly three functions — `input_map_vk`, `input_vk_down` and
`input_vk_to_char` (virtual-key mapping, which Skyrim needs for text entry).
`input.c`: 176 lines in FNV against 228 in Skyrim, six diff hunks in all.

## The renderer carries over untouched

`upstream/recomp/host/d3d9_metal.m`: **no references to AppKit or NSView** in either version.
The Skyrim one is 1776 lines with six references to MetalFX; the FNV one is 1058 with none.
No file under `upstream/` branches on `TARGET_OS_IPHONE`: everything platform-specific is shut
inside `ios/` and `macos/`.

## Building

`tools/build.py` is one script in both repositories, with the same `probe / game / host-check`
targets. Only the platform layer differs:

| | Skyrim-macOS-Port | FNV-iOS-Shim |
|---|---|---|
| target | `arm64-apple-macos14.0` | `arm64-apple-ios18.0` |
| SDK | `xcrun --sdk macosx` | `xcrun --sdk iphoneos` |
| output | `.app` | an unsigned `.ipa` |
| | | `UIDeviceFamily=[1,2]` — the iPad is already declared |

What has to come back to the Skyrim version: the `game` target with iOS packaging,
`build_codecs.py ios`, `tools/verify_ipa.py` and `tools/hybrid_input.py`.
