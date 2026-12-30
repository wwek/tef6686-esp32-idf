# Changelog

**English** | [简体中文](CHANGELOG_zh.md)

All notable user-facing changes to **tef6686-esp32-idf** are documented in this file.
Changes are grouped by user-visible capability across supported boards.

---

## [Unreleased]

### Overview
- Early preview & hardware verification milestone introducing the multi-board ESP-IDF v5.3.1 build system (`-DBOARD=<id>`), 4-layer decoupled local UI architecture, and initial support for `headless_esp32s3`, `pe5pvb_esp32_ili9341`, and `dp666`.

### Multi-Board BSP
- Added unified `boards/<board_id>/` architecture (`board.cmake`, `sdkconfig.defaults`, `board_pins.h`, and `./scripts/build_board.sh`) switching between `esp32s3` and classic `esp32` targets in one command.
- Preserved `headless_esp32s3` (`N16R8` 16MB & `--flash8m` `N8R8` 8MB) with `CONFIG_TEF_UI_ENABLED=n` (zero UI object files compiled) and native TEF668x digital I2S -> USB-C CDC/UAC + Wi-Fi/BLE/XDR-TCP.
- Added `pe5pvb_esp32_ili9341` (classic ESP32 + ILI9341 320x240 SPI TFT + quadrature rotary encoder + 4 buttons + battery ADC + amp mute GPIO).
- Added Deepelec `dp666` board support (classic ESP32 + inverted ILI9341 `INVON` 180° + inverted rotary encoder + PCA9555 I2C 12-key numeric keypad with I2C failure backoff).
- Documented bare-module external PCM1808 analog ADC fallback (`tef-analog-adc`) in standalone bilingual `docs/DIY_ANALOG_ADC.md` / `docs/DIY_ANALOG_ADC.zh.md`.

### Display & Input
- Implemented strict 4-layer UI decoupling (`docs/ARCHITECTURE.md`): Layer 2 `ui_display_ops_t` (ping-pong SPI DMA semaphore sync) & semantic `ui_action_t`, Layer 3 pure-C `ui_presenter`, and Layer 4 `ui_layout_320x240` shared across `pe5pvb_esp32_ili9341` and `dp666`.
- Added IRAM-safe `gpio_ll` rotary encoder ISR, local volume adjustment + quick volume mode + hardware amp mute sync, configurable auto-sleep with first-press wake guard (`Off / 30s / 60s / 5m`), direct numeric frequency entry for `dp666`, 16-slot NVS presets, live band spectrum sweep, and settings menu.
- Hardened tick-wrap safety for 32-bit timers and synchronized local controls with remote `TEFDeck` / `xdr-gtk` / Web UI via `tuner_controller`.

### XDR TCP & Protocol
- Enabled PSRAM-optional allocation fallback in `xdr_tcp` so classic PSRAM-less ESP32 boards (`pe5pvb_esp32_ili9341`, `dp666`) run XDR-TCP (`:7373`) alongside local UI and restart cleanly when toggled from the settings menu.
- Gated network audio UI/controls on boards without I2S audio capture.

### Build & Tests
- Added 5-language READMEs (EN / 简体 / 繁體 / 日本語 / 한국어), bilingual `SECURITY.md` & `CHANGELOG.md`, GitHub issue/PR templates, embedded review checklist (`.github/review-prompt.md`), PR hygiene workflow, and Tag-only multi-board GitHub Release pipeline (`espressif/idf:v5.3.1`).
- Expanded host verification suites: `test_nvs_guard`, `test_xdr_compat`, `test_board_ui` (input state machines, tick wrap, volume/sleep/direct-freq, 320x240 layout, RDS MS/AF), `test_cw_decoder`, and `test_audio_fanout`.

### Upgrade & Security Notes
- Verify downloaded release binaries against `SHA256SUMS.txt` before flashing.
- Never expose `:7373` (XDR TCP) or `:80` (Web UI) directly to the public Internet; use Tailscale, WireGuard/VPN, or SSH tunneling for remote access (see [SECURITY.md](SECURITY.md)).
