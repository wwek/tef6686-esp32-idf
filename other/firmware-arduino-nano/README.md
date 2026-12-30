# Arduino Nano 固件说明

本目录保存用于 Arduino Nano + TEF6686 模块的参考固件。它们不是主 ESP-IDF 固件路径，主要用于 TEF6686 模块验证、对照调试和临时烧录。
代码来源参考 https://www.hackster.io/mircemk/simple-tef6686-arduino-pc-am-fm-radio-receiver-227a38

![img](./f595898f-ca5f-4419-93af-b07092b8dbf7.jpg)

## 目录版本

| 目录                          | 说明                                                                        | 适用性                                 |
| ----------------------------- | --------------------------------------------------------------------------- | -------------------------------------- |
| `TEF6686-arduino-F8602/`      | Eustake / VoXiTPro 风格原始版本，使用 `TEF_INIT_V102_p224.h` 初始化。       | 保留原始基线，用于对照。               |
| `TEF6686-arduino-F8602-plus/` | 基于 F8602 的本项目验证版本，保留 XDR-GTK 换行兼容和 TEF6686 启动状态修复。 | 当前优先用于 old Arduino Nano 板验证。 |
| `TEF6686-arduino-F8605/`      | 与 F8602 主 sketch 基本一致，但使用 `TEF_INIT_V205_p512.h`。                | 用于 F8605 / V205 patch 对照。         |
| `TEF6686GTK102/`              | GTK102 风格单文件版本，DSP 初始化直接内嵌在 `.ino`。                        | 可作协议和初始化对照。                 |
| `TEF6686GTK102-pro/`          | GTK102 pro 变体。                                                           | 需要单独验证后再用于烧录。             |

## 当前推荐烧录版本

当前板子是 old Arduino Nano，优先烧录：

```sh
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old other/firmware-arduino-nano/TEF6686-arduino-F8602-plus
arduino-cli upload -p /dev/cu.usbserial-1120 --fqbn arduino:avr:nano:cpu=atmega328old other/firmware-arduino-nano/TEF6686-arduino-F8602-plus
```

如果串口号变化，先查看：

```sh
arduino-cli board list
```

## F8602 与 GTK102 的主要区别

- 两者当前都使用 `0x64` 作为 TEF6686 I2C 地址。
- 两者当前都使用 `9216 kHz` 晶振参考。
- 两者的调频命令主路径基本一致：
  - FM：`Set_Cmd(32, 1, 2, 1, REG_FREQ / 10)`
  - AM：`Set_Cmd(33, 1, 2, 1, REG_FREQ)`
- F8602 把 DSP patch 和参数放在 `TEF_INIT_V102_p224.h`，并提供 `INIT_SET1..4` 参数组。
- GTK102 把 DSP 初始化直接内嵌在 `.ino`，`Z` 命令主要切换 iMS / EQ 组合。
- F8602 的 `Z` 命令会切换整套参数组，包含 FM/AM softmute、highcut、level offset 等更多行为。
- F8602 的 `G` 命令按 IF/RF 增益语义处理；GTK102 的 `G` 命令主要调用 `Set_LevelOffset()`。

因此，如果主机端显示频点已切换，但实际不能正常解调，优先用 F8602 验证 TEF 模块、I2C、天线和音频路径。若 F8602 正常而 GTK102 不正常，问题更可能在 DSP 初始化参数或 `Z` / `G` 参数语义差异，而不是串口调频命令本身。

## F8602 与 F8605 的区别

`F8602` 和 `F8605` 的主 `.ino` 基本相同，实际代码差异只有 include 的初始化头文件：

```cpp
// F8602
#include "TEF_INIT_V102_p224.h"

// F8605
#include "TEF_INIT_V205_p512.h"
```

这意味着两者的串口协议、调频命令、扫描、音量、滤波、`Z` 参数组切换、`G` 增益语义基本一致。真正不同的是 TEF6686 DSP 初始化数据：

- `F8602` 使用 `V102 p224` patch。
- `F8605` 使用 `V205 p512` patch。
- 两者都保留 `9216 MHz` crystal reference。
- 两者都提供 `INIT_SET1..4`，用于 `Z0..Z3` 切换整套 FM/AM 参数。
- 两者的 `INIT_SET` 结构和大量后续参数相近，但 patch payload 不同，不能只看 `.ino` 判断兼容。

实际选择规则：

- 板上 TEF 芯片/模块标识或已知固件基线是 F8602 时，优先用 `TEF6686-arduino-F8602-plus/` 做当前项目验证；需要回到原始对照时再用 `TEF6686-arduino-F8602/`。
- 板上 TEF 芯片/模块标识或已知固件基线是 F8605 时，用 `TEF6686-arduino-F8605/`。
- 不确定模块版本时，优先使用当前已验证可编译、可上传的 `F8602-plus` 做基础验证；如果 I2C 正常但解调表现异常，再切换 `F8605` 对照。

## 验证记录

在本机已验证 F8602-plus old bootloader 编译和上传：

```sh
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old other/firmware-arduino-nano/TEF6686-arduino-F8602-plus
arduino-cli upload -p /dev/cu.usbserial-1120 --fqbn arduino:avr:nano:cpu=atmega328old other/firmware-arduino-nano/TEF6686-arduino-F8602-plus
```

编译结果：

- Sketch 使用约 `19088 bytes`
- 全局变量使用 `509 bytes`
- 上传端口：`/dev/cu.usbserial-1120`

### XDR-GTK 换行兼容

F8602 原始 sketch 在 `setup()` 阶段只接受严格的 `x\n` 启动握手。部分 Windows 或 macOS 串口工具会发送 `x\r\n` 或 `x\r`，旧代码会在收到 `\r` 后继续等待，导致上位机看起来无法进入 XDR 协议；Linux 工具常见默认发送 `\n`，所以可能表现为只在 Linux 正常。

当前 F8602-plus sketch 已改为接受 `x\n`、`x\r\n`、`x\r`，并在后续命令解析时忽略 `\r`。这属于应用层 XDR 协议兼容问题，不是 ATmega328PB bootloader 问题；更新 bootloader 只能改善上传/复位稳定性，不能修复已经运行后的串口换行解析。

### TEF6686 启动状态与电平返回

F8602 上电后如果 TEF6686 停在 `state=2`，`Get_Cmd(32, 128, ...)` 会返回 `0xFFFA` 这类无效质量状态。此时不能把后续字段当作真实电平处理，否则上位机会看到错误的信号强度。

当前 F8602-plus sketch 在初始化后显式发送 `Set_Cmd(64, 1, 1, 0)`，让 TEF6686 进入 FM operation mode。实测进入 `state=3` 后，FM quality 才返回有效字段。状态仍无效时，固件会把 XDR 状态推送中的电平、USN、WAM 输出为 `0,0,0`，避免把无效返回误显示成高电平。

本机当前板子验证：

```sh
arduino-cli upload -p /dev/cu.usbserial-1120 --fqbn arduino:avr:nano:cpu=atmega328old other/firmware-arduino-nano/TEF6686-arduino-F8602-plus
```

烧录后实测 `x\r\n` 和 `x\n` 都会返回 `OK`，随后开始输出 `S` / `P` / `R` 状态流。

## 注意事项

- old Arduino Nano 必须使用 `arduino:avr:nano:cpu=atmega328old`。
- 不要只根据串口回显判断 TEF 已正常解调；频点回显正常只说明命令路径基本可用。
- 如果更换 TEF 模块或晶振版本，需要重新确认初始化里的 crystal reference。
- 如果主机端会发送 `Z` 或 `G`，不同版本对这两个命令的语义不完全相同，需要按目标上位机行为选择固件。
