# Multi-Board Firmware & UI Architecture

**English** | [简体中文](ARCHITECTURE.zh.md)

This document defines the **4-layer decoupled architecture** used by `tef6686-esp32-idf` to support both **headless USB/network receivers** (`headless_esp32s3`) and **portable/desktop display+encoder radios** (`pe5pvb_esp32_ili9341` and future boards) from one shared ESP-IDF codebase — with zero Arduino dependencies and zero UI bloat on headless targets.

---

## 1. Design Principles & Dependency Rule

- **Strict One-Way Dependencies (Never Reverse)**: Upper presentation layers may depend on lower hardware/radio layers, and **Layer 1 (Radio Core) must never include or depend on any UI, display, or input header**.
- **Single Source of Truth**: Local physical controls (rotary encoder, buttons, touch) and remote protocols (`USB CDC`, `XDR-TCP` / `TEFDeck`, `BLE SPP`, `HTTP Web UI`) all mutate tuner state through `app_settings_*` / `tuner_controller_*` and read consistent snapshots — eliminating split-brain state and lock-order deadlocks.
- **Zero Overhead When Disabled**: When `CONFIG_TEF_UI_ENABLED=n` (all headless boards), Layers 2–4 UI sources and `esp_lcd` / `esp_adc` dependencies are completely excluded at CMake level (0 object files compiled).
- **Host-Testable Logic**: Input state machines, battery discharge curves, NVS config sanitization, RDS decoding, and band-buffered rendering are written in pure C without ESP-IDF headers so they compile and run natively on the host with `-Wall -Wextra -Werror`.

```
+---------------------------------------------------------------------------------+
|  Layer 4: Screen Profile / Resolution Layout Templates                          |
|  - Small set of layout templates: 320x240 TFT / 240x240 Square / 128x64 OLED    |
|  - Owns coordinates, font scale, color theme, and information density only      |
+----------------------------------------+----------------------------------------+
                                         | calls widgets & state getters
                                         v
+---------------------------------------------------------------------------------+
|  Layer 3: Common UI Logic & Radio Widgets (Board- & Panel-Agnostic Pure C)      |
|  - Views & state machines: Main, Memory Presets, Spectrum Sweep, Settings Menu  |
|  - Reusable radio widgets: Big Freq, Segmented S-Meter/WAM/USN/DEV, RDS, Sweep  |
|  - Logic modules: ui_gfx, ui_input_logic, ui_storage (dedicated "board_ui" NVS) |
+----------------------------------------+----------------------------------------+
                                         | reads/writes via HAL & controller APIs
                  +----------------------+----------------------+
                  v                                             v
+-------------------------------------------+   +---------------------------------+
|  Layer 2: Board BSP & Peripheral HAL      |   |  Layer 1: Radio Core            |
|  - boards/<board_id>/ (cmake, defaults)   |   |  - tef6686 I2C & V102/V205 DSP  |
|  - main/board_config.h capability gates   |   |  - tuner_controller (threadsafe)|
|  - Panel drivers: ILI9341 / ST7789 / OLED |   |  - rds_decoder / tuner_spectrum |
|    (esp_lcd + ping-pong DMA sync)         |   |  - XDR-GTK / V3 @ / Web / TCP   |
|  - Input HAL: encoder / keys / touch ->   |   |  - Wi-Fi / USB CDC+UAC / BLE    |
|    unified logical events (UI_EVT_*)      |   |  - app_settings (NVS v1 frozen) |
|  - Power HAL: Battery ADC, BL PWM, Mute   |   |  *** 100% UI-INDEPENDENT ***    |
+-------------------------------------------+   +---------------------------------+
```

> **Hard boundary**: Arrows **never** point from Layer 1 upward into Layer 2 UI, Layer 3, or Layer 4.

---

## 2. The Four Layers in Detail

### Layer 1: Radio Core (100% UI-Decoupled)

| Responsibility | Current Modules |
| --- | --- |
| TEF668x Silicon & DSP Driver | `components/tef6686/` (`tef6686.c`, V102/V205/IQ/FMSI patches, crystal NVS) |
| Unified Receiver Controller | `components/tuner_frontend/tuner_controller.*`, `rds_decoder.*`, `tuner_spectrum.*`, `cw_decoder.*` |
| Audio Pipeline (I2S-capable boards) | `components/tuner_frontend/audio.*`, `audio_profile.*`, `audio_fanout.*`, `net_audio.*`, `rtsp_audio.*` |
| Control Transports & Persistence | `main/app_settings.*`, `main/xdr_core.*`, `main/xdr_usb.*`, `main/xdr_tcp.*`, `main/xdr_ble.*`, `main/wifi_manager.*`, `main/web_server.*` |

**Contract**:
- Owns the I2C bus mutex, tuner state snapshots (`tuner_controller_get_state()`, `tuner_controller_get_rds_state()`), seek/sweep lifecycle, and `tuner_cfg` / `tuner_ext` NVS namespaces.
- Exposes safe, non-UI-specific C APIs consumed identically by USB CDC, XDR-TCP (`TEFDeck`), HTTP Web UI, and optional local UI tasks.
- Must remain buildable and verifiable with `CONFIG_TEF_UI_ENABLED=n`.

### Layer 2: Board BSP & Peripheral HAL

| Responsibility | Current & Target Design |
| --- | --- |
| Board Selection & Build Matrix | `boards/<board_id>/{board.cmake, sdkconfig.defaults, partitions-*.csv}`, `CMakeLists.txt` (`-DBOARD=<id>`), `scripts/build_board.sh` |
| Capability Gates & Pin Mapping | `main/board_config.h` (`BOARD_HAS_USB_OTG`, `BOARD_HAS_I2S_AUDIO`, `BOARD_HAS_UI`, `BOARD_HAS_BLE`, GPIO pins) + `main/Kconfig.projbuild` |
| Display Panel Drivers | Native `esp_lcd` SPI/I2C drivers (`main/ui/ui_display_ili9341.c` and `main/ui/ui_display_st7789.c`; planned `SSD1306/SH1106` OLED) with ping-pong DMA completion sync (`on_color_trans_done`) |
| Input Drivers -> Logical Events | Rotary encoder (IRAM ISR with `gpio_ll_get_level` + DRAM gray-code table), GPIO buttons, and future I2C keypads/touch panels normalized into logical events (`UI_EVT_TUNE_DELTA`, `UI_EVT_NAV_DELTA`, `UI_EVT_CONFIRM`, `UI_EVT_BACK`, `UI_EVT_BAND`, `UI_EVT_BW`, `UI_EVT_MODE`, `UI_EVT_MUTE`, `UI_EVT_SEEK`) |
| Power & Auxiliary Peripherals | Battery ADC (`esp_adc/adc_oneshot` + calibration), backlight LEDC PWM, hardware amp mute/standby GPIO |

**Contract**:
- Shields Layer 3 from MCU differences (`ESP32` vs `ESP32-S3`), SPI/I2C bus numbers, active-low vs I2C-expander buttons, and panel init sequences.
- Any ISR handler must remain 100% IRAM/DRAM-safe so NVS flash writes never trigger Flash Cache panics.

### Layer 3: Common UI Logic & Radio Widgets

| Responsibility | Current Modules |
| --- | --- |
| View & Interaction State Machine | `main/ui/ui_app.c` (`UI_VIEW_MAIN`, `UI_VIEW_PRESETS`, `UI_VIEW_SPECTRUM`, `UI_VIEW_MENU`, dual-control snapshot sync) |
| Pure-C Input & Battery Algorithms | `main/ui/ui_input_logic.*` (quadrature debouncer, 1x/2x/5x velocity acceleration, 25 ms/650 ms short/long press detector, Li-Ion piecewise curve + moving average) |
| Pure-C Radio Widgets & Band Renderer | `main/ui/ui_gfx.*` (clipped strip renderer, 5×7 font, 7-segment precision frequency digits, segmented S-Meter/WAM/USN/DEV bars, badges, battery icon) |
| UI-Only NVS Storage | `main/ui/ui_storage.*` (isolated `"board_ui"` namespace for backlight, rotation, step index, and 16 memory presets — zero interference with `tuner_cfg`) |

**Contract**:
- Consumes only logical input events and Layer 1 snapshots; issues changes only via Layer 1 `app_settings_*` / `tuner_controller_*` / `tuner_spectrum_*` / `wifi_manager_*` / `xdr_tcp_*` APIs.
- Never talks to GPIO, SPI, I2C, or panel registers directly.

### Layer 4: Screen Profile / Resolution Layout Templates

Rather than maintaining separate UI codebases for every commercial radio clone, boards map to a **small set of resolution profiles**:

| Screen Profile | Target Resolution & Color | Typical Boards | Layout Strategy |
| --- | --- | --- | --- |
| `SCREEN_PROFILE_320x240_RGB565` | 320×240 Landscape Color TFT | `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, `attaky` | Full instrument layout: top status bar, large 7-seg frequency + DSP flags, 24-seg S-Meter + WAM/USN/DEV row, full RDS card (PI/PS/PTY/TP/TA/MS/AF/scrolling RT), 8-row preset/menu lists, 300 px spectrum plot |
| `SCREEN_PROFILE_240x240_RGB565` *(Planned)* | 240×240 Square Color TFT | Compact ST7789 pocket tuners | Condensed 2-row meter + compact RDS ticker; 6-row lists |
| `SCREEN_PROFILE_128x64_MONO` *(Planned)* | 128×64 Monochrome OLED | Minimalist SSD1306/SH1106 desktop tuners | High-contrast frequency + PS/PI + compact bar S-Meter; single-column 4-row menu |

**Contract**:
- A Screen Profile chooses pixel coordinates, font metrics, strip buffer height, and color palette — **never** RF tuning rules, band limits, or protocol logic.

---

## 3. Current Decoupling Status & Roadmap (Honest Assessment)

All four layers are now structurally decoupled in code across `headless_esp32s3`, `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, and `attaky`. All boards remain in **Early Preview / Experimental** verification pending broader physical bench testing:

| Layer | Current Status | What Is Implemented Now | Future Evolution |
| --- | --- | --- | --- |
| **Layer 1: Radio Core** | **Decoupled (100%)** | Zero UI includes, zero UI objects on `headless_esp32s3`, thread-safe `tuner_controller`, shared I2C bus mutex helpers (`tef6686_i2c_*`), PSRAM-optional `xdr_tcp`, `BOARD_HAS_I2S_AUDIO` Web API gating & `@CAP` (`i2s=0\|1`) reporting | Keep invariants enforced via CI build & `test_nvs_guard.py` |
| **Layer 2: Board BSP & HAL** | **Decoupled across 5 boards (`headless_esp32s3`, `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, `attaky`)** | `boards/<id>/`, `board_config.h`, `board_rtc.*` + pure-C `board_rtc_codec.*` (shared-I2C auto-detect for `PCF8563@0x51`, `DS3231@0x68`, `RX8010SJ@0x32` with SNTP/RDS-CT sync), `scripts/build_board.sh`, panel-agnostic `ui_display_ops_t` (`ui_display.h`) + ILI9341 & ST7789 ping-pong DMA + sleep/wake + INVON + amp mute, semantic `ui_action_t` / `ui_input_ops_t` (`ui_action.h`), IRAM-safe rotary ISR + direct GPIO buttons (`display_esp32s3` 6-button + EC11) + ADC battery + DP-666 PCA9555 I2C keypad + Attaky AW9523/FT6636 | Add `ui_display_ssd1306.c` and optional XPT2046 resistive touch adapter for `dp666` |
| **Layer 3: Common UI Logic** | **Decoupled (100% pure C, Host-tested)** | `ui_presenter.*`, `ui_input_logic.*`, `ui_gfx.*`, `ui_storage.*` contain zero ESP-IDF hardware or panel dependencies and are shared identically across `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, and `attaky` (volume mode, auto-sleep/wake, direct digit frequency entry, presets, spectrum, menu) | Add more DX tools (AF list viewer, RDS2/RT+ widgets) directly in Layer 3 so all display boards gain them at once |
| **Layer 4: Screen Profiles** | **Decoupled (`320×240` template)** | `ui_layout.h` + `ui_layout_320x240.c` holds all 320×240 pixel coordinates and colors; `ui_app.c` is a thin panel-agnostic FreeRTOS glue task | Add `ui_layout_240x240.c` and `ui_layout_128x64.c` selected via `CONFIG_TEF_UI_LAYOUT_*` |

---

## 4. How to Add a New Board (or New Screen)

### Scenario A: Add a New Board Using an Existing Display & Layout (e.g., another ESP32/ESP32-S3 + ILI9341 320×240 board)

Only **4 small steps** are required — no changes to Layer 1 Radio Core or Layer 3 UI logic:

1. **Create `boards/<new_board_id>/`**:
   - `board.cmake`: set `IDF_TARGET` (`esp32` or `esp32s3`), `TEF_BOARD_ID`, `TEF_BOARD_HAS_USB_OTG`, `TEF_BOARD_HAS_UI`.
   - `sdkconfig.defaults`: set `CONFIG_TEF_BOARD_<NEW_BOARD>=y`, `CONFIG_TEF_UI_ENABLED=y/n`, flash size/mode, partition table path, I2C pins, and TFT/encoder/button/battery GPIOs.
   - Optional `partitions-*.csv` if flash size differs from existing 4 MB / 8 MB / 16 MB layouts.
2. **Register the Kconfig choice & capability flags**:
   - Add `config TEF_BOARD_<NEW_BOARD>` in `main/Kconfig.projbuild`.
   - Map `BOARD_ID_STR`, `BOARD_DISPLAY_NAME`, `BOARD_HAS_USB_OTG`, `BOARD_HAS_I2S_AUDIO`, `BOARD_HAS_UI`, `BOARD_HAS_BLE` in `main/board_config.h`.
3. **Build & verify**:
   ```bash
   ./scripts/build_board.sh <new_board_id>
   python3 scripts/test_nvs_guard.py --check
   python3 scripts/test_xdr_compat.py
   ```
4. **Document it**:
   - Add a row to the **Hardware Board Support Matrix** in `README.md` and `README_zh.md` with honest verification status (`Experimental / Build Verified, Pending Hardware Test` until verified on physical hardware).

### Scenario B: Add a New Panel Driver (e.g., ST7789 / SSD1306 OLED) or New Input Bus (e.g., I2C Keypad / Touch)

1. Implement the panel driver in Layer 2 (`main/ui/ui_display_<panel>.c`) behind the display flush/rotation/backlight API (`ui_display_init`, `ui_display_flush_band`, `ui_display_wait_done`, `ui_display_set_rotation`, `ui_display_set_backlight`) using native `esp_lcd`.
2. Implement the input adapter in Layer 2 (`main/ui/ui_input_<type>.c`) translating physical keys/touch/encoder into the standard poll/event struct consumed by Layer 3.
3. If the screen resolution differs from `320×240`, add a Layer 4 layout file (`ui_layout_<w>x<h>.c`) reusing `ui_gfx.*` and `ui_app` view state — **never** duplicate tuner tuning, RDS decoding, or NVS storage code.
4. Add host C unit tests to `scripts/test_board_ui.c` covering the new input mapping or layout bounds.

### Host-Side Zero-Hardware UI Pixel Preview

Because Layers 3 and 4 are pure C with zero ESP-IDF dependencies, you can render pixel-accurate `320×240` screenshots (5 individual 3× PNGs + 1 overview contact sheet `dp666_ui_overview.png`) directly from `main/ui/*.c` on your host machine with no hardware or third-party Python packages:

```bash
python3 scripts/render_ui_preview.py --out-dir /tmp/dp666_ui_preview
```

> Rendered `.png` previews are local inspection artifacts and should not be committed to Git.

---

## 5. `DISC` / `IQ` Dual-Path Audio Output (Analog L/R DAC + Digital I2S)

`components/tef6686/tef6686_audio_route.{h,c}` defines the single-source routing policy shared across `DISC`, `lowif12`, `IQ` (`stereo_offset` / `zero_if`), and normal `AF` modes:

- **Simultaneous Output**: On TEF6686 (User Manual Rev 1.6 Sections 3.33–3.35), the analog L/R DAC (`AUDIO_SET_OUTPUT_SRC(signal=128, source=224)`) and the digital `IIS_SD_1` output (`AUDIO_SET_OUTPUT_SRC(signal=33, source=224)` + `AUDIO_SET_DIG_IO(signal=33, mode=2, format=16, operation=256, rate)`) draw from the same upstream DSP audio processor bus (routed via `X[0751]/X[0752]` on V102 or `X[18FC]/X[18FD]` on V205). Neither path is muted or disabled when entering `DISC` / `lowif12` / `IQ`.
- **Safe Non-I2S Board Behavior**: On boards with `BOARD_HAS_I2S_AUDIO=0` (`dp666`, `pe5pvb_esp32_ili9341`, `attaky`), `s_i2s_output_rate` remains `0` and `AUDIO_SET_DIG_IO` is removed from unconditional `s_init_tab`, so neither `AUDIO_SET_OUTPUT_SRC(33, ...)` nor `AUDIO_SET_DIG_IO(33, ...)` is sent — absent I2S pins are never driven while the analog DAC (`signal=128`) remains active and unmuted at 0 dB. On `headless_esp32s3` and `display_esp32s3` (`BOARD_HAS_I2S_AUDIO=1`), 48 kHz stereo I2S capture continues seamlessly alongside the analog DAC.
- **Stereo Preservation**: `tef6686_set_mono(true)` is skipped in `TEF_ROUTE_MODE_IQ_STEREO` so L/R I/Q channels are not forced mono.
- **Clean Restore**: Exiting `DISC` / `IQ` back to `AF` restores `AUDIO_SET_OUTPUT_SRC(128, 224)` plus `AUDIO_SET_OUTPUT_SRC(33, 224)` / `AUDIO_SET_DIG_IO` (when configured), along with the saved volume, specials, and mute state.
- **3.5 mm Analog Jack Caveats**: Keep `BOARD_UI_MUTE_PIN` decoupled from TEF6686 core mute — firmware never forces `AUDIO_SET_MUTE=1` during `DISC`/`IQ` and does not blindly pull the board amp pin low because some portable PCBs share it with the headphone output. When tapping 3.5 mm analog output, avoid driving a Class-D speaker amp with 12 kHz Low-IF signals, and feed 40 kHz stereo I/Q into a stereo Line-In with client-side I/Q amplitude/phase calibration.
