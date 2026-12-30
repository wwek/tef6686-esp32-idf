# 更新日志

[English](CHANGELOG.md) | **简体中文**

本文件记录 **tef6686-esp32-idf** 所有面向用户的显著变更，按用户可感模块分组整理。

---

## [Unreleased]

- 持续推进各实验板级的实板测试与社区反馈收敛。

---

## [0.1.0-alpha.1] - 2026-12-30

### 概览
- 首个 **早期预览 / 实验验证（Early Preview / Experimental）** 多板级预发布版本，基于实测验证的 **NXP TEF6686** 调谐芯片（`TEF6687/6688/6689` 理论兼容同系列寄存器，但**未经实板验证**）。
- 零 Arduino 依赖，在单一原生 **ESP-IDF v5.3.1** 核心上同时覆盖主力无头远控板 `headless_esp32s3` 以及实验性带屏便携板 `pe5pvb_esp32_ili9341` 与 `dp666`。

### 多板级 BSP（`-DBOARD=<id>`）
- 建立统一 `boards/<board_id>/` 目录架构（`board.cmake`、`sdkconfig.defaults`、`board_pins.h` 与 `./scripts/build_board.sh`），一条命令切换 `esp32s3` / 经典 `esp32` 目标芯片与引脚映射。
- **`headless_esp32s3`（主力无头远控板 · 验证阶段）**：完整保留 `N16R8`（16MB）与 `--flash8m` `N8R8`（8MB）方案，默认 `CONFIG_TEF_UI_ENABLED=n`（编译 0 个 UI 目标文件），支持 TEF6686 原生数字 I2S -> USB-C 复合 CDC + 48 kHz UAC 立体声、Wi-Fi Web UI、BLE SPP 与 XDR-TCP。
- **`pe5pvb_esp32_ili9341`（实验性移植 · 编译通过待实板测试）**：面向无 PSRAM 经典 ESP32 + ILI9341 320×240 SPI 彩屏 + 旋转编码器 + 4 按键 + 电池 ADC + 硬件功放静音脚的原生 ESP-IDF 移植。
- **`dp666`（实验性移植 · 编译通过待实板测试）**：面向 Deepelec DP-666 的原生 ESP-IDF 移植（反色 180° ILI9341 + 反转编码器 + PCA9555 I2C 12 键数字键盘，内置 I2C 失败退避与中断节流）。
- 将无数字 I2S 引脚的裸模组外置 PCM1808 模拟 ADC（`tef-analog-adc`）接线图与折腾指南独立沉淀为双语文档 [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md) / [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md)。

### 四层解耦本地 UI 与输入
- 落地严格四层解耦架构（[docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)）：Layer 2 `ui_display_ops_t`（乒乓双缓冲 SPI DMA 信号量同步）与语义化动作 `ui_action_t`、Layer 3 纯 C `ui_presenter`、Layer 4 `ui_layout_320x240` 由 `pe5pvb_esp32_ili9341` 与 `dp666` 100% 共享。
- 实现 IRAM 安全的 `gpio_ll` 旋转编码器中断、本地音量调节与快捷音量模式、硬件功放静音同步、可配置自动息屏与首下仅唤醒（`Off / 30s / 60s / 5m`）、DP-666 数字键盘直输频率、16 槽位 NVS 记忆频道、本地实时频谱扫描与设置菜单。
- 加固 32 位 tick 回绕安全比较，本地操作与远程 `TEFDeck` / `xdr-gtk` / Web UI 共享同一 `tuner_controller` 状态源实时同步。

### XDR-GTK / FMDX、Extended `@CAP` 协议与网络音频
- 支持 USB CDC、BLE SPP 与 `xdrd` 兼容 TCP（`:7373`）承载经典 `XDR-GTK` 与 V3 `@` 扩展协议（`@CAP`、`@MODE`、`@TUNE`、`@DISC`、`@IQ`、`@FMSI`、`@DECODER`）。
- 为 `xdr_tcp` 补齐无 PSRAM 内存分配回退，确保无 PSRAM 的经典 ESP32 板（`pe5pvb_esp32_ili9341`、`dp666`）可与本地 UI 并行运行并在设置菜单安全启停。
- 内嵌响应式 HTTP Web 控制台与 REST API，在 `headless_esp32s3` 上支持 WebSocket / RTP / RTSP 网络音频推流（在无 I2S 采集能力的板级自动门控隐藏）。

### 国际文档、构建与测试
- 提供 5 语根目录 README（EN / 简体中文 / 繁體中文 / 日本語 / 한국어）、双语 `SECURITY` 与 `CHANGELOG`、包含 NXP Semiconductors 芯片补丁归属声明的 `NOTICE`、GitHub Issue/PR 模板、嵌入式审查清单，以及仅在打 `v*` Tag 触发的多板级 GitHub Release 自动构建流水线（`espressif/idf:v5.3.1`）。
- 全量通过 5 套 Host 回归单测（`test_nvs_guard`、`test_xdr_compat`、`test_board_ui`、`test_cw_decoder`、`test_audio_fanout`）与三板级 ESP-IDF v5.3.1 独立编译验证。

### 升级与安全提示
- 本版本为 **早期预览 / 实验验证（Early Preview / Experimental）** 预发布版，刷写固件包前请务必核对 `SHA256SUMS.txt`。
- 严禁将 `:7373`（XDR TCP）或 `:80`（Web UI）直接暴露至公网，远程控制请使用 Tailscale、WireGuard/VPN 或 SSH 隧道（详见 [SECURITY.zh.md](SECURITY.zh.md)）。
