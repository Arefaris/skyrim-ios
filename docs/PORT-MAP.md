# Карта переноса iOS-слоя в Skyrim-macOS-Port (Этап 3)

Установлено сравнением символов `fnv_*`, реализованных в `ios/` (FNV-iOS-Shim)
и в `macos/` (Skyrim-macOS-Port).

## Общий ABI хоста (есть в обоих — трогать не нужно)

`fnv_audio_*` (14 функций), `fnv_video_*` (7), `fnv_client_width/height`,
`fnv_display_client/configure/width/height`, `fnv_dshow_all_active`, `fnv_media_active`,
`fnv_pad_reset`, `fnv_pad_snapshot`, `fnv_probe`, `fnv_reserve_guest`,
`fnv_resize_surface`, `fnv_run_game`, `fnv_surface`, `fnv_wait_active`,
`fnv_analog_enabled`.

## Группа A — переносим iOS → Skyrim (тач, 5 символов)

Реализованы в `ios/FNVPad.c` + `ios/FNVGameplayTouchView.m`, объявлены в `ios/FNVPad.h`:

| Символ | Роль |
|---|---|
| `fnv_move(float right, float forward)` | плавающий стик движения |
| `fnv_pad_button(uint16_t mask, int down)` | нажатие виртуальной кнопки |
| `fnv_pad_trigger(int right, int down)` | виртуальный триггер |
| `fnv_pad_state(int16_t *x, int16_t *y, uint32_t *packet)` | состояние стика |
| `fnv_use_analog(int enabled)` | режим аналог / тank controls |

Тач-слой развязан: общается с движком только через эти C-функции.

## Группа B — дописываем в iOS-слое (10 символов, которых там нет)

### B1. Графика и апскейл (6) — основная работа, это и есть MetalFX/SMAA
| Символ | Роль |
|---|---|
| `fnv_graphics_configure` | общая конфигурация рендера |
| `fnv_graphics_upscaler` | выбор апскейлера (MetalFX Spatial / Bilinear) |
| `fnv_graphics_aa` | выбор сглаживания (Off / SMAA / FXAA) |
| `fnv_display_configure_scaled` | render scale 50–100 % |
| `fnv_output_width`, `fnv_output_height` | размер итогового кадра |

В macOS-версии их дёргает панель настроек в `AppDelegate`. Для iOS нужен
UIKit-эквивалент: `shadowQuality` (26 упоминаний), `fovPreset` со слайдерами (~60),
`renderScale` (14), MetalFX/SMAA/FXAA (5).

### B2. Параметры дисплея (3) — почти тривиальные заглушки
`fnv_display_adapter_description`, `fnv_display_refresh`, `fnv_display_set_refresh`.
На iPad частота фиксированная (60 Гц на A16), так что это константы.

### B3. Физический контроллер (2)
`fnv_pad_connected`, `fnv_pad_physical_state` — через GameController.framework.
В FNV-версии контроллер идёт через XInput-оверлей, нужно состыковать.

## Расхождение движка — минимальное

`input.h`: Skyrim добавила ровно 3 функции — `input_map_vk`, `input_vk_down`,
`input_vk_to_char` (раскладка VK-кодов, нужна Skyrim для ввода текста).
`input.c`: 176 строк в FNV против 228 в Skyrim, всего 6 diff-хунков.

## Рендерер — переносится без правок

`upstream/recomp/host/d3d9_metal.m`: **0 ссылок на AppKit/NSView** в обеих версиях.
В Skyrim-версии 1776 строк и 6 ссылок на MetalFX, в FNV — 1058 и ноль.
Ни один файл в `upstream/` не ветвится по `TARGET_OS_IPHONE`: платформенная
специфика заперта в `ios/` и `macos/`.

## Сборка

`tools/build.py` в обоих репозиториях — один скрипт с одинаковыми целями
`probe / game / host-check`. Разница только в платформенном слое:

| | Skyrim-macOS-Port | FNV-iOS-Shim |
|---|---|---|
| target | `arm64-apple-macos14.0` | `arm64-apple-ios18.0` |
| SDK | `xcrun --sdk macosx` | `xcrun --sdk iphoneos` |
| выход | `.app` | неподписанный `.ipa` |
| | | `UIDeviceFamily=[1,2]` — iPad уже заявлен |

Нужно вернуть в Skyrim-версию: цель `game` с iOS-упаковкой, `build_codecs.py ios`,
`tools/verify_ipa.py`, `tools/hybrid_input.py`.
