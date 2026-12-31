# tef6686-esp32-idf

[![Status](https://img.shields.io/badge/Status-Early%20Preview%20%2F%20Experimental-amber)](#板级硬件适配清单与状态)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#板级硬件适配清单与状态)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md) | **简体中文** | [繁體中文](README_zh-Hant.md) | [日本語](README_ja.md) | [한국어](README_ko.md)

> **早期开发与实验验证提示（Early Preview / Experimental）**：`tef6686-esp32-idf` 当前所有板级均处于**早期开发与硬件验证阶段**，尚未成熟，后续仍可能有接口与配置调整。非常欢迎社区朋友在真实硬件上实测反馈、提交 Issue 或 PR！

面向 **NXP TEF6686** 调谐器的原生 **ESP-IDF** 多板级固件（仅实测验证 **TEF6686**；同系列 `TEF6687/6688/6689` 理论兼容寄存器但**未经实板验证**）——零 Arduino 依赖，一套核心代码同时覆盖 **无头 USB-C / 网络调谐器（`ESP32-S3`）** 与 **带屏带旋钮便携/桌面收音机（`ESP32` + ILI9341，含经典 `PE5PVB/TEF6686_ESP32` DIY 参考板与 Deepelec `DP-666`）**。

---

## 核心特性

| 类别 | 能力说明 |
| --- | --- |
| **支持调谐芯片** | NXP **`TEF6686`**（实测验证；开机自动识别 `V102/p224` 与 `V205/p512` 补丁；支持 `4 / 9.216 / 12 / 55 MHz` 晶振 NVS 持久化）。`TEF6687/6688/6689` 理论兼容同系列寄存器，但**未经实板验证**。 |
| **波段与解调模式** | `FM`（65–108 MHz）、`OIRT`、`AIR`（航空 108–137+ MHz）、`LW`、`MW`、`SW`；支持 WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar 立体声；实验性 IQ 与鉴频器（DISC）输出 |
| **信号与 DSP 处理** | 自动/手动 IF 带宽、自定义 FM/AM 滤波器、去加重（`50/75 us`）、RF AGC、iMS 多径抑制、信道 EQ、FMSI、软静音、FM 峰值频偏与 MPX 频谱采集 |
| **完整 RDS / RBDS** | `PI`、`PS`、`RadioText (RT)` 滚动显示、`PTY` / `PTYN`、`TP` / `TA` / `M/S`（音乐/语音）、`CT` 时钟及 `AF` 备选频点计数 |
| **远程控制协议** | USB CDC / `xdrd` 兼容 TCP（`:7373`）/ BLE SPP 承载 `XDR-GTK` 与 V3 `@` 扩展指令；内嵌响应式 Web 控制台与 REST API |
| **音频通路** | `headless_esp32s3` 与 `display_esp32s3`：TEF668x 原生数字 I2S -> USB-C UAC（48 kHz 16-bit 立体声）+ WebSocket / RTP / RTSP（`display_esp32s3` 同时支持功放静音脚 GPIO 42）；`pe5pvb_esp32_ili9341` 与 `dp666`：TEF668x 模拟 L/R 直出 + 硬件功放静音控制 |
| **四层解耦本地精密仪器 UI** | 原生 `esp_lcd` ILI9341 与 ST7789 320×240 显示抽象（`ui_display_ops_t` + 乒乓双缓冲 DMA 同步）、语义化输入事件（`ui_action_t`）、跨板级共享 `ui_presenter` + `ui_layout_320x240`、顶栏 UTC 时钟与共享 I2C RTC 自动探测（`PCF8563` / `DS3231` / `RX8010SJ`）、本地音量调节与静音、可配自动息屏休眠/首下仅唤醒（Off/30s/60s/5m）、DP-666 PCA9555 数字键盘直输频率、16 槽位 NVS 收藏台、本地实时频谱扫描、设置菜单 |
| **双控无缝共存** | 本地旋钮/按键/数字键盘与通过 USB / XDR-TCP（`TEFDeck`）/ Web UI 发来的远程指令共享同一线程安全 `tuner_controller` 状态源，任意一端改频/改带宽/调音量/静音均实时双向同步，零死锁 |

---

## 与 TEFDeck 协同架构

`tef6686-esp32-idf` 作为统一底层接收引擎，与 **[TEFDeck](https://github.com/wwek/tef-deck)**（桌面/移动端精密无线电控制台）以及 `xdr-gtk`、`fm-dx-webserver` 无缝协同：

```
                         +---------------------------------------------------+
                         |            TEFDeck / xdr-gtk / Web 浏览器          |
                         |  (USB CDC + UAC  |  XDR-TCP :7373  |  HTTP API)   |
                         +-------------------------+-------------------------+
                                                   |
         +-----------------------------------------+-----------------------------------------+
         |                        tef6686-esp32-idf  (ESP-IDF v5.3.1)                        |
         |                                                                                   |
         |  +-----------------+   +--------------------+   +------------------------------+  |
         |  | 通信传输层       |   | L1 Radio Core      |   | L2-L4 本地 UI（按需编译）     |  |
         |  | - USB CDC/UAC   |<->| tuner_controller   |<->| (CONFIG_TEF_UI_ENABLED=y)    |  |
         |  | - XDR-TCP :7373 |   | app_settings (NVS) |   | - L2: display_ops/input_ops  |  |
         |  | - BLE SPP       |   | rds_decoder        |   | - L3: ui_presenter（纯 C）    |  |
         |  | - Wi-Fi Web UI  |   | tuner_spectrum     |   | - L4: ui_layout_320x240      |  |
         |  +-----------------+   +---------+----------+   +------------------------------+  |
         |                                  | I2C (400 kHz)                                  |
         |                        +---------v----------+                                     |
         |                        |    NXP TEF6686     |                                     |
         |                        +--------------------+                                     |
         +-----------------------------------------------------------------------------------+
```

> **四层解耦架构设计**：详见 [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)（[English Architecture](docs/ARCHITECTURE.md)），包含 Radio Core / Board BSP & HAL / 通用 UI 逻辑 / 分辨率布局模板的单向依赖边界，以及 **「如何新增一块新板级/新屏幕」** 分步指南。

---

## 板级硬件适配清单与状态

通过 `-DBOARD=<board_id>` 或 `./scripts/build_board.sh <board_id>` 一键切换目标芯片与板级引脚；无头板级默认 `CONFIG_TEF_UI_ENABLED=n`，**零字节**屏幕/按键代码开销。

| 板级 ID (`BOARD`) | 主控芯片 (MCU) | 屏幕 | 本地输入 | 音频通路 | 通信与控制 | 一行编译命令 | 当前状态 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3`（[详细说明](boards/headless_esp32s3/README.md)） | ESP32-S3（`N16R8` 16MB / `--flash8m` `N8R8` 8MB，8MB PSRAM） | 无（Headless） | 无 | TEF668x 数字 I2S -> USB-C UAC、RTP、RTSP、WS | USB CDC、Wi-Fi Web UI、XDR-TCP、BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **验证阶段（Experimental / Verification）** |
| `display_esp32s3`（[完整接线指南](boards/display_esp32s3/README.zh.md)） | ESP32-S3（`N16R8` 16MB Flash + 8MB Octal PSRAM） | ST7789（默认）/ ILI9341 320×240 SPI TFT + PWM 背光 | EC11 旋转编码器 + 6 按键（BAND/MODE/BW/MENU/VOL-/VOL+）+ 功放静音 | TEF668x 数字 I2S -> USB-C UAC、RTP、RTSP、WS（兼容 `headless_esp32s3`） | 本地精密仪器 UI、USB CDC/UAC、Wi-Fi Web UI、XDR-TCP、BLE SPP | `./scripts/build_board.sh display_esp32s3` | **实验性 · 已编译验证，待真机实测** |
| `pe5pvb_esp32_ili9341` | ESP32（`WROOM-32`，4MB Flash，无需 PSRAM） | ILI9341 320×240 SPI TFT + PWM 背光 | 四倍频旋转编码器 + 4 按键（ENC/BAND/BW/MODE）+ 电池 ADC | TEF 模拟 L/R 直出 + 功放静音 GPIO | 本地精密仪器 UI、Wi-Fi Web UI、XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **验证阶段 · 待实板测试** |
| `dp666` | ESP32（Deepelec DP-666，4MB Flash） | ILI9341 320×240 SPI TFT（反色 `INVON`、180°）+ PWM 背光 | 反转旋转编码器 + 4 按键 + PCA9555 I2C 12 键数字键盘 + 电池 ADC | TEF 模拟 L/R 直出 + 功放静音 GPIO | 本地精密仪器 UI、Wi-Fi Web UI、XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh dp666` | **验证阶段 · 待实板测试** |
| `attaky`（[说明](boards/attaky/README.md)） | ESP32-S3（Attaky Radio 系列，16MB Flash） | ST7789 320×240 SPI TFT + PWM 背光 | AW9523 I2C 8 键 + FT6636 电容触摸 + BW 直连按键 | 模拟 L/R | 本地精密仪器 UI、Wi-Fi Web UI、XDR-TCP | `./scripts/build_board.sh attaky` | **实验性 · 已编译验证，待真机实测** |
| `esp32_oled_ssd1306` | ESP32（极简 OLED 衍生板） | SSD1306（128×64 OLED） | 编码器 / 按键 | 模拟 / I2S | 本地 UI、Wi-Fi Web UI、XDR-TCP | *规划中* | **规划中（Planned）** |

> **适配范围与验证说明**：当前所有板级均处于早期开发与实验验证阶段。`headless_esp32s3` 正在实板持续验证中；`display_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666` 与 `attaky` 已通过 `ESP-IDF v5.3.1` 全量编译产出 `.bin` 并通过全套 Host 单元测试，尚待实板硬件联调（**Experimental / Untested**）。封闭非 ESP32 硬件架构的商业整机（如 Qodosen DX-286 / SR-286）因主控方案不同，不在本固件支持范围内。

---

## 快速编译与烧录

### 环境要求

- 已激活 **ESP-IDF v5.3.1**（`source ~/esp/esp-idf-v5.3.1/export.sh` 或 EIM 激活脚本）
- `gzip` 与 `python3`

### 一行编译命令

```bash
# 无头板 ESP32-S3（默认 16MB N16R8；8MB N8R8 加 --flash8m）
./scripts/build_board.sh headless_esp32s3

# 带屏全能板 ESP32-S3 N16R8（ST7789/ILI9341 320x240 + EC11 + I2S + USB CDC/UAC）
./scripts/build_board.sh display_esp32s3

# 经典 PE5PVB 兼容带屏带按键板 ESP32 + ILI9341 320x240
./scripts/build_board.sh pe5pvb_esp32_ili9341

# Deepelec DP-666（ESP32 + ILI9341 + PCA9555 12 键数字键盘）
./scripts/build_board.sh dp666
```

也可以直接调用 `idf.py -DBOARD=<board_id>` 编译并烧录：

```bash
idf.py -DBOARD=headless_esp32s3 -B build/headless_esp32s3 -DSDKCONFIG=sdkconfig.headless_esp32s3 build flash
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 build flash
idf.py -DBOARD=pe5pvb_esp32_ili9341 -B build/pe5pvb_esp32_ili9341 -DSDKCONFIG=sdkconfig.pe5pvb_esp32_ili9341 build flash
idf.py -DBOARD=dp666 -B build/dp666 -DSDKCONFIG=sdkconfig.dp666 build flash
```

编译产物统一输出至 `output/<variant>/`，包含独立 `app.bin`、可直接 `0x0` 烧录的合并镜像 `flash.bin`、`MANIFEST.txt` 与 `SHA256SUMS.txt`。

---

## 硬件引脚对照

### 1. `headless_esp32s3`（ESP32-S3）

| 功能 | ESP32-S3 GPIO | 说明 |
| --- | --- | --- |
| I2C SDA / SCL | `GPIO 8` / `GPIO 9` | 接 TEF668x `SDA` / `SCL`（建议 4.7 kΩ 上拉至 3.3 V） |
| I2S WS / BCLK / DATA | `GPIO 4` / `GPIO 5` / `GPIO 6` | TEF668x 数字 I2S 音频输入（`TEF668x digital I2S audio input`） |
| 原生 USB D- / D+ | `GPIO 19` / `GPIO 20` | USB-C 复合设备（CDC 串口 + UAC 声卡） |

> 如果你的 TEF668x 裸模组未引出数字 I2S 引脚，需要通过外置 PCM1808 模拟 ADC 采集音频，请参见独立指南：[docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md)（[English](docs/DIY_ANALOG_ADC.md)）。

### 2. `display_esp32s3`（ESP32-S3 N16R8 带屏全能板，实验性 / 待真机实测）

与 `headless_esp32s3` 保持 100% 兼容的 I2C / I2S / 原生 USB-C 引脚，并额外规划零冲突的 320×240 SPI 彩屏（默认 ST7789，可通过 `CONFIG_TEF_UI_PANEL_ST7789=n` 切换 ILI9341）、EC11 编码器、6 颗实体按键与功放静音脚——完整接线与避坑说明请见 [boards/display_esp32s3/README.zh.md](boards/display_esp32s3/README.zh.md)（[English](boards/display_esp32s3/README.md)）：

| 功能 | ESP32-S3 GPIO | 说明 |
| --- | --- | --- |
| I2S WS / BCLK / DATA / MCLK | `GPIO 4` / `5` / `6` / `7` | 与 `headless_esp32s3` 100% 兼容（`MCLK` 供可选外置 ADC 使用） |
| 共享 I2C SDA / SCL | `GPIO 8` / `9` | TEF6686 + 可选外置 RTC（`PCF8563`/`DS3231`/`RX8010SJ`）/ PCA9555 |
| 原生 USB-C D- / D+ | `GPIO 19` / `20` | USB-C 复合设备（CDC 串口 + UAC 声卡） |
| 320×240 SPI 彩屏（`SPI2`/FSPI） | `CS=10`、`MOSI=11`、`SCLK=12`、`DC=13`、`RST=14`、`BL=21` | 默认 ST7789（`CONFIG_TEF_UI_PANEL_ST7789=y`）；改 `=n` 切 ILI9341 |
| EC11 编码器 A / B / SW | `GPIO 15` / `16` / `17` | IRAM 中断四倍频编码器 + 按压键 |
| 实体功能按键 | `BAND=1`、`MODE=2`、`BW=38`、`MENU/BACK=39`、`VOL-=40`、`VOL+=41` | 低电平有效、内部上拉（`GPIO 39–42` 为外部 JTAG 脚，详见板级文档） |
| 功放静音控制 (`MUTE_CTRL`) | `GPIO 42` | 高电平工作、低电平静音（建议外接 10 kΩ 对地下拉防开机爆音） |

### 3. `pe5pvb_esp32_ili9341` 与 `dp666`（经典 ESP32，对标上游参考接线）

| 功能 | ESP32 GPIO | 说明 |
| --- | --- | --- |
| TEF668x 与 PCA9555 共享 I2C SDA / SCL | `GPIO 21` / `GPIO 22` | 经典 ESP32 默认 I2C（400 kHz，3.3 V 上拉）；DP-666 数字键盘地址 `0x20` |
| ILI9341 SPI MOSI / SCLK | `GPIO 23` / `GPIO 18` | VSPI（`SPI3_HOST`），20 MHz |
| ILI9341 CS / DC / RST | `GPIO 5` / `GPIO 17` / `GPIO 16` | SPI 屏幕控制线（`dp666` 默认启用 `INVON` 反色与 180° 旋转） |
| 背光 PWM（`CONTRASTPIN`） | `GPIO 2` | LEDC 5 kHz PWM（10–100%，自动息屏 Off/30s/60s/5m 写入 NVS） |
| 功放静音/待机（`STANDBYLED`） | `GPIO 19` | 高电平工作、低电平静音/待机 |
| 旋转编码器 A / B / 按压 | `GPIO 34` / `GPIO 36` / `GPIO 39` | ESP32 仅输入引脚（需外接上拉电阻；`dp666` 默认反转编码器方向） |
| 功能按键：BAND / BW / MODE | `GPIO 4` / `GPIO 25` / `GPIO 26` | 低电平有效，自动开启内部上拉 |
| 电池电压检测 ADC | `GPIO 13` | 1:1 二分压（3.00–4.20 V 锂电非线性电量曲线） |
| DP-666 键盘中断（`EXT_IRQ`） | `GPIO 14`（仅 `dp666`） | PCA9555 中断线（内部上拉）+ 25 ms 安全兜底轮询 |
| DP-666 触摸（`TOUCH_CS` / `IRQ`） | `GPIO 32` / `GPIO 33`（`dp666`） | 按上游资料记录引脚；XPT2046 触摸驱动暂未启用 |

> **经典 ESP32 硬件注意事项**：`GPIO 2` 为下载 Strapping 引脚（背光电路请勿强上拉）；`GPIO 16/17` 适用于无 PSRAM 的 `ESP32-WROOM-32` 模组（若使用带 PSRAM 的 `WROVER` 请在 `menuconfig` 重映射 DC/RST）；经典 ESP32 上 `GPIO 13` 属于 `ADC2`，Wi-Fi 开启期间硬件不支持并发采样（关闭 Wi-Fi 时可正常采集，或通过 `CONFIG_TEF_UI_BAT_ADC_PIN` 改接 `ADC1` 引脚如 `GPIO 35`）；共享 I2C 外置 RTC（`PCF8563`/`BM8563 @ 0x51`、`DS3231 @ 0x68` 及 DP-666 板载 `RX8010SJ @ 0x32`）默认随 `CONFIG_TEF_RTC_AUTODETECT=y` 开机自动探测，支持 SNTP 与离线 RDS CT 双向校时，未焊芯片时自动降级为 `None`（已通过主机单测与编译验证，待实板硬件测试）。

#### 本地按键与数字键盘操作一览（`pe5pvb_esp32_ili9341` / `dp666`）

| 操作件 | 短按 / 旋转 | 长按（>= 650 ms） |
| --- | --- | --- |
| **旋转编码器** | 调频（1x / 2x / 5x 速度加速）、在音量快捷模式下调节音量，或在菜单/记忆频道/频谱界面移动光标 | — |
| **编码器按压 (`ENC`)** | 切换步进（FM：`10/50/100/200 kHz`；AM：`1/5/9/10 kHz`）或确认选择 | 切换静音（同步 TEF668x 与功放静音脚） |
| **`BAND` 按键** | 切换波段（`FM -> LW -> MW -> SW`）；频谱视图下重新扫描 | 一键自动向上寻台（再次按压中止） |
| **`BW` 按键** | 切换 IF 带宽（FM：`AUTO/311/.../56 kHz`；AM：`8/6/4/3 kHz`） | 进入/退出快捷音量模式（旋钮直接调音量，3.5 秒无操作自动退回）；记忆频道界面下清空该槽位 |
| **`MODE` 按键** | 循环切换视图（`主界面 -> 记忆频道 -> 本地频谱 -> 主界面`） | 打开 / 退出设置菜单（音量、自动寻台、去加重、AGC、iMS、EQ、立体声、背光、息屏超时、旋转、Wi-Fi、XDR-TCP） |
| **DP-666 数字键盘（`0-9`、`ENT`、`DX`）** | 直接输入目标频率（如 `985` -> `98.50 MHz`、`1039` -> `103.90 MHz`、`1008` MW -> `1008 kHz`），`ENT` 确认跳转，`DX` 退格 | — |

> **自动息屏防误触唤醒**：在设置菜单启用自动息屏（`Off / 30s / 60s / 5m`）后，屏幕超时熄灭并进入面板省电休眠；任意按键或旋钮的**首次操作仅用于唤醒屏幕**，不会误触发调频或更改参数。

---

## 自动化测试

```bash
# NVS 闪存安全与 v1 配置结构体保护检查
python3 scripts/test_nvs_guard.py --check

# XDR-GTK 与 V3 @ 协议兼容性回归测试
python3 scripts/test_xdr_compat.py

# Host C 单元测试（板级 BSP、编码器/按键/PCA9555 键盘状态机、电池滤波、
# Layer 3 音量/息屏/数字直输状态机、Layer 4 320x240 布局渲染、RDS MS/AF）
cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
   scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c \
   main/ui/ui_storage.c main/ui/ui_presenter.c main/ui/ui_layout_320x240.c \
   components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui

# Host C 单元测试（RTC 编解码、PCF8563/DS3231/RX8010SJ 自动探测、RDS CT 解析）
cc -Wall -Wextra -Werror -O2 -Imain \
   scripts/test_board_rtc.c main/board_rtc_codec.c -o /tmp/test_board_rtc && /tmp/test_board_rtc
```

---

## 文档与安全边界

- 4 层解耦架构与新板级移植指南：[docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md) | [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- 无头 ESP32-S3 板级说明：[boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)
- 带屏全能板 ESP32-S3 完整接线指南：[boards/display_esp32s3/README.zh.md](boards/display_esp32s3/README.zh.md) | [boards/display_esp32s3/README.md](boards/display_esp32s3/README.md)
- 裸模组 DIY 外置 PCM1808 模拟 ADC 指南：[docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md) | [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md)
- 安全策略与网络暴露边界：[SECURITY.zh.md](SECURITY.zh.md) | [SECURITY.md](SECURITY.md)
- 版本更新日志：[CHANGELOG_zh.md](CHANGELOG_zh.md) | [CHANGELOG.md](CHANGELOG.md)

---

## 纯接收（RX-Only）合规与免责声明

本项目为面向 NXP TEF668x 广播接收芯片的开源 **纯接收（RX-Only）** DIY 固件与参考实现，**不具备任何射频发射能力**，亦非商业认证设备或法律意见。

- 使用、改装、烧录、部署或联网前，使用者须自行确认并遵守所在地无线电管理、广播电视、电信、网络安全、隐私保护、著作权及进出口等相关法律法规。
- 默认产品边界为本地接收与可信局域网/USB 本地控制。除非已取得合法授权与资质，请勿将控制接口（`:7373` / `:80`）、音频流、RDS 或频谱数据直接暴露至公网，亦不得用于公开转播、侵权录制、干扰或任何违法用途；远程访问请套用 Tailscale / VPN / SSH 加密隧道（详见 [SECURITY.zh.md](SECURITY.zh.md)）。
- 硬件组装、焊接、供电接线与 USB 连接均由使用者自行承担风险。本软件依据 GNU GPL-3.0 协议按“现状（AS IS）”提供，不附带任何明示或默示担保。

---

## 开源许可与上游致谢

本项目采用 **GNU General Public License v3.0 (GPL-3.0)** 许可协议发布，详见 [LICENSE](LICENSE) 与 [NOTICE](NOTICE)。

诚挚致谢以下上游开源项目与作者：

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)**（GPL-3.0）— TEF668x 寄存器/补丁体系、FMSI/MPX 扩展及经典 ESP32 + ILI9341 / DP-666 硬件参考设计
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)**（GPL-3.0）— XDR-GTK 串口与 TCP 协议规范
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)** — FM-DX 生态互通参考
- **[TEFDeck](https://github.com/wwek/tef-deck)** — 配套桌面与移动端精密控制台
