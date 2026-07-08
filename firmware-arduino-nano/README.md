# Arduino Nano 固件说明

本目录保存用于 Arduino Nano + TEF6686 模块的参考固件。它们不是主 ESP-IDF 固件路径，主要用于 TEF6686 模块验证、对照调试和临时烧录。

## 目录版本

| 目录 | 说明 | 适用性 |
| --- | --- | --- |
| `TEF6686-arduino-F8602/` | Eustake / VoXiTPro 风格版本，使用 `TEF_INIT_V102_p224.h` 初始化。 | 当前优先用于 old Arduino Nano 板验证。 |
| `TEF6686-arduino-F8605/` | 与 F8602 主 sketch 基本一致，但使用 `TEF_INIT_V205_p512.h`。 | 用于 F8605 / V205 patch 对照。 |
| `TEF6686GTK102/` | GTK102 风格单文件版本，DSP 初始化直接内嵌在 `.ino`。 | 可作协议和初始化对照。 |
| `TEF6686GTK102-pro/` | GTK102 pro 变体。 | 需要单独验证后再用于烧录。 |

## 当前推荐烧录版本

当前板子是 old Arduino Nano，优先烧录：

```sh
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686-arduino-F8602
arduino-cli upload -p /dev/cu.usbserial-1141130 --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686-arduino-F8602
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

- 板上 TEF 芯片/模块标识或已知固件基线是 F8602 时，用 `TEF6686-arduino-F8602/`。
- 板上 TEF 芯片/模块标识或已知固件基线是 F8605 时，用 `TEF6686-arduino-F8605/`。
- 不确定模块版本时，优先使用当前已验证可编译、可上传的 `F8602` 做基础验证；如果 I2C 正常但解调表现异常，再切换 `F8605` 对照。

## 验证记录

在本机已验证 F8602 old bootloader 编译和上传：

```sh
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686-arduino-F8602
arduino-cli upload -p /dev/cu.usbserial-1141130 --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686-arduino-F8602
```

编译结果：

- Sketch 使用 `19042 bytes`
- 全局变量使用 `503 bytes`
- 上传端口：`/dev/cu.usbserial-1141130`

## 注意事项

- old Arduino Nano 必须使用 `arduino:avr:nano:cpu=atmega328old`。
- 不要只根据串口回显判断 TEF 已正常解调；频点回显正常只说明命令路径基本可用。
- 如果更换 TEF 模块或晶振版本，需要重新确认初始化里的 crystal reference。
- 如果主机端会发送 `Z` 或 `G`，不同版本对这两个命令的语义不完全相同，需要按目标上位机行为选择固件。
