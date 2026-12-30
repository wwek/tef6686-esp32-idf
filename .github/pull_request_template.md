<!-- Fill in each section concisely; write "N/A (one-line reason)" where inapplicable, and remove HTML comments before submitting.
按下方结构简洁填写；不适用项写“无 / N/A（附一句原因）”，提交前可删除 HTML 注释。 -->

Related issue / 关联 Issue: <!-- e.g., Fixes #123; or "None" -->

## Symptom & Root Cause / 现象与根因

<!-- 1. Concrete hardware/protocol/UI symptom or requirement (serial logs, panic trace, build error, or failing test);
     2. Target board(s): headless_esp32s3 / pe5pvb_esp32_ili9341 / dp666 / other;
     3. Exact owning layer & module (L1 Radio Core / L2 BSP & HAL / L3 Presenter / L4 Screen Layout) and root cause. -->

## Change / 改动说明

<!-- 1. Owning modules and minimal change summary;
     2. Embedded risk check: IRAM ISR safety, SPI DMA ping-pong sync, PSRAM-less classic ESP32 fallback,
        I2C lock & backoff, 32-bit tick wrap, NVS wear/keys, and 4-layer one-way dependency boundaries;
     3. Same-cause sites checked across all supported boards. -->

## Self-review / 分级自审

<!-- • Tier 1 (single module, <= 100 non-test LOC, no ISR/DMA/I2C/NVS/protocol changes):
       confirm [ ] 4-layer boundary intact  [ ] headless_esp32s3 0 UI objs  [ ] No secrets/PII  [ ] RX-Only compliant.
     • Tier 2 (> 100 non-test LOC, or touches ISR/DMA/I2C/PSRAM/NVS/networking/security):
       run an independent review using `.github/review-prompt.md` and summarize T1–T6 results + verdict. -->

## Validation / 验证

<!-- • ESP-IDF v5.3.1 firmware builds (specify boards built & binary sizes):
       - `./scripts/build_board.sh headless_esp32s3` (confirm 0 UI objs)
       - `./scripts/build_board.sh pe5pvb_esp32_ili9341`
       - `./scripts/build_board.sh dp666`
     • Host unit & guard suites (`test_nvs_guard`, `test_xdr_compat`, `test_board_ui`, `test_cw_decoder`, `test_audio_fanout`):
     • Physical bench / hardware verification (clearly state which boards were tested on real hardware):
     • Not covered / 未覆盖范围 (explicitly state what was NOT tested on physical hardware): -->

## AI Assistance / AI 协助

<!-- Disclose every AI tool and exact model name/version involved (code, tests, docs, or review),
     matching any Co-Authored-By trailers. Write "None / 无" only if no AI was used at all. -->

## Sources & Licensing / 来源与许可

<!-- Confirm GNU GPL-3.0 compatibility. For any imported or adapted code/pinout tables, list upstream repo@commit,
     author, and SPDX license; otherwise write "None (original code under GPL-3.0)". -->
