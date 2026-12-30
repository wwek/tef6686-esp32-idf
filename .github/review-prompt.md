# Independent Embedded Review Prompt (T1–T6 Audit Checklist)

Use this checklist in a fresh, read-only review session before merging medium/large changes or any PR touching `boards/`, `main/ui/`, `components/tef6686/`, `components/tuner_frontend/`, `xdr_*`, `wifi_manager`, `web_server`, `app_settings`, or release workflows.

## T1 — Four-Layer Decoupling & Zero-Regression Headless Build
- Does Layer 1 (`components/tef6686/`, `components/tuner_frontend/`, `main/xdr_*`, `main/web_server.*`, `main/app_settings.*`) stay 100% free of `#include` references to `main/ui/`?
- Does `main/ui/ui_app.c` depend only on `ui_display_ops_t` and `ui_action_t` without including concrete panel headers (e.g., `esp_lcd_panel_ili9341.h`) or board-specific GPIO/I2C drivers?
- Are `pe5pvb_esp32_ili9341` and `dp666` sharing 100% of Layer 3 (`ui_presenter`) and Layer 4 (`ui_layout_320x240`) with board differences isolated to `boards/<id>/`?
- Does `headless_esp32s3` compile with `CONFIG_TEF_UI_ENABLED=n` and **zero** UI object files linked?

## T2 — IRAM ISR Safety & SPI DMA Synchronization
- Do all `IRAM_ATTR` GPIO ISRs avoid calling non-IRAM APIs (`gpio_get_level`, `ESP_LOG*`, heap alloc) and avoid reading Flash `.rodata` tables (using `gpio_ll_get_level(&GPIO, pin)` + `DRAM_ATTR` tables or pure task notification)?
- Does display rendering use ping-pong buffers synchronized with `esp_lcd_panel_io_callbacks_t.on_color_trans_done` semaphore (including draining stale semaphore tokens before flushing) so CPU never overwrites a buffer mid-DMA?
- Are array/cursor indices (e.g., spectrum cursor, menu index, preset slot) bounds-clamped before indexing buffers?

## T3 — PSRAM-Optional ESP32 Compatibility & Task Lifecycle
- Are all dynamic allocations in shared modules (`xdr_tcp`, `web_server`, UI buffers) safe on PSRAM-less classic ESP32 boards (`pe5pvb_esp32_ili9341`, `dp666`), using PSRAM-preferred + internal RAM fallback rather than mandatory `MALLOC_CAP_SPIRAM`?
- Do startable/stoppable FreeRTOS tasks (such as `xdr_tcp_task`) clear their task handle safely before exit so toggling services off and back on works reliably?
- Are board features gated cleanly by capability flags (e.g., hiding/blocking I2S network audio controls on boards without I2S capture)?

## T4 — I2C Bus Discipline, Tick Wrap & NVS Wear Protection
- Do all I2C peripherals sharing the bus with TEF668x (e.g., DP-666 `PCA9555`) hold `tef_i2c_lock`, pass **milliseconds** (not `pdMS_TO_TICKS`) to millisecond-timeout APIs, and implement failure backoff/INT throttling so a disconnected or faulty chip never starves the tuner?
- Do all 32-bit `uint32_t` millisecond timeouts (`vol_mode_until_ms`, `toast_until_ms`, sleep timer, debounce) use wrap-safe signed differences `(int32_t)(now_ms - deadline_ms) >= 0` or `uint64_t`?
- Does NVS usage obey all constraints (no writes inside boot/poll loops, checked `nvs_set_*`/`nvs_commit`, no `nvs_flash_erase()` in feature modules, safe defaults on missing/corrupt keys, reboot required for hardware role changes)?

## T5 — Security, Privacy & Receive-Only Compliance
- Are personal Wi-Fi SSIDs/passwords, private/corporate IPs or domains, local absolute paths, tokens, or private keys absent from code, configs, docs, and logs?
- Are `SECURITY.md` boundaries respected (no unauthenticated admin escalation, no silent credential logging)?
- Does the firmware remain strictly **RX-Only** with GPL-3.0 license/attribution compliance?
- In GitHub Actions workflows, are all untrusted expressions passed via `env:` (zero `${{ ... }}` interpolation inside shell `run:` blocks) and permissions minimized?

## T6 — Build, Host Tests & Merge Hygiene
- Do all 3 board targets compile cleanly to `.bin` under ESP-IDF v5.3.1 (`headless_esp32s3` with 0 UI objs, `pe5pvb_esp32_ili9341`, `dp666`)?
- Do all 5 host verification suites pass (`test_nvs_guard`, `test_xdr_compat`, `test_board_ui`, `test_cw_decoder`, `test_audio_fanout`)?
- Is the branch fast-forwardable onto `main`, with English Conventional Commits and a clean `git status`?

## Verdict Format
Report findings grouped by **P0 (Merge Blocker)**, **P1 (Should Fix)**, and **P2 (Minor)** with exact `file:line` references, and finish with `LGTM` or `NEEDS-FIX`.
