# Changelog

**English** | [简体中文](CHANGELOG_zh.md)

All notable user-facing changes to **tef6686-esp32-idf** are documented in this file.
Changes are grouped by user-visible capability across supported boards.

---

## [Unreleased]

- Ongoing bench validation and community feedback integration for Early Preview targets.

---

## [0.1.0-alpha.1] - 2026-12-30

### Overview
- First **Early Preview / Experimental** multi-board release for **hardware-tested NXP TEF6686** receivers (`TEF6687/6688/6689` share the same register family in theory but are **untested on hardware**).
- Unifies the primary `headless_esp32s3` USB/network tuner and experimental display+encoder portable boards (`pe5pvb_esp32_ili9341`, `dp666`) on a single native **ESP-IDF v5.3.1** core with zero Arduino dependencies.

### Multi-Board BSP (`-DBOARD=<id>`)
- Added unified `boards/<board_id>/` architecture (`board.cmake`, `sdkconfig.defaults`, `board_pins.h`, and `./scripts/build_board.sh`) switching between `esp32s3` and classic `esp32` targets in one command.
- **`headless_esp32s3` (Primary Headless Target — Experimental / Verification)**: Preserved `N16R8` (16MB) and `--flash8m` `N8R8` (8MB) builds with `CONFIG_TEF_UI_ENABLED=n` (0 UI object files compiled) and native TEF6686 digital I2S -> USB-C composite CDC + 48 kHz UAC stereo audio, Wi-Fi Web UI, BLE SPP, and XDR-TCP.
- **`pe5pvb_esp32_ili9341` (Experimental / Build Verified, Pending Hardware Test)**: Initial native ESP-IDF port for classic PSRAM-less ESP32 + ILI9341 320×240 SPI TFT + quadrature rotary encoder + 4 buttons + battery ADC + hardware amp mute GPIO.
- **`dp666` (Experimental / Build Verified, Pending Hardware Test)**: Initial native ESP-IDF port for Deepelec DP-666 (classic ESP32 + inverted 180° ILI9341 + inverted encoder + PCA9555 I2C 12-key numeric keypad with I2C failure backoff and INT throttling).
- Documented bare-module external PCM1808 analog ADC fallback (`tef-analog-adc`) with reference wiring diagrams in standalone bilingual [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) / [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md).

### 4-Layer Decoupled Local UI & Input
- Implemented strict 4-layer UI decoupling ([docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)): Layer 2 `ui_display_ops_t` (ping-pong SPI DMA semaphore sync) and semantic `ui_action_t`, Layer 3 pure-C `ui_presenter`, and Layer 4 `ui_layout_320x240` shared 100% across `pe5pvb_esp32_ili9341` and `dp666`.
- Added IRAM-safe `gpio_ll` rotary encoder ISR, local volume adjustment + quick volume mode + hardware amp mute sync, configurable auto-sleep with first-press wake guard (`Off / 30s / 60s / 5m`), DP-666 direct numeric frequency entry, 16-slot NVS presets, live band spectrum sweep, and settings menu.
- Hardened 32-bit tick-wrap timer safety and synchronized local UI state seamlessly with remote `TEFDeck` / `xdr-gtk` / Web UI through one shared `tuner_controller`.

### XDR-GTK / FMDX, Extended `@CAP` Protocol & Network Audio
- Full `XDR-GTK` / `xdrd`-compatible TCP (`:7373`), USB CDC, and BLE SPP control alongside V3 `@`-prefixed extended commands (`@CAP`, `@MODE`, `@TUNE`, `@DISC`, `@IQ`, `@FMSI`, `@DECODER`).
- Enabled PSRAM-optional allocation fallback in `xdr_tcp` so PSRAM-less classic ESP32 boards (`pe5pvb_esp32_ili9341`, `dp666`) run XDR-TCP alongside local UI and cleanly toggle on/off from the settings menu.
- Embedded responsive HTTP Web UI & REST API with WebSocket / RTP / RTSP network audio streaming on `headless_esp32s3` (properly gated on boards without I2S audio capture).

### Documentation, Build & Verification
- Published 5-language READMEs (English, 简体中文, 繁體中文, 日本語, 한국어), bilingual `SECURITY.md` & `CHANGELOG.md`, `NOTICE` (with explicit NXP Semiconductors silicon patch copyright notice), GitHub issue/PR templates, embedded review checklist, and Tag-only multi-board GitHub Release automation (`espressif/idf:v5.3.1`).
- Verified 5 host unit/regression test suites (`test_nvs_guard`, `test_xdr_compat`, `test_board_ui`, `test_cw_decoder`, `test_audio_fanout`) and clean 3-board firmware builds.

### Upgrade & Security Notes
- This is an **Early Preview / Experimental** release; verify downloaded firmware packages against `SHA256SUMS.txt` before flashing.
- Never expose `:7373` (XDR TCP) or `:80` (Web UI) directly to the public Internet; use Tailscale, WireGuard/VPN, or SSH tunneling for remote access (see [SECURITY.md](SECURITY.md)).
