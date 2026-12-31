# Arduino Nano 固件说明 (`tef6686-nano-xdr`)

[English](./README.md) | 简体中文

本目录保存用于 Arduino Nano (ATmega328P) + NXP TEF6686 模块的参考固件。它不是主 ESP-IDF 固件路径，主要用于 TEF6686 模块基础验证、XDR-GTK / `fm-dx-webserver` 对照调试和临时烧录。

上游代码来源参考：<https://www.hackster.io/mircemk/simple-tef6686-arduino-pc-am-fm-radio-receiver-227a38>

![Arduino Nano + TEF6686 接线参考图](./wiring-nano-tef6686.jpg)

---

## 目录结构（单一权威源码）

原有 5 个分散目录（`TEF6686-arduino-F8602/`、`TEF6686-arduino-F8602-plus/`、`TEF6686-arduino-F8605/`、`TEF6686GTK102/`、`TEF6686GTK102-pro/`）已整合收敛为单一权威目录 **`tef6686-nano-xdr/`**（历史对照版本均可在 Git 历史中查阅）：

```text
other/firmware-arduino-nano/
├── README.md                        # 英文主说明文档
├── README.zh.md                     # 简体中文说明文档
├── wiring-nano-tef6686.jpg          # Nano + TEF6686 接线参考图
└── tef6686-nano-xdr/
    ├── tef6686-nano-xdr.ino         # 统一主程序（以实板验证的 F8602-plus 为主干）
    ├── config.h                     # 编译期宏开关配置（Patch / 晶振 / G&Z 协议模式 / I2S）
    ├── tef_patch_v102.h             # V102 p224 (F8602) 裸补丁 + LUT（去除 520 B I2C 帧头冗余）
    ├── tef_patch_v205.h             # V205 p512 (F8605) 裸补丁 + LUT（去除 492 B I2C 帧头冗余）
    └── tef_init_presets.h           # 唯一共享的 INIT_SET1..4 与 AMFilterMap / FMFilterMap
```

---

## `config.h` 宏开关说明

所有开关均可在 [`tef6686-nano-xdr/config.h`](./tef6686-nano-xdr/config.h) 中直接修改，也可通过 `arduino-cli` 的 `--build-property "compiler.cpp.extra_flags=..."` 在命令行覆盖而无需改动源码：

| 宏名称 | 默认值 | 可选值 | 说明 |
| --- | --- | --- | --- |
| `TEF_PATCH_V102` / `TEF_PATCH_V205` | `TEF_PATCH_V102=1` | 二选一 | `TEF_PATCH_V102` 对应 F8602 / V102 p224（已实板验证默认基线）；`TEF_PATCH_V205` 对应 F8605 / V205 p512。 |
| `TEF_XTAL_KHZ` | `9216UL` | `9216UL` / `4000UL` / `12000UL` 等 | TEF6686 参考晶振频率（单位 kHz），默认 `9216`；另有 `TEF_XTAL_TYPE`（`0`=晶振默认，`1`=外部时钟输入）。 |
| `TEF_G_CMD_MODE` | `0` (`TEF_G_CMD_MODE_IF_RF`) | `0` / `1` | `0`（F8602-plus / 经典 TEF-GTK 模式）：`G<rf><if>` 控制 IF+/RF+ 增益偏移，`Z0..Z3` 切换 `INIT_SET1..4` 参数组。<br>`1`（`TEF_G_CMD_MODE_EQ_IMS`，`fm-dx-webserver` / canonical 模式）：`G<eq><ims>` 控制 cEQ (0x16) 与 iMS (0x14)，`Z0..Z3` 为单 SMA 天线协议占位（仅回显，且自动裁剪 `INIT_SET2..4` 节省 Flash）。 |
| `ENABLE_I2S_OUT` | `0` | `0` / `1` | 是否在初始化后启用 TEF6686 `IIS_SD_1` I2S 主机数字音频输出（16-bit I2S，48 kHz）。默认关闭，避免纯模拟输出 Nano 板驱动空悬 I2S 引脚。 |

---

## 编译与烧录命令

老版 Arduino Nano（ATmega328P old bootloader）使用 `--fqbn arduino:avr:nano:cpu=atmega328old`：

```sh
# 1. 默认变体：V102 (F8602) + 9216 kHz + 经典 IF/RF 模式（等价原 F8602-plus）
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  other/firmware-arduino-nano/tef6686-nano-xdr

# 2. V205 变体：V205 (F8605) + 9216 kHz（等价原 F8605 升级）
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  --build-property "compiler.cpp.extra_flags=-DTEF_PATCH_V205=1" \
  other/firmware-arduino-nano/tef6686-nano-xdr

# 3. fm-dx-webserver + I2S 变体：V102 + 9216 kHz + I2S 输出 + G<eq><ims>/Z 占位模式
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  --build-property "compiler.cpp.extra_flags=-DENABLE_I2S_OUT=1 -DTEF_G_CMD_MODE=1" \
  other/firmware-arduino-nano/tef6686-nano-xdr
```

烧录到板子（先用 `arduino-cli board list` 确认实际串口号）：

```sh
arduino-cli upload -p <serial_port> --fqbn arduino:avr:nano:cpu=atmega328old \
  other/firmware-arduino-nano/tef6686-nano-xdr
```

---

## 整合变更与已修复的 `GTK102-pro` 缺陷

本次整合以已实板验证的 `TEF6686-arduino-F8602-plus` 为主干，保留其全部板级修复：

- **XDR 换行兼容**：启动握手接受 `x\n`、`x\r\n`、`x\r`，后续命令解析忽略 `\r`（兼容 Linux / macOS / Windows 串口工具）。
- **TEF6686 启动状态修复**：初始化后显式执行 `APPL_Set_OperationMode(0)` 进入 FM active (`state=3`)；FM quality 按 6 个 word 读取，遇无效状态 `0xFFFA` 输出 `0,0,0` 避免误报高电平。
- **FMDX 扫描兼容**：支持 `Sa`/`Sb`/`Sc`/`Sf`/`Sw`/`Sz`/`H`/`J`/`K`，扫描可被串口新命令中断并恢复原频点与滤波设置。
- **显式加载 `INIT_SET1`**：剥离裸补丁后在 `tef_boot_init()` 末尾显式下发 `INIT_SET1`（含 DAC L/R 音频路由），彻底消除原版 `DSP_INIT` 缺少 `0x00` 终止符而依赖链接器数组紧邻排布的隐患。

同时择优吸收了原 `GTK102-pro` 的实用增强：

- `I<ms>` 动态调整信号质量状态推送间隔（默认 `66 ms`）。
- `E`（查询最近一次 I2C 写错误码与读取字节数）与 `e`（7-bit I2C 总线地址扫描）诊断命令，并启用 `Wire.setWireTimeout(10000, true)` 防总线锁死。
- `G<eq><ims>` 与 `Z` 天线占位作为可选协议模式（`TEF_G_CMD_MODE=1`）。
- `ENABLE_I2S_OUT` 可选 I2S 主机数字音频输出开关。

并**严格剔除/修复**了原 `GTK102-pro` 中的 4 个已知缺陷：

1. **晶振默认错误**：原 `GTK102-pro` 默认误设为 `4000 kHz`，现严格保持默认 `9216 kHz`（`TEF_XTAL_KHZ=9216UL`）。
2. **带宽类型溢出与单位错 10 倍**：原 `GTK102-pro` 用 `uint16_t` 存 `scan_bandwidth_hz`（超过 65535 Hz 截断）且把 Hz 除以 `1000`，现严格保持 `uint32_t` 并按 TEF API 要求的 **`0.1 kHz`（`/ 100`）** 匹配查表。
3. **自适应滤波负索引越界**：原 `GTK102-pro` 在 `current_filter == -1` 时直接下标读取 `FMFilterMap`/`AMFilterMap` 导致 PROGMEM 越界，现所有路径统一走边界校验封装函数。
4. **运行时 `x` 回包拼写错误**：原 `GTK102-pro` 运行时收到 `x` 误回 `"OB"`，现保持正确回包 `"OK"`。

---

## 编译体积验证记录（`arduino:avr:nano:cpu=atmega328old`）

以下为 `arduino-cli`（`--warnings all`，零警告）实测编译体积，与整合前实板基线 `F8602-plus`（`19,756 B` Flash / `517 B` RAM）对比：

| 构建变体 | Flash 占用（上限 30,720 B） | RAM 占用（上限 2,048 B） | 验证状态 |
| --- | --- | --- | --- |
| 原基线 `F8602-plus`（历史参考） | `19,756 B` (64%) | `517 B` (25%) | 已实板验证（历史基线） |
| 变体 1：默认 V102 + 9216 kHz（F8602-plus 等价） | `19,842 B` (64%) | `520 B` (25%) | 编译通过（零警告）；待实板复测 |
| 变体 2：V205 + 9216 kHz（F8605 升级等价） | `19,498 B` (63%) | `520 B` (25%) | 编译通过（零警告）；待实板验证 |
| 变体 3：V102 + 9216 kHz + `ENABLE_I2S_OUT=1` + `TEF_G_CMD_MODE=1` | `18,134 B` (59%) | `516 B` (25%) | 编译通过（零警告）；待实板验证 |

> 注：裸补丁去帧头为 V102 节省 520 B、为 V205 节省 492 B Flash，基本抵消了新增 `I`/`E`/`e` 及 I2C 超时逻辑的体积；在 `TEF_G_CMD_MODE=1` 下还会自动裁掉未使用的 `INIT_SET2..4`，总 Flash 反而比原基线再省 1,622 B。

---

## 注意事项

- 老版 Arduino Nano 必须使用 `arduino:avr:nano:cpu=atmega328old`。
- 不要只根据串口频点回显判断 TEF 已正常解调；若 I2C 正常但无信号/无法解调，请核对 `TEF_XTAL_KHZ`（模块晶振频率）与 `TEF_PATCH_V102` / `TEF_PATCH_V205` 芯片版本，也可用 `e` / `E` 命令检查 I2C 通信状态。
- 如果上位机是 `fm-dx-webserver` 且会发送 `G00..G11` 控制 cEQ/iMS，请在编译时设置 `TEF_G_CMD_MODE=1`。
