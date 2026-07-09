≥

# ESP32 TEF6686 Tuner

[![CI](https://github.com/wwek/tef-headless-tuner/actions/workflows/ci.yml/badge.svg)](https://github.com/wwek/tef-headless-tuner/actions/workflows/ci.yml)
[![Release](https://github.com/wwek/tef-headless-tuner/actions/workflows/release.yml/badge.svg)](https://github.com/wwek/tef-headless-tuner/actions/workflows/release.yml)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)
![Target](https://img.shields.io/badge/Target-ESP32--S3-00979d)
[![License](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md)

这是一个面向 `ESP32-S3` 的 `TEF6686` headless 调谐器固件项目，支持多种控制方式：

- **USB CDC ACM** — XDR-GTK 串口协议（兼容 kkonradpl/xdr-gtk、fm-dx-webserver 等工具）
- **USB Audio Class (UAC)** — 音频输入设备
- **Wi-Fi Web UI** — 本地状态页面和受密码保护的设置 API
- **I2C** — `TEF6686` 调谐器控制

Wi-Fi 支持 AP 模式（直连）和 STA 模式（连接现有网络），自动回退。

当前仓库默认配置面向 `N16R8`（`16MB` Flash + `8MB` octal PSRAM）模组。
`8MB` Flash 的 `N8R8` 模组通过构建 profile `--board` 选择，
无需手工调整 `sdkconfig` 和分区表（见 [板子/模块 profile](#板子模块-profile---board)）。

## 免责声明与合规提醒

本项目是开源 DIY 固件与参考实现，不是商业成品、认证设备或法律意见。使用、改装、销售、部署和联网前，使用者应自行确认所在地无线电、广播电视、电信、网络安全、数据安全、著作权和进出口等规定，并自行承担合规责任。

作者仅以开源形式发布固件源码和参考资料，不销售硬件套件、烧录服务、成品设备、云服务、远程访问服务或任何商业服务，也不委托、授权或指定任何第三方代表作者销售、部署或运营相关产品和服务。

本项目的开源发布不代表作者参与、控制、认可或担保任何第三方的使用、改装、烧录、销售、部署、联网、转发、集成或衍生项目。任何人基于本项目实施的行为均由其自行决定并自行承担后果；在适用法律允许的最大范围内，作者和贡献者不对第三方使用本项目产生的违法、侵权、干扰、安全事故、数据泄露、设备损坏、业务损失或其他直接/间接后果承担责任。

硬件组装、接线、焊接、短接焊盘、电源改造和 USB 连接均由使用者自行承担风险。接错线、焊锡连桥、短路、反接、反灌电源或多路电源同时接入，可能永久烧毁 ESP32-S3、TEF6686 模块、ADC 板、USB Hub、电脑 USB 口或其他外接设备。如果你在制作或使用过程中把硬件或电脑搞坏了，不要要求作者或贡献者维修、换新、赔偿或承担责任。

开源许可证仅在软件著作权层面授予复制、修改和分发等权利；它不授予任何无线电频率使用许可、无线电台执照、无线电发射设备型号核准、销售备案、产品认证、进网许可、广播电视传播许可、内容版权授权、网络服务许可或其他行政/民事许可。本免责声明不排除适用法律不得排除的责任，也不表示任何具体使用场景当然合法。

任何第三方将本项目用于硬件套件、烧录服务、成品设备、商业销售、云服务、远程访问服务、公共演示或衍生项目时，应自行完成适用的产品合规、无线电合规、平台合规、消费者保护、进出口和售后责任评估。本项目作者和贡献者不参与、不控制、也不担保这些第三方行为。

本项目默认定位为单收调谐器和本地控制设备：`TEF6686` 只负责接收，Web UI 仅用于本地可信网络内的状态查看和受密码保护的本地设置，主控制路径为 `USB CDC`，音频主路径为 `USB UAC`。除非你已经确认具备相应许可、资质和合法用途，请勿将本设备或其控制接口、REST 接口、音频、RDS、频谱/信号数据通过公网、端口转发、反向代理、云服务、远程桌面、互联网中继或其他方式向互联网开放，也不要用于公开转播、转发、发布、记录或商业利用接收到的无线电内容。

在中国大陆等法域，无线电设备和无线电信号的接收、传播、发布、利用、转发、联网、销售和进口可能受到专门管理。公开资料中，《中华人民共和国无线电管理条例》要求遵守无线电频率、无线电台（站）和无线电发射设备管理规定，并禁止传播、公布或者利用无意接收的信息；业余无线电等特定业务还受额外许可、呼号、日志、用途和转发限制约束。本项目不授予任何无线电台执照、频率使用许可、设备型号核准、进网许可、广播电视传播许可、著作权授权或其他行政/民事授权。

请勿将本项目用于干扰、监听受保护通信、规避加密或访问控制、连接发射机或功放进行未经许可的发射、接入公共通信网络提供服务、跨境提供敏感电波参数资料，或任何违法、侵权、危害安全的用途。若你不确定某个场景是否合法，优先保持设备离线或仅使用 USB/本地 AP，并咨询当地主管部门或专业人士。

## 当前状态

项目仍处于持续开发阶段。

当前仓库范围包括：

- 面向 `ESP32-S3` 的 `ESP-IDF` 固件
- `TEF6686` 初始化、补丁加载和基础调谐控制
- `CDC + UAC` 复合 USB 设备描述符
- 基于 USB CDC 的 XDR-GTK 串口协议（兼容 kkonradpl/TEF6686_ESP32、xdr-gtk、fm-dx-webserver）
- Wi-Fi AP/STA 双模式管理，支持 NVS 凭据持久化
- HTTP REST API，用于状态轮询和受密码保护的本地设置
- 内嵌 Web 状态与设置页面（暗色主题，响应式布局）
- 一个基于 USB CDC 的 XDR-GTK 主机侧 Python CLI

## 目录结构

- `main/`
  固件源码
- `docs/`
  设计说明和参考指引
- `host/`
  主机侧工具
- `.local/`
  本地克隆的参考项目目录，已被 Git 忽略

## 主要模块

- `components/tef6686/`
  `TEF6686` 驱动组件，负责补丁加载、时钟初始化和调谐器接口
- `components/tuner_frontend/`
  收音前端服务层，负责音频输入、RDS 解码、搜台逻辑和统一调谐控制
- `main/usb_cdc.*`
  USB CDC 传输原语
- `main/usb_descriptors.*`
  USB 复合设备描述符
- `main/xdr_core.*`
  XDR-GTK 协议核心：命令分发、状态推送、扫描任务
- `main/xdr_usb.*`
  USB CDC 上的 XDR-GTK transport：读循环、15Hz 推送、连接/断连
- `main/wifi_manager.*`
  Wi-Fi AP/STA 模式管理、NVS 凭据存储
- `main/web_server.*`
  HTTP 状态/设置 REST API、内嵌 Web 页面
- `main/html/`
  内嵌 HTML 页面（index.html、system.html）

## 环境要求

- `ESP-IDF 5.x` 或兼容的 `idf.py` 环境
- 支持原生 USB Device 的 `ESP32-S3` 开发板；默认配置面向 `N16R8`（`16MB` Flash + octal PSRAM），其它模块通过 `--board` profile 支持
- 通过 I2C 连接的 `TEF6686` 或兼容 `TEF668X` 模块
- 如果启用 USB 音频，需要与当前 I2S 配置一致的音频连接

## 配置项

项目配置位于 `menuconfig` 中的以下菜单：

- `TEF6686 Configuration`
- `USB XDR-GTK Configuration`
- `Audio Configuration`
- `Tuner Defaults`
- `WiFi Manager Configuration`

关键配置包括：

- I2C 引脚和总线频率
- TEF 芯片补丁版本：`0` 自动检测，或手工指定 `102`/`205`；高信昌铁壳模块识别为 `hw=0100/sw=0200` 时应解析为 `102`。自动检测读不到 tuner identification 时会显式失败。
- 默认晶振类型：通过 `CONFIG_TEF_XTAL_TYPE` 选择 `4 MHz`、`9.216 MHz`、`12 MHz`、`55 MHz`；运行时可用 NVS 配置覆盖，重启后生效
- I2S 引脚和采样格式
- 默认启动波段和音量
- Wi-Fi AP SSID 前缀、信道、STA 连接超时

## 接线图

GPIO 分配可通过 `menuconfig` 修改。音频接线取决于当前 profile，请以下面的对应引脚表为准。默认 profile 是 `tef-digital-i2s`：TEF6686 作为 I2S master 输出 BCLK/WS，ESP32-S3 作为 slave 接收音频：

```
                       USB-C
                         |
    +--------------------+---------------------+
    |              ESP32-S3 DevKit            |
    |                                         |
    |  GND  ------------------- GND  TEF6686  |
    |  GPIO  8 (SDA)  ------- SDI      (24)  |
    |  GPIO  9 (SCL)  ------- SCL      (23)  |
    |              4.7k 上拉至 3V3 (两根)      |
    |                                         |
    |  GPIO  4 (WS)   <------ I2S WS / LRCK   |
    |  GPIO  5 (BCLK) <------ I2S BCLK        |
    |  GPIO  6 (DATA) <------ I2S DATA        |
    |  MCLK           --- 不接                |
    |  5V/VBUS/VIN --------- B+5V             |
    |  GND  ---------------- GND              |
    |                                         |
    |  GPIO 19 (D-)  ---+                    |
    |  GPIO 20 (D+)  ---+ USB-C              |
    +-----------------------------------------+
                          |
                     ANT --- 天线口
```

如果模块只引出模拟 `LCH/RCH`，或 USB 音频希望走 PCM1808 这类外部 I2S ADC，则使用 `tef-analog-adc` 外部 ADC 接线示例：

```
                       USB-C
                         |
    +--------------------+---------------------+
    |              ESP32-S3 DevKit            |
    |                                         |
    |  GND  ------------------- GND  TEF6686  |
    |  GPIO  8 (SDA)  ------- SDI      (24)  |
    |  GPIO  9 (SCL)  ------- SCL      (23)  |
    |              4.7k 上拉至 3V3 (两根)      |
    |                                         |
    |  GPIO  7 (MCLK) ------ SCKI   PCM1808  |
    |  GPIO  4 (WS)   ------ LRCK            |
    |  GPIO  5 (BCLK) ------ BCK             |
    |  GPIO  6 (DATA) <----- DOUT            |
    |  5V/VBUS/VIN --------- 5V              |
    |  3V3 ----------------- 3.3V            |
    |  GND  ---------------- GND             |
    |                                         |
    |  TEF LCH/RCH/GND ---> PCM1808 LIN/RIN  |
    |  GPIO 19 (D-)  ---+                    |
    |  GPIO 20 (D+)  ---+ USB-C              |
    +-----------------------------------------+
                          |
                     ANT --- 天线口
```

高信昌 TEF6686 模块搭配 ESP32-S3 的实物接线参考：

![高信昌 TEF6686 模块搭配 ESP32-S3 接线](docs/assets/gaoxinchang-tef6686-esp32s3-wiring.jpg)

PCM1808 与 ESP32-S3 接线参考：

![PCM1808 与 ESP32-S3 接线参考](docs/assets/pcm1808-esp32s3-wiring-reference.png)

线色、不同开发板丝印和模块批次可能不一致，上电前必须按下面的引脚表逐项确认。音频部分只按当前选择的 ESP32-S3 I2S 输入 profile 接其中一张表。

### 引脚对照

#### 公共控制、电源和 USB

| 功能         | ESP32-S3 GPIO      | 目标                    | 说明                                        |
| ------------ | ------------------ | ----------------------- | ------------------------------------------- |
| I2C SDA      | 8                  | TEF6686 SDI / 10 针 SDA | 4.7k 上拉至 3.3V                            |
| I2C SCL      | 9                  | TEF6686 SCL / 10 针 SCL | 4.7k 上拉至 3.3V                            |
| TEF6686 电源 | 5V/VBUS/VIN 或 3V3 | TEF6686 电源输入        | 按模块要求供电；高信昌 10 针模块使用 `B+5V` |
| 地           | GND                | TEF6686 GND             | 与 ESP32-S3 共地                            |
| USB D-       | 19                 | USB-C                   | ESP32-S3 原生 USB                           |
| USB D+       | 20                 | USB-C                   | ESP32-S3 原生 USB                           |

#### 音频：`tef-digital-i2s` profile

默认 profile。TEF6686 驱动 I2S 时钟，ESP32-S3 作为 I2S slave 接收音频。

| 功能     | ESP32-S3 GPIO | 目标                    | 说明                               |
| -------- | ------------- | ----------------------- | ---------------------------------- |
| I2S BCLK | 5             | TEF6686 I2S BCLK        | TEF6686 作为 I2S master            |
| I2S WS   | 4             | TEF6686 I2S WS/LRCK     | TEF6686 作为 I2S master            |
| I2S Data | 6             | TEF6686 I2S data output | 音频数据输出到 ESP32-S3            |
| I2S MCLK | 不接          | -                       | 该 profile 下 ESP32-S3 不输出 MCLK |

#### 音频：`tef-analog-adc` / 外部 I2S ADC profile

TEF6686 模块只引出模拟 `LCH/RCH`，或者 USB 音频希望走 PCM1808 这类外部 I2S ADC 时，使用这张表。

| 功能         | ESP32-S3 GPIO | 目标                                       | 说明                            |
| ------------ | ------------- | ------------------------------------------ | ------------------------------- |
| I2S MCLK     | 7             | PCM1808 SCKI/MCLK                          | 除非 ADC 板自带时钟，否则必须接 |
| I2S BCLK     | 5             | PCM1808 BCK                                | ESP32-S3 作为 I2S master        |
| I2S WS       | 4             | PCM1808 LRCK/WS                            | ESP32-S3 作为 I2S master        |
| I2S Data     | 6             | PCM1808 DOUT                               | 音频数据输出到 ESP32-S3         |
| ADC 模拟电源 | 5V/VBUS/VIN   | PCM1808 5V                                 | 常见紫色模块的模拟电源          |
| ADC 数字电源 | 3V3           | PCM1808 3.3V                               | 数字电源和 I/O 电平             |
| ADC 模拟输入 | -             | TEF6686 LCH/RCH/GND -> PCM1808 LIN/RIN/GND | 音频地必须共地                  |

#### 参考固件：Arduino Nano V3.0 + `TEF6686GTK102.ino`

`firmware-arduino-nano/TEF6686GTK102/TEF6686GTK102.ino` 是 Arduino Nano V3.0 参考固件，文件内只调用 `Wire.begin()` 和 `Serial.begin(115200)`，没有自定义 GPIO。按 Arduino Nano V3.0 默认 I2C 引脚接线：

| 功能         | Arduino Nano V3.0 | 目标             | 说明                         |
| ------------ | ----------------- | ---------------- | ---------------------------- |
| I2C SDA      | A4 / SDA          | TEF6686 SDA/SDI  | 默认 `Wire` 数据线           |
| I2C SCL      | A5 / SCL          | TEF6686 SCL      | 默认 `Wire` 时钟线           |
| TEF6686 电源 | 5V                | TEF6686 5V/B+5V  | 参考固件标注在 5V Nano 上测试 |
| 地           | GND               | TEF6686 GND      | 必须共地                     |
| USB 串口     | Nano USB          | 主机             | 115200 bps 命令与状态交互    |
| 音频输出     | -                 | TEF6686 L/R/GND  | 不进 Nano，接功放、声卡或 ADC |
| 天线         | -                 | TEF6686 ANT      | 接 FM/AM 天线                |

如果 TEF6686 模块的 I2C 上拉到 3.3V，可以直接按模块说明接；如果模块只允许 3.3V I/O，而 Nano 侧上拉到 5V，则需要电平转换，不能直接硬接。

本项目实测的 Arduino Nano V3.0 使用 old bootloader。烧录时使用 `atmega328old`：

```bash
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328 firmware-arduino-nano/TEF6686GTK102
arduino-cli upload -p /dev/cu.usbserial-1141130 --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686GTK102
```

如果使用 `arduino:avr:nano:cpu=atmega328` 上传时出现 `programmer is not responding` / `not in sync: resp=0x00`，优先改用 `atmega328old`，不要先怀疑 I2C 接线。烧录后串口使用 `115200`，主机先发送 `x\n`，收到 `OK` 后再发送调谐命令。

当前随仓库保存的 Nano sketch 已按 `4 MHz` 晶振初始化 TEF6686，匹配常见高信昌 10 针铁壳模块。如果实际模块是 `XF` / `TDQ` 这类 `9.216 MHz` 晶振模块，烧录前需要把 `firmware-arduino-nano/TEF6686GTK102/TEF6686GTK102.ino` 里的 `DSP_INIT` 晶振行切回 `9216 kHz`。

Nano I2C 诊断命令：

- `E` 输出最近一次 I2C 写错误码和读取字节数，格式为 `E<write_error>,<read>/<expected>`。`E0,12/12` 表示最近一次 12 字节读取完成；`E5,0/12` 表示总线超时且没有读到字节。
- `e` 扫描 7-bit I2C 地址并用十六进制输出有 ACK 的地址，例如 `e,64`。如果只返回 `e`，表示总线上没有任何设备 ACK。

### 已知 TEF6686 模组

| 模组标识                                 | 脚位数 | 备注                                                      |
| ---------------------------------------- | ------ | --------------------------------------------------------- |
| 高信昌 TEF6686 铁壳模块                  | 10     | 使用 `B+5V` 供电，常见晶振为 `4 MHz`                      |
| 金海威 JHW `XD-6686AF-5` / `XD-6851AF-5` | 10     | 10 针排针同时引出模拟 `L/R`、`5V` 电源、I2C 和天线        |
| `XF` / `TDQ-230V-86(R)`                  | 19     | 晶振为 `9.216 MHz`；Pin 6/7/8 作为 TEF6686 I2S 标准引出位 |
| `XF` / `TDQ-230V-186(R)`                 | 10     | 晶振为 `9.216 MHz`；脚位见下表                            |

高信昌 TEF6686 10 针铁壳模块脚位参考：

![高信昌 TEF6686 10 针铁壳模块脚位](docs/assets/gaoxinchang-tef6686-10pin-pinout.png)

金海威 JHW `XD-6686AF-5` / `XD-6851AF-5` 10 针 TEF6686 模组针脚顺序：

| Pin | 名称  | 作用               | 默认连接建议                  |
| --- | ----- | ------------------ | ----------------------------- |
| 1   | `L`   | 左声道模拟音频输出 | 接后级左声道输入              |
| 2   | `R`   | 右声道模拟音频输出 | 接后级右声道输入              |
| 3   | `GND` | 音频/电源地        | ESP32-S3 / ADC 共地           |
| 4   | `5V`  | 模组电源           | ESP32-S3 `5V/VBUS/VIN`        |
| 5   | `NC`  | 空脚               | 不接                          |
| 6   | `SDA` | I2C 数据           | ESP32-S3 `GPIO8`，上拉到 3.3V |
| 7   | `SCL` | I2C 时钟           | ESP32-S3 `GPIO9`，上拉到 3.3V |
| 8   | `NC`  | 空脚               | 不接                          |
| 9   | `GND` | 电源地             | ESP32-S3 共地                 |
| 10  | `ANT` | 天线输入           | FM/AM 天线                    |

XF `TDQ-230V-86(R)` / `160728ND` 19 针 TEF6686 模组参考：

![XF TDQ-230V-86(R) 160728ND 19 针 TEF6686 模组](docs/assets/xf-tdq-230v-86r-19pin-module.png)

XF `TDQ-230V-86(R)` 19 针 TEF6686 模组针脚定义：

本项目约定：如果对 `TDQ-230V-86(R)` 19 针模块改版并引出 TEF6686 数字 I2S，默认使用原 `N.C` 的 Pin 6/7/8，并按实物焊接顺序对应 `I2S_WS/LRCK`、`I2S_BCLK`、`I2S_DATA`。

| Pin | 名称               | 作用                                | 默认连接建议                  |
| --- | ------------------ | ----------------------------------- | ----------------------------- |
| 1   | `ANT`              | FM/AM 天线输入                      | FM/AM 天线                    |
| 2   | `RF_GND`           | 天线射频地                          | 射频地 / GND                  |
| 3   | `RF_GND`           | 天线射频地                          | 射频地 / GND                  |
| 4   | `N.C`              | 空脚                                | 不接                          |
| 5   | `N.C`              | 空脚                                | 不接                          |
| 6   | `N.C` / `I2S_WS`   | 标准改版 TEF6686 I2S WS/LRCK 引出位 | ESP32-S3 `GPIO4`              |
| 7   | `N.C` / `I2S_BCLK` | 标准改版 TEF6686 I2S BCLK 引出位    | ESP32-S3 `GPIO5`              |
| 8   | `N.C` / `I2S_DATA` | 标准改版 TEF6686 I2S DATA 引出位    | ESP32-S3 `GPIO6`              |
| 9   | `SDA`              | I2C 数据                            | ESP32-S3 `GPIO8`，上拉到 3.3V |
| 10  | `SCL`              | I2C 时钟                            | ESP32-S3 `GPIO9`，上拉到 3.3V |
| 11  | `N.C`              | 空脚                                | 不接                          |
| 12  | `N.C`              | 空脚                                | 不接                          |
| 13  | `GPIO0`            | 模组 GPIO0                          | 未使用时不接                  |
| 14  | `GPIO1`            | 模组 GPIO1                          | 未使用时不接                  |
| 15  | `GND`              | 地                                  | ESP32-S3 / ADC 共地           |
| 16  | `R_OUT`            | AM/FM 右声道模拟音频输出            | 接后级右声道输入              |
| 17  | `L_OUT`            | AM/FM 左声道模拟音频输出            | 接后级左声道输入              |
| 18  | `GND`              | 地                                  | ESP32-S3 / ADC 共地           |
| 19  | `VCC_5V`           | 模组 5V 电源                        | `5V/VBUS/VIN`                 |

XF `TDQ-230V-186(R)` 10 针 TEF6686 模组参考：

![XF TDQ-230V-186(R) 10 针 TEF6686 模组](docs/assets/xf-tdq-230v-186r-10pin-module.png)

按 XF `TDQ-230V-186(R)` 10 针 TEF6686 模组背面丝印方向观察，排针在下方时从左到右：

| 顺序 | 丝印  | 作用               | 默认连接建议                             |
| ---- | ----- | ------------------ | ---------------------------------------- |
| 1    | `L`   | 左声道模拟音频输出 | 接后级左声道输入                         |
| 2    | `R`   | 右声道模拟音频输出 | 接后级右声道输入                         |
| 3    | `GND` | 地                 | ESP32-S3 / ADC 共地                      |
| 4    | `5V`  | 模组电源           | `5V/VBUS/VIN`                            |
| 5    | `NC`  | 空脚               | 不接                                     |
| 6    | `SDA` | I2C 数据           | ESP32-S3 `GPIO8`，上拉到 3.3V            |
| 7    | `SCL` | I2C 时钟           | ESP32-S3 `GPIO9`，上拉到 3.3V            |
| 8    | `EN`  | 使能脚             | 通常保持模块默认；如硬件要求再接使能控制 |
| 9    | `GND` | 地                 | ESP32-S3 / ADC 共地                      |
| 10   | `ANT` | 天线输入           | FM/AM 天线                               |

### 音频输出策略

当前默认音频 profile 使用 TEF6686 数字 I2S 作为 ESP32-S3 音频输入。TEF6686 驱动 BCLK/WS，ESP32-S3 作为 I2S slave 接收，USB/I2S 格式为 `48000 Hz`、`16-bit stereo`。

常见紫色 PCM1808 模块需要同时接 `5V` 模拟电源和 `3.3V` 数字电源。只接 `3.3V` 可能导致 ADC 工作不稳定或模拟性能下降。

如果模块没有引出 TEF6686 数字 I2S，则使用 `tef-analog-adc` 音频 profile：`TEF6686 LCH/RCH` 模拟输出进入外部 I2S ADC，例如 `PCM1808`，再由 ADC 的数据输出进入 ESP32-S3 I2S。该 profile 会让 ESP32-S3 作为 I2S master，从 I2S 读取 `48000 Hz`、`32-bit stereo`，通过 USB UAC 对主机暴露 `48000 Hz`、`16-bit stereo`，并向外部 I2S 源输出 MCLK。USB 输出增益由 Web UI 的 UAC 数字增益运行时设置控制。

TEF6686 数字 I2S 输出由独立配置项 `CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT` 控制，默认启用。也就是说，即使 ESP32-S3 当前用外部 ADC / PCM1808 profile 作为 USB 音频采集路径，固件仍会同时配置 TEF6686 数字 I2S 输出；是否可用取决于板子是否同时引出了模拟 L/R 和 TEF6686 I2S 引脚。

固件可以把 ESP32-S3 音频输入 profile 保存到 NVS。需要切换时，在 XDR-GTK 的 `x` 握手之前通过 USB CDC 管理命令发送 `AS,<profile>`，然后重启；新的 USB 音频描述符和 I2S 主从角色会在下次启动生效。如果 NVS 中没有保存音频 profile，固件默认使用 `tef-digital-i2s`。

### 外围电路

- **I2C 上拉电阻**：SDA 和 SCL 各 4.7kΩ 上拉至 3V3（如果模块已带则不需要）

I2C 总线只需要一组上拉电阻，不是每个设备各加一组。TEF6686 模块和 ESP32-S3 模组可能自带也可能不带。判断方法：万用表打到电阻档，分别量模块上 SDA/SCL 与 VCC 之间的电阻，如果任一侧量到约 4.7kΩ，说明已有上拉，无需额外添加。

3.3V 供电的 TEF6686 模块可以直接使用 ESP32-S3 DevKit 板载 3V3 输出。标有 `B+5V` 的高信昌铁壳模块应接 DevKit 的 `5V/VBUS/VIN`，不要接 3V3。TEF6686 铁壳模块已内置晶振和周围阻容。

部分 ESP32-S3 模组需要短接板上的 `IN` / `OUT` 焊盘，才会把 USB 输入的 5V 引到板上的 `5V/VBUS/VIN` 输出脚。如果这样短接，本设备就必须只从 ESP32-S3 的 USB 口供电。不要再从其他 USB 转接板、调谐器模块、外部稳压板或其他电源向 `5V/VIN/B+5V` 供电，否则会形成电源之间的反灌通路。

## 构建

已经引出 TEF6686 数字 I2S 的硬件，默认数字 I2S 镜像这样构建：

```bash
idf.py set-target esp32s3
scripts/build_firmware.sh
```

这条命令会构建一份带以下出厂默认值的镜像：

| 配置项                                     | 值                                     |
| ------------------------------------------ | -------------------------------------- |
| 默认音频 profile                           | NVS 没有覆盖值时使用 `tef-digital-i2s` |
| 出厂默认晶振                               | `4 MHz`                                |
| `CONFIG_AUDIO_SOURCE_*`                    | `CONFIG_AUDIO_SOURCE_TEF6686_I2S=y`    |
| `CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT` | `y`                                    |
| `CONFIG_TEF_XTAL_TYPE`                     | `0`，即 `4 MHz`                        |
| `CONFIG_TEF_CHIP_VERSION`                  | `0`，自动检测                          |

构建产物会写入 `output/N16R8/`。TEF 晶振通过 NVS 运行时配置选择，不需要单独发布镜像。

### Profile 选择

构建 profile 仍用于 release 和硬件特定产物，不需要手工记 `sdkconfig`。音频输入和 TEF 晶振不再是固件产物变体，而是 NVS 运行期配置。

音频 profile 表达 ESP32-S3 的 I2S 输入时钟 profile。固件启动时会先从 NVS 读取当前音频 profile，再安装 USB；如果保存项不存在或无效，则回落到 `tef-digital-i2s`。切换 profile 后必须重启，不能在同一次 USB 枚举中热切换。TEF6686 数字 I2S 输出是独立启动设置，可以在两个音频 profile 下都保持启用。

| 音频 profile      | ESP32-S3 I2S 输入路径                        |
| ----------------- | -------------------------------------------- |
| `tef-analog-adc`  | TEF6686 模拟输出 -> 外部 ADC -> ESP32-S3 I2S |
| `tef-digital-i2s` | TEF6686 数字 I2S -> ESP32-S3 I2S             |

TEF 晶振不再必须作为发布固件矩阵拆分。`CONFIG_TEF_XTAL_TYPE` 只是未保存 NVS 配置时的出厂默认值。实际晶振可以在 Web Admin 设置页修改，也可以在 XDR-GTK 握手前通过 USB CDC 修改：

```text
TI
TS,<0|1|2|3>
TS,
```

`TS,` 会清除保存值，下次启动回到编译默认值。

如果是高信昌 TEF6686 10 针铁壳模块，晶振通常选择 `4 MHz`。外部 ADC 按当前音频 profile 的接线表确认。音频输入 profile 通过 USB CDC 的 `AS,<profile>` 保存到 NVS，晶振值通过 Web Admin 或 `TS` 命令保存到 NVS。

#### 板子/模块 profile（`--board`）

`--board` 选择 ESP32-S3 模块型号，决定 Flash 大小和分区表（两者均使用 8 MB octal PSRAM）。型号会写进构建产物文件名（例如 `..._N16R8_app.bin`），便于区分烧录目标。缺省值为 `N16R8`。

| `--board`       | Flash | PSRAM      | 分区表       | 典型模块                  |
| --------------- | ----- | ---------- | ------------ | ------------------------- |
| `N16R8`（默认） | 16 MB | 8 MB octal | 16 MB 双 OTA | ESP32-S3-WROOM-1 N16R8 等 |
| `N8R8`          | 8 MB  | 8 MB octal | 8 MB 双 OTA  | N8R8 模组                 |

```bash
# N16R8（默认，可省略 --board）
scripts/build_firmware.sh
# 8 MB Flash 的 N8R8
scripts/build_firmware.sh --board N8R8
```

脚本会把产物放到 `output/<board>/`，文件名示例：

```text
esp32s3-N16R8-tef6686_v0.1.0_app.bin
esp32s3-N16R8-tef6686_v0.1.0_flash.bin
```

`*_app.bin` 是应用分区镜像，`*_flash.bin` 是按 ESP-IDF flash 参数合成的整包烧录镜像。

### TEF 晶振参数

固件初始化 TEF6686 时会配置模块晶振。启动时优先读取 NVS 保存值；没有保存值时回落到 `CONFIG_TEF_XTAL_TYPE`。晶振值必须和模块硬件一致，否则 I2C 可能能通信，但调谐、信号质量和搜台结果会异常。

| 模块晶振    | 值  | 适用说明                                       |
| ----------- | --- | ---------------------------------------------- |
| `4 MHz`     | `0` | 默认值；高信昌铁壳 TEF6686 10 针模块使用这个值 |
| `9.216 MHz` | `1` | 部分 TEF6686 模块使用                          |
| `12 MHz`    | `2` | 部分 TEF6686 模块使用                          |
| `55 MHz`    | `3` | 外部高频参考时钟方案                           |

如果不使用 Web Admin 或 CDC 命令，也可以通过 `menuconfig` 或直接在 `sdkconfig` 中设置编译默认值：

```ini
CONFIG_TEF_XTAL_TYPE=0
```

如果要让新 checkout 或 CI 默认使用某个晶振，把同一行写入 `sdkconfig.defaults`。如果已有 `sdkconfig`，修改 `sdkconfig.defaults` 后需要重新生成配置，或直接同步修改 `sdkconfig`。

手工开发构建仍然可以使用 `menuconfig`：

```bash
idf.py menuconfig
# Component config -> TEF6686 Configuration -> Crystal type
# Component config -> Audio Configuration -> Enable TEF6686 digital I2S output
idf.py build
```

### 烧录和验证

没有 `ESP-IDF` 开发环境、希望直接用 GUI 工具刷机的终端用户（Windows），可参考 [Flash Download Tool 刷机指南](docs/刷机指南.md)。

开发时可以直接烧录对应 profile 的 build 目录：

```bash
idf.py -B build/N16R8 flash
idf.py -B build/N16R8 monitor
```

如果使用脚本生成的整包镜像，从 `0x0` 写入 `*_flash.bin`：

```bash
esptool.py --chip esp32s3 write_flash 0x0 output/N16R8/*_flash.bin
```

刷机后可以用 host 工具确认固件实际使用的参数：

```bash
python3 host/tef_control.py --version-info
```

输出里的 `xtal=0` 表示当前启动正在使用 `4 MHz`。`chip=102` 或 `chip=205` 表示固件运行时实际选择的 TEF patch 版本。

## GitHub 自动化

仓库已经内置 GitHub Actions 工作流，位于 `.github/workflows/`：

- `ci.yml`
  在每次 `push` 和 `pull_request` 时自动构建 `ESP32-S3` 固件，并上传构建产物。
- `release.yml`
  当推送符合 `v*` 的版本 tag 时自动构建、打包，并发布 GitHub Release 资产。

CI / Release 产物包括：

- `esp32s3-<board>-tef6686_<version>_app.bin`
- `esp32s3-<board>-tef6686_<version>_flash.bin`
- `<board>_MANIFEST.txt`
- `SHA256SUMS.txt`

推荐发布流程：

1. 先在分支上提交代码，由 `ci.yml` 自动验证构建。
2. 创建并推送版本 tag，例如 `v0.1.0`。
3. 由 `release.yml` 自动构建固件并发布 GitHub Release。

## USB 接口

固件目标是枚举为一个复合 USB 设备，包含：

- `CDC ACM`
  控制、状态和命令通道，主机侧显示为 `TEF668X Serial`
- `UAC`
  主机侧音频输入设备，主机侧显示为 `TEF668X Audio`

默认 USB 产品名是 `TEF668X Headless USB Tuner`，默认 USB ID 是 `1209:6687`。这些标识符定义在 [main/usb_descriptors.h](main/usb_descriptors.h)。

## USB XDR-GTK 协议

USB CDC 接口实现 headless 场景需要的 XDR-GTK 控制主路径，面向 `fm-dx-webserver` / `xdr-gtk` 直连使用。本项目的兼容目标以 `fm-dx-webserver` 实际使用的串口 XDR 命令路径为准；`kkonradpl/TEF6686_ESP32` 的 USB 路径作为 TEF6686 硬件行为参考，`kkonradpl/FM-DX-Tuner` 在语义与 Webserver 主路径一致时作为协议参考。

固件不实现参考固件里的本机 UI、屏幕、preset、logbook 等管理命令，也不追求与 `FM-DX-Tuner` 每一个 controller 语义逐字节等价。USB 路径不需要鉴权 —— 客户端打开 CDC 端口后发送单行 `x\n` 启动会话，固件回复 `OK\n`，然后一次性下发当前调谐状态（`T<freq>,<step>`）和输出模式（`B..`）。

后续命令行使用单字符前缀：

- `T<freq>` — 调谐（kHz；FM 范围 64000–108000，AM 范围 144–27000）
- `M0` / `M1` — 切换波段（FM / 上次 AM）
- `C1` / `C2` — 向上 / 向下搜台（完成时自动推送 `C0`）
- `B0/1/2` — 自动立体声 / 强制单声道 / MPX
- `D0/1/2` — 去加重 50µs / 75µs / 关
- `F<idx>` — FM 滤波器索引
- `G<eq><ims>` — EQ + iMS 标志（两位数字，各 0/1；1 = 启用）
- `W<hz>` — FM 带宽（Hz，0 = 自动）
- `Q<db>` — 静噪 dB（`0` / `-1` = 关，`>0` = 门限）
- `Y<0-255>` — 音量（0 = 静音）
- `A<0-3>` — AGC 索引
- `Z<0-3>` — 天线选择
- `H/J/K/I` — 自动静噪 / DX 扫描 / 暂停扫描 / 扫描灵敏度
- `Sa/Sb/Sc/Sf/Sw/S` — 扫描范围设置 + 启动（结果以 `U` 帧推送）
- `x` — 重新下发完整状态
- `X` — 断开

固件默认约 15 Hz 推送状态；如果客户端发送 `I31..1000`，则改用对应毫秒间隔推送：

- `S<stereo><level>,<wam>,<usn>,<bw>` — 实时信号帧
- `P<PI>` — RDS PI（十六进制，变化时推送）
- `R<BBBB><CCCC><DDDD><EE>` — RDS B/C/D 块 + 打包的错误位

参考实现：[main/xdr_core.c](main/xdr_core.c)。

完整命令矩阵与兼容/扩展标注见：[docs/xdr-protocol-compatibility.md](docs/xdr-protocol-compatibility.md)。

## Wi-Fi 与 Web 状态

固件默认启动 Wi-Fi 热点（`TEF6686-XXXX`，IP `192.168.4.1`）。在浏览器中打开该 IP 即可进入本地状态与设置页面。

首次使用：

1. 设备上电后，等待手机或电脑的 Wi-Fi 列表出现 `TEF6686-XXXX` 热点。`XXXX` 来自设备 MAC 后缀，例如 `TEF6686-0D19`。
2. 连接这个 `TEF6686-XXXX` 热点。
3. 浏览器打开 `http://192.168.4.1`。
4. 使用默认 Web 管理密码 `tef6686` 登录，然后在 Settings / 设置页填写家里或机房路由器的 Wi-Fi SSID 和密码。
5. STA 验证成功后，设备会保存凭据并切换到 STA 模式。此时 `TEF6686-XXXX` 热点可能会消失；后续使用页面显示的新局域网 IP，或通过 USB CDC `WI` 命令查询 `ip=`。

只读状态接口无需登录；写入设置和 Wi-Fi 配置需要 Web 管理密码。出厂默认 Web 管理密码是 `tef6686`，首次登录后建议在系统页的安全区修改。这个密码只用于本地管理保护，不能替代网络层安全。忘记密码时，可通过 USB CDC 将 Web 管理密码重置回固件默认值。

Wi-Fi STA 凭据可以在 Web 管理登录后配置。固件会先进入 APSTA 模式验证候选凭据，验证成功后才保存到 NVS；验证失败时仍保留 AP 恢复路径。同样的操作也可以通过 USB CDC 管理命令完成。这些命令是本固件扩展，不属于 XDR-GTK 命令。它们只在 `x` XDR-GTK 握手前生效。一旦客户端进入 XDR 会话，所有命令行都会交给 XDR core，因此正常 XDR `W<hz>` 带宽命令不会被 Wi-Fi 管理逻辑拦截。

| 命令                                   | 说明                                                                       |
| -------------------------------------- | -------------------------------------------------------------------------- |
| `VI`                                   | 查询固件版本、git 构建、板卡 profile、chip、Flash、PSRAM、晶振和 TEF patch |
| `WI`                                   | 查询 Wi-Fi 模式、开启状态、连接状态、是否保存 STA 凭据、IP 和 AP SSID      |
| `WE,<0\|1>`                            | 保存并应用 Wi-Fi 射频开启状态                                              |
| `WM,<AP\|APSTA>`                       | 保存并切换 Wi-Fi 工作模式；同时重新开启 Wi-Fi                              |
| `WF,<ssid>,<password>`                 | 设置并验证 STA 凭据，验证成功后保存到 NVS                                  |
| `WC`                                   | 清除已保存的 STA 凭据并回到 AP 模式                                        |
| `AI`                                   | 查询当前音频 profile、采样率、位深、I2S 主从角色和 MCLK GPIO               |
| `AS,<tef-digital-i2s\|tef-analog-adc>` | 将音频输入 profile 保存到 NVS；重启后生效                                  |
| `AS,`                                  | 清除已保存的音频输入 profile；重启后使用默认 `tef-digital-i2s`             |
| `SI`                                   | 查询应用级调谐器设置和设备设置摘要                                         |
| `SR`                                   | 将应用级调谐器设置和设备设置重置为固件默认值                               |
| `PI`                                   | 查询 Web 管理密码状态，不返回密码                                          |
| `PR`                                   | 只删除 auth key，将 Web 管理密码重置为固件默认值                           |

### REST API

| 端点                   | 方法 | 说明                                                                                                                                |
| ---------------------- | ---- | ----------------------------------------------------------------------------------------------------------------------------------- |
| `/`                    | GET  | 调谐器状态与本地设置页面                                                                                                            |
| `/system`              | GET  | 系统状态、安全配置与 OTA 页面                                                                                                       |
| `/api/wifi`            | GET  | Wi-Fi 状态                                                                                                                          |
| `/api/wifi`            | POST | 设置或清除 Wi-Fi STA 凭据；需要 `Authorization: Bearer <token>`                                                                     |
| `/api/system`          | GET  | 系统与运行状态                                                                                                                      |
| `/api/state`           | GET  | 内嵌页面使用的聚合状态：调谐器状态、信号质量、RDS                                                                                   |
| `/api/tuner-settings`  | GET  | 当前调谐器设置                                                                                                                      |
| `/api/tuner-settings`  | POST | 更新调谐器设置；需要 `Authorization: Bearer <token>`                                                                                |
| `/api/device-settings` | GET  | 当前设备侧设置（例如天线选择）                                                                                                      |
| `/api/device-settings` | POST | 更新设备侧设置；需要 `Authorization: Bearer <token>`                                                                                |
| `/api/audio-profile`   | POST | 保存音频输入 profile；需要登录并重启后生效                                                                                          |
| `/api/ota`             | POST | 上传 OTA app 镜像（`*_app.bin` 或原始 app 镜像），写入下一个 OTA 槽并设为下次启动分区；需要登录；不要上传整包烧录用的 `*_flash.bin` |
| `/api/reboot`          | POST | 重启设备；需要登录                                                                                                                  |
| `/api/auth/status`     | GET  | Web 管理密码状态                                                                                                                    |
| `/api/auth/login`      | POST | 创建仅保存在 RAM 中的 Web 管理 session token                                                                                        |
| `/api/auth/password`   | POST | 修改 Web 管理密码；需要登录                                                                                                         |
| `/api/version`         | GET  | 固件版本信息                                                                                                                        |

## 主机侧 CLI

仓库提供了一个 Python CLI：[host/tef_control.py](host/tef_control.py)。它明确区分本固件握手前的 CDC 管理命令和 XDR-GTK 调谐器控制。

安装依赖：

```bash
pip install pyserial
```

列出串口：

```bash
python host/tef_control.py --list-ports
```

CDC 管理模式是默认模式，不会发送 XDR `x` 握手：

```bash
python host/tef_control.py
python host/tef_control.py /dev/ttyACM0 --cdc
python host/tef_control.py /dev/ttyACM0 --mgmt-command 'WF,ssid,password'
python host/tef_control.py /dev/ttyACM0 --reset-config
```

XDR-GTK 调谐器模式会发送 `x` 握手，用于调谐器控制：

```bash
python host/tef_control.py --xdr
python host/tef_control.py /dev/ttyACM0 --xdr
python host/tef_control.py --scan-fm
```

## 设计文档

项目设计说明和关键参考指引见：

- [docs/项目设计.md](docs/项目设计.md)

该文档也说明了 `.local/` 中参考项目的阅读顺序和借鉴范围。

## 说明

- 本仓库优先关注 headless 使用路径，而不是本地 UI。
- 参考项目主要用于借鉴 TEF 补丁数据、调谐器行为和 headless 产品形态。
- 当社区实现与 Espressif 官方 USB 文档存在差异时，应以官方文档和 `ESP-IDF` 约束为准。

## 参考

- https://github.com/kkonradpl/FM-DX-Tuner
- https://github.com/FMDX-org/headless-tef-lite
- https://github.com/RTVDXRO/TEF6686-AM_FM_RDS-Radio
