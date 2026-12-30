# tef6686-esp32-idf

[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#板级硬件适配清单与状态)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md) | **简体中文**

面向 **NXP TEF6686 / TEF6687 / TEF6688 / TEF6689（TEF668x）** 系列调谐器的原生 **ESP-IDF** 多板级固件——零 Arduino 依赖，一套核心代码同时覆盖 **无头 USB/网络调谐器（`ESP32-S3`）** 与 **带屏带旋钮便携/桌面收音机（`ESP32` + ILI9341，兼容经典 `PE5PVB/TEF6686_ESP32` 硬件）**。

---

## 核心特性

| 类别 | 能力说明 |
| --- | --- |
| **支持调谐芯片** | NXP `TEF6686` / `TEF6687` / `TEF6688` / `TEF6689`（开机自动识别 `V102/p224` 与 `V205/p512` 补丁；支持 `4 / 9.216 / 12 / 55 MHz` 晶振 NVS 持久化） |
| **波段与解调模式** | `FM`（65–108 MHz）、`OIRT`、`AIR`（航空 108–137+ MHz）、`LW`、`MW`、`SW`；支持 WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar 立体声；实验性 IQ 与鉴频器（DISC）输出 |
| **信号与 DSP 处理** | 自动/手动 IF 带宽、自定义 FM/AM 滤波器、去加重（`50/75 us`）、RF AGC、iMS 多径抑制、信道 EQ、FMSI、软静音、FM 峰值频偏与 MPX 频谱采集 |
| **完整 RDS / RBDS** | `PI`、`PS`、`RadioText (RT)` 滚动显示、`PTY` / `PTYN`、`TP` / `TA` / `M/S`（音乐/语音）、`CT` 时钟及 `AF` 备选频点计数 |
| **远程控制协议** | USB CDC / BLE SPP / `xdrd` 兼容 TCP（`:7373`）承载 `XDR-GTK` 协议与 V3 `@` 扩展指令；内嵌响应式 Web 控制台与 REST API |
| **音频通路** | `headless_esp32s3`：支持 TEF6686 数字 I2S 或外置 PCM1808 ADC -> USB UAC（48 kHz 16-bit 立体声）+ WebSocket / RTP / RTSP；`pe5pvb_esp32_ili9341`：TEF668x 模拟 L/R 直出 + 硬件功放静音控制 |
| **本地精密仪器 UI** | 纯 `esp_lcd` 原生 ILI9341 320×240 行带缓冲渲染（仅占 ~25 KB DMA RAM）、四倍频格雷码防抖旋转编码器（带速度加速）、短/长按物理按键、锂电池 ADC 分段曲线监测、16 槽位 NVS 收藏台、本地实时频谱扫描、设置菜单 |
| **双控无缝共存** | 本地旋钮/按键与通过 USB / XDR-TCP（`TEFDeck`）/ Web UI 发来的远程指令共享同一线程安全 `tuner_controller` 状态源，任意一端改频/改带宽/静音均实时双向同步，零死锁 |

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
         |  | 通信传输层       |   | 统一核心层          |   | 本地屏幕与物理输入 (按需编译)  |  |
         |  | - USB CDC/UAC   |<->| tuner_controller   |<->| (CONFIG_TEF_UI_ENABLED=y)    |  |
         |  | - XDR-TCP :7373 |   | app_settings (NVS) |   | - ILI9341 320x240 (esp_lcd)  |  |
         |  | - BLE SPP       |   | rds_decoder        |   | - 旋转编码器 + 4 枚物理按键    |  |
         |  | - Wi-Fi Web UI  |   | tuner_spectrum     |   | - 实时频谱 / 记忆频道 / 菜单   |  |
         |  +-----------------+   +---------+----------+   +------------------------------+  |
         |                                  | I2C (400 kHz)                                  |
         |                        +---------v----------+                                     |
         |                        |  NXP TEF6686/7/8/9 |                                     |
         |                        +--------------------+                                     |
         +-----------------------------------------------------------------------------------+
```

> **四层解耦架构设计**：详见 [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)（[English Architecture](docs/ARCHITECTURE.md)），包含 Radio Core / Board BSP & HAL / 通用 UI 逻辑 / 分辨率布局模板的单向依赖边界，以及 **「如何新增一块新板级/新屏幕」** 分步指南。

---

## 板级硬件适配清单与状态

通过 `-DBOARD=<board_id>` 或 `./scripts/build_board.sh <board_id>` 一键切换目标芯片与板级引脚；无头板级默认 `CONFIG_TEF_UI_ENABLED=n`，**零字节**屏幕/按键代码开销。

| 板级 ID (`BOARD`) | 主控芯片 (MCU) | 屏幕 | 本地输入 | 音频通路 | 通信与控制 | 一行编译命令 | 当前状态 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3` | ESP32-S3（`N16R8`，16MB Flash / 8MB PSRAM） | 无（Headless） | 无 | TEF 数字 I2S / PCM1808 -> USB UAC、RTP、RTSP、WS | USB CDC、Wi-Fi Web UI、XDR-TCP、BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **Stable** |
| `headless_esp32s3`（`--flash8m`） | ESP32-S3（`N8R8`，8MB Flash / 8MB PSRAM） | 无（Headless） | 无 | TEF 数字 I2S / PCM1808 -> USB UAC、RTP、RTSP、WS | USB CDC、Wi-Fi Web UI、XDR-TCP、BLE SPP | `./scripts/build_board.sh headless_esp32s3 --flash8m` | **Stable** |
| `pe5pvb_esp32_ili9341` | ESP32（`WROOM-32`，4MB Flash，无需 PSRAM） | ILI9341 320×240 SPI TFT + PWM 背光 | 四倍频旋转编码器 + 4 按键（ENC/BAND/BW/MODE）+ 电池 ADC | TEF 模拟 L/R 直出 + 功放静音 GPIO | 本地精密仪器 UI、Wi-Fi Web UI、XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **Beta** |
| `dp666_esp32_ili9341` | ESP32（DEEPELEC DP-666） | ILI9341 320×240 SPI TFT + 触摸 | 编码器 + 矩阵按键 + 电池 | 模拟 L/R + 喇叭功放 | 本地 UI、Wi-Fi Web UI、XDR-TCP | *规划中* | **Planned** |
| `attaky_esp32s3_st7789` | ESP32-S3（Attaky Core） | ST7789 320×240 SPI TFT | I2C 按键 + 电量计 | 模拟 / I2S | 本地 UI、USB、Wi-Fi Web UI、XDR-TCP | *规划中* | **Planned** |

> **验证说明**：`headless_esp32s3` 已在实板长期稳定验证；`pe5pvb_esp32_ili9341` 已通过 `ESP-IDF v5.3.1 (esp32)` 全量编译产出固件 `.bin` 并通过 Host 侧状态机/渲染/存储单元测试，真机上板调测阶段标记为 **Beta**。

---

## 快速编译与烧录

### 环境要求

- 已激活 **ESP-IDF v5.3.1**（`source ~/esp/esp-idf-v5.3.1/export.sh` 或 EIM 激活脚本）
- `gzip` 与 `python3`

### 一行编译命令

```bash
# 默认主力无头板 ESP32-S3 (16MB N16R8)
./scripts/build_board.sh headless_esp32s3

# 无头板 ESP32-S3 (8MB N8R8)
./scripts/build_board.sh headless_esp32s3 --flash8m

# 经典 PE5PVB 兼容带屏带按键板 ESP32 + ILI9341 320x240
./scripts/build_board.sh pe5pvb_esp32_ili9341
```

也可以直接调用 `idf.py -DBOARD=<board_id>` 编译并烧录：

```bash
# 编译并烧录 headless_esp32s3
idf.py -DBOARD=headless_esp32s3 -B build/headless_esp32s3 -DSDKCONFIG=sdkconfig.headless_esp32s3 build flash

# 编译并烧录 pe5pvb_esp32_ili9341
idf.py -DBOARD=pe5pvb_esp32_ili9341 -B build/pe5pvb_esp32_ili9341 -DSDKCONFIG=sdkconfig.pe5pvb_esp32_ili9341 build flash
```

编译产物统一输出至 `output/<variant>/`，包含独立 `app.bin`、可直接 `0x0` 烧录的合并镜像 `flash.bin`、`MANIFEST.txt` 与 `SHA256SUMS.txt`。

---

## 硬件引脚对照

### 1. `headless_esp32s3`（ESP32-S3）

| 功能 | ESP32-S3 GPIO | 说明 |
| --- | --- | --- |
| I2C SDA / SCL | `GPIO 8` / `GPIO 9` | 接 TEF668x `SDA` / `SCL`（建议 4.7 kΩ 上拉至 3.3 V） |
| I2S WS / BCLK / DATA | `GPIO 4` / `GPIO 5` / `GPIO 6` | 默认接 TEF668x 数字 I2S（ESP32-S3 从机）或 PCM1808 ADC（主机） |
| I2S MCLK | `GPIO 7` | 仅外置 ADC（`tef-analog-adc` 模式）输出 |
| 原生 USB D- / D+ | `GPIO 19` / `GPIO 20` | USB-C 复合设备（CDC 串口 + UAC 声卡） |

### 2. `pe5pvb_esp32_ili9341`（经典 ESP32，对标 PE5PVB 参考接线）

| 功能 | ESP32 GPIO | 说明 |
| --- | --- | --- |
| TEF668x I2C SDA / SCL | `GPIO 21` / `GPIO 22` | 经典 ESP32 默认 I2C（400 kHz，3.3 V 上拉） |
| ILI9341 SPI MOSI / SCLK | `GPIO 23` / `GPIO 18` | VSPI（`SPI3_HOST`），20 MHz |
| ILI9341 CS / DC / RST | `GPIO 5` / `GPIO 17` / `GPIO 16` | SPI 屏幕控制线 |
| 背光 PWM（`CONTRASTPIN`） | `GPIO 2` | LEDC 5 kHz PWM（10–100%，NVS 持久化） |
| 功放静音/待机（`STANDBYLED`） | `GPIO 19` | 高电平工作、低电平静音/待机 |
| 旋转编码器 A / B / 按压 | `GPIO 34` / `GPIO 36` / `GPIO 39` | ESP32 仅输入引脚（需外接上拉电阻） |
| 功能按键：BAND / BW / MODE | `GPIO 4` / `GPIO 25` / `GPIO 26` | 低电平有效，自动开启内部上拉 |
| 电池电压检测 ADC | `GPIO 13` | 1:1 二分压（3.00–4.20 V 锂电非线性电量曲线） |

> **经典 ESP32 硬件注意事项**：`GPIO 2` 为下载 Strapping 引脚（背光电路请勿强上拉）；`GPIO 16/17` 适用于无 PSRAM 的 `ESP32-WROOM-32` 模组（若使用带 PSRAM 的 `WROVER` 请在 `menuconfig` 重映射 DC/RST）；经典 ESP32 上 `GPIO 13` 属于 `ADC2`，Wi-Fi 开启期间硬件不支持并发采样（关闭 Wi-Fi 时可正常采集，或通过 `CONFIG_TEF_UI_BAT_ADC_PIN` 改接 `ADC1` 引脚如 `GPIO 35`）。

#### 本地按键操作一览（`pe5pvb_esp32_ili9341`）

| 操作件 | 短按 / 旋转 | 长按（>= 650 ms） |
| --- | --- | --- |
| **旋转编码器** | 调频（速度感应 1x / 2x / 5x 加速步进）或在菜单/记忆频道/频谱界面移动光标 | — |
| **编码器按压 (`ENC`)** | 切换步进（FM：`10/50/100/200 kHz`；AM：`1/5/9/10 kHz`）或确认选择 | 切换静音（同步 TEF668x 与功放静音脚） |
| **`BAND` 按键** | 切换波段（`FM -> LW -> MW -> SW`）；频谱视图下重新扫描 | 一键自动向上寻台（再次按压中止） |
| **`BW` 按键** | 切换 IF 带宽（FM：`AUTO/311/.../56 kHz`；AM：`8/6/4/3 kHz`） | 切换立体声 / 强制单声道（记忆频道界面下清空该槽位） |
| **`MODE` 按键** | 循环切换视图（`主界面 -> 记忆频道 -> 本地频谱 -> 主界面`） | 打开 / 退出设置菜单（去加重、AGC、iMS、EQ、背光、旋转、Wi-Fi、XDR-TCP） |

---

## 自动化测试

```bash
# NVS 闪存安全与 v1 配置结构体保护检查
python3 scripts/test_nvs_guard.py

# XDR-GTK 与 V3 @ 协议兼容性回归测试
python3 scripts/test_xdr_compat.py

# Host C 单元测试（板级 BSP、编码器/按键状态机、电池滤波、行带渲染缓冲、RDS MS/AF）
cc -Wall -Wextra -Werror -O2 -Imain -Imain/ui -Icomponents/tuner_frontend \
   scripts/test_board_ui.c main/ui/ui_input_logic.c main/ui/ui_gfx.c main/ui/ui_storage.c \
   components/tuner_frontend/rds_decoder.c -o /tmp/test_board_ui && /tmp/test_board_ui
```

---

## 纯接收（RX-Only）合规与免责声明

本项目为面向 NXP TEF668x 广播接收芯片的开源 **纯接收（RX-Only）** DIY 固件与参考实现，**不具备任何射频发射能力**，亦非商业认证设备或法律意见。

- 使用、改装、烧录、部署或联网前，使用者须自行确认并遵守所在地无线电管理、广播电视、电信、网络安全、隐私保护、著作权及进出口等相关法律法规。
- 默认产品边界为本地接收与可信局域网/USB 本地控制。除非已取得合法授权与资质，请勿将控制接口、音频流、RDS 或频谱数据暴露至公网，亦不得用于公开转播、侵权录制、干扰或任何违法用途。
- 硬件组装、焊接、供电接线与 USB 连接均由使用者自行承担风险。本软件依据 GNU GPL-3.0 协议按“现状（AS IS）”提供，不附带任何明示或默示担保。

---

## 开源许可与上游致谢

本项目采用 **GNU General Public License v3.0 (GPL-3.0)** 许可协议发布，详见 [LICENSE](LICENSE) 与 [NOTICE](NOTICE)。

诚挚致谢以下上游开源项目与作者：

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)**（GPL-3.0）— TEF668x 寄存器/补丁体系、FMSI/MPX 扩展及经典 ESP32 + ILI9341 硬件参考设计
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)**（GPL-3.0）— XDR-GTK 串口与 TCP 协议规范
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)** — FM-DX 生态互通参考
- **[TEFDeck](https://github.com/wwek/tef-deck)** — 配套桌面与移动端精密控制台
