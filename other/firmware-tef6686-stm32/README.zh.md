# STM32F072C8T6 + TEF6686 v3.0.0 SSB / CW / SAM / NFM / AIR / IQ 固件

[English](./README.md) | 简体中文

本目录是 `other/` 下唯一的独立 **STM32F072C8T6**（Cortex-M0，64 KB Flash / 16 KB RAM）+ **NXP TEF6686** 接收机固件目录。原有无硬件对应的 AVR Arduino Nano 固件已归档退出（可在 Git 历史中随时查阅）。

本固件的 `STM32F072C8T6 + TEF6686` 适配、Flash 压缩、音频链重构与扩展协议对齐由 **wwek** 完成，基于 [FM-DX Tuner](https://github.com/kkonradpl/FM-DX-Tuner)（GPL-3.0，Konrad Kosmatka）、[PE5PVB/TEF6686_ESP32 v3.0.0](https://github.com/PE5PVB/TEF6686_ESP32)（GPL-3.0）及本仓主干 `components/tef6686/` 同源补丁表构建。

> **验证状态声明（Early Preview / 实验阶段）**
> - **已实机验证（STM32F072C8T6 + TEF6686 V102 前序基线）**：USB CDC + UAC2（`1209:6687`）复合设备枚举、100 kHz I2C1（`PB6/PB7`）通信、TEF6686 冷启动初始化（`x -> OK`、`det=V102`、`tef_state=0003`）、`@CAP`/`@INFO`/`@DIAG` 及实时 FM 场强/立体声回传。
> - **已交叉编译与主机单测验证**：双芯片默认变体 `auto-full`（一份 64 KB 固件通吃 V102 + V205）、`auto-slim`、`v205-full`、`v102-full` 均以 0 告警编过并稳稳装入 64 KB Flash / 16 KB RAM；双套补丁载荷与 `components/tef6686/` 100% 逐字节一致，AUTO 识别回退、V102/V205 IQ 自动路由及真实 `xdr_proto.c` 的 `@CAP`/`@INFO`/`@DIAG` 主机单测全过。
> - **待实机复测**：`auto-full` 在 V102 与 V205 真机上的冷启动自动识别、I2S WS 对齐加固在重启/恢复下的声道相关性、`TEF_RF_SPLIT_HZ=2300000L` 在短波 < 10 MHz 的 SSB 边带复核、UAC2 音频播放及 V205 立体声正交 IQ（`draft=1`）真机校准。

---

## 目录结构

```text
other/firmware-tef6686-stm32/
├── README.md                    # 英文说明文档
├── README.zh.md                 # 简体中文说明文档
├── build.sh                     # 交叉编译脚本（默认 auto-full + auto-slim + v102/v205 单芯片）
├── verify_patches.py            # 主仓补丁逐字节一致性与流式分块仿真校验脚本
├── test_patch_stream_host.c     # 主机 C 单元测试（AUTO + V102 + V205 + 真实 xdr_proto.c）
├── wiring-tef6686-ref.jpg       # TEF6686 模块针脚历史参考图
└── tef6686-stm32-ssb/           # Arduino STM32duino 工程目录
    ├── tef6686-stm32-ssb.ino    # 主循环与 I2S/XDR 生命周期
    ├── Config.h                 # 芯片版本 / 功能开关 / 时钟宏配置
    ├── hal_conf_extra.h         # 精简后的 STM32 HAL 模块裁剪配置
    ├── tusb_config.h            # TinyUSB 0.19.0 CDC + UAC2 立体声采集描述符
    └── src/                     # 裸寄存器 I2C1、SPI1 I2S Slave DMA、UAC2/CDC、v3.0.0 DSP 与 XDR/@ 协议
```

---

## 硬件接线（STM32F072C8T6 LQFP48）

请严格按以下接线表及 [docs/stm32-tef6686-接线参考.md](../../docs/stm32-tef6686-接线参考.md) 连接 STM32F072C8T6 与 TEF6686：

| 总线 | STM32F072C8T6 | TEF6686 | 说明 |
| --- | --- | --- | --- |
| I2C1 | `PB6`（SCL）、`PB7`（SDA） | SCL、SDA | AF1 开漏，默认 100 kHz（`TEF_I2C_CLOCK_HZ`，适配洞洞板/飞线） |
| I2S1 | `PA4`（WS）、`PA5`（BCLK）、`PA7`（SDATA） | WS、BCLK、SDATA | AF0，STM32 从机接收，16-bit Philips 48 kHz（TEF6686 主机，不接 MCLK） |
| USB | `PA11`（D-）、`PA12`（D+） | 宿主机 PC | 直接使用核心板板载 USB 口（CDC 控制 + UAC2 48 kHz 立体声录音 IN EP `0x81`） |
| 电源 | `5V` / `3V3` / `GND` | VCC / VDDIO / GND | 核对模组丝印（通常主电 5 V、IO 电平 3.3 V、粗线共地） |
| 时钟 | 外部 8 MHz HSE（默认） | 9.216 MHz 晶振 | 无外部晶振的 F072 板编译时加 `-DSTM32_USE_INTERNAL_CLOCK=1`（走 HSI48 + USB CRS） |

> **TEF6686 模组针脚参考图**（历史台架图，用于对照 TEF6686 模组侧引脚丝印；MCU 侧请按上表连接 STM32F072C8T6，而非图中旧 AVR 脚位）：
>
> ![TEF6686 模组接线参考图](./wiring-tef6686-ref.jpg)

---

## STM32F072C8T6 实测编译体积（64 KB Flash / 16 KB RAM）

工具链：`arduino-cli` + `STMicroelectronics:stm32 2.12.0` + `xpack-arm-none-eabi-gcc 14.2.1`（`-Os -flto`，`--warnings all` 零告警，`arm-none-eabi-size` 精确统计）：

| 变体 | 目标芯片 | 功能集 | `text` | `data` | `bss` | Flash（`text+data` / 65,536 B） | RAM（`data+bss` / 16,384 B） |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| **`auto-full`（默认）** | **AUTO（V102 + V205）** | 一份通用固件通吃双芯片：开机 I2C 自动识别 V102/V205 并无缝加载补丁，含 CDC + UAC2 48k I2S + WFM/AM/SSB/CW/SAM/NFM + AIR + 14 档 AM 滤波 + 全自动极限 IQ（V102 `real_if` / V205 `complex_iq` draft 且支持安全回退 `lowif12`）+ `S*` 扫频 + `@DIAG` | 53,652 | 56 | 6,152 | **53,708 B（81.95%）**，余 11,828 B | **6,208 B（37.89%）**，余 10,176 B |
| **`auto-slim`** | **AUTO（V102 + V205）** | 双芯片精简版（`TEF_SLIM_BUILD=1`）：关闭 AIR 与 `@DIAG` 计数器 | 52,044 | 56 | 6,128 | **52,100 B（79.50%）**，余 13,436 B | **6,184 B（37.74%）**，余 10,200 B |
| **`v205-full`** | V205（F8605） | 单芯片 V205 完整版（极小体积需求保留） | 42,888 | 56 | 6,152 | **42,944 B（65.53%）**，余 22,592 B | **6,208 B（37.89%）**，余 10,176 B |
| **`v102-full`** | V102（F8602） | 单芯片 V102 完整版（极小体积需求保留） | 43,724 | 56 | 6,152 | **43,780 B（66.80%）**，余 21,756 B | **6,208 B（37.89%）**，余 10,176 B |

> 通过直引 `components/tef6686/` V102 + V205 双裸补丁（无冗余 24 B I2C 帧头）、<= 49 B 栈缓冲流式分块合并发送器、裸寄存器 I2C1 以及 `-Os -flto` + `hal_conf_extra.h` 裁剪，单份 `auto-full` 固件即可同时装入 V102 与 V205 两套完整 v3.0.0 DSP 补丁，仅占 53.7 KB（剩余 ~11.9 KB Flash）。刷机无需再区分 `v102.bin` 还是 `v205.bin`，同时仍保留单芯片编译开关。

---

## 编译、校验与 DFU 烧录

```bash
# 1. 校验补丁载荷与主仓 components/tef6686/ 100% 逐字节一致
python3 other/firmware-tef6686-stm32/verify_patches.py --verify

# 2. 运行主机 C 单元测试（AUTO 双芯片 + 单芯片 V205/V102 + 真实 xdr_proto.c 协议断言）
cc -Wall -Wextra -Werror -O2 -DTEF_HOST_TEST=1 -DTEF_PATCH_AUTO=1 \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
  -Icomponents/tef6686 \
  other/firmware-tef6686-stm32/test_patch_stream_host.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_dsp.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/xdr_proto.c \
  -o /tmp/test_stm32_patch_auto && /tmp/test_stm32_patch_auto

# 3. 交叉编译（需 TinyUSB 0.19.0，通过 TINYUSB_LIB 或 ~/Documents/Arduino/libraries/TinyUSB 自动定位）
./other/firmware-tef6686-stm32/build.sh auto-full  # 默认变体；亦可编 auto-slim / v102-full / v205-full / all

# 4. 进入 ROM DFU（BOOT0=1 + 按 RESET -> 出现 0483:df11）并烧录，完成后拨回 BOOT0=0 + RESET
dfu-util -a 0 -s 0x08000000 -D other/firmware-tef6686-stm32/build/auto-full/tef6686-stm32-ssb.ino.bin -d 0483:df11
```

> **Windows UAC2 声卡缓存提示**：本固件使用 VID:PID `1209:6687`，USB 描述符为标准 **Capture 录音/麦克风** 48 kHz 16-bit 立体声 IN 端点（`0x81`，接口名 `"TEF6686 Audio"`）。若同一块开发板此前刷过旧版 `FM-DX-Tuner`，Windows 注册表可能仍缓存旧名 `"TEF668X Audio"`，在“声音设置 → 录制（麦克风）”中选用即可，或在设备管理器卸载后重插刷新名称。

---

## 控制协议（默认对齐现代 `fm-dx-webserver` + `TEFDeck`）

### 标准 XDR-GTK 命令（现代 `fm-dx-webserver` 默认语义）

- 会话：`x`（启动并初始化 TEF6686，成功回 `OK`，失败回 `E_INIT`）、`X`（休眠退出）
- 调谐与模式：`M0`（WFM）、`M1`（AM）、`T<khz>`（若处于 IQ 模式自动退出后调谐；按频段自动切 WFM / AM / 航空波段）
- 射频与音频：`D<0..2>`（去加重 50us/75us/关）、`A<0..3>`（RF AGC）、`V<att_db>`（衰减）、`W<bw_hz>`（带宽）、`Y<0..100>`（音量）、`Q<val>`（静噪）、`B<0..2>`（立体声/单声道/MPX）
- **标准频谱扫描（`S*`）**：支持 `Sa<起频kHz>`、`Sb<止频kHz>`、`Sc<步进kHz>`、`Sw<带宽Hz>`、`Sz<天线>`（占位）、`S`（单次扫频）、`Sm`（连续扫频），输出标准 XDR 单行格式 `U<f1>=<dbf1>,<f2>=<dbf2>,...\n`；收到任意新命令自动中止扫频并恢复原频点、带宽与静音状态。
- **现代 `fm-dx-webserver` 默认语义**：`G<eq><ims>`（严格 2 位 `G00..G11` 控制 cEQ 与 iMS）、`Z<0..3>`（单 SMA 天线协议占位回显），以及诊断快捷命令 `G?`（`@INFO`）、`G?i`（`DI2S`）、`G?s`（`DSCAN`）。

### 扩展 `@` 命令（与 `TEFDeck` 及主仓 ESP-IDF 对齐）

| 命令 | 示例 | 返回与说明 |
| --- | --- | --- |
| `@CAP` | `@CAP` | `@CAP,chip=V102\|V205,fw=3.0.0-stm32,patch=auto,bands=fm,oirt,lw,mw,sw,air,demods=wfm,am,usb,lsb,cw,sam,nfm,iq,air=1,am_filters=14,iq=...,iq_fmt=real_if\|complex_iq,iq_max_bw=17000\|40000,iq_bw=12\|17,iq_draft=0\|1,iq_stereo_draft=0\|1,audio=uac2_48k` |
| `@INFO` | `@INFO` | `@INFO,chip=V102\|V205,fw=3.0.0-stm32,mode=wfm,freq=87500000,bw=0,patch=0,ssb_agc=slow,iq=off,iq_fmt=real_if\|complex_iq,iq_max_bw=17000\|40000,iq_bw=0,iq_draft=0\|1,stage=7,i2c_err=ok`（`patch=0` 普通基线、`1` AIR、`2` SSB、`4` NFM、`16` IQ） |
| `@DIAG` | `@DIAG` | 输出 I2C 时钟/错误码/ISR、`PB6/PB7` 电平、总线扫描、TEF 状态与芯片原始 ID、`det=V102\|V205`、`exp=AUTO`（或单芯片 `V102`/`V205`），以及实时音频统计 `i2s_en`、`i2s_ws_to`、`i2s_dma_cnt`、`i2s_peak`、`i2s_ovr`、`uac_alt`、`uac_tx_cnt`、`i2s_pins` |
| `@BAND,<band>` | `@BAND,AIR`、`@BAND,FM`、`@BAND,SW`、`@BAND,MW` | 支持 `FM`、`OIRT`、`LW`、`MW`（兼容 `AM` 别名）、`SW`、`AIR`，返回 `@BAND,<NAME>,<freq_hz>`（自动退出 IQ） |
| `@MODE,<demod>` | `@MODE,usb`、`@MODE,lsb`、`@MODE,cw`、`@MODE,sam`、`@MODE,nfm`、`@MODE,wfm`、`@MODE,am` | 切换解调模式并按需热重载 v3.0.0 DSP 补丁，返回 `@MODE,<demod>` |
| `@MODE,iq[,...]` | `@MODE,iq`、`@MODE,iq,auto`、`@MODE,iq,default`、`@MODE,iq,12`、`@MODE,iq,17`、`@MODE,iq,lowif12[,12\|17]`、`@MODE,iq,off` | 进入/退出 48 kHz UAC2 IQ 输出（`patch=16`）。必须在 AM/LW/MW/SW 频段（`144..27000 kHz`）下调用，否则明确返回 `@ERR,iq_am_band_only`。`@MODE,iq` / `auto` / `default` 自动选择当前芯片极限能力：`V102` 进入单声道 `real_if`（`lowif12`，默认 12 kHz，可选 17 kHz，`draft=0`）；`V205` 进入立体声正交 IQ（`offset` @ 8 kHz，`complex_iq`，`draft=1`，异常时自动安全回退 `lowif12`）。 |
| `@IQ,<submode>` | `@IQ,lowif12`、`@IQ,lowif12,17`、`@IQ,off` | 直接控制 IQ 模式（同时兼容 `@SIG,<off\|if12\|iq,...>` 别名） |
| `@TUNE,<hz>` | `@TUNE,7074000`、`@TUNE,118100000` | Hz 级精调（SSB/CW/SAM/NFM 支持 10 Hz 步进），返回 `@TUNE,<freq_hz>` |
| `@BW,<hz>` | `@BW,2400`、`@BW,114000` | 设定 FM 带宽或就近匹配 14 档 AM 中频滤波器，返回 `@BW,<bw_hz>` |
| `@FILTER,am:<1..14>` | `@FILTER,am:5` | 选择 14 档自定义 AM/SSB 中频 FIR 滤波器（1.8 kHz – 17 kHz） |
| `@SSB_AGC,<fast\|slow>` | `@SSB_AGC,fast` | 切换 SSB AGC 释放速度（V205 写芯片单元；V102 记录状态） |
| `@SAM_SIDE,<both\|usb\|lsb>` | `@SAM_SIDE,usb` | 选择同步 AM 边带（双边带 / 上边带 / 下边带） |
| `@CW_NARROW,<0\|1>` | `@CW_NARROW,1` | 开关 CW 窄带音频峰值滤波 |
