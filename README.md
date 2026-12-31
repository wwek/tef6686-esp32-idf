# tef6686-esp32-idf

[![Status](https://img.shields.io/badge/Status-Early%20Preview%20%2F%20Experimental-amber)](#hardware-board-support-matrix)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#hardware-board-support-matrix)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

**English** | [简体中文](README_zh.md) | [繁體中文](README_zh-Hant.md) | [日本語](README_ja.md) | [한국어](README_ko.md)

> **Early Preview / Experimental Notice**: All board targets in `tef6686-esp32-idf` are currently in **early development and hardware verification**. This firmware is **not yet mature** — expect rough edges and breaking changes. Community bench testing, pinout feedback, bug reports, and pull requests are warmly welcome!

Native **ESP-IDF** multi-board receiver firmware for **NXP TEF6686** tuners (hardware-tested; `TEF6687/6688/6689` share the same register family in theory but are **untested on hardware**) — built with zero Arduino dependencies for **headless USB-C / network tuners** (`ESP32-S3`) as well as **portable/desktop display + encoder radios** (`ESP32` + ILI9341, including `PE5PVB/TEF6686_ESP32` DIY boards and **Deepelec DP-666**).

---

## Highlights & Feature Matrix

| Category | Capabilities |
| --- | --- |
| **Supported Tuner Silicon** | NXP **`TEF6686`** *(hardware-tested; `V102/p224` & `V205/p512` auto-detected at boot; `4 / 9.216 / 12 / 55 MHz` crystals persisted in NVS)*. `TEF6687/6688/6689` are register-compatible in theory but **untested on hardware**. |
| **RF Bands & Modes** | `FM` (65–108 MHz), `OIRT`, `AIR` (108–137+ MHz), `LW`, `MW`, `SW`; WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar Stereo; experimental IQ & Discriminator tap |
| **DSP & Signal Processing** | Auto/manual IF bandwidths, custom FM/AM filters, De-emphasis (`50/75 us`), RF AGC, iMS multipath suppression, Channel EQ, FMSI, soft-mute, FM peak deviation & MPX spectrum |
| **RDS / RBDS Decoding** | `PI`, `PS`, scrolling `RadioText (RT)`, `PTY` / `PTYN`, `TP` / `TA` / `M/S`, `CT`, and `AF` alternative-frequency counter |
| **Remote Control Protocols** | `XDR-GTK` over USB CDC / `xdrd`-compatible TCP (`:7373`) / BLE SPP, V3 `@`-prefixed extended protocol, embedded responsive Web UI & REST API |
| **Audio Paths** | `headless_esp32s3` & `display_esp32s3`: TEF668x native digital I2S -> USB-C UAC 48 kHz 16-bit stereo + WebSocket / RTP / RTSP (`display_esp32s3` also drives amp mute GPIO 42); `pe5pvb_esp32_ili9341` & `dp666`: Direct TEF668x analog L/R output with hardware amp mute control |
| **4-Layer Local Instrument UI** | Native `esp_lcd` ILI9341 & ST7789 320×240 drivers (`ui_display_ops_t`, ping-pong DMA sync), semantic input actions (`ui_action_t`), shared `ui_presenter` + `ui_layout_320x240`, top-bar UTC clock + shared-I2C RTC auto-detection (`PCF8563` / `DS3231` / `RX8010SJ`), local volume control + mute, configurable auto-sleep/wake (Off/30s/60s/5m), DP-666 PCA9555 direct numeric frequency entry, 16-slot NVS presets, live band spectrum sweep, and settings menu |
| **Dual-Control Sync** | Local rotary/buttons/keypad and remote `TEFDeck` / `xdr-gtk` / Web UI share one thread-safe `tuner_controller` state source — changes on either side sync immediately without deadlocks |

---

## Architecture & TEFDeck Ecosystem

`tef6686-esp32-idf` serves as the unified embedded receiver engine that pairs seamlessly with **[TEFDeck](https://github.com/wwek/tef-deck)** (desktop/mobile precision DX console) as well as classic `xdr-gtk` and `fm-dx-webserver`.

```
                         +---------------------------------------------------+
                         |            TEFDeck / xdr-gtk / Web Browser        |
                         |  (USB CDC + UAC  |  XDR-TCP :7373  |  HTTP API)   |
                         +-------------------------+-------------------------+
                                                   |
         +-----------------------------------------+-----------------------------------------+
         |                        tef6686-esp32-idf  (ESP-IDF v5.3.1)                        |
         |                                                                                   |
         |  +-----------------+   +--------------------+   +------------------------------+  |
         |  | Transports      |   | Layer 1 Radio Core |   | Layers 2-4 Local UI          |  |
         |  | - USB CDC/UAC   |<->| tuner_controller   |<->| (CONFIG_TEF_UI_ENABLED=y)    |  |
         |  | - XDR-TCP :7373 |   | app_settings (NVS) |   | - L2: display_ops/input_ops  |  |
         |  | - BLE SPP       |   | rds_decoder        |   | - L3: ui_presenter (pure C)  |  |
         |  | - Wi-Fi Web UI  |   | tuner_spectrum     |   | - L4: ui_layout_320x240      |  |
         |  +-----------------+   +---------+----------+   +------------------------------+  |
         |                                  | I2C (400 kHz)                                  |
         |                        +---------v----------+                                     |
         |                        |    NXP TEF6686     |                                     |
         |                        +--------------------+                                     |
         +-----------------------------------------------------------------------------------+
```

> **4-Layer Decoupled Architecture**: See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) ([中文架构设计](docs/ARCHITECTURE.zh.md)) for the strict one-way boundaries across Radio Core, Board BSP/HAL, Common UI Logic, and Screen Profiles, plus the step-by-step **How to Add a New Board** guide.

---

## Hardware Board Support Matrix

Select a board profile via `-DBOARD=<board_id>` or `./scripts/build_board.sh <board_id>`. Headless builds compile **zero** display/input code (`CONFIG_TEF_UI_ENABLED=n`).

| Board ID | MCU | Display | Local Input | Audio Path | Comms & Control | One-Line Build Command | Status |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3` ([Guide](boards/headless_esp32s3/README.md)) | ESP32-S3 (`N16R8` 16MB / `--flash8m` `N8R8` 8MB, 8MB PSRAM) | None (Headless) | None | TEF668x digital I2S -> USB-C UAC, RTP, RTSP, WS | USB CDC, Wi-Fi Web UI, XDR-TCP, BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **Experimental / Verification** |
| `display_esp32s3` ([Wiring Guide](boards/display_esp32s3/README.md)) | ESP32-S3 (`N16R8` 16MB Flash + 8MB Octal PSRAM) | ST7789 (default) or ILI9341 320×240 SPI TFT + PWM Backlight | EC11 Rotary Encoder + 6 Buttons (BAND/MODE/BW/MENU/VOL-/VOL+) + Amp Mute | TEF668x digital I2S -> USB-C UAC, RTP, RTSP, WS (+ optional analog amp mute) | Local TFT UI, USB CDC/UAC, Wi-Fi Web UI, XDR-TCP, BLE SPP | `./scripts/build_board.sh display_esp32s3` | **Experimental / Build Verified, Pending Hardware Test** |
| `pe5pvb_esp32_ili9341` | ESP32 (`WROOM-32`, 4MB Flash, no PSRAM required) | ILI9341 320×240 SPI TFT + PWM Backlight | Quadrature Rotary Encoder + 4 Buttons (ENC/BAND/BW/MODE) + Battery ADC | Analog L/R out + Amp Mute/Standby GPIO | Local TFT UI, Wi-Fi Web UI, XDR-TCP (`TEFDeck`) | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **Experimental / Build Verified, Pending Hardware Test** |
| `dp666` | ESP32 (Deepelec DP-666, 4MB Flash) | ILI9341 320×240 SPI TFT (`INVON`, 180°) + PWM Backlight | Rotary Encoder (inverted) + 4 Buttons + PCA9555 I2C 12-Key Numeric Keypad + Battery ADC | Analog L/R + Amp Mute/Standby GPIO | Local TFT UI, Wi-Fi Web UI, XDR-TCP (`TEFDeck`) | `./scripts/build_board.sh dp666` | **Experimental / Build Verified, Pending Hardware Test** |
| `attaky` ([Guide](boards/attaky/README.md)) | ESP32-S3 (Attaky Radio Series, 16MB Flash) | ST7789 320×240 SPI TFT + PWM Backlight | AW9523 I2C 8-Key Matrix + FT6636 Capacitive Touch + Direct BW Button | Analog L/R | Local TFT UI, Wi-Fi Web UI, XDR-TCP | `./scripts/build_board.sh attaky` | **Experimental / Build Verified, Pending Hardware Test** |
| `esp32_oled_ssd1306` | ESP32 (Compact OLED Builds) | SSD1306 (128×64 OLED) | Encoder / Buttons | Analog / I2S | Local UI, Wi-Fi Web UI, XDR-TCP | *Upcoming* | **Planned** |

> **Scope & verification note**: All supported targets are currently in early preview and verification. `headless_esp32s3` is undergoing active bench verification; `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, and `attaky` compile cleanly under ESP-IDF v5.3.1 with host unit tests and await physical hardware testing (**Experimental / Untested**). Closed non-ESP32 commercial receivers (such as Qodosen DX-286 / SR-286) use a different MCU and hardware architecture and are out of scope for this firmware.

---

## Quick Start (Build & Flash)

### Prerequisites

- **ESP-IDF v5.3.1** (sourced via `source ~/esp/esp-idf-v5.3.1/export.sh` or your Espressif EIM activation script)
- `gzip` and `python3`

### One-Line Build

```bash
# Headless ESP32-S3 (16MB N16R8; add --flash8m for 8MB N8R8)
./scripts/build_board.sh headless_esp32s3

# All-in-one ESP32-S3 N16R8 + ST7789/ILI9341 320x240 + EC11 + I2S + USB CDC/UAC
./scripts/build_board.sh display_esp32s3

# PE5PVB-compatible ESP32 + ILI9341 320x240 display + encoder + buttons
./scripts/build_board.sh pe5pvb_esp32_ili9341

# Deepelec DP-666 (ESP32 + ILI9341 + PCA9555 12-key numeric keypad)
./scripts/build_board.sh dp666
```

Or invoke `idf.py` directly with `-DBOARD=<board_id>`:

```bash
idf.py -DBOARD=headless_esp32s3 -B build/headless_esp32s3 -DSDKCONFIG=sdkconfig.headless_esp32s3 build flash
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 build flash
idf.py -DBOARD=pe5pvb_esp32_ili9341 -B build/pe5pvb_esp32_ili9341 -DSDKCONFIG=sdkconfig.pe5pvb_esp32_ili9341 build flash
idf.py -DBOARD=dp666 -B build/dp666 -DSDKCONFIG=sdkconfig.dp666 build flash
```

Each board build produces standalone `app.bin` and merged single-file `flash.bin` artifacts under `output/<variant>/` together with `MANIFEST.txt` and `SHA256SUMS.txt`.

---

## Board Pinouts

### 1. `headless_esp32s3` (ESP32-S3)

| Function | ESP32-S3 GPIO | Target / Notes |
| --- | --- | --- |
| I2C SDA / SCL | `GPIO 8` / `GPIO 9` | TEF668x `SDA` / `SCL` (4.7 kΩ pull-up to 3.3 V) |
| I2S WS / BCLK / DATA | `GPIO 4` / `GPIO 5` / `GPIO 6` | TEF668x digital I2S audio input |
| Native USB D- / D+ | `GPIO 19` / `GPIO 20` | USB-C composite CDC + UAC |

> Building with a bare TEF668x module that lacks digital I2S breakout pins? See the standalone external analog ADC DIY guide: [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) ([中文](docs/DIY_ANALOG_ADC.zh.md)).

### 2. `display_esp32s3` (ESP32-S3 N16R8, All-in-One Display + USB/I2S, Experimental / Untested)

100% I2C / I2S / USB-C pin-compatible with `headless_esp32s3`, plus a zero-conflict 320×240 SPI TFT (ST7789 default, switchable to ILI9341 via `CONFIG_TEF_UI_PANEL_ST7789=n`), EC11 encoder, 6 buttons, and amp mute control — see the full wiring & pitfall guide in [boards/display_esp32s3/README.md](boards/display_esp32s3/README.md) ([中文](boards/display_esp32s3/README.zh.md)):

| Function | ESP32-S3 GPIO | Notes |
| --- | --- | --- |
| I2S WS / BCLK / DATA / MCLK | `GPIO 4` / `5` / `6` / `7` | 100% compatible with `headless_esp32s3` (`MCLK` for optional external ADC) |
| Shared I2C SDA / SCL | `GPIO 8` / `9` | TEF6686 + optional external RTC (`PCF8563`/`DS3231`/`RX8010SJ`) / PCA9555 |
| Native USB-C D- / D+ | `GPIO 19` / `20` | Composite CDC + UAC audio |
| 320×240 SPI TFT (`SPI2`/FSPI) | `CS=10`, `MOSI=11`, `SCLK=12`, `DC=13`, `RST=14`, `BL=21` | ST7789 default (`CONFIG_TEF_UI_PANEL_ST7789=y`); set `=n` for ILI9341 |
| EC11 Rotary A / B / SW | `GPIO 15` / `16` / `17` | IRAM ISR quadrature encoder + push switch |
| Tactile Buttons | `BAND=1`, `MODE=2`, `BW=38`, `MENU/BACK=39`, `VOL-=40`, `VOL+=41` | Active-low, internal pull-up (`GPIO 39–42` are external JTAG pins; see board README) |
| Amp Mute (`MUTE_CTRL`) | `GPIO 42` | High = Active, Low = Muted (add 10 kΩ pull-down on amp mute line) |

### 3. `pe5pvb_esp32_ili9341` & `dp666` (Classic ESP32, Upstream Reference Pinout)

| Function | ESP32 GPIO | Target / Notes |
| --- | --- | --- |
| TEF668x & PCA9555 I2C SDA / SCL | `GPIO 21` / `GPIO 22` | Shared ESP32 I2C bus (400 kHz, 3.3 V pull-ups); DP-666 keypad @ `0x20` |
| ILI9341 SPI MOSI / SCLK | `GPIO 23` / `GPIO 18` | VSPI (`SPI3_HOST`), 20 MHz |
| ILI9341 CS / DC / RST | `GPIO 5` / `GPIO 17` / `GPIO 16` | SPI control lines (`dp666` enables `INVON` + 180° default rotation) |
| Backlight PWM (`CONTRASTPIN`) | `GPIO 2` | LEDC 5 kHz PWM (10–100%, auto-sleep Off/30s/60s/5m persisted in NVS) |
| Amp Mute / Standby (`STANDBYLED`) | `GPIO 19` | High = Active, Low = Muted/Standby |
| Rotary Encoder A / B / Push | `GPIO 34` / `GPIO 36` / `GPIO 39` | Input-only pins (external pull-ups required; `dp666` inverts rotary direction) |
| Buttons: BAND / BW / MODE | `GPIO 4` / `GPIO 25` / `GPIO 26` | Active-low with internal pull-up |
| Battery Voltage ADC | `GPIO 13` | 1:1 voltage divider (3.00–4.20 V Li-Ion curve) |
| DP-666 Keypad INT (`EXT_IRQ`) | `GPIO 14` (`dp666` only) | PCA9555 interrupt line (internal pull-up) + 25 ms safety poll |
| DP-666 Touch (`TOUCH_CS` / `IRQ`) | `GPIO 32` / `GPIO 33` (`dp666`) | Documented from upstream reference; XPT2046 touch driver not yet enabled |

> **Classic ESP32 hardware notes**: `GPIO 2` is a boot strapping pin (avoid heavy pull-up loads on backlight). `GPIO 16/17` match PSRAM-less `ESP32-WROOM-32` modules (on PSRAM-equipped `WROVER` modules, remap DC/RST via `menuconfig`). `GPIO 13` uses `ADC2`, which classic ESP32 hardware cannot sample while Wi-Fi is active; turn Wi-Fi off to read battery voltage or remap `CONFIG_TEF_UI_BAT_ADC_PIN` to an `ADC1` pin (e.g. `GPIO 35`). Optional shared-I2C external RTC chips (`PCF8563`/`BM8563 @ 0x51`, `DS3231 @ 0x68`, and DP-666 `RX8010SJ @ 0x32`) are auto-probed at boot (`CONFIG_TEF_RTC_AUTODETECT=y`), synced with SNTP and offline RDS CT, and gracefully fall back to `None` when unpopulated (host-tested, pending physical hardware verification).

#### Local Button & Keypad Controls (`pe5pvb_esp32_ili9341` / `dp666`)

| Control | Short Press / Turn | Long Press (>= 650 ms) |
| --- | --- | --- |
| **Rotary Encoder Turn** | Tune frequency (1x/2x/5x velocity acceleration), adjust Volume in VOL Mode, or scroll menu/presets/spectrum cursor | — |
| **Rotary Push (`ENC`)** | Cycle step (`FM: 10/50/100/200 kHz`, `AM: 1/5/9/10 kHz`) / Confirm selection | Toggle Mute (syncs TEF + hardware amp mute pin) |
| **`BAND` Button** | Cycle Band (`FM -> LW -> MW -> SW`) / Rescan in Spectrum view | Auto Seek Up (press again to abort) |
| **`BW` Button** | Cycle IF Bandwidth (`AUTO/311/.../56 kHz` FM, `8/6/4/3 kHz` AM) | Toggle Quick Volume Mode (rotary adjusts volume; auto-exits after 3.5 s) or Clear Preset in Memory view |
| **`MODE` Button** | Cycle View (`Main -> Memory Presets -> Spectrum Sweep -> Main`) | Open / Close Settings Menu (Volume, Seek, De-emphasis, AGC, iMS, EQ, Stereo/Mono, Backlight, Screen Sleep, Rotation, Wi-Fi, XDR-TCP) |
| **DP-666 Numeric Keypad (`0-9`, `ENT`, `DX`)** | Type frequency directly (e.g. `985` -> `98.50 MHz`, `1039` -> `103.90 MHz`, `1008` MW -> `1008 kHz`), `ENT` to tune, `DX` for backspace | — |

> **Auto-Sleep Wake Guard**: When the screen enters sleep after the configured timeout (`Off / 30s / 60s / 5m`), the **first** button press or encoder turn only wakes the display without retuning or changing settings.

---

## Testing & Verification

```bash
# NVS flash-safety & v1 layout guard checks
python3 scripts/test_nvs_guard.py --check

# XDR-GTK / V3 @-protocol compatibility suite
python3 scripts/test_xdr_compat.py

# Host C unit tests (board BSP, rotary/button/PCA9555 state machines, battery curve,
# Layer 3 presenter volume/sleep/direct-freq, Layer 4 320x240 layout, RDS MS/AF)
cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
   scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c \
   main/ui/ui_storage.c main/ui/ui_presenter.c main/ui/ui_layout_320x240.c \
   components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui

# Host C unit tests (RTC codec, PCF8563/DS3231/RX8010SJ auto-detect, RDS CT parser)
cc -Wall -Wextra -Werror -O2 -Imain \
   scripts/test_board_rtc.c main/board_rtc_codec.c -o /tmp/test_board_rtc && /tmp/test_board_rtc
```

---

## Documentation & Security

- Architecture (4-layer decoupling & board porting guide): [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)
- Headless ESP32-S3 Board Guide: [boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)
- Display ESP32-S3 All-in-One Wiring Guide: [boards/display_esp32s3/README.md](boards/display_esp32s3/README.md) | [boards/display_esp32s3/README.zh.md](boards/display_esp32s3/README.zh.md)
- Bare-Module DIY External PCM1808 Analog ADC Guide: [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) | [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md)
- Security policy & network exposure boundaries: [SECURITY.md](SECURITY.md) | [SECURITY.zh.md](SECURITY.zh.md)
- Release history & upcoming changes: [CHANGELOG.md](CHANGELOG.md) | [CHANGELOG_zh.md](CHANGELOG_zh.md)

---

## Repository Layout

- `boards/` — Per-board `board.cmake`, `sdkconfig.defaults`, partition tables, board-specific HAL, and per-board docs (`headless_esp32s3`, `display_esp32s3`, `pe5pvb_esp32_ili9341`, `dp666`, `attaky`)
- `components/tef6686/` — Native ESP-IDF TEF668x I2C driver, V102/V205 patches, crystal config, IQ/DISC/FMSI support
- `components/tuner_frontend/` — Unified `tuner_controller`, RDS decoder, spectrum sweep, CW/RTTY/PSK decoder, I2S/UAC/RTP/RTSP audio pipeline
- `main/` — Application entry, `board_config.h`, NVS `app_settings`, Wi-Fi/HTTP server, XDR core & transports (`usb`, `ble`, `tcp`)
- `main/ui/` — 4-layer local UI stack (`ui_display.h`, `ui_display_ili9341.c`, `ui_display_st7789.c`, `ui_action.h`, `ui_input.*`, `ui_presenter.*`, `ui_layout_320x240.c`, `ui_app.c`; compiled only when `CONFIG_TEF_UI_ENABLED=y`)
- `scripts/` — Multi-board build scripts (`build_board.sh`, `build_firmware.sh`), release note extractor, and automated verification suites
- `host/` — Python CLI (`tef_control.py`) and RTP audio test utilities (`rtp-test.py`, `rtp-listen.sh`, `tef.sdp`)
- `other/` — Unified Arduino Nano XDR-GTK reference firmware (`other/firmware-arduino-nano/tef6686-nano-xdr/`)
- `docs/` — 4-layer architecture docs, DIY analog ADC guide, protocol references, and module pinout images

---

## Receive-Only Compliance & Disclaimer

This project is open-source **receive-only (RX-Only)** DIY firmware and a reference implementation for NXP TEF668x broadcast receiver ICs. It has **no RF transmission capability** and is not a certified commercial product or legal advice.

- Before building, flashing, modifying, operating, or networking a receiver, you are solely responsible for complying with all applicable radio spectrum, broadcasting, telecom, privacy, copyright, and import/export regulations in your jurisdiction.
- The default operating boundary is local reception and trusted-LAN/USB control. Do **not** expose control endpoints (`:7373`, `:80`), audio streams, or received broadcast content to the public Internet, rebroadcast protected content, or use this project for unlawful monitoring or interference. See [SECURITY.md](SECURITY.md) for recommended encrypted tunneling (Tailscale / VPN / SSH).
- Hardware assembly, soldering, power supply wiring, and USB connection are performed entirely at your own risk. The authors and contributors provide this software **"AS IS"**, without warranty of any kind, as stated in the GNU General Public License v3.0.

---

## License & Acknowledgments

Licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see [LICENSE](LICENSE) and [NOTICE](NOTICE).

Special thanks to the upstream open-source radio community:

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)** (GPL-3.0) — TEF668x register/patch knowledge, FMSI/MPX innovations, and classic ESP32 + ILI9341 / DP-666 reference hardware definitions
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)** (GPL-3.0) — XDR-GTK serial & TCP control protocol specification
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)** — FM-DX ecosystem interoperability
- **[TEFDeck](https://github.com/wwek/tef-deck)** — Companion desktop & mobile precision control console
