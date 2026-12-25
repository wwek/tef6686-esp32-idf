# tef-headless-tuner Phase 0 只读调研与架构规划报告

- 调研对象：`tef-headless-tuner`（git worktree，HEAD `c137895`，分支 `wwek/phase0-plan`）
- 上游对照：`PE5PVB/TEF6686_ESP32` tag `v300`（= `main`，commit `b44eed0e369837d62d19c0f086c7a491c2f35cba`，2026-12-23）
- 只读约束：未修改仓库任何文件，也未修改 `.local/TEF6686_ESP32`；上游核对已确认本地 `.local/TEF6686_ESP32` 已更新为 tag `v300`（`main` = `b44eed0e369837d62d19c0f086c7a491c2f35cba`），后续直接只读使用该目录；临时 clone `/tmp/pe5pvb_v300` 已删除；仓库 `git status --porcelain` 为空。
- 说明：本报告区分“文件/源码可证实事实”和“需要上板/编写 DSP patch 验证的推断”。

---

## 0. 关键结论摘要

1. **项目现状不是 PlatformIO，而是 ESP-IDF 5.3.1 + ESP32-S3 单一目标**。CMake 硬编码 `set(IDF_TARGET esp32s3)`；默认 `N16R8`（16 MB Flash + 8 MB Octal PSRAM），另有 `N8R8` 构建 profile；双 OTA 分区，4 MB/3.75 MB per slot。
2. **基线可构建，但存在依赖漂移风险**：当前 worktree 没有 `dependencies.lock`（被 `.gitignore` 忽略）。按 `main/idf_component.yml` 的 `espressif/esp_tinyusb >=1.4.0,<2.0.0` 让组件管理器重新解析时，会拉取 `espressif/tinyusb 0.21.0~6`，而项目代码仍使用旧 3 参数 `TUD_AUDIO_EP_SIZE(freq, bytes, ch)`，构建直接失败（0.21 要求 4 参数）。使用父仓库已有的 `dependencies.lock`（`esp_tinyusb 1.7.6~2` + `tinyusb 0.19.0~3` + `esp-dsp 1.8.2`）后构建成功。
3. **基线构建结果（N16R8，IDF 5.3.1，ESP32-S3）**：`esp32-tef6686-tuner.bin` = `0x1077d0` = **1,079,248 bytes**；4 MB app 分区剩余 `0x2f8830`（74%）；`Flash Code 731,250 B`、`Flash Data 226,888 B`、`DIRAM 127,807 / 341,760 B (37.4%)`、`IRAM 16,383 / 16,384 B (99.99%，只剩 1 字节)`。**后续不能在 IRAM 里加新代码/大 ISR，否则可能直接链接失败。**
4. **仓库没有单元测试框架**（无 pytest/Unity/test 目标，CI 只做构建）。阶段验收测试需要新建脚本/主机侧测试，不能假设已有测试基线。
5. **本仓库 `components/tef6686/tef6686_patch_v102.h`、`tef6686_patch_v205.h` 中的原厂补丁二进制与上游 v3.0.0 的 `Tuner_Patch_Lithio_V102_p224.h`、`Tuner_Patch_Lithio_V205_p512.h` 逐字节一致**（V102 patch 6108 B / LUT 118 B；V205 patch 5754 B / LUT 128 B）。本项目目前只搬了“原厂补丁加载 + 少量基础 FM/AM 命令”，**没有**上游 v3.0.0 的 `Tuner_Patch_Base.h`（厂商补丁之上的基础修正）、`demod/ssb/nfm/agc/scale/air/half/fine/polar` 补丁层，也没有 `Tuner_Interface` 的 DSP 数据存储读写、模式切换、自研滤波器、SSB/NFM/CW/RTTY/PSK31/SAM/AIR/OIRT/RDS2 逻辑。
6. **对外协议红线**：USB CDC XDR-GTK（`x` 握手、`T/M/A/B/D/W/Y/Q/F/G/H/I/J/K/S*/C/Z/V?/VQ/x/X` 及 `S/P/R/U/C0` 推送）、握手前管理命令（`VI/AI/AS/AD/TI/TS/SI/SR/PI/PR/WI/WE/WM/WF/WC`）、HTTP `/api/*` 字段、USB VID/PID `1209:6687` + CDC/UAC 描述符、NVS 旧键、默认启动 FM 87.5 MHz / 48 kHz 16-bit stereo / `tef-digital-i2s` 均不得改语义。**当前 HEAD 没有 TCP/WebSocket 服务**（`docs/wifi-web-control-design.md` 描述的是设计草案；TCP 分支在 `feat/xdr-tcp-transport`，未合入本 worktree）。
7. **上游 v3.0.0 能力可大部分按“只读参考/移植数据与算法”合入，但必须适配无头架构**：上游是 Arduino 全屏收音机固件（`TEF6686_ESP32.ino` + `gui.cpp` 7000+ 行 UI），本项目是 ESP-IDF 无头 tuner；DSP 补丁表可复用，UI 逻辑必须拆掉，只保留驱动/解码/状态。
8. **IQ over 声卡结论**：
   - 现有 TEF6686 音频输出链路没有可直接开启的“零中频 I/Q 音频输出”命令；**必须做 DSP 微码补丁 + 音频路由**，这在上游 v3.0.0 的 `polarPatch` 中已有“用 DSP 做 32-tap 低通/载波锁相/正弦表/把左右声道写入两个音频单元并经 `X[18FC]/X[18FD]` 路由”的完整先例，因此**技术上可行**。
   - **V205 空间足够做实验原型，V102 非常紧**：V205 补丁总容量 1024 项（6144 B），原厂 959 项，上游基础补丁把剩余 65 项全部占满；变体表可覆盖/替换的额外空间：`polar` 独占 143 项，`SSB/NFM/AGC/scale/demod/half/fine/air` 合计 118 项（两者合计可复用 261 项）。V102 总容量 1023 项（6138 B），原厂 1018 项，基础补丁占 196 项，变体相对基础只有 65 项额外可替换空间（`polar` 与 SSB 族大量共享）。
   - **12 kHz 低中频单声道比立体声零中频 I/Q 容易**：只需单路混频 + 低通/抽取 + 一路音频单元；立体声 I/Q 需要同时维护 I/Q 两路并路由到左右两个音频源单元（V205 `X[18FC]/X[18FD]`，V102 `X[0751]/X[0752]`），对 DSP 指令/状态空间和相位一致性要求更高。建议 Phase 3 先做 V205 的 12 kHz 低中频验证，再做零中频 I/Q；V102 至少先支持低中频，能力通过能力查询返回。
   - **必须同时绕过 TEF6686 音频后处理和 ESP32 侧 `audio_enhancer`/音量/静音**：TEF 侧可关 Softmute/Highcut/Lowcut/NoiseBlanker/CoChannel/Deemphasis 并把音频音量设 0 dB/取消静音；ESP32 侧必须跳过 `audio_enhancer_process_i16()` 与 `audio_process_buffer()` 的增益/静音。
   - **模拟口 vs I2S**：模拟 `LCH/RCH` 经过模块隔直电容和 DAC 偏置，**不适合传输含 DC/近 DC 的零中频 I/Q**；12 kHz 低中频可通过（仍受模块低切/耦合电容影响），但推荐用 TEF6686 数字 I2S（默认 `tef-digital-i2s`，TEF 主模式 48 kHz/16 bit 双声道，经 ESP32-S3 原样转发到 USB UAC 声卡）。I2S 是零中频 I/Q 的唯一干净主路径。
   - **额外发现（高价值但高风险）**：TEF668X 用户手册记录了 `Set_DigitalRadio` / `Set_DR_Options` 的原生 **DR baseband I/Q I2S 输出**（650/675 kHz，16-bit，3-wire 单 I/Q 或 4-wire 独立 I/Q，模块 32/33 cmd 30/84，`Get_Interface_Status` cmd 135），但手册标注“仅 TEF6688/TEF6689”。上游 v3.0.0 的 `Tuner_Enable_All()` 已经演示可通过写芯片类型码把 TEF668x 变成 TEF6689；若模块能引出 DR 引脚且 ESP32-S3 能接收 650 kHz I2S 并抽取到 48 kHz，这是比微码改 AM 解调器更干净的宽带回调路线。不过 TEF6686 模块当前 PCB/接口没有引 DR 引脚，需硬件飞线验证，不能作为 Phase 3 的唯一方案。

---

## 1. 仓库全貌与构建基线

### 1.1 目录结构（核心）

```text
.
├── CMakeLists.txt                 # 顶层，硬编码 esp32s3，project 0.1.4
├── sdkconfig, sdkconfig.defaults  # ESP-IDF 配置；默认 N16R8 / 16MB / 8MB octal PSRAM
├── sdkconfig.defaults.*           # flash8m、4种晶振、两种音频 profile 覆盖
├── partitions.csv                 # 16MB：nvs/otadata/phy_init/ota_0 4MB/ota_1 4MB/coredump
├── partitions-8mb.csv             # 8MB：ota_0/ota_1 各 3.75MB
├── components/
│   ├── tef6686/                   # TEF6686 驱动组件
│   │   ├── tef6686.c/.h           # I2C、补丁加载、时钟、调谐、FM/AM 参数、状态读取
│   │   ├── tef6686_patch_v102.h   # 原厂 V102 p224 补丁（与上游 v3 二进制一致）
│   │   ├── tef6686_patch_v205.h   # 原厂 V205 p512 补丁（与上游 v3 二进制一致）
│   │   ├── tef6686_xtal_config.*  # 晶振 NVS 配置（0=4M/1=9.216M/2=12M/3=55M）
│   │   ├── Kconfig.projbuild, CMakeLists.txt
│   └── tuner_frontend/            # 无头前端服务层
│       ├── tuner_controller.c/.h  # 状态机、seek、squelch、XDR 设置、RDS 解码、质量历史
│       ├── audio.c/.h             # I2S RX -> USB UAC2 桥、增益/静音、诊断
│       ├── audio_profile.c/.h     # tef-digital-i2s / tef-analog-adc 运行时 profile（NVS）
│       ├── audio_enhancer.c/.h    # ESP-DSP 均衡/压缩/软限幅（默认开启）
│       ├── audio_buffer.c/.h      # USB 音频环形缓冲
│       ├── rds_decoder.c/.h       # RDS 状态解码
│       ├── quality_history.c/.h
│       ├── tusb_config.h, usb_audio_desc.h
│       └── Kconfig.projbuild, CMakeLists.txt, idf_component.yml (esp-dsp ^1)
├── main/
│   ├── main.c                     # 启动顺序：NVS/profile/xtal/auth/TEF/USB/CDC/audio/WiFi/web/XDR
│   ├── xdr_core.c/.h              # XDR-GTK 协议核心、扫描、状态推送
│   ├── xdr_usb.c/.h               # CDC 读循环、握手、管理命令、15Hz 推送
│   ├── usb_descriptors.c/.h       # CDC+UAC2 组合配置描述符
│   ├── usb_cdc.c/.h
│   ├── app_settings.c/.h          # tuner_cfg/settings v1 + device_cfg/routing v1 blob
│   ├── web_server.c/.h            # HTTP REST + 内嵌 HTML（gzip 资产）
│   ├── html/                      # index.html / settings.html / system.html
│   ├── wifi_manager.c/.h, auth_manager.c/.h, firmware_info.c/.h
│   └── Kconfig.projbuild, CMakeLists.txt, idf_component.yml (esp_tinyusb >=1.4,<2)
├── scripts/                       # build_firmware.sh / build_release_profiles.sh / 打包 / 双音频分析
├── host/                          # tef_control.py / web-tuner(WebSerial 前端) / tef-web-tuner-win
├── docs/                          # 设计、XDR 兼容矩阵、音频流设计、接线/模块手册/PDF
├── hardware/pcb/                  # ESP32-S3 + TEF6686 主载板 KiCad 工程
├── .github/workflows/             # CI: N16R8 build；Release: N16R8+N8R8
└── other/TEF6686GTK102/           # 参考 Arduino 文件
```

### 1.2 git log 最近 15 条（HEAD `c137895`）

```text
c137895 2026-07-02 Add RDS state support to tuner frontend
d343fe4 2026-07-02 Fix preset button row sizing
4df04e6 2026-07-02 Add frequency sorting to preset editor
1d5c1cc 2026-07-02 Add tuning action to preset editor
f379c8a 2026-07-01 Fix ButtonPresetsPlus mobile controls
ca571e4 2026-07-01 Add ButtonPresetsPlus plugin
2267c56 2026-06-30 Add audio diagnostics and persistent STA reconnect
6a72670 2026-06-29 Split Wi-Fi power apply from SSID save
dce2431 2026-06-29 Remove unused RDS decode and fix RDS sync bit
28d2cf2 2026-06-29 fix(docs): 更新 TEF6686 模块引脚说明和连接建议
8fb9f12 2026-06-28 feat(docs): 添加 STM32F072C8T6 + TEF6686 接线参考文档
3662508 2026-06-28 fix(pcb): 修正尺寸格式为浮点数
614df5e 2026-06-26 Add Wi-Fi power state support
c92c2ac 2026-06-25 fix(web-tuner): fine-tune step matches xdr-gtk (FM 5 kHz / AM 1 kHz)
b298975 2026-06-24 Bump web tuner version to 0.1.1
```

### 1.3 构建工具与硬件配置

| 项 | 值 |
|---|---|
| 构建系统 | ESP-IDF v5.3.1（CMake + Ninja），**无 PlatformIO/Makefile** |
| 目标芯片 | `esp32s3`（CMakeLists 硬编码），无 ESP32 原版构建 |
| CPU | `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ=160`（双核，可到 240） |
| Flash | 默认 16 MB (`CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`)；`sdkconfig.defaults.flash8m` 覆盖为 8 MB |
| PSRAM | 8 MB Octal 80 MHz (`CONFIG_SPIRAM=y`, `SPIRAM_MODE_OCT=y`, `SPIRAM_SPEED_80M=y`) |
| 分区表 | `partitions.csv`（16MB，双 OTA 各 4MB，无 factory/无文件系统）；`partitions-8mb.csv`（双 OTA 各 0x3C0000） |
| USB | ESP32-S3 原生 Full-Speed USB；TinyUSB device；复合 CDC ACM + UAC2，VID/PID `1209:6687` |
| 构建脚本 | `scripts/build_firmware.sh [--board N16R8|N8R8]`；`scripts/build_release_profiles.sh` 循环两板 |
| CI | `.github/workflows/ci.yml` 仅构建 N16R8；`release.yml` 构建两板并合并 flash.bin |
| 单元测试 | **无**（仓库无 test 目录、无 Unity/pytest/ctest 目标） |

### 1.4 实际构建验证

本机 `export.sh` 因 `riscv32-esp-elf` 工具版本不匹配返回非零（与项目无关的环境问题）；实际采用手工环境：

```bash
export IDF_PATH=$HOME/esp/esp-idf-v5.3.1
export IDF_TOOLS_PATH=$HOME/.espressif
export IDF_PYTHON_ENV_PATH=$HOME/.espressif/python_env/idf5.3_py3.14_env
export PATH=$IDF_PYTHON_ENV_PATH/bin:\
$IDF_TOOLS_PATH/tools/xtensa-esp-elf/esp-13.2.0_20240530/xtensa-esp-elf/bin:\
$IDF_TOOLS_PATH/tools/cmake/3.24.0/CMake.app/Contents/bin:\
$IDF_TOOLS_PATH/tools/ninja/1.12.1:\
$IDF_PATH/tools:$IDF_PATH/components/espcoredump:$IDF_PATH/components/partition_table:$IDF_PATH/components/app_update:$PATH

# 在 /tmp 的源码副本中构建（避免污染 worktree），复制了父仓库 managed_components 和 dependencies.lock
python3 $IDF_PATH/tools/idf.py -B /tmp/tef-baseline-build \
  -DSDKCONFIG=/tmp/tef-baseline-sdkconfig \
  -DSDKCONFIG_DEFAULTS="sdkconfig.defaults" build
```

结果：

| 指标 | 数值 |
|---|---|
| 结果 | **成功**（`Project build complete`） |
| 耗时 | **27.6 s real / 86.8 s user / 44.5 s sys**（全新 build 目录，1258 ninja steps） |
| app bin | `0x1077d0` = 1,079,248 B（约 1.03 MiB）；`esp32-tef6686-tuner.bin` |
| app 分区余量 | 4 MB 分区剩余 `0x2f8830`（74%）；8 MB profile 的 3.75 MB 分区剩余约 2.72 MiB |
| bootloader | `0x5260` B，剩余 36% |
| IDF `size` | Flash Code 731,250 B；Flash Data 226,888 B；Total image 1,079,136 B |
| RAM | DIRAM 127,807 / 341,760 B (37.4%)；**IRAM 16,383 / 16,384 B (99.99%)** |
| 组件体积 | `libmain.a` 64,121；`tinyusb` 25,523；`libtuner_frontend.a` 18,667；`libtef6686.a` 17,970（其中 patch 数据 12,443 rodata） |

**依赖锁问题（必须在 Phase 1 处理）**：

- 第一次不加 `dependencies.lock` 构建失败：
  `managed_components/espressif__tinyusb/src/class/audio/audio_device.h:110: error: macro "TUD_AUDIO_EP_SIZE" requires 4 arguments, but only 3 given`
- 原因：`dependencies.lock` 在 `.gitignore` 中被忽略；项目 `main/idf_component.yml` 只约束 `espressif/esp_tinyusb >=1.4.0,<2.0.0`，其传递依赖 `espressif/tinyusb >=0.14.2` 在无锁时解析到 `0.21.0~6`，而项目 5 处使用旧 3 参数宏（`components/tuner_frontend/audio_profile.c:24,35`、`components/tuner_frontend/usb_audio_desc.h:6`、`components/tuner_frontend/tusb_config.h:133`、`main/usb_descriptors.c:25,38`）。
- 父仓库 `dependencies.lock` 锁定 `esp_tinyusb 1.7.6~2`、`tinyusb 0.19.0~3`、`esp-dsp 1.8.2` 后构建成功。
- 建议：Phase 1 先解决依赖可复现性——优先把 `dependencies.lock` 纳入版本控制或把 `espressif/tinyusb` 显式锁到 `0.19.0~3`；更长期可加兼容宏/改 4 参数调用以兼容 0.20+，但不要和 v3 迁移混在一个不可回滚的大改里。

---

## 2. 现有协议、音频与硬件架构

### 2.1 对外接口/协议清单

| 通道 | 实现 | 现有能力 | 回归红线 |
|---|---|---|---|
| USB CDC ACM | `main/usb_cdc.c`, `xdr_usb.c`, `xdr_core.c` | 握手前管理命令；XDR-GTK 会话命令；15Hz `S/P/R` 推送；扫描 `U` | **最高红线**：`x` 握手、`T/M/A/B/D/W/Y/Q/F/G/H/I/J/K/S*/C/Z/V?/VQ/x/X` 及原有帧格式/语义不变 |
| USB UAC2 麦克风 | `audio.c`, `usb_descriptors.c`, `usb_audio_desc.h` | 固定 48 kHz、16-bit stereo（默认 `tef-digital-i2s`）或 32-bit I2S 转 16-bit（`tef-analog-adc`），UAC2 异步输入端点、音量/静音 Feature Unit | VID/PID `1209:6687`、描述符长度/端点/采样率/声道数不变；音量/静音/32→16 转换行为不变 |
| Wi-Fi + HTTP | `wifi_manager.c`, `web_server.c`, `main/html/*` | AP/STA/APSTA/Off；REST GET/POST；内嵌 gzip HTML；鉴权 session token；OTA | 已有路由、JSON 字段名/单位/鉴权语义不变；旧页面 POST 缺新字段不能把新状态重置 |
| Host web-tuner | `host/web-tuner/*` | 浏览器 WebSerial 直连 CDC，解析 XDR 帧 | 旧 `protocol.js` 解析器保持可解析新固件的旧帧 |
| Host Python CLI | `host/tef_control.py` | 通过 CDC 管理/XDR 控制 | 可作为台架回归脚本基础 |
| 当前 HEAD TCP/WebSocket | **不存在** | 无 `xdr_server.c`；`docs/wifi-web-control-design.md` 只是历史设计；TCP 在 `feat/xdr-tcp-transport` 分支 | 不要把设计文档当成现状；后续扩展协议时预留可复用 `xdr_core` 分发 |
| I2C | `components/tef6686/tef6686.c` | 400 kHz 默认，I2C 互斥锁，TEF6686 地址 0x64 | 新增长 I2C 读取/快速模式时不能破坏 15Hz 状态轮询和扫码 |

**握手前管理命令（`xdr_usb.c`）**：`VI`、`AI`、`AS,<profile>`、`AD`（音频诊断）、`TI`、`TS,<0..3>`、`SI`、`SR`、`PI`、`PR`、`WI`、`WE,<0|1|2>`、`WM,<AP|APSTA>`、`WF,<ssid>,<pass>`、`WC`。未识别命令忽略，不自动进入 XDR 会话。

**XDR 会话命令（`xdr_core.c`）现状**：
- `T<freq>`：FM 只接受 `64000..108000` kHz（10 kHz 粒度），AM 只接受 `144..27000` kHz；返回 `T<freq>,<step>` 与 `V0`，切 FM/AM 时额外 `M0/M1`。
- `M0/M1`：FM / 上次 AM 波段（LW/MW/SW），返回 `M..` + `T..`。
- `A0..3` AGC 映射 FM 84..92 / AM 94..102；`D` 去加重 50/75/off；`W` FM 带宽 Hz 或 kHz，AM 只认 3/4/6/8 kHz；`F0..15` FM 滤波器索引；`G00/G01/G10/G11` cEQ/iMS；`H` 自动静噪；`I` (1..30 扫描灵敏度 / 31..1000 状态间隔)；`J/K` 扫描；`S*` 扫描；`C1/C2` seek；`Z` 天线；`B0/B1/B2` 输出模式；`Y` 音量；`Q` 静噪；`V?` 版本、`VQ` 调试；`x` 重发状态、`X` 断开。
- 推送：`S<stereo><level>,<wam>,<usn>,<bw>\n\n`、`P<PI>`、`R<B><C><D><EE>`、`U...` 扫描、`C0` seek 结束。

### 2.2 现有 Web/API 如何表达 band / mode / bandwidth / step / agc

| 概念 | 位置 | 当前表达 | 兼容性影响 |
|---|---|---|---|
| band | `tef_band_t`（`components/tef6686/tef6686.h`） | 只有 `FM=0, LW=1, MW=2, SW=3`；`web_server.c` `parse_band_name()` 也只接受 `FM/MW/AM/LW/SW` | 新波段只能**追加枚举值**，不能改旧值/重排；旧 JSON 仍返回 `FM/LW/MW/SW` |
| mode/demod | `tuner_xdr_audio_mode_t`（`tuner_controller.h`） | 只有 `0=自动立体声`、`1=强制单声道`、`2=MPX`；没有 AM/USB/LSB/CW/NFM/SAM 等 demod 概念 | 新 demod 放独立字段，不扩展/改变旧 `audio_mode` 语义 |
| bandwidth | `fm_bandwidth_khz`（0=auto，56..311），`am_bandwidth_khz`（默认 4，XDR `W` 仅 3/4/6/8） | 旧 AM 过滤器限制在 `am_bandwidth_valid()` 硬编码 3/4/6/8 | 新 14 档 AM 滤波器（含 12/17 kHz）走新命令/新字段，旧 `W` 仍只按原规则分派 |
| step | `tuner_controller.c` band profile：FM 100 kHz、LW/MW 9 kHz、SW 5 kHz；`xdr_step_for_band()` 返回 FM `10`、AM `1`；`host/web-tuner` 目前 UI 侧另有 fine step | 没有 1 kHz FM 步进；没有 AIR 8.33 kHz；没有 SSB 10/100 Hz 步进 | 默认 band profile 和 `T<freq>,<step>` 返回值不变；新步进设置独立保存/独立命令 |
| agc | `agc_index 0..3` 映射 FM 84..92 / AM 94..102；`web_server.c` 校验 0..255 后归一化到 0..3 | 旧 `A0..3` 保持不变；新 SSB AGC/AM 噪声控制另开字段 |
| filter | `F<idx>` 0..15 映射 stock FM 宽度；`W` 分派 AM 3/4/6/8 | 新 FM own 28/32/36/42/48、AM 14 档走新命令，旧 `F` 旧索引不变 |
| NVS | `app_settings.c`：`tuner_cfg/settings` v1 blob + `device_cfg/routing` v1 blob；`audio_profile`：`audio/profile`；`audio_enhancer`：`audio/enhancer`；`tef6686_xtal_config` 等 | 新设置不能改变旧 blob 结构/大小，否则旧配置会被判 invalid 回落默认；建议新 key/namespace 独立版本化保存，保持旧键 owner 唯一 |

### 2.3 硬件引脚与音频链路

| 功能 | 默认 GPIO / 目标 | 配置位置 |
|---|---|---|
| I2C SDA / SCL | GPIO 8 / GPIO 9，400 kHz | `components/tef6686/Kconfig.projbuild` |
| TEF 电源/地 | 模块 B+5V/5V + GND（10-pin 高信昌）；3.3V 模块可选 | 硬件接线 |
| USB D-/D+ | GPIO 19 / GPIO 20，原生 USB | ESP32-S3 固定 |
| I2S BCLK / WS / DIN | GPIO 5 / 4 / 6 | `components/tuner_frontend/Kconfig.projbuild` |
| I2S MCLK | `tef-digital-i2s` 不接；`tef-analog-adc` 默认 GPIO 7 输出给 PCM1808 | 同上 |
| 音频 profile | 默认 `tef-digital-i2s`（TEF6686 I2S 主模式，ESP32 从模式，48 kHz 16-bit stereo）；可选 `tef-analog-adc`（ESP32 主模式，48k/32-bit I2S 读 PCM1808，UAC 16-bit） | `audio_profile.c`，NVS `audio/profile`，需重启切换 |
| 模拟音频口 | 主载板 J6 引出 `TEF_L_MON/R_MON/GND`（3.5mm AUX）；模块自身通常带隔直/耦合电容 | `hardware/pcb/tef-headless-tuner-carrier` |
| 支持的 TEF 模块 | 高信昌 10-pin 金属壳（B+5V，常见 4 MHz 晶振，模拟 L/R，未必引出数字 I2S）；XF TDQ-230V-186(R) 10-pin；XF TDQ-230V-86(R) 19-pin（原 N.C 的 Pin6/7/8 改装引出 I2S WS/BCLK/DATA） | `README.md`、`docs/` |
| USB 音频链路 | TEF6686 I2S/模拟 -> ESP32 `audio_task`（core 1, prio 6, 4096B stack）-> 16-bit PCM -> `audio_enhancer_process_i16()` -> `audio_buffer` 32KB ring -> UAC2 48k stereo 16-bit 输入端点 EP 0x83 -> 主机看到 `TEF668X Audio` | `audio.c`, `audio_enhancer.c`, `audio_buffer.c`, `usb_descriptors.c` |
| 音频采样率 | 固定 **48000 Hz**（`AUDIO_PROFILE_FIXED_SAMPLE_RATE`），没有 44.1 kHz 运行时配置；TEF I2S 输出 API 支持 44100/48000，但项目只配 48000 | `audio_profile.h`, `tef6686.c:set_i2s_output` |
| 音频增强 | 默认开启 `CONFIG_AUDIO_ENHANCER_ENABLE=y`：每声道 6 段 biquad EQ + 帧 RMS 压缩 + 软限幅（`PRE_GAIN_Q8=640`、`TARGET_RMS=11000`、`MAX_GAIN_Q8=1280`）；会严重破坏 IQ 相位/幅度 | `audio_enhancer.c`；IQ 模式必须旁路 |

**当前支持的 TEF 版本/补丁自动识别**：默认 `CONFIG_TEF_CHIP_VERSION=0` 自动读 `APPL_Get_Identification`，`type=9 && hw_major*100+sw_major == 102` 或 `205`；高信昌金属壳通常 `hw=0100/sw=0200` -> V102。识别失败会明确的 `ESP_ERR_NOT_SUPPORTED` 失败，不支持其他版本（V3 接入时保留该行为，新增能力要按版本能力降级/报错）。

---

## 3. 上游 `PE5PVB/TEF6686_ESP32` v3.0.0 差异与复用评估

### 3.1 版本基准

- 本地参考目录（已核实）：`.local/TEF6686_ESP32` 当前 `HEAD = b44eed0e369837d62d19c0f086c7a491c2f35cba`，`git describe --tags` 为 `v300`，`main` 分支，`src/` 已包含 `Tuner_Patch_Base.h`、`Tuner_Interface.cpp`(1653 行)、`TEF668X.cpp/.h`、`Tuner_Drv_Lithio.cpp/.h`、`cw.cpp`、`rds2.cpp`、`config.h`（`HAS_AIR_BAND` 已启用）。该目录为只读参考，不修改。此前调研时该目录曾是 `v2.20-161-g873a5ee`，现已由 coordinator 更新为 v300；本报告内容与 v300 一致（部分数据同时用临时 clone 交叉核对并已删除）。
- `refs/tags/v300` 与 `refs/heads/main` 均指向 `b44eed0e369837d62d19c0f086c7a491c2f35cba`（2026-12-23）。
- 已核实本地 `.local/TEF6686_ESP32` 为 tag `v300`（与 `main` 同一 commit），包含 v3.0.0 的 `Tuner_Patch_Base.h`、`Tuner_Interface.cpp` 全部 `demod/ssb/nfm/agc/scale/air/half/fine/polar` 补丁、`cw.cpp` 解码、`rds2.cpp` 等；后续无需再联网下载或 clone。
- 许可证：上游与本项目均为 GPLv3，移植数据/算法兼容；移植时保留版权/许可说明。
- 原厂补丁二进制对比：本项目 V102/V205 与 v3.0.0 原厂补丁 **逐字节相同**：
  - V102: patch 6108 B (1018 entries ×6), LUT 118 B (59 ×2), sha256 前缀 `42e4185b29aa` / `1e75adb0f324`
  - V205: patch 5754 B (959 entries ×6), LUT 128 B (64 ×2), sha256 前缀 `63015f61875b` / `cea118a509dc`

### 3.2 模块对照表

| 上游能力/文件 | 上游实现要点 | 本项目复用结论 | 版本/硬件前提 |
|---|---|---|---|
| `Tuner_Patch_Base.h` basePatch/baseLut | 在厂商补丁上替换 6 字节条目与 2 字节 LUT；V205 扩展 959→1024 项（+65 项全占用），V102 扩展 1018→1023 项（+5 项全占用） | **可直接移植数据表**，加载器需改为支持“6 字节整项替换 + 2 字节 LUT 替换 + 零填充扩展”；Phase 1 先接基础层并回归 | V102/V205 均需；`Tuner_Write_Memory` 需要先解锁内存写 |
| `Tuner_Init_Clock()` unlock/startValues | V102/V205 发送解锁码（`0x40 0x02` 等）、写入 `startValues205`/`startValues102`、时钟设置；`Tuner_Enable_All()` 可把芯片设为 TEF6689 | **需适配 ESP-IDF I2C**；unlock + startValues 是后续 DSP/滤波器读写前提。`Enable_All` 改变芯片类型，**不要默认开启**，作为 Phase 3 的独立实验/能力开关 | V102/V205；Enable_All 有风险（写错码锁命令） |
| `Tuner_Read/Write_Memory`、`Tuner_Read_Memory_Now` | 通过 `FA 82/02/81` 读写 TEF 数据存储；`Now` 省 2 ms 延时，用于 CW/RDS2 高频读取；I2C 可临时 1 MHz | **直接复用协议**，但在 `components/tef6686` 用 `i2c_master_*` 实现；需完整命令级互斥（一次 memory 操作锁住 write+read），并保留 `tef6686` 现有互斥/日志 | V102/V205；1 MHz 需硬件验证 |
| `Tuner_Patch()` / `Tuner_Patch_Load()` | 支持 `fast` 模式（块 120、pause 5ms）和完整模式（块 24、pause 100ms）；补丁/ LUT 统一合并加载 | **直接适配**为 `tef6686_patch_load(variant, fast)`；注意本项目目前 `tef_patch_load` 固定 24 字节块，需改为可配块长和 pause | V102/V205 |
| `Tuner_Patch_Mode()` | 不重载补丁，仅改 `X[0EA0]` 处 5 个 LUT 项在 AM/SSB/NFM 之间切换；gain control 初值清零 | **直接复用**，需新增 `tef6686_patch_mode(variant)`；模式切换后要重新 apply 设置（上游 `UsePatch` 的做法） | V102/V205 |
| AM/USB/LSB/CW/RTTY/PSK（`demodPatch*`、`ssbPatch*`、`agcPatch*`、`scalePatch*`、`halfPatch*`） | AM Tune_To mode 5 + 相位旋转；`SAMPLE_RATE=40612`，`SetShift(shift)=16384+shift`；CW/RTTY/PSK 通过 `SetFreqFine` 调偏 + tone filter；SSB AGC patch | **直接移植算法/表**到无头驱动；新增 `tef_demod_t` 与 API。注意 `SAMPLE_RATE`/晶振、`TUNER_VOLUME_GAIN_DB10` 与音频后处理 | V102/V205 补丁表不同；需要解锁内存写 |
| NFM（`nfmPatch*`） | 走 AM 部分，相位差分；复用 FM softmute 设置（20 dB） | **直接移植**；需定义 NFM 带宽/静噪/AGC 行为与旧 AM/FM 隔离 | V102/V205 |
| SAM（同步 AM） | V205/V102 `SetFreqFine` 中 `hasSAM()`；`X[17C7]`(V205)/`X[0803]`(V102) 开关；`followCarrier()` 读 tone cell I/Q 每 100ms 调整 shift（1.614 units=1Hz） | **直接移植**；需在事件任务里周期调用 `followCarrier()`，不能在 ISR/音频任务里做 I2C | V102/V205 |
| AIR 航空波段 108–327 MHz + 8.33 kHz | `PATCH_AIR` + `airPatch`/`finePatch`；`SetFreqAIR` 写 `X[17BA]`(V205)/`X[07FA]`(V102) 100 Hz 余数；5 kHz 步进 + 8/17 kHz 通道编码；WFM 复用 FM 到 210.3 MHz/327.1 MHz | **需适配**：新增 `TEF_BAND_AIR`/频率范围/8.33 步进；`airPatch`/`finePatch` 表移植；注意 `HAS_AIR_BAND` 编译条件 | V102/V205；芯片在 210.3 MHz 以上有 gaps，需实测 |
| 扩展频段 AM 5–32766 kHz、FM 46–327.1 MHz | 上游 `constants.h`：`FREQ_LW_LOW_EDGE_MIN=5`、`FREQ_SW_END=32766`、`FREQ_FM_LOW_EDGE_MIN=4600`（46 MHz）、`FREQ_FM_HIGH_EDGE_MAX=32710`（327.1 MHz 以 10kHz 计数） | 旧 XDR `T` 保持 64–108 MHz/144–27000；新 `@` 命令/新 API 支持扩展范围；`halfPatch` 处理 LW/MW/SW 0.5 kHz 偏移；`FREQ_FM_OIRT_START/END` 65–74 MHz | 需验证前端滤波器/灵敏度；"扩展频段"不是简单放开范围 |
| 1 kHz FM 步进 | `Tuner_Set_KHz`：写 `X[1D03]`(V205)/`X[1D8E]`(V102) 为 kHz 余数；`SetFreq(freq, kHz)` | **直接移植**；旧 `T` 仍按 10kHz 兼容，新命令支持 1kHz 或设置后 `T` 仅对非 10k 倍频走新路径（默认不变） | V102/V205 | 
| FM 自研滤波器 48/42/36/32/28 kHz + stock 16 档 | `fmOwn` 5×28 taps 写入 `0x1209`(V205)/`0x114C`(V102) + 30*(17+record)；选择单元 `X[0BC2]`/`X[0B4D]`，请求单元 `X[0BAF]`/`X[0B3B]` | **直接移植数据和写入流程**，封装为 `tef6686_set_fm_filter_custom(khz)`；旧 `F`/`W` stock 行为不变 | V102/V205 |
| AM 14 档自定义滤波器（1.8/2/2.4/3.5/4.7/5.1/7/10/12/17 kHz） | `amWidths/amTaps` 写入两颗 16-tap 记录：V205 `0x1127+16*set`、宽度 `0x116B+set`；V102 `0x10DF+16*set`、宽度 `0x1123+set`；通过 `Set_BandwidthAM(0, set?40:30)` 选择 set0/set1；stock 3/4/6/8 仍走原命令 | **直接移植**；旧 `W` 仍只接受 3/4/6/8；新 `@FILTER`/新 `@BW` 支持 14 档；12/17 kHz 已有上游数据 | V102/V205；17 kHz 超出 stock 8 kHz 需验证 |
| 无静音调谐 | `FadeSpeed()` 读 `X[18A0]`(V205)/`X[0754]`(V102) 判断已开声，返回 `-807` 写 `X[189E]`/`X[0750]`；FM mute 时间 `X[1C9E]=0x63FC` / `X[0C19]=2`；AM `TuneAM` 写 `X[051F]`/`X[0506]=3000` | **直接移植**；要区分“无静音调谐”只用于正常听音模式，不能影响 seek/scan 的静音逻辑；作为新选项，默认不启用 | V102/V205 |
| AM 降噪/AGC（`updateLevel`） | 读相位 `X[050F]`/`X[04F6]` 和幅度 `X[0533]`/`X[051A]`；噪声门通过调音量和 SSB floor 单元 `X[17BF..]`/`X[07F3..]`；SSB AGC 单元 `X[17BC..]`/`X[07F0..]`，`agcPatch` | **需适配**：无头固件没有上游主循环；建议把 100ms 级别逻辑放到 tuner_controller 事件任务，减少 I2C 频率；先实现基础 SSB AGC floor，NR 作为可选项 | V102/V205；注意 esp32 I2C 与 15Hz 状态轮询负载 |
| OIRT 极化立体声（`polarPatch*`、`Tuner_Polar*`） | V205：hook FM MPX 帧，每 8 sample 做 32-tap 低通/31.25kHz 载波锁相/去加重，L/R 写入 `X[1A5E]/X[1A5F]`，改 `X[18FC]/X[18FD]` 指向解码器单元；V102 同类，输出 `X[0D1E]/X[0D1F]`，改 `X[0751]/X[0752]`；V102 仅 OIRT 频段(≤74MHz)或与 RDS2 二选一 | **直接移植 V205 完整功能**；V102 需能力限制（OIRT 频段/无 RDS2 同时） | V102/V205；需要 FM MPX hook 空间，和 SSB 族互斥 |
| RDS2（`rds2.cpp`、`Tuner_Rds2_*`） | 复用极性解码器/表，DSP 把 S/E 高字节写入 128 字 ring，ESP32 任务读 ring 解 BPSK/群；V205 可与 polar 共享（退出 RDS2 恢复 polar）；V102 RDS2 仅 normal patch，不能和 polar；4 个 stream（57/66.5/71.25/76 kHz） | **部分移植**：建议 Phase 2 先 V205 RDS2（可选），解码器从 `rds2.cpp` 抽为无头任务 + 新 `@` 上报/API 字段；V102 先不承诺 | V205/V102 限制不同；I2C 1MHz 读取 ring 需实测 |
| FM 偏差/MPX 采样（`Tuner_MPX`/`deviation`） | 写 `X[0EA0]` hook `mpxTuner->hook`，通过 `FA 81` 读块；V205 可用 `X[1923]=0x63A7` 一次读 4 words；325/337.5 kHz 帧速率 | 与 polar/RDS2/IQ 共用同一类 hook 空间；无头可作为可选调试/数据源，但**不与 IQ 同时开启** | V102/V205 |
| `cw.cpp`（CW/RTTY/PSK31 解码） | 独立采样任务每 2ms `Tuner_Read_Memory_Now(toneCell())` 读 I/Q 两单元；C 语言算法/偏移表可拆分：CW Morse、RTTY 45/50/75 Bd ITA2、PSK31 31.25 Bd varicode；原实现直接写屏幕 | **算法可直接移植**为无头 `cw_decoder`：去掉 `tftPrint`/`gui`/`add()`，改为文本回调/行缓冲；需增加 `tef6686_read_memory_now()`、调谐/模式切换 reset、结果上报 `@DEC`/API；采样任务需要独立 stack（上游 2048B） | V102/V205；只在 PATCH_SSB 有效；I2C 占用约 2ms 一次 |
| RDS 原始比特模式（`Set_RDS_Raw` mode 2） | `devTEF_Radio_Set_RDS_Raw()` 命令 2 返回 32bit RAW | 可选：本项目现有 `rds_decoder` 走 group 模式；如果 RDS2/高级 RDS 需要可单独加，不改旧 RDS 行为 | — |
| `TEF6686_ESP32.ino` / `gui.cpp` / `comms.cpp` | 全屏 UI、Wi-Fi/网页/日志/记忆台/频谱显示、仅传统 FM/AM XDR 命令 | **不复用 UI**；XDR 协议完整性以本项目 `xdr_core` 为准；可参考 `TEF668X.cpp` 的调谐/滤波器算法 | 无头适配工作量大在驱动/状态机，不在 UI |
| AGC/Softmute/Highcut 各类参数 | `TEF668X.cpp` 中的命令封装 | 本项目已有大部分基础命令；需补 `Set_Highcut_Max/Min`、`Set_Lowcut_Max/Min`、`Set_Output_Source` 等 | 不影响旧 API |

### 3.3 补丁空间精确统计（用于评估新补丁，尤其 IQ）

上游补丁加载格式：每个 PatchWord 为 6 字节（3 个 16-bit word）；LUT 每项 2 字节。`Tuner_Patch_Load` 按表顺序把基础表和变体表叠加覆盖到完整发送镜像。

| 指标 | V205 | V102 |
|---|---:|---:|
| 原厂 PatchSize | 5754 B = 959 项 | 6108 B = 1018 项 |
| 发送总大小（patchBytes） | 6144 B = 1024 项 | 6138 B = 1023 项 |
| 扩展区项数 | 65（959..1023） | 5（1018..1022） |
| 原厂 LUT 大小 / 项数 | 128 B / 64 项 | 118 B / 59 项 |
| `basePatch` 占用项 | 137（其中 72 项改原厂、65 项占满扩展区） | 196（其中 191 项改原厂、5 项占满扩展区） |
| `polarPatch` | 159（与 base 重叠 1，与 SSB/AIR 族重叠 16；`polar` 独占 143） | 136（与 base 重叠 76，与 SSB/AIR 族重叠 116；相对 base 仅 60 项新增） |
| SSB/NFM 族（ssb+nfm+agc+scale+demod+half） | 126 项（含 air+fine 共 151） | 132 项（含 air+fine 共 152） |
| base + polar 并集 | 295 项 | 256 项 |
| base + SSB/AIR 并集 | 255 项 | 246 项 |
| base + polar + SSB/AIR 总并集 | 398 项（原厂未触碰 626 项） | 261 项（原厂未触碰 762 项） |
| 变体相对 base 可替换项 | 261 项（polar 158 + ssb_air 118，两者几乎不重叠） | 65 项（polar-base 60 + ssb_air-base 50，重叠 45） |
| 已用 LUT `0xDFFF` 关闭项 | demodLut 9 + polarLut 21 | 无（LUT 主要是重映射） |

**解释**：
- “未触碰的原厂项”仍是 NXP 原厂代码，不是可随意覆盖的空闲空间；要新增独立 DSP 代码，必须像上游那样通过 LUT 关闭不用功能或复用变体覆盖的代码槽。
- **V205 余量明显好于 V102**：V205 的 `polar` 与 `SSB/NFM` 是互斥模式，二者合计可提供 ~261 个可重写项（外加 64 项 LUT 中可重映射/关闭的钩子）；V102 已经高度压缩（基础补丁就重写了 191 项，变体相对基础只有 65 项额外空间）。
- 因此 **IQ 补丁应设计为独占 `PATCH_IQ` 变体**：进入 IQ 前整包重载（fast patch），与 `PATCH_POLAR`、`PATCH_SSB|NFM`、`PATCH_AIR` 互斥；退出后重载回原变体。不要试图在 SSB/NFM/AM 共享补丁上再叠 IQ 代码。V205 先做原型；V102 仅承诺能放下的最简低中频版本或直接返回不支持。

### 3.4 IQ over 声卡：DSP 补丁可行性深挖

#### 3.4.1 已确认的寄存器/地址与数据流

| 逻辑 | V205 地址/证据 | V102 地址/证据 | 说明 |
|---|---|---|---|
| AM 解调器幅度 | `X[0533]`（`ssbPatch205` 708 项 `F0 00 05 33 60 08`；`TEF668X.cpp:954` `MeasureStrength` 读） | `X[051A]`（`ssbPatch102` 409 项；`TEF668X.cpp:954`） | 用于 AM/SSB 强度/AGC；约 40.6 kHz 采样率域 |
| AM 解调器相位 | `X[050F]`（`ssbPatch205` 709 项 `F0 00 05 0F 60 09`；`updateLevel()` 972 行读） | `X[04F6]`（`ssbPatch102` 410 项；`updateLevel()` 972 行） | 相位值 16-bit，`updateLevel` 用相邻相位差判断载波/噪声；SSB 用其旋转回放 |
| AM 解调器音频输出单元 | `X[0518]`（`ssbPatch205` 726 项 `F0 00 05 18 60 08`；NFM 747 项同样） | `X[04FF]`（`ssbPatch102` 427 项；NFM 697 项同样） | 解调器目的单元；基带/音频后处理从这里取声 |
| 解调器入口/模式 | `demodPatch205`: `{47, F000 62C4 D280}`（原 ROM 024d 调检测器）、`{28, F000 61CA D080}`（AM Tune_To mode5 入口）、458..464 写 `X[17B9]` 旋转步进/`C000` 等 | `demodPatch102`: `{28, F000 3ABE D080}`、667..708 写 `X[07F9]` 等 | SSB/NFM/SAM 复用 AM 硬件 + DSP 检测器 hook |
| 音频左右声源指针 | `X[18FC] / X[18FD]`，默认值 `X[18AD] / X[18AE]`（`polar205 = {..., audio=0x18FC, sound=0x18AD}`；`Tuner_Rds2_Start` 恢复写 `0x18FC=0x18AD, 0x18FD=0x18AE`） | `X[0751] / X[0752]`，默认值 `X[08F9] / X[08FA]`（`polar102 = {..., audio=0x0751, sound=0x08F9}`） | 音频后处理读取左右声道的源地址；**运行时用 `Tuner_Write_Memory` 可重定向**（polar decoder 已这么做） |
| 极化解码器输出单元 | `X[1A5E] / X[1A5F]`（`POLAR_OUT = POLAR+14 = 0x1A5E`，从 `state-16` 起写入） | `X[0D1E] / X[0D1F]`（`PolarCell(POLAR_OUT)`，state `0x0D10`） | 二路自定义立体声样本写入单元；可类比作为 IQ 的 L/R 输出单元 |
| 极化解码器状态/表空间 | state `X[1A40..1A5F]`，buffer `X[1E40..]`，coef `X[1F00..]`，sin/cos 表 `X[1F20..]`，brows `X[1F9C]`，trows `X[1FB8]` | state `0x0D00..0x0D1F`（以 `state = 0x0D10` 为中心，输出单元 `X[0D1E]/X[0D1F]`），buffer `0x01C0..`，coef `0x0280..`，tab `0x02E0..`（V102 表较小） | 复用同一块数据存储即可避免新增内存 |
| 音调滤波器 I/Q 单元（CW/RTTY/PSK） | `toneCell()=0x17C3`（re/im 两单元），step=`0x17C2`，窄带开关 `0x17C6`，SAM `0x17C7`，SAM shift `0x17B9`，AGC state `0x17BC..`，振荡器 `0x0D75` | `toneCell()=0x07FE`，step=`0x07FD`，窄带 `0x0802`，SAM `0x0803`，shift `0x07F9`，AGC `0x07F0..`，振荡器 `0x0CDC` | 说明 DSP 有可用的复数滤波结果读写能力，但 SSB tone filter 带宽约 200Hz，不能直接当宽带 IQ |
| FM MPX / hook | `X[0EA0]` hook 切换（`halfPatch205`/`finePatch205` 也操作它）；V205 可把 `X[1923]=0x63A7` 一次读 4 words | V102 需 `FA 81` sub 16，`mpx102` 控制 `0x1ECB`、rate `0x0BF8`、hook `0x5753` | polar/RDS2/MPX 共用 FM 帧 hook 空间，IQ 若走 AM 检测器 hook 则不要和 FM polar 同时启用 |
| FM 1kHz 偏移 | `X[1D03]` | `X[1D8E]` | `Tuner_Set_KHz` |
| 航空 8.33k 余数 | `X[17BA]` | `X[07FA]` | `SetFreqAIR` 写 `total%100`（100Hz 单位） |
| 无静音 | fade `X[189E]`，FM mute `X[1C9E]`，AM AGC time `X[051F]`；开声判断 `X[18A0]` | fade `X[0750]`，FM mute `X[0C19]`，AM AGC `X[0506]`；开声判断 `X[0754]` | `FadeSpeed()`/`TuneAM` |
| AM 原厂三档滤波器/高切 | AM cmd 10 仅 3/4/6/8 kHz；AM cmd 56 `Highcut_Min` 范围 2700..15000 Hz；AM cmd 55 `Highcut_Max` 范围 1350..7000 Hz；低切 cmd 57/58 默认开启 | 同 | 12 kHz 可用 Highcut_Min=12000 或自定义 IF 滤波器；**17 kHz 超出 Highcut_Min 15 kHz 上限，必须用自定义 AM 通道滤波器** |
| 自定义 AM 滤波器写入位置 | 16 taps 写到 `0x1127 + 16*set`，宽度写 `0x116B + set`；选择 `RADIO_Set_BandwidthAM(0, set?40:30)` | 16 taps 写到 `0x10DF + 16*set`，宽度写 `0x1123 + set` | 上游 `amWidths[14]` 已含 12kHz(码 13)/17kHz(码 14) |

上游补丁代码的关键证据：
- `ssbPatch205` 708–709 把 `X[0533]`/`X[050F]` 作为检测器输入参数，726 把 `X[0518]` 作为输出；`ssbPatch102` 409–410/427 对应 `X[051A]/X[04F6]/X[04FF]`。
- `demodPatch205` 第 47 项 `F000 62C4 D280` 注释明确 `ROM 024d (entry 47) calls the detector at 62c4: amplitude X[0533], phase X[050f], sound X[0518]`；这与 `demodLut205` 关闭/重映射 entry 47 对应。
- `polarPatch205` 注释明确：在每帧 8 个 MPX 样本里做 M/S 的 32-tap 低通、31.25kHz 载波 sin/cos 表、锁相、去加重，然后写到由 `X[18FC]`/`X[18FD]` 指向的两个单元；`Tuner_Polar()` 运行时反复写这两个指针，并在退出时恢复默认 `0x18AD/0x18AE`。**这是“DSP 微码能生成两路自定义音频样本并注入立体声音频链路”的现成可行性证据。**

#### 3.4.2 指令空间与实现可行性判断

- **没有真正空闲的补丁槽**：V205 的 65 个扩展项和 V102 的 5 个扩展项都被 `basePatch` 占满；新增 DSP 代码只能：
  1. 做独占 `PATCH_IQ` 变体，复用 `polar` 槽（V205 独占 143 项，V102 相对 base 60 项），并允许覆盖原本给 SSB/NFM/AGC 的槽（V205 另有 118 项，V102 另有 50 项且与 polar 重叠）；或
  2. 在 LUT 中关闭不需要的 ROM 功能（V205 已有 30 个 `0xDFFF` 关闭项；V102 仅 59 项 LUT 且大多被基础/变体占用，空间更紧）。
- **结论**：
  - **V205 12 kHz 低中频单声道：可行度高**。只需从 AM 检测器的幅度/相位得到基带（或直接在检测器 hook 里取旋转后的单路实信号），用 12 kHz NCO/相位累加器和 32-tap 低通（可直接参考 `polarCoef` 的 32-tap 结构、sin/cos 表结构）写一路输出到 `X[1A5E]`，把 `X[18FC]` 指向它、`X[18FD]` 指向同一单元（或复制到 `X[1A5F]`）实现单声道重复；无需同时维护两路独立状态。代码/状态规模应小于 `polarPatch205` 的 159 项，空间可容纳。
  - **V205 立体声零中频 I/Q：可行但需要原型验证**。需要从 `X[0533]/X[050F]`（极坐标幅度/相位）重建 I/Q（每样本 sin/cos 或 CORDIC/查表），或从 AM 检测器内部取出正交分量；需要两路 32-tap 低通、两路输出单元和路由 `X[18FC]/X[18FD]`；还要验证 L/R 相位一致性、直流偏置、调谐/模式切换时 `X[18FC]/X[18FD]` 是否被固件重写（参考 polar 每次轮询重写）。这在 V205 的 polar/SSB 槽预算内理论可放下，但工作量明显大于低中频。
  - **V102**：空间非常紧（相对 base 仅 65 个可替换项）。建议只承诺 **12 kHz 低中频最简实现或返回 `UNSUPPORTED`**；不要把“V102 立体声零中频”作为 Phase 3 必须交付项。需先在真机确认 V102 的 `demodPatch102`/`ssbPatch102` 槽复用和 LUT 行为。
- **外部时钟/重采样**：TEF 内部 DSP/SSB 采样率由晶振决定约 40612/42187 Hz（上游 `SAMPLE_RATE=40612`、`setToneStep` 中 40625/42187），而 I2S 输出配置为 48 kHz，TEF 内部会做采样率转换。IQ 模式下外部声卡固定拿到 48 kHz 立体声 16-bit；必须验证 TEF I2S 的内置重采样对 L/R 相位/幅度保持一致（polar 立体声已经走同一路径，可作为先验，但 IQ 的镜像抑制对相位更敏感）。

#### 3.4.3 TEF6686 音频后处理绕过与 12/17 kHz 滤波器

针对 AM/IQ 输出，进入 IQ 前建议按以下顺序配置并保存旧值，退出时恢复：

| 后处理/影响项 | 命令（TEF668X 手册/上游） | IQ 模式取值 | 说明 |
|---|---|---|---|
| Softmute | FM/AM cmd 45 `Set_Softmute_Max(mode, limit)` | `mode=0`（off） | 当前项目已有 `tef6686_set_softmute_am/fm(bool)`；需允许明确 mode=0，且不要触发 ESP32 静噪门控对 IQ 静音 |
| Highcut Max | FM/AM cmd 55 `Set_Highcut_Max(mode, limit)` | `mode=0`（off，仅评估目的） | 当前项目未封装；需新增 |
| Highcut Min | FM/AM cmd 56 `Set_Highcut_Min(mode, limit)` | `mode=0`（off；AM 默认 on，2700..15000 Hz） | 上游 `setSSBBandw` 用它做 SSB 音频低通；IQ 必须关闭 |
| Lowcut Max/Min | FM/AM cmd 57/58 `Set_Lowcut_Max/Min(mode, limit)` | `mode=0`（off；AM 默认开启！） | **零中频必须关闭低切**，否则 DC 附近被衰减；当前项目也未封装 |
| Noise Blanker | AM cmd 23 `Set_NoiseBlanker(0, 1000)`；AM cmd 24 `Set_NoiseBlanker_Audio(0, 1000)` | `mode=0` | 会修改时域样本，破坏 IQ；FM cmd 23 也需 off |
| CoChannel Detector | AM cmd 14 `Set_CoChannelDet(0, ...)` | `mode=0` | 当前 `set_am_cochannel(0,...)` 已封装 mode 0 |
| Deemphasis | FM cmd 31 `Set_Deemphasis(0)` | 0（off） | 当前 `set_deemphasis(0)` 已支持 |
| AGC / RF AGC | FM/AM cmd 11 `Set_RFAGC` | 保持固定 RF AGC（可保留当前设置/固定值，不要动态音频增益） | RF AGC 影响前端增益不影响 IQ 线性度，但不要用 SSB `agcPatch` 的音频 AGC |
| AM audio level / SSB AGC | 上游 `agcPatch` + `updateLevel`（写 `X[17BF..]`/`X[07F3..]`、`X[17BC..]`/`X[07F0..]`） | IQ 模式不加载 `agcPatch`/不跑 SSB NR/AGC；只用固定缩放 | 避免 AGC 压扁幅度；如动态范围过大由外部软件 AGC |
| 音频音量/静音 | AUDIO cmd 10 `Set_Volume(0)` = 0 dB；cmd 11 `Set_Mute(0)` = 取消静音 | 0 dB / unmuted | 当前项目 `tuner_controller_set_volume` 带 `TUNER_VOLUME_GAIN_DB10=60` (+6dB) 和百分比映射；IQ 模式必须绕过，直接发 0 dB |
| 音频输出源 | AUDIO cmd 13 `Set_Output_Source(signal=33, source=224)` 默认音频处理器；`source=4` analog radio 直连可作为**候选旁路实验** | 默认 processor + 全后处理关闭；可实验 source=4 | 手册说明 source=4 直接连接“analog radio”绕过音频处理器；需实测是否包含该 DSP 单元/AM 路径，不要依赖未验证行为 |
| Audio specials（FM MPX） | RADIO cmd 85 `Set_Specials(0)` | 0 | 当前 `tef6686_set_specials` |
| ESP32 侧 enhancer | `audio_enhancer_process_i16()` 在 `audio.c` 中只要 `CFG_TUD_AUDIO` 且 16-bit 就无条件调用 | **IQ 模式强制跳过**（新增 raw passthrough 状态，与 NVS enhancer 设置无关） | 否则 EQ/压缩/软限幅会破坏 I/Q；同时跳过 `audio_process_buffer()` 的音量与静音处理；`audio_convert_i2s_to_usb` 16bit→16bit 本来就是 memcpy，正好 bit-exact |
| 低切/耦合电容 | 模拟模块 L/R 通常有隔直电容；TEF 内部 AM 低切默认开启 | 零中频禁用模拟口；12k 低中频关闭 TEF 低切 | 模拟口无法传输 DC；I2S 数字口无隔直电容 |
| 12 kHz / 17 kHz 滤波器 | 用自定义 AM 滤波器（14 档）：上游 `amTaps` 12 kHz/17 kHz；或 Highcut_Min 设 12000（仅 12k，范围到 15k） | IQ 带宽选择 `12 kHz` 或 `17 kHz`；高切关闭 | 17 kHz 不能靠 Highcut_Min（最大 15000 Hz），必须走自定义 AM 滤波器写入；滤波器在 demod 前/通道选择上需验证 IQ 基带响应 |
| ESP32 电压/静噪/UI | `tuner_controller` 自动静噪 `Q/H`、`seek` 静音、`app_settings` 静音 | IQ 模式应忽略/暂停自动静噪对音频的静音，或明确提示用户关闭静噪；`tuner_controller_apply_effective_mute_locked` 不能把 IQ 输出静音掉 | 需要状态机层面的 IQ 保护 |

#### 3.4.4 模拟口 vs I2S 口实操方案

| 路径 | 硬件接线 | 零中频 I/Q | 12 kHz 低中频 | 关键注意 |
|---|---|---|---|---|
| `tef-digital-i2s`（默认，推荐） | TEF6686 I2S WS/BCLK/DATA -> ESP32 GPIO4/5/6（TEF 主模式，ESP32 从模式）；USB UAC 枚举为 `TEF668X Audio` 48k 16-bit stereo | **推荐/唯一干净路径**；L=I、R=Q 经 I2S 原样进 USB UAC；DC 可保留；主机用 SDR++/HDSDR/Dream 打开该声卡 | 支持；TEF I2S 输出 L/R 都放同一 12kHz IF（或 L=IF/R=静音，可配置） | 需要模块引出 I2S（XF 19-pin 已约定改装 Pin6/7/8；高信昌 10-pin 需确认/飞线）；必须旁路 ESP32 enhancer/音量/静音；I2S 48k 对 TEF 内部 ~40.6k 的重采样相位需实测 |
| `tef-analog-adc`（PCM1808） | TEF LCH/RCH -> PCM1808 LIN/RIN -> ESP32 I2S（ESP32 主，48k/32bit I2S，UAC 16bit） | **不推荐**：模拟模块隔直电容 + PCM1808/耦合链路阻隔 DC，零中频载波/低频丢失；且模拟噪声/相位失配影响镜像抑制 | **可用**：12 kHz 在音频带内，只要旁路 enhancer 与 TEF lowcut/highcut；注意 PCM1808 板供电 5V+3.3V、耦合电容、输入阻抗 | 适合没有 I2S 引出的模块；需确认模块 L/R 偏置与电容；关闭所有 AM 低切/高切处理 |
| 模拟 3.5mm AUX 直连外部声卡（主载板 J6） | TEF L/R -> 3.5mm AUX -> PC line-in/声卡 | 不可用（DC 阻断） | 可用（外部声卡以 48/96k 采样） | 不经过 ESP32 UAC，需外部软件把输入当 IF；模块输出电平/偏置以实际模块为准 |
| 原生 DR I2S I/Q（实验） | 需从 TEF668x 芯片 DR_I_DATA/DR_BCK/DR_WS 引脚飞线到 ESP32-S3 I2S；手册标注 TEF6688/6689 | 原生 650/675 kHz 16-bit I/Q（3-wire 或 4-wire），需 ESP32 抽取到 48 kHz UAC | 不适用（原生已是 I/Q） | 上游 `Tuner_Enable_All()` 可把 TEF6686 设成 TEF6689；芯片/模块是否有 DR 引脚、能否接收 650k I2S 待硬件验证；不是当前 PCB 的现成能力 |

**明确结论**：模拟 L/R 口同样支持同时输出立体声正交 I/Q（L=I、R=Q），并不是只有数字 I2S 才能走 I/Q；只是严格 0 Hz 零中频会被模拟链路（模块隔直电容、PCM1808/耦合电容）挖掉 DC 附近分量。因此 Phase 3 的 `PATCH_IQ` 会将“中心频偏”作为可配参数——0 Hz 零中频给 `tef-digital-i2s`，6~12 kHz 低中频立体声 I/Q 给模拟 L/R（`tef-analog-adc` 或 3.5mm AUX）——从而同时覆盖模拟口和数字 I2S 两条路径。

**声卡侧建议**：三个外部工具（Dream DRM30、SDR++、HDSDR、WEFAX/FT8）都能把 USB UAC 的 48 kHz 立体声输入当 IQ 或 12 kHz IF。提供统一命名：`TEF668X Audio` 已是现有 UAC 字符串，**不要改**；IQ 模式通过新 `@IQ` 命令切换后再让用户选择输入通道/正交模式。建议在固件文档中明确：零中频时 L=I、R=Q；12 kHz 低中频时 L/R 均为实数 IF（或明确 L=IF），避免相位约定歧义。

---

## 4. 分阶段实施方案

> 总原则：每个 Phase 都能单独构建、单独回滚；不改旧默认路径；新增能力通过新 `@` 命令/新 JSON 字段/新 NVS key 暴露；不新增抽象层/依赖，除非本 Phase 明确需要；所有 I2C 操作保持互斥，所有失败显式日志/返回错误。

### Phase 1：V3.0.0 补丁层与驱动底座接入 + 零回归构建

**目标**：接入上游基础补丁层和数据存储读写能力，构建稳定、可复现，旧 FM/AM/XDR/音频行为完全不变；为 Phase 2/3 提供 `patch load / patch mode / memory R/W / filter write / chip unlock` 底座。

**涉及文件边界**
- `main/idf_component.yml`、`components/tuner_frontend/idf_component.yml`（依赖 pin 或兼容处理）、`dependencies.lock`（若纳入版控则同步改 `.gitignore`）
- `components/tef6686/tef6686_patch_v102.h`、`tef6686_patch_v205.h`（保持原厂数据不动；可新增注释/校验脚本不修改字节）
- 新增 `components/tef6686/tef6686_patch.c/.h`（建议：补丁表/合并/校验，纯数据与加载算法，避免 `tef6686.c` 继续膨胀）
- `components/tef6686/tef6686.c/.h`（新增 memory R/W、patch variant、fast patch load、clock unlock、startValues；保留旧 API 签名/行为）
- `components/tef6686/CMakeLists.txt`
- `components/tuner_frontend/tuner_controller.c`（仅必要适配/状态字段，默认路径不变）
- `scripts/build_firmware.sh` 不改流程，仅作为验收入口；可选新增 `scripts/check_patch_tables.py`（Phase 1 验收脚本）

**关键工作**
1. 解决依赖漂移：pin `espressif/tinyusb` 或提交 `dependencies.lock`；验证 fresh build 成功。
2. 实现 `tef6686_enter_patch_mode`、`tef6686_patch_load_changes()`：支持 6 字节 patch 项覆盖、2 字节 LUT 覆盖、扩展区零填充、块大小/pause 可配；保持旧签名 `tef6686_init` 的自动识别。
3. 实现 `tef6686_read_memory()` / `write_memory()` / `read_memory_now()`：基于 `i2c_master_transmit/receive`；整次 transaction 持锁；提供 2ms 延迟版本与 no-delay 版本；I2C 1MHz 读取能力可先仅接口预留（Phase 2 启用）。
4. 移植 `basePatch205/102` + `baseLut205/102` 及 `Tuner_Init_Clock` 的内存解锁/`startValues`；先不加载任何新模式补丁、不改 `s_init_tab` 行为（或仅在确认与 v3 一致后同步 FM lowcut 初始化为 off，需单独回归）。
5. 提供 `tef6686_patch_variant_t`（NORMAL/AIR/SSB/NFM/POLAR/IQ 位标志）内部占位；Phase 1 只允许 NORMAL。
6. 写主机侧补丁表校验脚本：校验表项范围、原厂补丁 sha256、叠加载后长度、basePatch 扩展区占用、变体间不非法重叠。

**风险点**
- `Tuner_Write_Memory` 解锁命令写错可能让芯片命令锁死（上游注释警告 `Tuner_Enable_All` 写错码会锁命令）；Phase 1 **不要调用 `Enable_All`**，只用上游验证过的 unlock 命令；所有写入失败显式报错。
- 解锁/startValues 会改变底层 DSP 初始数据，可能影响旧 FM/AM 行为；必须真机 A/B 对比。
- I2C 失败/重试逻辑如果改到旧 `tef_read_cmd`，可能影响 RDS/状态轮询；新 memory R/W 独立实现，不重写旧路径。
- 依赖升级不能顺手改 UAC 行为；Phase 1 只锁版本，不动音频描述符。

**回滚方法**
- 新增代码尽量为独立 `tef6686_patch.*` + 新 API；旧 `tef6686_init` 默认不调用新变体；如需回滚，恢复旧 `tef6686.c` 中初始化路径或通过构建配置关闭 v3 patch（建议编译期宏/Kconfig `CONFIG_TEF_V3_PATCH` 仅用于过渡，最终保留单一主路径；若按 AGENTS 避免多模式 flag，可直接回退 commit）。
- 依赖 pin 本身可独立回退，不涉及运行时代码。

**可自动化验收标准**
- [ ] 干净环境（仅有/锁定依赖）执行 N16R8 和 N8R8 `scripts/build_firmware.sh --board ...` 均成功；记录 app bin/IRAM/DIRAM，要求 app < 0x3C0000、IRAM 不超 16384 B、DIRAM 不超基线 +2 KB（Phase 1 不应显著增加 RAM）。
- [ ] `scripts/check_patch_tables.py` 通过：原厂二进制的 sha256 与上游 v3.0.0 一致；V205 最大项 1023、V102 最大项 1022；basePatch 不越界；LUT 项数不越界。
- [ ] 真机回归（自动化串口脚本 `host/tef_control.py` 或等价工具）：默认启动日志/识别、`VI`/`AI`/`TI`/`SI`；FM 87.5/98.0/108.0 调谐、AM 999/6000/27000 调谐；`T/M/A/B/D/W/Y/Q/F/G/H/I/J/K/S*/C/Z` 旧命令响应与 Phase 0 快照逐行一致（允许时间戳/状态值波动但帧格式/字段值语义一致）；`x` 握手后旧 `S/P/R` 帧可被 `host/web-tuner/protocol.js` 解析；Wi-Fi/Web `/api/state` 字段与原页面完全一致。
- [ ] 上板验证 V102（高信昌）与 V205（如可用）自动识别仍分别加载正确原厂补丁，不发生 `Unsupported TEF patch version`。

---

### Phase 2：V3.0.0 全模式 + FMDX 协议向后兼容扩展 + CW/RTTY/PSK31 解码上报

**目标**：完整接入 V3.0.0 的调谐/解调/滤波/波段能力与机内解码，对外通过**新命名空间**暴露，旧 XDR/FMDX/Web 接口 100% 保持。

**涉及文件边界**
- `components/tef6686/tef6686.h/.c`、`tef6686_patch.c/.h`（新增变体表：`air/demod/ssb/nfm/half/fine/agc/scale/polar`；data memory 滤波器写入；`toneCell`/`followCarrier`/`polar`/`rds2` 基础 API）
- `components/tuner_frontend/tuner_controller.c/.h`（扩展 band 枚举追加、`tef_demod_t`、新设置/状态字段、细步进、seek/scan 兼容策略、事件任务中的 `followCarrier`/NR/AGC 逻辑）
- 新增 `components/tuner_frontend/cw_decoder.c/.h`（移植 `cw.cpp` 的 CW/RTTY/PSK31 算法；无 UI 依赖；提供 `init/reset/feed sample/start/stop/poll text` 接口；采样任务/内存管理放此模块）
- `components/tuner_frontend/CMakeLists.txt`（添加 `cw_decoder.c`）
- `main/xdr_core.c/.h`（新增 `@` 会话命令分发；旧 switch 不变）
- `main/xdr_usb.c/.h`（握手前 `@` 管理命令；`VI` 只追加能力字段或新增 `@CAP`，不改旧字段顺序/含义）
- `main/app_settings.c/.h`（新增 `tuner_ext` 独立 NVS key/namespace 或版本化扩展；旧 v1 blob 读写不变）
- `main/web_server.c/.h`、`main/html/*`（`/api/state`、`/api/tuner-settings` 追加新字段/新路由；旧字段不变；前端可选渐进展示）
- `main/firmware_info.c`（若扩展能力查询，追加字段；不改旧字段）
- `docs/xdr-protocol-compatibility.md`、`README.md`、`README.zh-CN.md`、`docs/audio-streaming-design.md`（同步记录新命令与能力边界）
- `host/web-tuner/*`、`host/tef_control.py`（支持新命令/新字段；保持旧协议解析器兼容）

**关键工作**
1. **补丁层全量移植**：按上游 `Tuner_Patch_Changes` 顺序加载 `base + air + demod + agc + ssb + nfm + scale + half/fine` 或 `base + polar`；实现 `patch_mode` 在 AM/SSB/NFM 间无重载切换；`PATCH_AIR`/`PATCH_POLAR` 触发 fast reload + 重新初始化 + 恢复设置；将 `Tuner_Init` 的 v3 init table 差异（FM Lowcut 默认 off）作为显式行为变更验证，不同时改太多初始化参数。
2. **调谐扩展**：`tef_demod_t` 追加 `AM/USB/LSB/NFM/CW/RTTY/SAM/WFM/PSK/...`；按上游 `SetFreqFine`/`SetFreqAIR` 实现 SSB 频率偏移、10 Hz 精度、AIR 8.33 kHz、扩展 AM 5..32766 kHz、FM 46..327.1 MHz、1 kHz FM step（`Tuner_Set_KHz`）、OIRT 65..74 MHz。旧 `T`/`M` 入口继续只接受原范围，走原逻辑；新 `@TUNE`/`@MODE`/`@BAND` 接受扩展范围/Hz 精度。默认启动与 NVS 缺失仍为旧 FM 87.5。
3. **滤波与后处理**：移植 FM own 28/32/36/42/48 kHz 和 AM 14 档（含 12/17 kHz），保留旧 `F`/`W` 语义；实现 `set_highcut_min/max`、`set_lowcut_min/max`、`set_output_source` 等底层命令封装（供 Phase 3 使用）。
4. **无静音调谐**：`FadeSpeed`/mute timing 写入作为新命令/选项，默认关闭或按旧行为；不改变 seek/scan 静音。
5. **CW/RTTY/PSK31**：
   - `cw_decoder` 使用 `Tuner_Read_Memory_Now` 采样 `toneCell()` 两单元（V205 `0x17C3/0x17C4`；V102 `0x07FE/0x07FF`），独立 FreeRTOS 任务（优先级低于 audio/高于 idle，stack ~2KB，PSRAM 可选），仅在 `@DECODER,on` 且模式为 CW/RTTY/PSK 时运行；调谐/模式切换/退出自动清理。
   - 解码文本行缓冲（避免每字符刷串口）；新帧 `@DEC,<mode>,<text>`（或明确转义）仅发送给显式开启的会话；HTTP `/api/state` 新字段 `decoder` 不改变旧字段。
6. **OIRT 极化立体声 / RDS2**：
   - Phase 2 优先 V205 polar stereo（完整 `polarPatch205` + `Tuner_Polar`）；V102 按上游限制仅在 OIRT 频段支持。
   - RDS2 可选：V205 复用 polar decoder + `rds2.cpp` 解码任务；能力查询声明 `rds2: v205-only / v102-not-with-polar`；不改变传统 RDS `P/R` 推送。
7. **协议扩展命名设计（建议）**：所有新命令用 **`@` 前缀**，旧 XDR 客户端不会发送 `@`，因此零碰撞风险；握手前也可识别 `@` 配置命令。
   - `@CAP` → 能力/版本/支持的 demod/滤波器/IQ/decoder 限制（JSON-like key=value）
   - `@MODE,<am|usb|lsb|nfm|cw|rtty|sam|wfm|air|...>`
   - `@BAND,<FM|LW|MW|SW|AIR|OIRT|...>`（仅在需要时）
   - `@TUNE,<hz>`（统一 Hz 精度，带 band/mode 校验；响应 `@T,DONE` 或 `@ERR,range`）
   - `@FILTER,<...>` / `@BW,<hz>`（扩展带宽；旧 `W`/`F` 不变）
   - `@STEP,<hz>`（1 kHz FM / 8.33 kHz AIR / SSB 10/100 Hz；默认仍旧步进）
   - `@AGC,<...>`（新 AM/SSB AGC；旧 `A` 不变）
   - `@DECODER,<off|cw|rtty|psk>`、`@DEC,...` 上报；解码参数如 pitch/shift/baud 可通过 `@DECODER,...` 配置
   - `@IQ,...` 留到 Phase 3 注册，但 Phase 2 的 `@CAP` 可返回 `iq_supported=0`
   - 所有 `@` 命令需要 `@ERR,<code>` 显式错误与状态回显；不得向旧客户端推送未知帧（只在 `@` 命令或新订阅后推送 `@` 帧）。
8. **Web/API 扩展**：`/api/state` 追加 `demod`, `filter`, `step_khz`, `air_band`, `decoder_text`, `capabilities` 等；`/api/tuner-settings` POST 仅处理出现的键，缺省保持现值；旧 `audio_mode`/`fm_bandwidth_khz`/`am_bandwidth_khz` 语义不变；新设置独立 NVS key；旧设置缺失/损坏仍回落默认。
9. **资源控制**：IRAM 已满，所有新函数默认放 flash（不要 `IRAM_ATTR`）；新增任务 stack 总量需检查 internal RAM（建议 decoder buffer 放 PSRAM 或静态小缓冲，避免超过 ~10-20KB 内部 RAM 余量）；补丁数据放 flash rodata。

**风险点**
- **补丁变体互斥与状态恢复**：AIR/POLAR/SSB/NFM 切换需要重载补丁、重新初始化时钟/寄存器；若失败保持静音并报错；中途残留旧设置可能造成无声/错误带宽。
- **V102 vs V205 行为差异**：V102 不支持所有 V3 能力（polar/RDS2 互斥、LUT 少、部分滤波器行为不同）；必须按版本能力返回 `@ERR` 而不是静默降级。
- **V102/V205 的 V3 补丁是否依赖 `Tuner_Enable_All`**：上游在 `Tuner_Init_Clock` 总是调用 `Tuner_Enable_All`；若只搬 base/变体不调用可能部分功能不通，调用又可能改变芯片识别/行为；Phase 2 需真机对照验证，作为开关/实验项谨慎启用。
- **I2C 负载/实时性**：CW 采样 2ms 一次 + 15Hz 状态轮询 + Web/HTTP 访问可能增 I2C 总线延迟；1MHz 仅用于批量读，需保证 400kHz 默认稳定。
- **协议解析/旧客户端**：新增 `@` 帧若误用旧前缀会被 `host/web-tuner/protocol.js` 等忽略但可能被 fm-dx-webserver 误会；坚持 `@` 前缀并测试旧客户端。
- **NVS 兼容**：不能在 `tuner_cfg/settings` v1 struct 里直接加字段导致旧 blob 尺寸不匹配丢失旧设置；新扩展键必须独立。
- **音频路径误改**：Phase 2 不应改变 `audio.c` 的默认处理；仅加 decoder 采样任务。

**回滚方法**
- 新功能全部通过 `@` 命令/新字段启用，旧路径不改；如出问题可先禁用/回退 `@` 命令分发或通过编译宏关闭 `cw_decoder`/新补丁表；恢复 Phase 1 commit 即回到基础补丁但保留依赖 pin。
- 每次补丁变体切换失败自动回退到 NORMAL patch 并恢复默认静音状态；提供 `@RESET`/`README` 恢复流程（或 USB CDC `SR` 重置设置，复用现有）。

**可自动化验收标准**
- [ ] 构建矩阵：N16R8/N8R8 成功；app < 0x3C0000；IRAM 仍 < 16384 B；DIRAM 增长记录阈值（如不超过 ~20KB，确保 internal RAM 余量 > ~100KB）；新增 patch rodata 体积记录。
- [ ] 静态校验脚本：所有新补丁表项索引合法；`base+air+demod+agc+ssb+nfm+scale+half+fine` 与 `base+polar` 各自合并镜像无未授权覆盖冲突（允许上游定义的重叠）；V102/V205 各自最大项正确。
- [ ] 主机侧协议 golden test（Python + `host/web-tuner/protocol.js` 或解析脚本）：对旧命令 `x/T/M/A/B/D/W/Y/Q/F/G/H/I/J/K/S*/C/Z/V?/VQ/x/X` 的输入/输出交易快照与 Phase 0 基线一致（不因新增命令改变旧响应）；旧 `protocol.js` 解析器解析新旧混合流不报错。
- [ ] `@CAP`/`@MODE`/`@TUNE`/`@FILTER`/`@BW`/`@STEP` 单元/协议脚本覆盖越界值、版本差异、非法模式返回 `@ERR`；确认旧 `T` 输入 143999/108001 等边界行为与基线一致。
- [ ] CW/RTTY/PSK31 主机侧测试：`cw_decoder` 纯逻辑编译为 host C 测试，输入合成 CW 点划/ RTTY ITA2 比特/PSK31 varicode 基带样本，断言输出字符串、重置行为、阈值鲁棒性；在真机用信号发生器/音频源做台架冒烟。
- [ ] 真机台架回归（如有 V102/V205 板 + 可控射频源/音频源）：FM/AM 旧参数、SSB USB/LSB 解调、SAM 追踪、NFM、AIR 8.33 步进、扩展 AM/FM 边界、1 kHz FM step、OIRT polar（V205）、AM 14 档/FM 5 档滤波器、无静音调谐；Web `/api/state` 旧字段值与旧页面渲染回归；NVS 旧设置升级后保留、重启默认模式仍 FM 87.5。

---

### Phase 3：IQ over 声卡实验补丁（12 kHz 低中频 + 立体声 L=I/R=Q 双模式 + 开关保护 + 单测/仿真校验）

**目标**：在 Phase 2 底座上实现可回退的实验性 IQ 输出，默认完全关闭；提供 12 kHz 低中频单声道和（V205 优先）立体声零中频 I/Q；不破坏任何旧路径。

**涉及文件边界**
- `components/tef6686/tef6686_iq_patch.c/.h` 或并入 `tef6686_patch.c/.h`（新增 `iqPatch205` / `iqPatch102` 数据表；`PATCH_IQ` 变体，互斥）
- `components/tef6686/tef6686.c/.h`（`tef6686_iq_enter(mode)` / `iq_exit()` / `iq_get_status()`；内存指针路由 `X[18FC]/X[18FD]` 或 `X[0751]/X[0752]`；后处理 bypass 命令；失败回滚）
- `components/tuner_frontend/tuner_controller.c/.h`（IQ 状态机、保护条件、入口前保存/退出恢复 settings、屏蔽 seek/scan/auto-squelch/squelch mute、事件任务停止 RDS/CW/polar）
- `components/tuner_frontend/audio.c/.h`、`audio_enhancer.c/.h`（新增 raw IQ passthrough：跳过 enhancer、音量/静音处理、UAC 音量/静音固定；不改 UAC 描述符/采样率）
- `main/xdr_core.c`（注册 `@IQ,<off|lowif12|iq0>` 与新状态/错误回显；`@CAP` 增加 IQ 能力；旧命令不变）
- `main/web_server.c`、`main/html/*`（可选 IQ 状态/开关字段；默认关闭，页面旧功能不变）
- `scripts/host_iq_sim.py` 或 `host/iq_verify.py`（主机侧 DSP 数学仿真 + 台架采集分析脚本；Python 标准库/已有环境依赖最小化）
- `docs/audio-streaming-design.md` + 新增 `docs/iq-over-soundcard.md`（接线、协议、SDR 软件设置步骤）

**关键工作**
1. **入口开关保护（必须在任何 DSP 改动前完成）**：
   - 仅允许 `@IQ,...` 在会话内显式开启；**默认关闭，不写入启动默认状态**（NVS 可只保存最近选择但启动强制 off，或完全不持久化；建议默认不持久化，避免变砖/误开）。
   - 拒绝条件：正在 scan/seek；当前 patch 版本不支持（V102 视能力仅 lowif12 或 unsupported）；`tef-analog-adc` profile 下拒绝 `iq0`（可允许 `lowif12` 并警告隔直电容）；补丁重载失败；I2C memory 操作失败；电压/其他不允许。返回明确 `@ERR,<code>`。
   - 进入前：`abort_seek`, stop scan, 停 CW/RDS2/polar/decoder，保存当前 `app_tuner_settings_t`/demod/filter/volume/mute 等，静音并等待 audio buffer 清空；从 `PATCH_NORMAL` 或当前变体 fast reload 到 `PATCH_IQ`（若失败则重载 NORMAL 并恢复，保持静音或恢复旧声音）。
   - 退出：停止 IQ patch，重载 NORMAL/原变体，重新初始化时钟/init tab/apply 保存的设置，恢复音量/静音、滤波器，取消 `audio raw passthrough`，重新允许 squelch/seek；失败也保证回到安全 NORMAL 状态并报错。
2. **DSP 补丁原型（建议先 V205 12 kHz 低中频，后零中频）**：
   - 复用 polar 状态/表空间与输出单元：V205 `X[1A5E]/X[1A5F]`，音频指针 `X[18FC]/X[18FD]`（默认 `X[18AD]/X[18AE]`）；V102 输出 `X[0D1E]/X[0D1F]`，指针 `X[0751]/X[0752]`（默认 `X[08F9]/X[08FA]`）。
   - 12 kHz 低中频：在 AM 检测器/帧 hook 取 `X[0533]/X[050F]`（V205）或 `X[051A]/X[04F6]`（V102），实现 12 kHz NCO（查表/相位累加）+ 低通（参考 `polarCoef` 32 阶结构）输出单路实信号；写入一路输出单元并让左右声道指向它（或复制到两路）；调谐频偏/符号约定记录在案。
   - 零中频 I/Q：重建 `I=A*cos(φ)`、`Q=A*sin(φ)`（或从检测器内部取正交分量，视微码可达性），两路低通后写 `X[1A5E]`/`X[1A5F]`（或 IQ 专用单元），`X[18FC]=I单元`、`X[18FD]=Q单元`；每次轮询/模式变化重写指针（参考 `Tuner_Polar` 每次重写）；确认 L/R 顺序、符号、缩放和无 90° 相位失配。
   - 若采用“DR I/Q 原生”作为 Phase 3 旁路 spike：先写独立硬件测试固件分支/脚本，验证 `Set_DigitalRadio`/`Set_DR_Options`/`Get_Interface_Status` 在 TEF6686（经 `Enable_All` 变 TEF6689）上是否返回 650/675 kHz 及能否在 DR 引脚抓到 I/Q；不通过则不进入主线。必须与主线补丁方案分开，避免混淆风险。
3. **后处理与音频旁路**：
   - TEF 侧按 3.4.3 关闭所有 AM/FM 音频后处理与低切/高切/Softmute/NB/CoChannel/Deemphasis；音量 0 dB、取消静音、关闭 auto-squelch 对音频的 mute；12/17 kHz 自定义 AM 滤波器按模式选择；退出恢复保存值。
   - ESP32 `audio.c`：新增 `audio_set_raw_iq(bool)`，`audio_task` 在 raw 模式下跳过 `audio_process_buffer` 和 `audio_enhancer_process_i16`，保持 16-bit→16-bit memcpy；UAC 音量/静音控制回调在 raw 模式下固定 0 dB/unmuted（或显示 raw 状态）；不改 UAC 描述符/48k 格式；`audio_buffer` 仅在 host 端有断流时丢最旧（保持现有行为，但 IQ 对断流敏感，需诊断计数）。
   - 主机侧继续以 `TEF668X Audio` 48k stereo S16_LE 采集；文档说明 L/R 约定。
4. **单测/仿真校验**：
   - 主机侧 `host_iq_sim.py`：用相同 NCO/32-tap 滤波器系数、符号约定模拟 1 kHz AM/SSB/IF 信号，生成 48 kHz 复数序列，验证 I/Q 相位关系、镜像抑制、12 kHz 低中频频谱位置；生成“期望 L/R 样本向量”作为 DSP 补丁的数学基线。
   - 补丁表检查脚本加入 IQ 变体：验证 `PATCH_IQ` 独占、覆盖项在允许集合内、LUT 项合法、V205/V102 资源预算；禁止 IQ 与 polar/SSB 同时加载。
   - 硬件台架脚本（有设备时）：通过信号发生器注入 1 kHz AM 调制载波（MW/SW/多个频率），PC 录制 UAC 48k stereo WAV 10s，自动计算 FFT、I/Q 相位差/镜像抑制、12k 低中频峰、直流偏移、SNR；自动运行 `@IQ,lowif12` → 验证 → `@IQ,iq0` → 验证 → `@IQ,off` → 验证旧 AM 音频恢复；记录 UAC ring 溢出/欠载诊断。
5. **模拟口/I2S 文档与限制检查**：`@CAP` 返回当前有效路径；若 profile 为 `tef-analog-adc` 且 `iq0` 请求则返回错误；`lowif12` 允许但文档明确隔直电容/切低切要求；模拟 3.5mm AUX 使用单独说明。

**风险点**
- **最大风险：DSP 微码补丁是本项目从未做过的反向工程工作**；上游没有现成 IQ patch，只有 polar/SSB 作为结构先例。需要预留原型调试时间，且 V102 可能无法容纳完整 I/Q。
- **相位/符号/缩放错误**：L=I/R=Q 反了或 Q 符号反了会导致 SDR 镜像；需用数学仿真 + 台架已知频率信号双重验证；12 kHz 低中频 vs 零中频的命令/文档命名必须清晰。
- **TEF 内部 40.6k→48k 重采样与 I2S/UAC 时钟漂移**：现有 UAC 音频链是固定环形缓冲、无反馈重采样；IQ 对相位连续性/丢样本更敏感；若出现断流/溢出需评估 PSRAM 缓冲或 UAC 反馈（Phase 3 仅实验，不能影响普通音频）。原有 `docs/audio-streaming-design.md` 已指出时钟域漂移是已知风险。
- **音频静音/状态机误操作**：`tuner_controller` 的 auto-squelch、seek mute、`apply_effective_mute_locked()` 可能在 IQ 模式把声音静音；必须显式 raw 模式旁路并测试。
- **切回/失败恢复**：patch reload 失败/掉电/看门狗可能让 tuner 停在缺失补丁状态；必须有超时、错误日志、强制 NORMAL 重载路径；不能把 IQ 状态写进启动默认 NVS。
- **IRAM 满 + 任务内存**：新增 decoder 采样任务/STATE/缓冲区需用 PSRAM 或复用现有 task，注意 stack/internal RAM；新补丁表放 flash。
- **范围膨胀**：FM 零中频 IQ（MPX 域）与 AM IQ 机制不同，Phase 3 建议明确以 **AM/LW/MW/SW 的 DRM/WEFAX/FT8 场景**为交付目标；FM MPX/立体声 MPX 已有 `Set_Specials(1)` + MPX patch 能力，可作为后续独立条目，不阻塞 AM IQ。

**回滚方法**
- 运行时不启用即默认旧行为；`@IQ,off` 恢复 NORMAL 补丁 + 原设置；如固件异常，硬件复位后因 IQ 不持久化而启动旧默认；保留上一版 release OTA 回滚。
- 代码上 IQ 补丁/路由作为独立文件 + 独立 `@IQ` 分发，出现回归可仅回退 Phase 3 commit，Phase 1/2 保留。

**可自动化验收标准**
- [ ] 构建：N16R8/N8R8 成功；app 分区余量 > 0；IRAM 不超限；新增任务/缓冲区内存用量有静态检查/日志记录；无新编译器 warning 增长。
- [ ] 静态/数学测试：`check_patch_tables.py` 校验 IQ 变体合法性 + 与 polar/SSB 互斥；`host_iq_sim.py` 通过（已知 tone 的 I/Q 相位差、12k IF 峰位置、镜像抑制理论值符合阈值），且仿真系数直接来自固件表，避免“仿真一套、固件一套”。
- [ ] 保护路径自动化（可在设备/桩测试注入错误）：扫描中 `@IQ,on` 返回 `@ERR,busy`；`tef-analog-adc` + `iq0` 返回 `@ERR,unsupported_profile`；模拟补丁加载/I2C 失败后固件仍能回到 NORMAL 且旧调谐可用（日志/状态断言）；IQ 未开启时音频二进制输出与 Phase 2 基线一致（同一主机采集对比）。
- [ ] 真机台架（需要 V205 板和射频信号源/环回）：注入 1 kHz AM 载波，PC 用脚本采集 UAC：`lowif12` 模式下 12 kHz 中心 ±1 kHz 边带峰正确、无 DC 依赖；`iq0` 模式下 L/R 正交相位/镜像抑制达到预设阈值（例如镜像抑制 ≥ 30-40 dB，视 TEF/硬件实测基线调整，不先拍脑袋定高门槛）；`@IQ,off` 后普通 AM/FM 音频恢复、`S/P/R` 旧帧正常、无静音残留。
- [ ] 文档/兼容：旧 XDR 命令/旧 Web 页面在 IQ 支持固件上与 Phase 0 基线一致；`host/web-tuner` 旧解析器不受 `@` 帧影响；重启后默认仍正常 FM/AM 音频。

---

### Phase 4：综合回归、真机验证指引与文档

**目标**：把 Phase 1-3 的能力固化为可发布/可回滚版本，完善文档、台架与现场验证流程，清理临时/实验开关，确保 V102/V205、N16R8/N8R8、两种音频 profile 全矩阵可验证。

**涉及文件边界**
- `docs/xdr-protocol-compatibility.md`（新增 `@` 命令兼容矩阵、旧命令红线、能力矩阵）
- `README.md` / `README.zh-CN.md` / `docs/audio-streaming-design.md` / `docs/iq-over-soundcard.md`
- `docs/` 新接线/配置说明（模块 I2S 引出、模拟口隔直、PCM1808、信号源/软件设置 SDR++/HDSDR/Dream）
- `scripts/`（构建矩阵、patch 校验、台架回归脚本；是否新增测试脚本按仓库习惯保持最小）
- `.github/workflows/ci.yml`（可选：把 N8R8 纳入 CI 矩阵、增加 patch 校验脚本；依赖 pin 后 CI 可复现）
- 清理临时实验代码/调试日志，确保无 `/tmp`/`.local` 引用，`git status` 干净

**关键工作**
1. 全矩阵回归：N16R8/N8R8 × V102/V205（如硬件可得）× `tef-digital-i2s`/`tef-analog-adc`；旧固件→新固件 OTA 升级和回退；NVS 旧配置保留/损坏回退默认。
2. 真机验证指引：分阶段检查清单（启动日志、识别版本、旧 XDR 握手、各模式调谐、滤波器、RDS、CW/RTTY/PSK、AIR、polar/RDS2、IQ 12k/IQ0、模拟/I2S 接线、声卡/SDR 软件配置）。
3. 性能与稳定性：长时间运行（Wi-Fi + USB CDC + UAC + XDR 15Hz + decoder/IQ）内存泄漏/heap 监控、I2C 错误率、音频 ring under/overflow 诊断、Wi-Fi 功率模式对音频/I2C 的影响。
4. 版本/能力文档：明确 V102 vs V205 支持差异（RDS2/polar/IQ 空间）、哪些功能需 V205、哪些仅实验；不要声称未验证的 IQ 性能；记录已知限制（模拟口不能零中频、V102 IQ 限制、IRAM 余量、依赖 pin）。
5. 发布构建：确认 `scripts/build_release_profiles.sh` 产生 N16R8/N8R8 合并镜像与校验，更新 manifest 中的默认 profile 说明（保持默认 `tef-digital-i2s`）。

**风险点**
- 文档/协议前后不一致导致老客户端回归；必须把“旧命令红线”写成可执行 golden test 并纳入回归。
- 不同模块晶振/引脚/是否引出 I2S 导致现场差异；文档必须按模块型号给接线表，要求用户核对晶振（4/9.216/12/55 MHz）和 I2S 引脚。
- 实验 IQ 开关若隐藏/默认开启会破坏普通用户；保持默认关闭、显式错误提示、恢复路径清晰。
- CI 中依赖/工具版本漂移；通过 pin/兼容宏和构建矩阵缓解。

**可自动化验收标准**
- [ ] CI/本地 `scripts/build_release_profiles.sh` 成功；N16R8+N8R8 产物/MANIFEST/SHA256 生成；旧 commit 构建产物对比 app 大小预算/IRAM 红线。
- [ ] `scripts/check_patch_tables.py` + 主机侧 decoder/IQ 数学测试全部通过。
- [ ] 自动化台架回归脚本（设备连接时）：依次执行旧 XDR 全命令 golden 脚本、V3 新模式 smoke、decoder、IQ 开关/回退、Web API 旧字段一致性、重启默认状态检查；输出 pass/fail 报告；无设备时至少静态/主机测试通过并在报告中明确“仍需上板验证”项。
- [ ] 升级/回退测试：旧版本 NVS（tuner_cfg/settings v1、device_cfg/routing v1、audio/profile、audio/enhancer、晶振/鉴权/Wi-Fi）升级到新固件后旧值生效；清除新键后回落默认；非法/截断 NVS 不擦分区且回退默认（符合 AGENTS NVS 约束）。

---

## 5. 精确文件清单

### 5.1 现有必须关注的文件（本次调研实际读取/核对）

**构建/依赖**
- `CMakeLists.txt`、`main/CMakeLists.txt`、`components/tef6686/CMakeLists.txt`、`components/tuner_frontend/CMakeLists.txt`
- `main/idf_component.yml`、`components/tuner_frontend/idf_component.yml`
- `sdkconfig.defaults`、`sdkconfig.defaults.flash8m`、`sdkconfig.defaults.audio-tef-digital-i2s`、`sdkconfig.defaults.audio-tef-analog-adc`、`sdkconfig.defaults.xtal*`
- `partitions.csv`、`partitions-8mb.csv`、`scripts/build_firmware.sh`、`scripts/build_release_profiles.sh`、`.github/workflows/ci.yml`、`.gitignore`

**TEF 驱动**
- `components/tef6686/tef6686.c`、`components/tef6686/tef6686.h`
- `components/tef6686/tef6686_patch_v102.h`、`components/tef6686/tef6686_patch_v205.h`
- `components/tef6686/tef6686_xtal_config.c/.h`、`components/tef6686/Kconfig.projbuild`

**前端/音频/协议/设置**
- `components/tuner_frontend/tuner_controller.c/.h`
- `components/tuner_frontend/audio.c/.h`、`audio_enhancer.c/.h`、`audio_profile.c/.h`、`audio_buffer.c/.h`、`quality_history.c/.h`、`rds_decoder.c/.h`、`tusb_config.h`、`usb_audio_desc.h`、`Kconfig.projbuild`
- `main/main.c`、`main/usb_cdc.c/.h`、`main/usb_descriptors.c/.h`、`main/xdr_core.c/.h`、`main/xdr_usb.c/.h`
- `main/app_settings.c/.h`、`main/web_server.c/.h`、`main/html/index.html`、`main/html/settings.html`、`main/html/system.html`、`main/html/common.js`、`main/html/common.css`、`main/firmware_info.c/.h`、`main/wifi_manager.c/.h`、`main/auth_manager.c/.h`

**文档/主机工具**
- `README.md`、`README.zh-CN.md`、`docs/xdr-protocol-compatibility.md`、`docs/audio-streaming-design.md`、`docs/wifi-web-control-design.md`、`docs/项目设计.md`、`docs/User_Manual_TEF6686.pdf`（用于手册核对）、`docs/stm32-tef6686-接线参考.md`
- `hardware/pcb/tef-headless-tuner-carrier/README.md`、`docs/module-interface.md`、`.kicad_sch`
- `host/tef_control.py`、`host/web-tuner/protocol.js`、`main.js`、`scan.js`、`README.md`、`host/tef-web-tuner-win/*`

**上游参考（外部，未放入仓库）**
- `PE5PVB/TEF6686_ESP32` v300：`src/Tuner_Interface.cpp`（1653 行，含全部补丁/内存/DSP hook/polar/RDS2/MPX）、`src/Tuner_Interface.h`、`src/Tuner_Patch_Base.h`、`src/TEF668X.cpp/.h`、`src/Tuner_Drv_Lithio.cpp/.h`、`src/cw.cpp/.h`、`src/rds2.cpp/.h`、`src/constants.h`、`src/config.h`、`platformio.ini`、`TEF6686_ESP32.ino`、`src/gui.cpp`、`src/comms.cpp`
- 本地参考 `.local/TEF6686_ESP32`（已核实为 v300 / b44eed0，主上游对照目录，只读）、`.local/FM-DX-Tuner`（协议 golden 来源）、`.local/xdr-gtk`

### 5.2 建议新增文件（按 Phase）

| Phase | 文件 | 作用 |
|---|---|---|
| 1 | `components/tef6686/tef6686_patch.c/.h` | 补丁表、变体合并、内存读写、patch load/mode；避免在 `tef6686.c` 堆大表 |
| 1/2 | `scripts/check_patch_tables.py`（或同类最小脚本） | 补丁 SHA/索引/重叠/LUT 静态验收 |
| 2 | `components/tuner_frontend/cw_decoder.c/.h` | CW/RTTY/PSK31 无头解码器+采样任务，替代上游 `cw.cpp` UI 绑定 |
| 2/3 | `components/tef6686/tef6686_iq_patch.c/.h`（或并入 `tef6686_patch.c`） | IQ 专属补丁表/路由/开关状态机 |
| 2/3 | `host/tef_control.py` 扩展或新增 `scripts/tef_regression.py` | 串口协议 golden / 台架自动化 |
| 3 | `scripts/host_iq_sim.py`（或 `host/iq_verify.py`） | IQ 数学仿真/台架采集频谱+相位验证 |
| 4 | `docs/iq-over-soundcard.md`、`docs/v3-modes.md`（可合并进现有文档） | 接线、命令、声卡/SDR 配置、限制与验证指引 |
| 1 | 依赖 pin：`main/idf_component.yml` 修改或提交 `dependencies.lock`（调整 `.gitignore`） | 修复 fresh build tinyusb 0.21 失败 |

> 不建议新增：新的音频 profile 名/新 USB 描述符/新分区/新 NVS 大结构；不要修改 `app_settings_tuner_settings_t` v1 blob 布局；不要修改 `audio_profile.h` 的 48000 Hz 常量来“顺手支持 44.1k”。

---

## 6. 仍需确认/上板验证的问题

1. **实际硬件**：手头 V102（高信昌 10-pin）是否只有模拟 L/R，能否引出 I2S？V205 模块型号与晶振？主载板 J6 模拟耦合电容值/偏置？这些直接决定 Phase 2 AIR/SSB 和 Phase 3 IQ 的可用路径。
2. **依赖策略选择**：锁 `tinyusb 0.19.0~3` vs 适配 0.21+ 的 4 参数 `TUD_AUDIO_EP_SIZE`；建议 Phase 1 先锁定并修复 CI 可复现，再单独立项升级。
3. **`Tuner_Enable_All`（TEF6689 模拟）**：是否默认启用？是否会影响旧 FM/AM/RDS/Identification？以及 DR 原生 I/Q 引脚是否可用——需要独立实验，不影响 Phase 1/2 主线。
4. **IQ DSP hook 点**：AM 检测器 `demodPatch` 入口/hook 的具体指令空间分配和采样率域（~40.6k vs 48k）、`X[18FC]/X[18FD]` 是否会被调谐/模式命令重写、TEF I2S 内建重采样对 L/R 相位一致性，需微码原型和上板实测。
5. **V102 IQ 能力承诺**：建议先只承诺 V205 IQ 原型；V102 是否只做 12k 低中频或直接返回不支持，需要评估微码空间和实际需求后决定。
6. **RDS2 范围**：V205 完整支持、V102 与 polar 互斥；是否需要把 RDS2/高级 RDS 字段加入 XDR/Web 协议，需确认 fm-dx-webserver/上位机是否有消费端，避免做无消费端的复杂功能。
7. **CW/RTTY/PSK31 文本上报格式**：建议 `@` 新帧 + Web 字段，需要与目标上位机/用户约定字段、行缓冲/最大长度、字符转义；不能复用旧 `P/R/S/U` 帧前缀。
8. **模拟口 vs I2S 用户路径**：是否要求高信昌 10-pin 用户也能用 IQ；若必须支持，只能走 `tef-analog-adc` + 12 kHz 低中频，需明确“不支持零中频”。
9. **音频时钟域**：现有 UAC/I2S 无反馈重采样，IQ 长时间录制漂移/溢出是否可接受；若不可接受，需要单独评估 UAC feedback/PSRAM 缓冲，不应在 Phase 3 悄悄扩大范围。

---

*报告生成：Phase 0 只读调研；未改仓库源码；工作区已保持 `git status` 干净。*
