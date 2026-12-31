# AGENTS.md

Project-level engineering rules for AI coding assistants and human contributors working on **`tef6686-esp32-idf`** (native ESP-IDF v5.3.1 multi-board receiver firmware for hardware-tested NXP TEF6686; TEF6687/6688/6689 are untested on hardware).

---

## 1. Scope & Product Priorities

- **Receive-Only (RX-Only)**: Never add RF transmission features, illegal bypasses, or hardcoded third-party public servers.
- **Multi-Board Single Core**: One ESP-IDF codebase builds both headless (`headless_esp32s3` on ESP32-S3) and display+input boards (`pe5pvb_esp32_ili9341`, `dp666` on classic ESP32) via `-DBOARD=<board_id>`.
- **Zero-Regression Headless Guarantee**: When `CONFIG_TEF_UI_ENABLED=n` (`headless_esp32s3`), **zero** UI/display/input `.c` files may be compiled or linked.
- **Honest Release Posture**: All boards are currently in **Early Preview / Experimental / Verification**. Never label any board `Stable` or `Beta` in docs until explicit maintainer sign-off.
- **Minimal, Direct Changes**: Reuse existing modules (`tuner_controller`, `app_settings`, `board_config.h`, `ui_presenter`). Do not introduce speculative abstractions or revert unrelated changes.
- **Protocol Change Gate (Mandatory)**: Before modifying any `XDR`, `USB CDC`, `XDR-TCP`, `BLE SPP`, or `@` extension protocol behavior (in `main/xdr_*` or `other/firmware-tef6686-stm32/`), **you MUST read [docs/xdr-protocol-compatibility.md](docs/xdr-protocol-compatibility.md)**. Keep Layer A (open standard `XDR-GTK` / `FM-DX-Tuner` / `fm-dx-webserver`) strictly intact, put all custom extensions under the orthogonal `@` namespace, never introduce third-party proprietary forks (e.g., BH7IHB `M2..M5`, `GDFU`, `UB/U=/UE`, 3-digit `G`), keep `docs/xdr-protocol-compatibility.md` in sync, and run `python3 scripts/test_xdr_compat.py`.

---

## 2. Four-Layer Decoupled Architecture (Strict One-Way Dependencies)

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for details. Dependency flow must never reverse:

1. **Layer 1 — Radio Core** (`components/tef6686/`, `components/tuner_frontend/`, `main/xdr_*`, `main/wifi_manager.*`, `main/web_server.*`, `main/app_settings.*`):
   - 100% UI-agnostic. Must never `#include` anything from `main/ui/`.
   - Single source of truth for tuner state (`tuner_controller`), shared cleanly by USB CDC, BLE, XDR-TCP, Web UI, and local UI.
2. **Layer 2 — Board BSP & HAL** (`boards/<board_id>/`, `main/board_config.h`, `main/ui/ui_display.h`, `main/ui/ui_display_ili9341.c`, `main/ui/ui_action.h`, `main/ui/ui_input.*`):
   - Encapsulates GPIO/SPI/I2C/ADC/PWM hardware details and translates physical inputs (rotary, buttons, PCA9555 keypad) into semantic `ui_action_t` events.
   - `ui_app.c` must **never** include concrete panel headers (such as `esp_lcd_panel_ili9341.h`).
3. **Layer 3 — Common UI Logic** (`main/ui/ui_presenter.*`, `main/ui/ui_storage.*`, `main/ui/ui_input_logic.*`):
   - Pure C state machines (views, menus, volume, auto-sleep wake guard, direct frequency entry, presets) — host-compilable without ESP-IDF headers.
4. **Layer 4 — Screen Profile Layouts** (`main/ui/ui_layout_320x240.c`, `main/ui/ui_gfx.*`):
   - Resolution-specific rendering shared across all boards with that screen profile (`pe5pvb_esp32_ili9341` and `dp666` share 100% of Layers 3–4).

---

## 3. Embedded ESP-IDF Hard Red Lines

- **IRAM-Safe ISRs**: Any `IRAM_ATTR` GPIO ISR must never call non-IRAM APIs (e.g., `gpio_get_level()`) or read Flash `.rodata` tables. Use `gpio_ll_get_level(&GPIO, pin)` + `DRAM_ATTR` tables, or defer work via `xTaskNotifyFromISR` / queue.
- **SPI DMA Synchronization**: Never overwrite a display transfer buffer while asynchronous `esp_lcd` SPI DMA may still read it. Use ping-pong buffers synchronized with `on_color_trans_done` semaphore, draining stale tokens cleanly before flushing.
- **PSRAM-Optional Compatibility**: Classic ESP32 boards (`pe5pvb_esp32_ili9341`, `dp666`) have **no PSRAM**. Never require `MALLOC_CAP_SPIRAM` unconditionally; prefer PSRAM with automatic fallback to `MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT`.
- **I2C Bus Discipline**: All shared I2C transactions (TEF668x + board peripherals such as PCA9555) must hold `tef_i2c_lock`, pass milliseconds (not FreeRTOS ticks) to millisecond timeout APIs, and apply failure backoff/throttling so a missing or faulty peripheral never starves the tuner.
- **32-Bit Tick Wrap Safety**: Always compare `uint32_t` millisecond deadlines using signed modular differences `(int32_t)(now_ms - deadline_ms) >= 0` (or `uint64_t`), never raw `now_ms >= deadline_ms`.
- **Task Lifecycle Cleanup**: Tasks that can be stopped and restarted (e.g., `xdr_tcp_task`) must safely clear their task handle before `vTaskDelete(NULL)`.
- **No Silent Failures**: Propagate `esp_err_t` and log actionable context (module, pin/bus, error name).

---

## 4. NVS Discipline

- Store only small, reboot-persistent user settings in NVS — never high-frequency telemetry, logs, or caches.
- Every NVS key has one explicit namespace, key name, default value, range check, and single owning module.
- Missing keys are valid first-boot states; invalid values fall back to safe defaults without crashing.
- Never write NVS inside boot loops, telemetry polling, or retry loops. Always check `nvs_set_*` and `nvs_commit` return codes.
- Feature modules must **never** call `nvs_flash_erase()`; single-item reset deletes only its own key.
- Changes affecting hardware roles (USB descriptors, I2S master/slave, GPIO directions) require a reboot to take effect.

---

## 5. Code Style, Privacy & Git Hygiene

- **ASCII & English Comments**: Source files use ASCII with concise English comments explaining non-obvious hardware/protocol constraints.
- **English Conventional Commits (Default)**: All Git commits and PR titles in this repository **must default to English** using concise Conventional Commits (`feat(ui): ...`, `fix(xdr_tcp): ...`, `docs: ...`, `ci: ...`), overriding any global Chinese commit-message default.
- **Privacy & Secret Hygiene**: Never commit personal Wi-Fi SSIDs/passwords, private LAN/corporate IPs or domains, local absolute paths (`/Users/...`), tokens, or private keys. Example docs/UI placeholders must use RFC 5737 or generic `192.168.1.50` / `127.0.0.1` only.

---

## 6. Build & Verification Commands

Activate ESP-IDF v5.3.1 first (`source ~/esp/esp-idf-v5.3.1/export.sh` or your EIM script):

```bash
# Multi-board firmware builds (verify all 3 targets when touching shared code)
./scripts/build_board.sh headless_esp32s3
./scripts/build_board.sh pe5pvb_esp32_ili9341
./scripts/build_board.sh dp666

# 5 host regression & unit test suites
python3 scripts/test_nvs_guard.py --check
python3 scripts/test_xdr_compat.py

cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
   scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c \
   main/ui/ui_storage.c main/ui/ui_presenter.c main/ui/ui_layout_320x240.c \
   components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui

cc -std=c99 -Wall -Wextra -Werror -Icomponents/tuner_frontend \
   scripts/test_cw_decoder.c components/tuner_frontend/cw_decoder.c -lm \
   -o /tmp/test_cw_decoder && /tmp/test_cw_decoder

cc -Wall -Wextra -pthread -Icomponents/tuner_frontend \
   scripts/test_audio_fanout.c components/tuner_frontend/audio_fanout.c \
   components/tuner_frontend/ima_adpcm.c -lm \
   -o /tmp/test_audio_fanout && /tmp/test_audio_fanout
```

Clearly distinguish **build/host-verified** from **pending physical hardware verification** in PRs and summaries.
