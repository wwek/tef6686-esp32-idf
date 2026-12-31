# 多板级固件与屏幕 UI 四层解耦架构设计

[English](ARCHITECTURE.md) | **简体中文**

本文档阐述 `tef6686-esp32-idf` 的 **4 层解耦架构**，用于以同一套原生 ESP-IDF 核心代码同时支撑 **无头 USB/网络调谐器**（`headless_esp32s3`）与 **带屏带旋钮便携/桌面收音机**（`pe5pvb_esp32_ili9341` 及后续扩展板级）——零 Arduino 依赖，无头板级零 UI 体积开销。

---

## 1. 设计原则与单向依赖铁律

- **严格单向依赖（绝不反向依赖）**：上层展示与交互可以依赖下层无线电核心与板级 HAL；**Layer 1（Radio Core）严禁 `#include` 或依赖任何 UI、屏幕、编码器/按键代码**。
- **唯一状态真相源（Single Source of Truth）**：本地物理操作（旋钮、按键、触摸）与远程协议（`USB CDC`、`XDR-TCP` / `TEFDeck`、`BLE SPP`、`HTTP Web UI`）全部通过 `app_settings_*` / `tuner_controller_*` 修改状态并读取一致性快照，天然保证双控实时同步、零脑裂、零死锁。
- **无头零开销编译隔离**：当 `CONFIG_TEF_UI_ENABLED=n`（所有无头板级）时，CMake 层彻底排除 Layer 2–4 的 UI 源文件及 `esp_lcd`/`esp_adc` 组件依赖（编入目标文件数为 `0`）。
- **核心算法 Host 可单测**：编码器防抖/加速、按键短长按状态机、锂电池曲线滤波、NVS 配置校验、RDS 解码与行带渲染缓冲均以纯 C 编写，不依赖 ESP-IDF 头文件，可直接在主机 `cc -Wall -Wextra -Werror` 编译验证。

```
+---------------------------------------------------------------------------------+
|  Layer 4: 分辨率布局模板（Screen Profile / Layout Templates）                     |
|  - 维护少量分辨率模板：320x240 彩屏 / 240x240 方屏 / 128x64 单色 OLED             |
|  - 只负责坐标网格、字号、配色与信息密度取舍，不写任何射频或协议业务                 |
+----------------------------------------+----------------------------------------+
                                         | 调用通用组件与状态快照
                                         v
+---------------------------------------------------------------------------------+
|  Layer 3: 通用 UI 逻辑与无线电组件（跨板级复用，纯 C 硬件无关）                     |
|  - 视图与状态机：主界面 / 记忆频道 / 本地频谱 / 设置菜单 / Seek / 收藏存取         |
|  - 通用无线电组件：大号频率 / 分段 S-Meter / WAM / USN / DEV / RDS / 频谱柱图      |
|  - 基础逻辑模块：ui_gfx、ui_input_logic、ui_storage（独立 "board_ui" NVS 空间）    |
+----------------------------------------+----------------------------------------+
                                         | 通过 HAL 与核心 API 读写
                  +----------------------+----------------------+
                  v                                             v
+-------------------------------------------+   +---------------------------------+
|  Layer 2: 板级 BSP 与外设 HAL              |   |  Layer 1: Radio Core（无线电核心）|
|  - boards/<board_id>/（cmake、defaults）   |   |  - tef6686 I2C & V102/V205 补丁 |
|  - main/board_config.h 能力门控与引脚映射  |   |  - tuner_controller（线程安全）  |
|  - 屏幕驱动：ILI9341 / ST7789 / OLED       |   |  - rds_decoder / tuner_spectrum |
|    （原生 esp_lcd + 乒乓双缓冲 DMA 同步）   |   |  - XDR-GTK / V3 @ / Web / TCP   |
|  - 输入抽象：编码器 / 按键 / 触摸 ->        |   |  - Wi-Fi / USB CDC+UAC / BLE    |
|    统一逻辑输入事件（UI_EVT_*）            |   |  - app_settings（NVS v1 冻结）   |
|  - 电源外设：电池 ADC / 背光 PWM / 静音脚   |   |  *** 100% 与 UI 完全解耦 ***     |
+-------------------------------------------+   +---------------------------------+
```

> **红线边界**：依赖箭头**永远不可**从 Layer 1 指向上层的 UI、屏幕驱动或输入模块。

---

## 2. 四层职责与边界详述

### Layer 1：Radio Core（无线电核心，100% 与 UI 解耦）

| 职责 | 对应模块 |
| --- | --- |
| TEF668x 芯片与 DSP 驱动 | `components/tef6686/`（`tef6686.c`、V102/V205/IQ/FMSI 补丁、晶振 NVS） |
| 统一收音前端控制器 | `components/tuner_frontend/tuner_controller.*`、`rds_decoder.*`、`tuner_spectrum.*`、`cw_decoder.*` |
| 数字音频流水线（带 I2S 板级） | `components/tuner_frontend/audio.*`、`audio_profile.*`、`audio_fanout.*`、`net_audio.*`、`rtsp_audio.*` |
| 远程控制协议与配置持久化 | `main/app_settings.*`、`main/xdr_core.*`、`main/xdr_usb.*`、`main/xdr_tcp.*`、`main/xdr_ble.*`、`main/wifi_manager.*`、`main/web_server.*` |

**约束契约**：
- 独占 I2C 总线互斥锁、调谐状态快照（`tuner_controller_get_state()`、`tuner_controller_get_rds_state()`）、自动寻台/频谱扫描生命周期以及 `tuner_cfg` / `tuner_ext` NVS 命名空间。
- 向上提供统一、线程安全的 C API，USB CDC、XDR-TCP（`TEFDeck`）、HTTP Web UI 与可选本地 UI 均等价调用。
- 必须确保在 `CONFIG_TEF_UI_ENABLED=n` 下独立编译运行且通过全部协议与 NVS 回归检查。

### Layer 2：Board BSP & HAL（板级支持包与外设硬件抽象）

| 职责 | 当前实现与目标抽象 |
| --- | --- |
| 板级构建与参数矩阵 | `boards/<board_id>/{board.cmake, sdkconfig.defaults, partitions-*.csv}`、顶层 `CMakeLists.txt`（`-DBOARD=<id>`）、`scripts/build_board.sh` |
| 能力门控与引脚映射 | `main/board_config.h`（`BOARD_HAS_USB_OTG`、`BOARD_HAS_I2S_AUDIO`、`BOARD_HAS_UI`、`BOARD_HAS_BLE`、外设 GPIO 宏）+ `main/Kconfig.projbuild` |
| 屏幕面板驱动 | 原生 `esp_lcd` SPI/I2C 驱动（已落地 `main/ui/ui_display_ili9341.c` 与 `main/ui/ui_display_st7789.c`；后续可扩展 `SSD1306/SH1106` OLED），内置 `on_color_trans_done` 信号量同步与乒乓双缓冲 |
| 输入硬件 -> 逻辑事件映射 | 旋转编码器（`IRAM_ATTR` 中断 + `gpio_ll_get_level` 寄存器直读 + `DRAM_ATTR` 格雷码查表）、独立 GPIO 按键，以及后续 I2C 键盘/触摸屏，统一归一化为逻辑事件（`UI_EVT_TUNE_DELTA`、`UI_EVT_NAV_DELTA`、`UI_EVT_CONFIRM`、`UI_EVT_BACK`、`UI_EVT_BAND`、`UI_EVT_BW`、`UI_EVT_MODE`、`UI_EVT_MUTE`、`UI_EVT_SEEK`） |
| 电源与辅助外设 | 电池分压 ADC（`esp_adc/adc_oneshot` + 校准）、背光 LEDC PWM、硬件功放静音/待机 GPIO |

**约束契约**：
- 向上完全屏蔽芯片差异（`ESP32` vs `ESP32-S3`）、SPI/I2C 控制器编号、GPIO 直连 vs I2C 扩展键盘、屏幕初始化寄存器序列。
- 所有外设 ISR 必须严格满足 IRAM/DRAM 安全（严禁访问 Flash Cache），确保 NVS 写入擦除期间旋钮/按键操作绝不触发 Panic。

### Layer 3：Common UI Logic & Radio Widgets（通用 UI 逻辑与无线电组件）

| 职责 | 当前模块 |
| --- | --- |
| 视图与交互状态机 | `main/ui/ui_app.c`（主界面 `UI_VIEW_MAIN`、记忆频道 `UI_VIEW_PRESETS`、频谱扫描 `UI_VIEW_SPECTRUM`、设置菜单 `UI_VIEW_MENU` 及双控快照同步） |
| 纯 C 输入与电池算法 | `main/ui/ui_input_logic.*`（四倍频防抖、1x/2x/5x 速度加速、25 ms/650 ms 短长按状态机、锂电池非线性放电曲线与滑动滤波） |
| 纯 C 无线电仪表与行带渲染器 | `main/ui/ui_gfx.*`（自动裁切行带缓冲渲染、5×7 字体、大号 7 段精密频率数字、分段 S-Meter/WAM/USN/DEV 仪表条、徽章、电池图标） |
| UI 专属 NVS 存储 | `main/ui/ui_storage.*`（独立 `"board_ui"` 命名空间保存背光、旋转、步进及 16 槽收藏台，零触碰 `tuner_cfg`） |

**约束契约**：
- 仅消费逻辑输入事件与 Layer 1 状态快照；所有控制动作只调用 Layer 1 的 `app_settings_*` / `tuner_controller_*` / `tuner_spectrum_*` / `wifi_manager_*` / `xdr_tcp_*`。
- 严禁直接操作 GPIO、SPI、I2C 或任何屏幕控制寄存器。

### Layer 4：Screen Profile / 分辨率布局模板

不为每块市面衍生板单独重写一套 UI，而是收敛为 **少量分辨率布局模板（Screen Profile）**，新板级只需绑定对应模板：

| 分辨率模板 | 尺寸与色彩 | 典型板级 | 布局策略 |
| --- | --- | --- | --- |
| `SCREEN_PROFILE_320x240_RGB565` | 320×240 横屏彩屏 | `display_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666`、`attaky` | 完整精密仪器布局：顶部状态栏、大号 7 段频率+DSP 标志、24 段 S-Meter + WAM/USN/DEV 行、完整 RDS 卡片（PI/PS/PTY/TP/TA/MS/AF/RT 滚动）、8 行记忆/菜单列表、300 px 实时频谱 |
| `SCREEN_PROFILE_240x240_RGB565` *（规划中）* | 240×240 方屏彩屏 | 紧凑 ST7789 便携机 | 精简双行仪表 + 紧凑 RDS 滚动条；6 行菜单/记忆列表 |
| `SCREEN_PROFILE_128x64_MONO` *（规划中）* | 128×64 单色 OLED | 极简 SSD1306/SH1106 桌面调谐器 | 高对比主频率 + PS/PI + 紧凑条形 S-Meter；单列 4 行菜单 |

**约束契约**：
- 布局模板只定义像素坐标、字号、条带高度与色板，**绝不**写入任何频段范围、步进规则、Seek 或协议状态逻辑。

---

## 3. 当前代码解耦现状与演进路线（诚实对照）

当前代码已在 `headless_esp32s3`、`display_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666` 与 `attaky` 五块板级上完整落地 4 层解耦结构；所有板级目前均处于 **早期开发与实验验证阶段（Early Preview / Experimental）**，等待更多真机实板验证反馈：

| 层级 | 当前状态 | 已落地的解耦事实 | 后续演进方向 |
| --- | --- | --- | --- |
| **Layer 1：Radio Core** | **已完全解耦（100%）** | 零 UI 头文件引用、`headless_esp32s3` 编入 `0` 个 UI 目标文件、`tuner_controller` 线程安全、提供共享 I2C 总线互斥原语（`tef6686_i2c_*`）、`xdr_tcp` 无 PSRAM 自动回退、无 I2S 板级 HTTP 501 门控与 `@CAP`（`i2s=0\|1`）能力透出 | 持续由多板级构建与 `test_nvs_guard.py` / `test_xdr_compat.py` 守护 |
| **Layer 2：Board BSP & HAL** | **已落地 5 块板级（`headless_esp32s3`、`display_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666`、`attaky`）** | `boards/<id>/`、`board_config.h`、`board_rtc.*` + 纯 C `board_rtc_codec.*`（共享 I2C 自动探测 `PCF8563@0x51`/`DS3231@0x68`/`RX8010SJ@0x32` 与 SNTP/RDS-CT 双向校时）、`scripts/build_board.sh`、面板无关 `ui_display_ops_t`（`ui_display.h`）+ ILI9341 与 ST7789 乒乓双缓冲 DMA/休眠唤醒/反色/功放静音、语义化 `ui_action_t`/`ui_input_ops_t`（`ui_action.h`）、IRAM 安全编码器 ISR + 实体按键（含 `display_esp32s3` 6 按键+EC11）+ 电池 ADC + DP-666 PCA9555 I2C 数字键盘 + Attaky AW9523/FT6636 | 新增 `ui_display_ssd1306.c` 及 `dp666` 可选 XPT2046 触摸适配 |
| **Layer 3：Common UI Logic** | **已完全解耦（100% 纯 C，全 Host 单测）** | `ui_presenter.*`、`ui_input_logic.*`、`ui_gfx.*`、`ui_storage.*` 零 ESP-IDF/面板依赖，`display_esp32s3`、`pe5pvb_esp32_ili9341`、`dp666` 与 `attaky` 100% 共享同一套逻辑（音量快捷模式、自动息屏防误触唤醒、直接数字键频率解析、收藏台、频谱、设置菜单） | 后续新增 DX 工具（AF 列表、RDS2/RT+）直接在 Layer 3 沉淀，所有带屏板级同步受益 |
| **Layer 4：Screen Profile** | **已完全解耦（`320×240` 独立模板）** | `ui_layout.h` + `ui_layout_320x240.c` 收敛全部 320×240 像素坐标与配色；`ui_app.c` 为轻量面板无关 FreeRTOS 胶水任务 | 后续按 `CONFIG_TEF_UI_LAYOUT_*` 扩展 `ui_layout_240x240.c` / `ui_layout_128x64.c` |

---

## 4. 新增一块新板级 / 新屏幕指南（How to Add a New Board）

### 场景 A：新增一块复用现有屏幕与布局的板级（例如新的 ESP32 / ESP32-S3 + ILI9341 320×240 板）

只需 **4 步**，**零修改** Layer 1 Radio Core 与 Layer 3 UI 逻辑：

1. **新增板级配置目录 `boards/<new_board_id>/`**：
   - `board.cmake`：声明 `IDF_TARGET`（`esp32` 或 `esp32s3`）、`TEF_BOARD_ID`、`TEF_BOARD_HAS_USB_OTG`、`TEF_BOARD_HAS_UI`。
   - `sdkconfig.defaults`：开启 `CONFIG_TEF_BOARD_<NEW_BOARD>=y`、`CONFIG_TEF_UI_ENABLED=y/n`，配置 Flash 大小/模式、分区表、I2C 及屏幕/旋钮/按键/电池引脚。
   - 若 Flash 容量不同于现有 4 MB / 8 MB / 16 MB 布局，附带专属 `partitions-*.csv`。
2. **注册 Kconfig 选项与能力门控**：
   - 在 `main/Kconfig.projbuild` 添加 `config TEF_BOARD_<NEW_BOARD>`。
   - 在 `main/board_config.h` 补充该板级的 `BOARD_ID_STR`、`BOARD_DISPLAY_NAME` 及 `BOARD_HAS_*` 能力宏。
3. **编译与回归验证**：
   ```bash
   ./scripts/build_board.sh <new_board_id>
   python3 scripts/test_nvs_guard.py --check
   python3 scripts/test_xdr_compat.py
   ```
4. **同步文档清单**：
   - 在 `README.md` 与 `README_zh.md` 的「Hardware Board Support Matrix（板级硬件适配清单）」追加一行，实板验证完成前诚实标注 `验证阶段 · 待实板测试`。

### 场景 B：新增一种屏幕面板驱动（如 ST7789 / SSD1306 OLED）或新型输入（如 I2C 键盘 / 触摸）

1. 在 Layer 2 新增原生 `esp_lcd` 面板驱动 `main/ui/ui_display_<panel>.c`，实现统一的 `ui_display_init` / `ui_display_flush_band` / `ui_display_wait_done` / `ui_display_set_rotation` / `ui_display_set_backlight` 接口。
2. 在 Layer 2 新增输入适配器 `main/ui/ui_input_<type>.c`，将物理按键、I2C 矩阵或触摸手势统一映射为 Layer 3 消费的逻辑输入事件。
3. 若新屏幕分辨率不是 `320×240`，在 Layer 4 新增对应布局文件 `ui_layout_<w>x<h>.c`，复用 `ui_gfx.*` 与 `ui_app` 视图状态——**绝不**复制任何调谐、RDS 解码或 NVS 存储逻辑。
4. 在 `scripts/test_board_ui.c` 中补充新输入映射或新分辨率裁切边界的 Host 侧单元测试。

### 零硬件主机端 UI 像素预览工具

得益于 Layer 3 与 Layer 4 纯 C、零 ESP-IDF 依赖的架构，无需开发板、无需烧录，也无需安装任何第三方 Python 包，即可直接编译仓库真实的 `main/ui/*.c` 在主机端一键输出 5 张 3× 锐利分屏图与 1 张总览图 `dp666_ui_overview.png`：

```bash
python3 scripts/render_ui_preview.py --out-dir /tmp/dp666_ui_preview
```

> 生成的 `.png` 预览图仅供本地视觉核验，请勿提交进 Git 仓库。

---

## 5. `DISC` / `IQ` 双路音频同时输出（模拟 L/R DAC + 数字 I2S）

`components/tef6686/tef6686_audio_route.{h,c}` 定义了 `DISC`、`lowif12`、`IQ`（`stereo_offset` / `zero_if`）及正常 `AF` 模式的单源音频路由策略：

- **双路并发输出**：在 TEF6686 硅片上（NXP 官方手册 Rev 1.6 Sections 3.33–3.35），模拟 L/R DAC（`AUDIO_SET_OUTPUT_SRC(signal=128, source=224)`）与数字 `IIS_SD_1` 输出（`AUDIO_SET_OUTPUT_SRC(signal=33, source=224)` + `AUDIO_SET_DIG_IO(signal=33, mode=2, format=16, operation=256, rate)`）共享同一上游 DSP 音频处理器总线（V102 为 `X[0751]/X[0752]`，V205 为 `X[18FC]/X[18FD]`）。进入 `DISC` / `lowif12` / `IQ` 时两路均保持开启且取消 TEF 芯片内部静音（0 dB），绝不互斥关断另一路。
- **无 I2S 板级安全保护**：在 `BOARD_HAS_I2S_AUDIO=0` 的板级（`dp666`、`pe5pvb_esp32_ili9341`、`attaky`）上 `s_i2s_output_rate` 为 `0`，且已将 `AUDIO_SET_DIG_IO` 移出无条件执行的 `s_init_tab`；因此不会发送任何 `signal=33` 的 `AUDIO_SET_OUTPUT_SRC` 或 `AUDIO_SET_DIG_IO`，绝不驱动不存在的 I2S 引脚，同时保留模拟 DAC（`signal=128`）直通。在 `headless_esp32s3` 与 `display_esp32s3`（`BOARD_HAS_I2S_AUDIO=1`）上 48 kHz 立体声 I2S 采集与模拟 DAC 同步运行。
- **立体声 I/Q 保护**：`TEF_ROUTE_MODE_IQ_STEREO` 模式下跳过 `tef6686_set_mono(true)`，避免误将 I/Q 双声道混为单声道。
- **干净恢复**：退出 `DISC` / `IQ` 回到 `AF` 时，同步恢复 `AUDIO_SET_OUTPUT_SRC(128, 224)`、已配置板级的 `AUDIO_SET_OUTPUT_SRC(33, 224)` 与 `AUDIO_SET_DIG_IO`，以及原音量、specials 和静音状态。
- **3.5mm 模拟孔注意事项**：固件明确区分 TEF6686 内部静音与板级 `BOARD_UI_MUTE_PIN`——`DISC` / `IQ` 期间不会置位 `AUDIO_SET_MUTE=1`，也不会盲目拉低可能与耳放共用的板级功放使能脚。从 3.5mm 耳机孔直取信号时：12 kHz Low-IF 需避开 D 类喇叭功放以防啸叫，40 kHz 立体声 I/Q 需接入立体声 Line-In 并建议在客户端做 I/Q 幅度/相位校准。
