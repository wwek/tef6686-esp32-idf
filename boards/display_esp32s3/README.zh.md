# `display_esp32s3` — ESP32-S3 带屏全能板（ST7789/ILI9341 + I2S + USB CDC/UAC）

[English](README.md) | **简体中文**

> **状态声明：Experimental / 尚未在真实硬件上验证（Untested on physical hardware）**
> 本板级已完成 `ESP-IDF v5.3.1 (esp32s3)` 全量编译验证、零冲突 GPIO 分配与 Host 单元测试，但**尚未上真机实测**。上电前请务必再次核对屏幕供电电压（3.3 V）、背光驱动管脚与 I2C 上拉电阻。

## 硬件定位

`display_esp32s3` 基于 **ESP32-S3 N16R8**（16 MB Flash + 8 MB Octal PSRAM），面向带 **320×240 SPI 彩屏**（默认 ST7789，可切 ILI9341）与 **EC11 旋转编码器 + 6 颗独立实体按键** 的全功能便携/桌面收音机，同时**100% 保留与 [`headless_esp32s3`](../headless_esp32s3/README.md) 完全兼容的 I2S、I2C 与原生 USB-C 接线**：

- **本地精密仪器 UI + 无头全能力双模并存**：本地 320×240 屏幕交互与 USB-C 复合设备（CDC XDR-GTK + UAC 48 kHz 16-bit 立体声声卡）、Wi-Fi Web 控制台 / IQ 瀑布图 / WebSocket / RTP / RTSP 音频流、XDR-TCP（`:7373`）、BLE SPP 全部同时可用。
- **16 MB Flash 分区布局**（`boards/display_esp32s3/partitions.csv`）：双 4 MiB OTA 分区（`ota_0` / `ota_1`）、与 `headless_esp32s3` 完全对齐的 NVS / otadata / phy_init / coredump 偏移，外加 **1 MiB LittleFS `storage` 分区**，轻松容纳 EiBi 广播时刻表与长期 DX Logbook。
- **ESP32-S3 N16R8 零冲突引脚规划**：严格避开 Octal Flash/PSRAM（`GPIO 26–37`）、UART0（`GPIO 43/44`）及核心 Strapping 引脚（`GPIO 0/45/46`）。

## 完整 GPIO 接线对照表（ESP32-S3 N16R8）

### 1. I2S 数字音频（与 `headless_esp32s3` 100% 兼容）

| 功能 | ESP32-S3 GPIO | 目标模块脚 | 备注与避坑 |
| --- | --- | --- | --- |
| I2S WS (LRCLK) | `GPIO 4` | TEF6686 `I2S_WS`（或 PCM1808 `LRCK`） | 默认 TEF6686 主机 -> ESP32-S3 从机（48 kHz / 16-bit） |
| I2S BCLK (SCK) | `GPIO 5` | TEF6686 `I2S_BCLK`（或 PCM1808 `BCK`） | 走线尽量短，远离天线和 RF 输入端避免数字时钟干扰 |
| I2S DATA (DIN) | `GPIO 6` | TEF6686 `I2S_SDO`（或 PCM1808 `DOUT`） | ESP32-S3 数字音频输入 |
| I2S MCLK *(可选)* | `GPIO 7` | 外置 ADC `SCKI`（如 PCM1808） | 仅在 `AUDIO_SOURCE_EXTERNAL_I2S` 模式下输出；使用 TEF6686 原生数字 I2S 时悬空即可 |

### 2. 共享 I2C 总线（TEF6686 + 可选外部 RTC / PCA9555）

| 功能 | ESP32-S3 GPIO | 目标模块脚 | 备注与避坑 |
| --- | --- | --- | --- |
| I2C SDA | `GPIO 8` | TEF6686 `SDA`（+ 可选 RTC / PCA9555 `SDA`） | 400 kHz 总线，需外接 4.7 kΩ 上拉电阻至 3.3 V |
| I2C SCL | `GPIO 9` | TEF6686 `SCL`（+ 可选 RTC / PCA9555 `SCL`） | 默认开启 `CONFIG_TEF_RTC_AUTODETECT=y`，开机自动探测 `PCF8563@0x51` / `DS3231@0x68` / `RX8010SJ@0x32`，未焊芯片时自动无害降级为 `None` |

### 3. 原生 USB-C OTG（CDC 串口 + UAC 声卡）

| 功能 | ESP32-S3 GPIO | 目标模块脚 | 备注与避坑 |
| --- | --- | --- | --- |
| USB D- | `GPIO 19` | USB-C `D-` | 原生 USB OTG（TinyUSB 复合 CDC + UAC） |
| USB D+ | `GPIO 20` | USB-C `D+` | 烧录和串口调试日志建议使用 UART0（`GPIO 43/44`），或按住 `BOOT`（`GPIO 0`）进下载模式 |

### 4. SPI 320×240 彩屏（`SPI2_HOST` / FSPI，ST7789 默认 / 可切 ILI9341）

| 功能 | ESP32-S3 GPIO | 目标模块脚 | 备注与避坑 |
| --- | --- | --- | --- |
| TFT CS | `GPIO 10` | 屏幕 `CS` | ESP32-S3 原生 FSPI `FSPICS0` IOMUX 脚 |
| TFT MOSI | `GPIO 11` | 屏幕 `SDA` / `SDI` / `MOSI` | 原生 FSPI `FSPID` IOMUX 脚（默认 20 MHz） |
| TFT SCLK | `GPIO 12` | 屏幕 `SCL` / `SCK` | 原生 FSPI `FSPICLK` IOMUX 脚 |
| TFT DC | `GPIO 13` | 屏幕 `DC` / `RS` / `A0` | 数据/命令选择脚 |
| TFT RST | `GPIO 14` | 屏幕 `RES` / `RST` | 硬件复位输出（若屏幕 RST 直接接主板 `EN`，可在 Kconfig 设为 `-1`） |
| TFT 背光 (PWM) | `GPIO 21` | 屏幕 `BLK` / `LED`（经三极管/MOS 管驱动） | LEDC 5 kHz 10-bit PWM；**切勿**用 GPIO 直接驱动大电流背光灯珠 |

### 5. EC11 旋转编码器、实体按键与功放静音控制

| 功能 | ESP32-S3 GPIO | 目标模块脚 | 备注与避坑 |
| --- | --- | --- | --- |
| 编码器 `ROT_A` | `GPIO 15` | EC11 `A` 脚（公共端 `C` 接地） | IRAM 中断 + 内部上拉；`GPIO 15/16` 复用为 32.768 kHz 晶振脚，标准 N16R8 开发板未焊 32k 晶振可正常作 GPIO |
| 编码器 `ROT_B` | `GPIO 16` | EC11 `B` 脚（公共端 `C` 接地） | 编码器抖动严重时可在 A/B 对地并 100 nF 电容消抖 |
| 编码器按压 `ROT_SW` | `GPIO 17` | EC11 `SW` 脚 -> GND | 低电平有效，已启用内部上拉 |
| `BTN_BAND` | `GPIO 1` | 轻触按键 -> GND | 低电平有效，已启用内部上拉 |
| `BTN_MODE` | `GPIO 2` | 轻触按键 -> GND | 低电平有效，已启用内部上拉 |
| `BTN_BW` | `GPIO 38` | 轻触按键 -> GND | **避坑**：早期 ESP32-S3-DevKitC-1 **v1.0** 板载 WS2812 RGB 灯接在 `GPIO 38`（v1.1 已改至 `GPIO 48`），使用 v1.0 开发板时请断开 RGB 跳线焊盘 |
| `BTN_MENU / BACK` | `GPIO 39` | 轻触按键 -> GND | **外部 JTAG 脚 (`MTCK`)** — 详见下方避坑说明 |
| `BTN_VOL_DOWN` | `GPIO 40` | 轻触按键 -> GND | **外部 JTAG 脚 (`MTDO`)** — 详见下方避坑说明 |
| `BTN_VOL_UP` | `GPIO 41` | 轻触按键 -> GND | **外部 JTAG 脚 (`MTDI`)** — 详见下方避坑说明 |
| `MUTE_CTRL` | `GPIO 42` | 功放 `MUTE` / `SD` 控制脚 | **外部 JTAG 脚 (`MTMS`)**；高电平=工作/解除静音，低电平=静音。建议在功放静音脚对地加 10 kΩ 下拉电阻，防止上电复位瞬间爆音 |

### 保留 / 严格避开的引脚（ESP32-S3 N16R8）

| GPIO 范围 | 保留原因 |
| --- | --- |
| `GPIO 0`、`GPIO 45`、`GPIO 46` | 启动模式 / `VDD_SPI` 电压 / ROM 日志 Strapping 引脚（已避开） |
| `GPIO 26–37` | N16R8 内部 **Octal Flash 与 Octal PSRAM 专用** — **严禁外接任何信号** |
| `GPIO 43`、`GPIO 44` | UART0 TXD / RXD 串口日志与烧录通道 |
| `GPIO 48` | DevKitC-1 v1.1 板载 WS2812 RGB 灯（已避开） |
| `GPIO 3`、`GPIO 18`、`GPIO 47` | 空闲备用脚（若后续加电池分压检测，`GPIO 3` 属于 `ADC1_CH2`，但注意 `GPIO 3` 也是 JTAG 来源 Strapping 脚，避免上电强下拉） |

> **`GPIO 38 / 39 / 40 / 41 / 42` 约束与避坑说明**：
> 1. `GPIO 39–42`（`MTCK` / `MTDO` / `MTDI` / `MTMS`）是 ESP32-S3 的外部 JTAG 调试脚。在默认未熔断 `DIS_USB_JTAG` 的出厂芯片上，JTAG 默认路由至 USB Serial/JTAG，因此软件 `gpio_config()` 初始化后这 4 个引脚可作为普通 GPIO 正常使用；但**不可同时连接外置 JTAG 调试器（如 ESP-Prog）**。
> 2. 实体按键采用悬空常开、按下接地的方式，上电瞬间不会改变启动电平；`MUTE_CTRL`（`GPIO 42`）推荐外接 10 kΩ 对地下拉电阻，确保芯片复位初始化完成前功放保持静音。
> 3. 如果使用旧版 DevKitC-1 v1.0，请核对 `GPIO 38` 是否与板载 RGB LED 焊盘相连。

## 本地按键操作表

| 操作件 | 短按 / 旋转 | 长按（>= 650 ms） |
| --- | --- | --- |
| **EC11 旋转编码器** | 调频（1x / 2x / 5x 速度加速）、快捷音量/静噪调节，或在菜单/记忆频道/频谱界面移动光标 | — |
| **编码器按压 (`ROT_SW`)** | 切换调谐步进 / 确认选择 | 切换静音（同步控制 TEF6686 与 `MUTE_CTRL` GPIO 42） |
| **`BTN_BAND` (`GPIO 1`)** | 切换波段（`FM -> LW -> MW -> SW`）；频谱视图下重新扫描 | 一键向上自动寻台（再次按压中止） |
| **`BTN_MODE` (`GPIO 2`)** | 循环切换视图（`主界面 -> 记忆频道 -> 本地频谱 -> 主界面`） | 打开 / 退出设置菜单 |
| **`BTN_BW` (`GPIO 38`)** | 切换 IF 中频带宽 | 切换快捷音量模式（记忆频道视图下清空当前槽位） |
| **`BTN_MENU/BACK` (`GPIO 39`)** | 主界面：打开设置菜单；子页面：返回上一级 | 切换设置菜单 |
| **`BTN_VOL_DOWN` (`GPIO 40`)** | 音量 `-5%` | 音量 `-15%` |
| **`BTN_VOL_UP` (`GPIO 41`)** | 音量 `+5%` | 音量 `+15%` |
| **组合键** | 长按 `BAND + MODE`（1.5 秒）：切换按键锁；长按 `BW + BAND`（0.4 秒）：切换 FM MPX 频谱 | — |

## ST7789（默认）与 ILI9341 切换说明

ST7789 与 ILI9341 共用完全相同的 SPI 引脚（`CS=10`, `MOSI=11`, `SCLK=12`, `DC=13`, `RST=14`, `BL=21`）与静音脚（`MUTE_CTRL=42`），通过 Kconfig 开关 `CONFIG_TEF_UI_PANEL_ST7789` 在编译期切换：

- **ST7789 320×240（默认）**：`CONFIG_TEF_UI_PANEL_ST7789=y`、`CONFIG_TEF_UI_TFT_INVERT=y`（主流 IPS ST7789 屏幕通常需要 `INVON` 反色；若实机显示反色，将 `CONFIG_TEF_UI_TFT_INVERT` 改为 `n` 即可）。
- **切换为 ILI9341 320×240**：关闭 `CONFIG_TEF_UI_PANEL_ST7789`（普通非反色 ILI9341 屏幕同时关闭 `CONFIG_TEF_UI_TFT_INVERT`）：

```bash
# 方式 A：通过 menuconfig 交互切换
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 menuconfig
# -> Board Configuration -> [ ] Use ST7789 320x240 display driver instead of ILI9341
# -> Board Configuration -> Local TFT UI & Input Pins -> [ ] Invert TFT display colors

# 方式 B：使用覆盖配置文件一键编译 ILI9341 变体
printf "CONFIG_TEF_UI_PANEL_ST7789=n\nCONFIG_TEF_UI_TFT_INVERT=n\n" > /tmp/display_s3_ili9341.defaults
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3_ili9341 \
  -DSDKCONFIG=sdkconfig.display_esp32s3_ili9341 \
  -DSDKCONFIG_DEFAULTS="boards/display_esp32s3/sdkconfig.defaults;/tmp/display_s3_ili9341.defaults" \
  build
```

## 编译与烧录

```bash
# 先激活 ESP-IDF v5.3.1 环境
source ~/esp/esp-idf-v5.3.1/export.sh

# 一行编译（产物输出至 output/display_esp32s3/，含独立 app.bin 与合并 flash.bin）
./scripts/build_board.sh display_esp32s3

# 或直接使用 idf.py 编译、烧录并打开串口监视器
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 build flash monitor
```
