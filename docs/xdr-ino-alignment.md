# XDR 协议对齐与参考固件修正记录

本文档记录一次围绕原 `other/firmware-arduino-nano/TEF6686GTK102/TEF6686GTK102.ino` 参考固件与当前 ESP-IDF 固件
的 XDR 协议对齐工作:核对 `.ino` 缺失/偏离的命令、纠正语义错位、并在当前固件补齐
长期缺失的 RSSI level offset 调用。

> 注:原有多个 Arduino Nano 参考目录曾收敛至 `other/firmware-arduino-nano/tef6686-nano-xdr/`,
> 现已归档于 Git 历史中;`other/` 现统一收拢为唯一一套 STM32F072C8T6 + TEF6686 独立固件
> `other/firmware-tef6686-stm32/`(默认采用本文所述的现代 `fm-dx-webserver` / `TEFDeck` 协议语义:
> `G<eq><ims>` 与 `Z0..Z3` 单 SMA 天线占位回显)。

权威基线为 `.local/FM-DX-Tuner`(协议作者 Konrad Kosmatka 的原始实现),客户端兼容目标
以 `fm-dx-webserver` 为主。

## 基线裁定原则

- 协议语义以 `.local/FM-DX-Tuner/src/Protocol.h` 和 `Controllers/Tuner/Tuner.cpp` 注册表为准。
- 客户端实际行为以 `fm-dx-webserver` 为主、`xdr-gtk` 为辅。
- 当 `.local/FM-DX-Tuner` 与 `xdr-gtk` 原始语义冲突时,优先对齐 `fm-dx-webserver` 的真实用法。
- `level offset`(TEF cmd 39)在 canonical 中是**编译期常量**,不属于 XDR 协议面。

## 当前 ESP-IDF 固件改动

### 1. RSSI level offset 公式修正

`components/tef6686/tef6686.c`:

- `tef6686_set_offset`: `(int)(offset * 10 - 70)` → `(int)(offset * 10)`
- `tef6686_set_am_offset`: 同上

原因:canonical(`Lithio.hpp`)的公式是 `offset * 10`,无 `-70`。原函数的 `-70` 没有注释、
没有调用者(改前是死代码)、且 `int8_t` 减常量存在溢出风险,判定为 bug。

### 2. 启动时下发 level offset

`main/main.c` 的 TEF 初始化序列(deemphasis 之后)新增:

```c
err = tef6686_set_offset(0);      // FM
err = tef6686_set_am_offset(0);   // AM
```

原因:这两个函数改前从未被调用,TEF6686 一直用上电默认 offset。本设备使用汽车级
TEF6686 模组,SMA 直连模组天线输入脚,无前置放大器与额外匹配网络损耗,因此 FM/AM
offset 均为 0 dB。canonical 默认的 FM -7.5 dB 是 STM32 DIY 板的实测值,不适用于本硬件。

> 注意:offset=0 是基于硬件拓扑的推断。若上板后 RSSI 读数与已知信号源偏差明显,
> 需按实测重新校准该值。

### 验证

`idf.py build` 通过(`Project build complete`,0 errors)。

## `.ino` 参考固件改动

### 命令补齐(对齐 canonical / fm-dx-webserver)

| 命令 | 分类 | 语义来源 | 说明 |
| --- | --- | --- | --- |
| `W<Hz>` | P0 | `Tuner.cpp:362` cbBandwidth | 带宽设置,输入 Hz,内部转 kHz;`W0`=自适应。FM/AM 分派 |
| `I<ms>` | P0 | `Tuner.cpp:441` cbQuality | quality 状态推送间隔,替换固定的 `TIMER_INTERVAL` |
| `H<0\|1\|else>` | P1 | `TEF6686_ESP32/comms.cpp:557` | 自动静噪;0 关、1 开、其他值 toggle |
| `Sw<Hz>` | P1 | `Tuner.cpp:484` | 扫描带宽,Hz 单位,扫描开始时应用、结束恢复 |
| `J<0\|1>` | P2 | `TEF6686_ESP32/comms.cpp:600` | DX 扫描标志 |
| `K<0-30>` | P2 | `TEF6686_ESP32/comms.cpp:608` | 扫描保持时间 |
| `Sz<0-3>` | P2 | `Tuner.cpp:488`(canonical TODO) | 扫描天线占位,静默接受 |

### 语义纠正

#### `G`:level offset → cEQ/iMS 两位打包

- 改前:`G<RF1><RF2>` 调 `Set_LevelOffset` → TEF cmd 39(level offset),非 canonical 用法。
- 改后:`G<eq><ims>`(如 `G00`/`G01`/`G10`/`G11`),调 `FM_Set_MphSuppression`(0x14)与
  `FM_Set_ChannelEqualizer`(0x16)。
- 依据:`fm-dx-webserver` 实际发 `G00..G11` 表示 cEQ/iMS 组合(`server/index.js:529`)。
- 删除 `Set_LevelOffset` 函数;level offset 回归 canonical 做法(编译期常量,不进协议面)。

#### `Z` / `Sz`:EQ/iMS 预设 → 天线回显占位

- 改前:`Z0..Z3` 调 `INIT_1..4`(cEQ/iMS 四组合),与 `G` 完全重复,且偏离 `Z`=ANTENNA 的协议语义。
- 改后:`Z<0-3>` 仅回显,不做硬件动作。
- 依据:
  - `Protocol.h` 定义 `Z`=ANTENNA;`xdr-gtk` 的 Ant A/B/C/D 按钮发 `Z0..Z3`(`ui-tuner-set.c:105`)。
  - 本 `.ino` 硬件为单 SMA 直连模组,无可电控切换的多路天线。
  - EQ/iMS 控制完全交给 `G`,职责单一。
- 删除 `INIT_1..4` 数组定义(改后无引用)。

### I2S 数字音频输出

`AUDIO_Set_Dig_IO`(`Set_Cmd(48, 22, ...)`)的 format 参数 `32` → `16`,对齐当前 ESP-IDF 固件
(`components/tef6686/tef6686.c:641`)。其余参数(signal=33, mode=2, operation=256, samplerate=4800)
原本一致。

> format 是硬件相关位宽/格式选择。若上板无声音或音质异常,需按 I2S 接收端实际期望回退。

## 客户端兼容矩阵(改后)

| 客户端命令 | `.ino`(改后) | 当前固件 | fm-dx-webserver 是否使用 |
| --- | --- | --- | --- |
| `G00/G01/G10/G11` | 设 cEQ/iMS | 设 cEQ/iMS | 是 |
| `Z0..Z3` | 回显占位 | GPIO 切天线 | 是(天线) |
| `W` / `I` / `H` / `Sw` / `J` / `K` / `Sz` | 已实装 | 已实装 | 是 |

## 待验证项

- `.ino` 无法在本仓库(ESP-IDF 工具链)编译,需在 Arduino IDE 编译验证。
- 当前固件 level offset 公式与取值需上板对比 RSSI 读数确认。
- `.ino` 的 I2S format=16 需上板确认音频输出正常。
