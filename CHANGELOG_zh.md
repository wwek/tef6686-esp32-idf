# 更新日志

[English](CHANGELOG.md) | **简体中文**

本文件记录 **tef6686-esp32-idf** 所有面向用户的显著变更，按用户可感模块分组整理。

---

## [Unreleased]

### 概览
- 早期预览与硬件验证里程碑：建立多板级 ESP-IDF v5.3.1 一键构建体系（`-DBOARD=<id>`）、四层解耦本地仪器 UI 架构，覆盖 `headless_esp32s3`、`pe5pvb_esp32_ili9341` 与 `dp666` 三块板级目标。

### 多板级 BSP（Multi-Board BSP）
- 新增统一 `boards/<board_id>/` 目录架构（`board.cmake`、`sdkconfig.defaults`、`board_pins.h` 与 `./scripts/build_board.sh`），一条命令自动切换 `esp32s3` / 经典 `esp32` 目标芯片与引脚映射。
- 保持 `headless_esp32s3`（`N16R8` 16MB 与 `--flash8m` `N8R8` 8MB）默认 `CONFIG_TEF_UI_ENABLED=n`（编译零 UI 目标文件），保留 TEF668x 原生数字 I2S -> USB-C CDC/UAC + Wi-Fi/BLE/XDR-TCP 主路径。
- 新增 `pe5pvb_esp32_ili9341` 板级（经典 ESP32 + ILI9341 320×240 SPI 彩屏 + 旋转编码器 + 4 按键 + 电池 ADC + 功放静音 GPIO）。
- 新增 Deepelec `dp666` 板级（经典 ESP32 + 反色 180° ILI9341 + 反转编码器 + PCA9555 I2C 12 键数字键盘，含 I2C 失败退避与中断节流保护）。
- 将无数字 I2S 引脚的裸模组外置 PCM1808 模拟 ADC（`tef-analog-adc`）指南独立沉淀为中英双语文档 `docs/DIY_ANALOG_ADC.md` / `docs/DIY_ANALOG_ADC.zh.md`。

### 显示与输入（Display & Input）
- 落地严格四层 UI 解耦（详见 `docs/ARCHITECTURE.zh.md`）：Layer 2 `ui_display_ops_t`（乒乓双缓冲 SPI DMA 信号量同步）与语义化输入动作 `ui_action_t`、Layer 3 纯 C `ui_presenter`、Layer 4 `ui_layout_320x240` 由 `pe5pvb_esp32_ili9341` 与 `dp666` 完整共享。
- 实现 IRAM 安全的 `gpio_ll` 旋转编码器中断、本地音量调节与快捷音量模式、功放静音同步、可配置自动息屏与首下仅唤醒（`Off / 30s / 60s / 5m`）、DP-666 数字键盘直输频率、16 槽位 NVS 记忆频道、本地实时频谱扫描与设置菜单。
- 加固 32 位 tick 回绕安全比较，确保本地操作与远程 `TEFDeck` / `xdr-gtk` / Web UI 通过 `tuner_controller` 实时双向同步。

### XDR TCP 与协议（XDR TCP & Protocol）
- 为 `xdr_tcp` 补齐无 PSRAM 内存分配回退，确保无 PSRAM 的经典 ESP32 板（`pe5pvb_esp32_ili9341`、`dp666`）在本地 UI 运行时可正常启用与反复启停 XDR-TCP（`:7373`）。
- 在无 I2S 音频采集能力的板级上正确门控 Web 网络音频入口。

### 构建与测试（Build & Tests）
- 补齐 5 语根目录 README（EN / 简 / 繁 / 日 / 韩）、中英双语 `SECURITY` 与 `CHANGELOG`、GitHub Issue/PR 模板、嵌入式对抗审查清单（`.github/review-prompt.md`）、PR 规范检查流水线，以及仅在打 `v*` Tag 触发的多板级 GitHub Release 发布流水线（`espressif/idf:v5.3.1`）。
- 完善 5 套 Host 自动化校验套件：`test_nvs_guard`、`test_xdr_compat`、`test_board_ui`（编码器/按键/PCA9555、tick 回绕、音量/息屏/数字直输、320×240 渲染、RDS MS/AF）、`test_cw_decoder` 与 `test_audio_fanout`。

### 升级与安全提示
- 刷写官方预编译固件包前请务必核对 `SHA256SUMS.txt`。
- 严禁将 `:7373`（XDR TCP）或 `:80`（Web UI）直接暴露至公网，远程控制请使用 Tailscale、WireGuard/VPN 或 SSH 隧道（详见 [SECURITY.zh.md](SECURITY.zh.md)）。
