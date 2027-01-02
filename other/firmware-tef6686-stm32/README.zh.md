# STM32F072C8T6 + TEF6686 v3.0.0 SSB / CW / SAM / NFM / AIR / IQ 固件

[English](./README.md) | 简体中文

本目录是 `other/` 下唯一的独立 **STM32F072C8T6**（Cortex-M0，64 KB Flash / 16 KB RAM）+ **NXP TEF6686** 接收机固件目录。原有无硬件对应的 AVR Arduino Nano 固件已归档退出（可在 Git 历史中随时查阅）。

本固件的 `STM32F072C8T6 + TEF6686` 适配、Flash 压缩、音频链重构与扩展协议对齐由 **wwek** 完成，基于 [FM-DX Tuner](https://github.com/kkonradpl/FM-DX-Tuner)（GPL-3.0，Konrad Kosmatka）、[PE5PVB/TEF6686_ESP32 v3.0.0](https://github.com/PE5PVB/TEF6686_ESP32)（GPL-3.0）及本仓主干 `components/tef6686/` 同源补丁表构建。

> **验证状态声明（Early Preview / 实验阶段）**
> - **已实机验证（STM32F072C8T6 + TEF6686 V102 前序基线）**：USB CDC + UAC2（`1209:6687`）复合设备枚举、100 kHz I2C1（`PB6/PB7`）通信、TEF6686 冷启动初始化（`x -> OK`、`det=V102`、`tef_state=0003`）、`@CAP`/`@INFO`/`@DIAG` 及实时 FM 场强/立体声回传。
> - **已交叉编译与主机单测验证**：双芯片默认变体 `auto-full`（一份 64 KB 固件通吃 V102 + V205）、`auto-slim`、`v205-full`、`v102-full` 均以 0 告警编过并稳稳装入 64 KB Flash / 16 KB RAM；双套补丁载荷与 `components/tef6686/` 100% 逐字节一致，AUTO 识别回退、V102/V205 IQ 自动路由及真实 `xdr_proto.c` 的 `@CAP`/`@INFO`/`@DIAG` 主机单测全过。
> - **待实机复测**：`auto-full` 在 V102 与 V205 真机上的冷启动自动识别、I2S WS 对齐加固在重启/恢复下的声道相关性、`TEF_RF_SPLIT_HZ=2300000L` 在短波 < 10 MHz 的 SSB 边带复核、UAC2 音频播放、V205 立体声正交 IQ（`draft=1`）真机校准，以及 `@SIG,iq,mem` 连续内存 IQ 的左右声道是否分别为 I 和 Q。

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
| **`auto-full`（默认）** | **AUTO（V102 + V205）** | 一份通用固件通吃双芯片：开机 I2C 自动识别 V102/V205 并无缝加载补丁，含 CDC + UAC2 Line-In 48k I2S + WFM/AM/SSB/CW/SAM/NFM + AIR + 14 档 AM 滤波 + 全自动极限 IQ（V102 `real_if` / V205 `complex_iq` draft 且支持安全回退 `lowif12`）+ 连续 `@SIG,iq,mem` draft + `S*` 扫频 + `@DIAG` | 58,236 | 64 | 6,536 | **58,300 B（88.96%）**，余 7,236 B | **6,600 B（40.28%）**，余 9,784 B |
| **`auto-slim`** | **AUTO（V102 + V205）** | 双芯片精简版（`TEF_SLIM_BUILD=1`）：关闭 AIR 与 `@DIAG` 计数器 | 55,460 | 56 | 6,512 | **55,516 B（84.71%）**，余 10,020 B | **6,568 B（40.09%）**，余 9,816 B |
| **`v205-full`** | V205（F8605） | 单芯片 V205 完整版（极小体积需求保留） | 46,828 | 64 | 6,536 | **46,892 B（71.55%）**，余 18,644 B | **6,600 B（40.28%）**，余 9,784 B |
| **`v102-full`** | V102（F8602） | 单芯片 V102 完整版（极小体积需求保留） | 47,068 | 56 | 6,536 | **47,124 B（71.91%）**，余 18,412 B | **6,592 B（40.23%）**，余 9,792 B |

> 通过直引 `components/tef6686/` V102 + V205 双裸补丁（无冗余 24 B I2C 帧头）、<= 49 B 栈缓冲流式分块合并发送器、裸寄存器 I2C1 以及 `-Os -flto` + `hal_conf_extra.h` 裁剪，单份 `auto-full` 固件即可同时装入 V102 与 V205 两套完整 v3.0.0 DSP 补丁及 FMDX 兼容修复（RDS `err_a==3` 过滤、切波段记忆、`T`→`V0` 重置、`H` 自动静噪与静音引用计数、`Q<0` 立体声静噪、`B1` `SS/SM`），占 58,300 B（剩余 7,236 B Flash）。刷机无需再区分 `v102.bin` 还是 `v205.bin`，同时仍保留单芯片编译开关。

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

> **Windows UAC2 声卡缓存提示**：本固件使用 VID:PID `1209:6687`，USB 描述符为 **Capture Line-In（终端类型 `0x0603`，IO Box 功能类）** 48 kHz 16-bit 立体声 IN 端点（`0x81`，接口名 `"TEF6686 Audio"`），避免宿主把设备当作麦克风而启用降噪/AGC。若同一块开发板此前刷过旧版固件，Windows 注册表可能仍缓存旧设备类型/名称，需在设备管理器卸载后重插刷新。

---

## 控制协议（默认对齐现代 `fm-dx-webserver` + `TEFDeck`）

### 标准 XDR-GTK 命令（现代 `fm-dx-webserver` 默认语义）

- 会话：`x`（启动并初始化 TEF6686，回 `OK`、`T<khz>,<step>`、`B<0..2>`）、`X`（休眠退出）、空行（静默取消当前扫频并恢复电台状态）
- 调谐与模式：`M0`（WFM）、`M1`（AM）、`T<khz>`（若处于 `@SIG` 会自动退出，且在已发过 `@` 的会话推送 `@SIG,off,...`；按频段自动切 WFM / AM / 航空波段）
- 射频与音频：`D<0..2>`（去加重 50us/75us/关）、`A<0..3>`（RF AGC）、`V<0..100>`（真实下发 TEF6686 `FM/AM_Set_Antenna` 衰减，6 dB 档 `0..36`，`T` 后归零回 `V0`）、`W<hz|khz>`（带宽，`0`=auto，`<1000`=kHz，`>=1000`=Hz）、`Y<0..100>`（音量）、`Q<val>`（静噪：`<0` 立体声静噪，无导频强制单声道/有导频恢复立体声且不整机静音；`0`=关；`>0`=电平静噪并带 250 ms 关门去抖）、`B<0..2>`（立体声/单声道/MPX，`B1` 有导频报 `SS`、无导频报 `SM`）
- **标准频谱扫描（`S*`）**：支持 `Sa<起频kHz>`、`Sb<止频kHz>`、`Sc<步进kHz>`、`Sw<带宽Hz>`、`Sz<天线>`（占位）、`S`（单次扫频）、`Sm`（连续扫频），输出标准 XDR 单行格式 `U<f1>=<dbf1>,<f2>=<dbf2>,...\n`（`+10.875 dB`，1 位小数）；收到任意新命令或空行自动中止扫频并恢复原频点、带宽与静音状态。
- **现代 `fm-dx-webserver` 默认语义**：`G<eq><ims>`（严格 2 位 `G00..G11` 控制 cEQ 与 iMS）、`F<-1..15>`（FM 滤波器索引）、`H[0|1]`（自动静噪：FM USN<300/WAM<230/|offset|<100 且 1 s 关门，AM USN<300/|offset|<2 且 50 ms 关门；静音引用计数避免与 `Q` 冲突）、`I<31..1000>`（状态推送间隔 ms）、`Z<0..3>`（单 SMA 天线协议占位回显）。RDS 过滤 Block A `err_a==3`；切波段恢复上次 FM/AM 频率。受 64 KB Flash 限制，有意裁剪 `C1/C2/C0`、`J`、`K`、`Sf`（且不会误触发搜台）。

### 扩展 `@` 命令（严格对齐 [docs/xdr-protocol-compatibility.md](../../docs/xdr-protocol-compatibility.md)）

| 命令 | 示例 | 返回与说明 |
| --- | --- | --- |
| `@CAP` | `@CAP` | 5 行 `proto=1` 分段帧（`|` 分隔列表）+ `@CAP,END`（`http_port=0`、`rtp_fmt=none`、`feat=cw_narrow`、动态 `paths`/`iq_modes`/`sig_bw`/`iq_draft`）。USB TX 缓冲为 512 B，避免 ~393 B 突发截断。 |
| `@INFO` | `@INFO` | 动态运行态快照：`@INFO,band=<BAND>,mode=<demod>,freq=<hz>,bw=<hz>,sig=<off\|if\|iq>,fmt=<off\|real_if\|complex_iq>,draft=<0\|1>,stage=<n>` |
| `@DIAG` | `@DIAG` | 受 `TEF_ENABLE_DIAG` 门控（关闭时回 `@ERR,unsupported`）：输出 I2C 时钟/错误码/ISR、`PB6/PB7` 电平、总线扫描、TEF 状态与原始 ID、`det=V102\|V205`、`exp=AUTO`（或单芯片 `V102`/`V205`），以及 I2S/UAC2 实时音频统计。STM32 诊断子命令：`@DIAG,mem,<addr>` 读 DSP X 内存（addr 十六进制），回 `@DIAG,mem=<AAAA>:<WWWW>`；`@DIAG,mem,<addr>,<value>` 写单元（value 十进制，`0x` 前缀为十六进制），随后回显写入后读回值（同格式）；`@DIAG,memq` 单行输出连续 IQ 快照 `@DIAG,memq,1EE2=…,1EE4=…,1EF0=…,1EF1=…,mode=<off\|lowif12\|offset\|iq0\|mem>,armed=<0\|1>,slot=<AAAA>`。地址范围为 `tef_read_mem`/`tef_write_mem` 接受的 16 位 X 内存空间。 |
| `@BAND,<band>` | `@BAND,AIR`、`@BAND,FM`、`@BAND,SW`、`@BAND,MW` | 支持 `FM`（`64..108 MHz`）、`OIRT`（`65..74 MHz`）、`LW`、`MW`（兼容 `AM` 别名）、`SW`、`AIR`，返回 `@BAND,<NAME>,<freq_hz>`（`@SIG` 激活态回 `@ERR,state`）。 |
| `@MODE,<demod>` | `@MODE,usb`、`@MODE,lsb`、`@MODE,cw`、`@MODE,sam`、`@MODE,nfm`、`@MODE,wfm`、`@MODE,am` | 切换解调模式并按需重载 v3.0.0 DSP 补丁，返回 `@MODE,<demod>`（`@SIG` 激活时先安全退出；拒 `iq`/`disc`）。 |
| `@SIG,<mode>` | `@SIG,if`、`@SIG,if,12`、`@SIG,iq,offset8,12`、`@SIG,iq,mem`、`@SIG,off` | 唯一基带直出入口（48 kHz UAC2）。探测器式 `if`/`iq` 支持 AM 全范围（`5,000..32,766,000 Hz`，否则 `@ERR,band,iq_am_band_only`）。`@SIG,iq,mem` 为 V102/V205 连续内存 IQ，回显带 `tap=i2s_mem`、`bw=40000`、`draft=1`，无带宽参数；WFM/FM 回 `@ERR,band,iq_memory_not_fm`。`@SIG,disc` 与 `TEF_ENABLE_IQ=0` 统一回 `@ERR,unsupported`。退出或失败回滚恢复进入前解调/频率/带宽。 |
| `@TUNE,<hz>` | `@TUNE,7074000`、`@TUNE,118100000` | 全范围 Hz 精调（AM `5k..32.766M`、FM/VHF/UHF `46M..327.1M`、AIR `108M..327.1M`），返回 `@TUNE,<effective_hz>`（`@SIG` 激活态回 `@ERR,state`）。 |
| `@BW,<hz>` | `@BW,500`、`@BW,2400`、`@BW,114000` | 唯一带宽/滤波入口：`0`=auto，CW `<1000 Hz` 映射 `500 Hz` 窄带，WFM 匹配最近档位，AM 就近匹配 14 档自定义 FIR 滤波器 -> `@BW,<effective_hz>`（`@SIG` 激活态回 `@ERR,state`）。 |
| `@OPT,<key>,<val>` | `@OPT,ssb_agc,fast`、`@OPT,sam_side,usb` | 支持 `ssb_agc`（`slow\|fast`）与 `sam_side`（`both\|usb\|lsb`）；不支持的 key 返回 `@ERR,unsupported,<key>`。 |
