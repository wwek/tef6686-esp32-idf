# IQ over 声卡：TEF6686 AM IQ 输出设计与使用指南

> **历史归档文档提示**：本文记录了 Phase 3A/3B 设计与早期命令形态（如 `@IQ`、`@DISC`、`@MODE,iq|disc`）。现行对外协议契约与命令语法已收口至唯一权威规范 [xdr-protocol-compatibility.md](xdr-protocol-compatibility.md)（统一使用 `@SIG` 与 `@BW`）。

本文档对应 Phase 3A/3B 及并列 DISC（`tef6686_iq_patch.{h,c}`、`tef6686.{c,h}`、`tuner_controller.{c,h}`、`audio.{c,h}`、`main/xdr_core.c`、`scripts/host_iq_sim.py` 与 `docs/iq-over-soundcard.md`），描述 TEF6686 V205/V102 在 AM/LW/MW/SW 下把解调器基带送到声卡的理论设计、固件入口、接线、软件配置、验证与回滚流程，并补充并列 **`DISC` 鉴频器原始基带直出** 与 **`IQ` 12/17 kHz 带宽切换**。固件已接线 `PATCH_IQ`、`@IQ`/`@MODE,iq`、`@DISC`/`@MODE,disc` 安全开关和 ESP32 raw passthrough，但全部新路径默认关闭、不持久化到 NVS，且 IQ/DISC 真机信号验证仍需按下文台架清单执行。

> 重要状态说明（先看这里）
>
> - **`lowif12`（12 kHz 低中频单声道实信号）**：直接复用上游 v3.0.0 已在真实硅片上使用的 `demodPatch` + `ssbPatch` + `scalePatch` 检测器链路，不新增微码操作码，属于**已核实的上游补丁原语复用**。固件集成（重新加载 `PATCH_IQ`、后处理旁路、音频路由）仍需上板回归。
> - **`stereo_offset`（6/8/12 kHz 立体声偏置 I/Q）与 `zero_if`（0 Hz 零中频 I/Q）**：I 路复用上游 SSB 检测器，Q 路复制检测器并尝试把相位减去 `0x4000`（π/2）。**Q 路相位偏移 prelude、输出单元地址替换、检测器调用链和 LUT 使能均为 `DRAFT / UNVERIFIED_ON_SILICON`**，必须按本文“真机验证清单”上板校准，未通过前不要当作可用功能发布。
> - **V102**：补丁镜像相对 `basePatch102` 只有 65 个可替换槽位，**只支持 `lowif12`，不支持立体声 `stereo_offset`/`zero_if`**；调用 `tef6686_iq_get_patch_tables(102, ...)` 查询立体声模式会明确返回 `ESP_ERR_NOT_SUPPORTED`。
> - 本文档中的地址、微码事实以仓库内只读参考 `PE5PVB/TEF6686_ESP32` v3.0.0（tag `v300`）源码与 `components/tef6686/tef6686_patch.c` 为准；仿真数字来自 `scripts/host_iq_sim.py` 的实测输出。

---

## 1. 三种模式与 L/R 约定

| 模式 | `tef_iq_mode_t` | L 声道 | R 声道 | 中心频率 | 模拟口（3.5 mm / PCM1808） | 数字 I2S（`tef-digital-i2s`） | 状态 |
|---|---|---|---|---|---|---|---|
| `off` | `TEF_IQ_OFF = 0` | 原音频 | 原音频 | — | 正常 | 正常 | 默认，不持久化 |
| `lowif12` | `TEF_IQ_LOWIF12 = 1` | 实数 IF | 同 L（实数 IF） | +12 kHz | **推荐** | 支持 | 上游原语已核实；集成需上板 |
| `stereo_offset` | `TEF_IQ_STEREO_OFFSET = 2` | `I = A·cos(φ − ωt)` | `Q = A·sin(φ − ωt)` | 默认 8 kHz（可选 6/8/12 kHz） | 支持（避开隔直凹陷） | 支持 | **DRAFT / 待硅片校准** |
| `zero_if` | `TEF_IQ_ZERO_IF = 3` | `I` | `Q` | 0 Hz | **禁止使用**（隔直电容/耦合会挖掉载波与近 DC 分量） | **唯一干净路径** | **DRAFT / 待硅片校准** |

### 1.1 L/R 与相位符号

- 立体声 IQ 模式统一约定 **L = I，R = Q**：
  - `I = A·cos(φ − ωt)`
  - `Q = A·cos(φ − ωt − π/2) = A·sin(φ − ωt)`
- 在 16-bit 满量程圆周（`0x10000` = 360°）中，**`0x4000` = 90°**。Q 与 I 相差 −90°（即 R 相对 L 滞后 90°）。部分 SDR 软件按 `I + jQ` 解释时若镜像，需要在软件里勾选 **Swap I/Q** 或 **Invert Q**；以实际频谱镜像测试为准。
- `lowif12` 只输出实数低中频：L、R 都是同一个 12 kHz IF 信号（硬件单声道 AM 路径天然复制到 L/R）。主机可以用 SDR 软件的 “real IF/IF input” 处理，或自己做 Hilbert/复数混频；**不要**把 `lowif12` 当成 L=I/R=Q 的复数信号输入。
- AM 调制的基带是实数包络（理想调谐到载波时 Q≈0）；立体声 IQ 模式要测 IRR/正交相位，台架信号源应使用**复数 I/Q 源（DRM 激励器、SDR 发射板）或单边带（SSB）信号**，不要用普通双边带 AM 单音来要求 90° 相位差。

### 1.2 相位步进与中心频偏

`tef6686_iq_calc_shift_for_offset_hz(offset_hz, sample_rate_hz, mirrored)` 返回 16-bit 相位圆周下的每样本相位增量，和上游 `SetFreqFine()` 的整数截断一致：

```text
shift = trunc(offset_hz * 65536 / 40612)
mirrored = true 时取 -offset_hz
```

内部检测器/DSP 采样率为 **40,612 Hz**，现有 UAC 输出固定为 **48,000 Hz**（`TEF668X Audio`，S16_LE 立体声），两者之间由 TEF 内部重采样衔接。常用值（`sample_rate_hz = 40612`）：

| 目标中心频偏 | `shift`（16-bit 相位单位/样本） | 截断残差（Hz） | 1 秒相位漂移（°） |
|---:|---:|---:|---:|
| 0 Hz（`zero_if`） | 0 | 0 | 0 |
| 6,000 Hz | 9682 | −0.162 | −58.3 |
| 8,000 Hz | 12909 | −0.423 | −152.2 |
| 12,000 Hz（`lowif12` / 可选 `stereo_offset`） | 19364 | −0.324 | −116.6 |

> 残差来自 16-bit 相位字长截断，表现为整个频谱的微小中心频偏，**不会**在共享同一 NCO 的 I/Q 两路之间产生镜像（镜像来自两路幅度/相位失配、模拟器件误差和重采样差异）。主机 SDR 可按实际中心微调 LO；如果 Phase 3B 需要更小残差，可在保持 `shift` 为整数的前提下做四舍五入或由主机软件校正，但应与上游 SSB 行为回归。

---

## 1.4 并列模式 `WFM | NFM | AM | SAM | USB | LSB | CW | RTTY | PSK31 | DISC | IQ`

`DISC` 与 `IQ` 是与普通解调模式并列的会话级动态热切换模式，默认关闭、**绝不写入 NVS**，重启固定回到普通 FM/旧配置恢复路径。任意时刻在 `DISC`/`IQ` 下切回 `@MODE,wfm|nfm|am|sam|usb|lsb|cw|rtty|psk` 或旧 `M0/M1`（以及旧 `T`）时，固件按顺序执行：**静音并清音频缓冲 → 退出 `DISC`/`IQ` 重载 `TEF_PATCH_NORMAL` → 恢复原后处理/滤波/音量/静音 → 关闭 raw passthrough → 切入目标模式**。

### 1.4.1 `DISC`（鉴频器原始基带直出）

`DISC` 复用 TEF6686 已有解调/滤波路径，全旁路 TEF 音频后处理（Deemphasis=0、Softmute=0、HighCut Max/Min=0、LowCut Max/Min=0、NoiseBlanker=0、CoChannel=0、Set_Specials=0，音量 0 dB、取消静音），并在 ESP32 侧开启与 IQ 相同的 raw passthrough（跳过 enhancer/音量/静音/软限幅，48 kHz S16_LE 立体声 UAC 直通）。

| Profile | 前端/补丁路径 | 频率范围 | 自定义滤波 | 推荐用途 | 芯片支持 |
|---|---|---|---|---|---|
| `nfm12` | VHF/AIR `PATCH_AIR\|PATCH_NFM` 或 AM `PATCH_NORMAL\|PATCH_NFM` | 108–327.1 MHz（含 2 米段 144–148 MHz）或 5 kHz–32.766 MHz | 12 kHz AM 行（choice 13） | 6.25/12.5 kHz DMR / P25 / NXDN / C4FM / D-STAR | V102/V205 |
| `nfm17` | 同上 | 同上 | 17 kHz AM 行（choice 14，最大 DMR/12.5k 带宽） | 12.5 kHz 数字信号余量更大、部分 AIS/APRS/POCSAG | V102/V205 |
| `fm28` | FM 前端 `PATCH_NORMAL`（108–327 MHz 也走 VHF/FM 前端） | 46–327.1 MHz（FM 1 kHz 步进） | 28 kHz 自研 FM 滤波器 | 25 kHz NFM、9600 bps APRS、162 MHz 海事 AIS、POCSAG | V102/V205 |
| `fm32` / `fm36` / `fm42` / `fm48` | 同上 | 同上 | 32/36/42/48 kHz 自研 FM 滤波器 | 更宽宽带数字/寻呼/模拟音频余量 | V102/V205 |

- 命令：`@MODE,disc`（自动优选：FM/OIRT 选 `fm28`，AM/HF 或 AIR/VHF 选 `nfm17`）、`@MODE,disc,<profile>`、`@DISC,<off|nfm12|nfm17|fm28|fm32|fm36|fm42|fm48>`；退出用 `@DISC,off`、`@IQ,off` 或直接切回普通 `@MODE`/旧 `M0/M1`。
- 驱动入口：`tef6686_disc_enter(bool use_fm_28k_path, uint16_t am_bw_choice)`、`tef6686_disc_set_fm_bw()`、`tef6686_disc_exit()`、`tef6686_is_disc_active()`；任一步失败自动回滚 `TEF_PATCH_NORMAL` 并返回具体 `esp_err_t`。
- `tef-analog-adc` 下允许进入 `DISC`，但模拟隔直/耦合电容会衰减极低频 4FSK 分量，建议 4FSK 数字模式优先使用 `tef-digital-i2s`。
- **诚实标记**：`DISC` 复用的是上游已硅片验证的 `nfmPatch` 与 `28 kHz` 自研 FM 滤波器（V102/V205 均可支持），但本固件集成及解调链路仍**待真机信号台架验证**，未上板前不得宣称“实测通过”。

### 1.4.2 `DISC` 对接 DSD-FME / DSD+ / Direwolf / Multimon-NG

主机应把 `TEF668X Audio` 当普通 48 kHz / S16_LE / 2ch 声卡输入，固件 raw passthrough 已保证无 ESP32 音效/增益/静音处理；可将 L/R 混为单声道或取 L 声道送入解码器：

1. 先用 `@TUNE,<hz>` 或旧 `T<khz>` 调谐到目标中心频率（例如 2 米 DMR / P25 / AIS / POCSAG / APRS）。
2. 进入 `DISC`：数字窄带 6.25/12.5 kHz 优先 `@DISC,nfm12` 或 `@DISC,nfm17`；25 kHz NFM / 9600 bps APRS / AIS / POCSAG 优先 `@MODE,disc`（FM 波段自动 `fm28`）或 `@DISC,fm28`。检查 `/api/state` 的 `raw_mode="disc"`、`disc_profile`。
3. 采集示例（设备名按 `arecord -l` 实际替换）：
   ```bash
   arecord -D plughw:CARD=TEF668X,DEV=0 -f S16_LE -r 48000 -c 2 -d 600 capture_disc.wav
   ```
   - **DSD-FME**：输入选声卡/PulseAudio 的 `TEF668X Audio`（或把采集流按 48 kHz S16_LE 单声道喂给其音频输入），协议选对应模式（DMR / P25 / NXDN / C4FM / D-STAR），关闭主机侧 AGC/降噪；若解调反转，尝试 Swap/Invert 或调换极性后记录结果。
   - **DSD+（Fast Lane）**：输入设备选 `TEF668X Audio`，采样率 48000，按 DMR/P25/NXDN/C4FM/D-STAR 选择解码模式；`nfm12`/`nfm17` 用于窄带数字，出现频谱/极性反转时在软件内切换 Invert/极性。
   - **Direwolf（APRS）**：调谐到本地 APRS 频率（如 144.390 MHz）；9600 bps G3RUH 推荐 `@DISC,fm28`，1200 bps AFSK 可用 `nfm17`/`fm28`。将 `TEF668X Audio`（或 `arecord` 管道/虚拟声卡）设为 Direwolf `ADEVICE` 音频输入，配置 `MODEM 9600`（或 1200）、`AUDIO 48000 1`；必要时在 Direwolf 中启用/关闭反相以匹配鉴频极性。
   - **Multimon-NG（POCSAG / AFSK 等）**：可直接从 `arecord` 管道送入标准输入，例如：
     ```bash
     arecord -D plughw:CARD=TEF668X,DEV=0 -f S16_LE -r 48000 -c 1 \
       | multimon-ng -t raw -a POCSAG512 -a POCSAG1200 -a POCSAG2400 -a AFSK1200 -a AFSK2400 -
     ```
     162 MHz 海事 AIS 建议 `@DISC,fm28` 后按 9600 bps GMSK 输入 AIS 解码器（或先录 WAV 离线验证再实时对接）。
4. 结束后发 `@DISC,off` 或 `@MODE,wfm`，确认 `/api/state` 的 `raw_mode="off"`、旧音频/音量/静音/滤波器恢复；UAC 声卡名仍为 `TEF668X Audio`，描述符未变。

### 1.4.3 `IQ` 12 kHz / 17 kHz 带宽切换

- IQ 带宽映射到 AM 自定义滤波行：**`12` kHz = choice 13（默认）**，**`17` kHz = choice 14（最大 DMR/12.5k 带宽）**。
- 兼容旧参数并新增可选带宽：`@IQ,lowif12`（默认 12）、`@IQ,lowif12,17`、`@IQ,iq0,17`、`@IQ,offset,8000,17`；`@MODE,iq` 默认使用最近一次显式 `@IQ` 子模式与带宽（初始 `lowif12` + `12 kHz`），也支持 `@MODE,iq,12` / `@MODE,iq,17`。
- 已处于 IQ 时切换带宽/子模式会走热切换：静音 → 退出 → 恢复 → 重入新档位；`/api/state` 追加 `iq_bw_khz`（`12|17`），`@CAP` 追加 `iq_bw_options=12|17`。
- 带宽选择建议：12 kHz 为最稳默认（复用上游 SSB 检测器 + 12 kHz AM 滤波行）；17 kHz 给更宽抗混叠/时延余量与最大 12.5k DMR 带宽，OOB 抑制会略弱（见第 3 节仿真表）。

---

## 2. 已核实的微码/地址事实与 DRAFT 边界

### 2.1 48-bit 补丁字与地址映射

- 每个补丁项是 6 字节（48-bit）DSP 指令束，按 3 个 16-bit 字段理解：主操作/寄存器字段、16-bit 共享立即数/地址、次操作/寄存器字段。
- 已核实操作码实例（仅这些模式在补丁表中能一一对应，**不要据此臆造新 opcode**）：
  - `F0 00 <imm16> 60 0R`：`MOVI rR, imm16`（例如 `60 08` 装载指针/地址到 r8）。
  - `F0 00 <addr16> D2 80`：V205 子程序调用。
  - `F0 00 <addr16> D0 80`：V205 尾跳转。
  - `F0 00 70 00 F0 00`：上游手写补丁中使用的 NOP 序列。
- 补丁重载后代码的线性地址映射（已用上游跳转目标逐项验证）：
  - **V205**：代码地址 = `0x6000 + patch item index`（总 1024 项）。
  - **V102**：代码地址 = `0x3800 + patch item index`（总 1023 项）。
- 验证例子：
  - V205 `demodPatch205` item 47 位于 `0x602F`，其跳转目标 `0x62C4` = item 708（`ssbPatch205[708]` 检测器起点）；item 28 跳转 `0x61CA` = item 458（mode 5 Tune_To 处理器）。
  - V102 `ssbPatch102` item 29 位于 `0x381D`，跳转 `0x3999` = item 409（V102 SSB 检测器起点）；`demodPatch102` item 28 跳转 `0x3ABE` = item 702；检测器 item 417 调用 `0x3ACE` = item 718（`scalePatch102` helper）。

### 2.2 ROM → 补丁向量表 X[0EA0]

上游 `Tuner_Patch_Mode()` 在加载补丁后通过写数据内存切换 AM/SSB/NFM 检测器：

| 项 | V205 | V102 |
|---|---|---|
| 表基址 | `X[0EA0]` | `X[0EA0]` |
| 检测器表项 | `47`（对应 ROM 0x024D） | `29`（对应 ROM 0x021D） |
| 检测器使能值 | `0x824D`（高标志位 `0x8000` + ROM 地址） | `0x421D`（高标志位 `0x4000` + ROM 地址） |
| AGC 表项 / 值 | `46` / `0x824B` | `33` / `0x421B` |
| 关闭值 | `0xDFFF` | `0x3FFF` |

`demodLut205`/`demodLut102` 在补丁镜像里先把相关 ROM 入口重映射/关闭，随后运行时再写 `X[0EA0+47] = 0x824D`（V205）或 `X[0EA0+29] = 0x421D`（V102）打开检测器。**IQ 模式不需要 SSB AGC（表项 46/33 保持关闭），但必须确保检测器项被打开**。`tef6686_iq_get_state_cells()` 返回了 `lut_detector_entry`、`lut_detector_on`、`lut_gain_entry`、`lut_off` 等值，固件 `tef6686_iq_enter()` 已在补丁加载后按此写内存。

### 2.3 AM 检测器与输出/路由单元

| 逻辑 | V205 | V102 | 证据/备注 |
|---|---|---|---|
| 幅度 | `X[0533]` | `X[051A]` | `ssbPatch205[708]` / `ssbPatch102[409]` |
| 相位 | `X[050F]` | `X[04F6]` | `ssbPatch205[709]` / `ssbPatch102[410]` |
| 音频输出单元 | `X[0518]` | `X[04FF]` | `ssbPatch205[726]` / `ssbPatch102[427]` |
| 每样本相位步进 | `X[17B9]` | `X[07F9]` | `SetFreqFine()` / `tef_set_shift()` |
| 检测器读取的相位/移位单元 | `X[17B8]` | `X[07F8]` | `ssbPatch205[710]` / `ssbPatch102[411]` |
| 振荡器/采样率缩放单元 | `X[0D75]` | `X[0CDC]` | `scalePatch205[692]` / `scalePatch102[718]` |
| 音频左右源指针 | `X[18FC] / X[18FD]` | `X[0751] / X[0752]` | `polar205.audio` / `polar102.audio` |
| 默认音频源 | `X[18AD] / X[18AE]` | `X[08F9] / X[08FA]` | `Tuner_Polar()` 恢复值 |
| Polar 输出单元（IQ 复用） | `X[1A5E] / X[1A5F]` | `X[0D1E] / X[0D1F]` | `POLAR_OUT = POLAR + 14`，基于 `state - 16` 的 offset +30 |
| Polar 状态/缓冲/系数/表/行指针 | `0x1A50 / 0x1E40 / 0x1F00 / 0x1F20 / 0x1F9C / 0x1FB8` | `0x0D10 / 0x01C0 / 0x0280 / 0x02E0 / 0x02A0 / 0x0080` | 独占 IQ 变体可复用这些 scratch |
| 音调滤波器单元 | `X[17C3]`（step `17C2`） | `X[07FE]`（step `07FD`） | CW/RTTY/PSK 用 |
| SAM 开关 | `X[17C7]` | `X[0803]` | — |

> **V102 输出单元地址勘误**：`docs/v3-and-iq-plan.md` 中写 V102 polar 输出为 `X[0D0E]/X[0D0F]`，经上游代码核算这是笔误：`Tuner_Polar_Start()` 把 32 个状态写到 `state - 16`，V102 `state = 0x0D10`，因此状态范围是 `0x0D00..0x0D1F`；`PolarCell(POLAR_OUT) = (0x1A5E - 0x1A50) + 0x0D10 = 0x0D1E`，即 **`X[0D1E]/X[0D1F]`**。本模块和文档以 `0x0D1E/0x0D1F` 为准。

### 2.4 上游已验证的补丁原语

`tef6686_iq_get_patch_tables()` 返回的是**有序叠加层**（固件 `tef_patch_send_iq()` 已按顺序在 `basePatch`/`baseLut` 之后应用）：

- `LOWIF12`，V205：
  1. `demodPatch205`（9 项：entry 28/47 与 mode 5 Tune_To 处理器 458–464）
  2. `ssbPatch205`（60 项：含检测器 708–728；也包含未被 IQ 使用的音调滤波器 903–934 及 155–161，保持与上游 `PATCH_SSB` 镜像一致）
  3. `scalePatch205`（10 项：692–700 采样率缩放 helper，716 与 `ssbPatch205` 重复且字节相同）
  - LUT：`demodLut205`
- `LOWIF12`，V102：
  1. `demodPatch102`
  2. `ssbPatch102`
  3. `scalePatch102`
  - LUT：`demodLut102`
- `STEREO_OFFSET` / `ZERO_IF`，V205 在上述 V205 三层后追加：
  4. `iqStereoOverlay205`（29 项，DRAFT）：
     - `47`：LUT ROM 跳板改为 `call 0x639E`（item 926，进入普通补丁包装器；LUT 槽位 0..63 的 `CALL` 压入 ROM 返回地址）
     - `726`：I 检测器输出地址 `0x0518 → 0x1A5E`
     - `727`：NOP 延迟槽
     - `728`：I 结果存入 `X[1A5E]` 后返回包装器 item 927（`D0 08`）
     - `903–904`：**DRAFT** 相位偏移 prelude：`F000 4000 6001`（把 `0x4000` 装入 r1，编码形式来自上游 `demodPatch205[459]` 仅改立即数）、`808A 7000 F000`（原样取自 `demodPatch205[462]`，上游用于 mode 5 的 ±16384 调整；**其在相位路径上的寄存器绑定未在硅片验证**）
     - `905–925`：复制 `ssbPatch205[708..728]` 检测器。其中 `906`（原 709）相位输入地址 `0x050F → 0x1A40`（专用 phase_q 暂存单元），`923`（原 726）输出地址 `0x0518 → 0x1A5F`，其余 19 条逐字节复用上游指令；`925` 存入 Q 并返回 ROM
     - `926–927`：**DRAFT** 普通补丁包装器：`CALL 0x62C4`（item 708，压入补丁返回地址 927），随后 `927` 尾跳转 `0x6387`（item 903，Q 检测器）。普通补丁槽位的 `CALL` 与 LUT 0..63 跳板不同，因此 I 在 728 落盘后才执行 Q，最终由 `925` 统一返回 ROM。
  - LUT：`demodLut205`
  - `903–925` 在上游 `ssbPatch205` 中属于 CW/RTTY/PSK 音调滤波器槽位，IQ 独占变体不使用音调滤波器；该槽位复用仍需上板回归确认不会影响 AM 路径。
- V102 的 `STEREO_OFFSET` / `ZERO_IF` 返回 `ESP_ERR_NOT_SUPPORTED`。原因：V102 相对 `basePatch102` 仅 65 个可替换项（V205 为 261），不足以安全容纳第二份 21 指令检测器、prelude 和校准余量。

### 2.5 为什么 Q 不能用“频率偏移”替代

Q 需要的是对同一时刻相位减固定 `90°`（`0x4000`），而不是再加一个累计频率偏移；把 shift 改成另一个值只会把频谱搬到另一个中心频率，不能得到正交分量。上游没有可直接调用的“相位常数减法”独立内建指令说明，因此 `iqStereoOverlay205` 的 `903–904` 与 phase_q 单元内容属于**唯一未逐指令硅片验证的环节**，代码中已逐条标注 `DRAFT / UNVERIFIED_ON_SILICON`，`tef6686_iq_get_caps()` 返回 `stereo_modes_draft_on_silicon = true`。

---

## 3. 主机端数学仿真结果

运行：

```bash
python3 scripts/host_iq_sim.py
python3 scripts/host_iq_sim.py --json        # 机器可读结果
```

脚本纯 Python 标准库实现，直接解析 `components/tef6686/tef6686.c` 的真实 `s_am_taps[14][8]`（10/12/17 kHz 行分别对应 width code 100/120/170，展开为 16-tap 对称系数），在 40,612 Hz 下模拟：复数基带 → 16-tap FIR → 相位旋转 ±offset（16-bit NCO 相位步进截断）→ I=Re、Q=Re(phase−0x4000) → 16-bit 量化 → 可选 30 Hz 一阶 RC 隔直高通，并测量 IRR、通带平坦度、带外响应和直流凹陷。

### 3.1 实测关键数字（本机运行 exit 0）

**ZERO_IF（0 Hz 零中频）**

| 指标 | 结果 |
|---|---:|
| 理想/16-bit 对称量化 IRR（单边带相干单音，数学对称抵消/浮点底噪） | 318.7 dB（数值底噪，不代表硬件上限） |
| 16-bit 独立 dither/随机量化噪声底（镜像） | 137.3 dB |
| 30 Hz 隔直高通后的稳态模拟 IRR（仿真，trim 2048） | 162.6 dB |
| 模拟 30 Hz 高通在 0 Hz | 理论 −∞ dB |
| 模拟 30 Hz 高通在 1 / 10 / 30 / 100 Hz | −29.55 / −10.00 / −3.01 / −0.37 dB |
| 模拟 30 Hz 高通在 1 kHz | 0.00 dB |
| 模拟 DC 输入经 1 s 后残留（float 仿真） | −272 dB（数值残留；实际受运放偏置/ADC 限制） |
| 12 kHz 低中频模式下数字/模拟路径的 16-bit 量化论证 | 见下节 |

**STEREO_OFFSET（L=I, R=Q；12 kHz FIR 行；模拟 30 Hz 隔直）**

| 偏置 | `shift` | 残差 Hz | 数字 16-bit IRR | 含 30 Hz 高通 IRR | 模拟 DRM 带内平坦度 | 带边 HPF 衰减 |
|---:|---:|---:|---:|---:|---:|---:|
| 6,000 Hz | 9682 | −0.162 | 162.3 dB | 162.3 dB | 0.54 dB pp（1–11 kHz） | 0.00 dB |
| 8,000 Hz | 12909 | −0.423 | 162.3 dB | 162.3 dB | 0.54 dB pp（3–13 kHz） | 0.00 dB |
| 12,000 Hz | 19364 | −0.324 | 162.3 dB | 159.0 dB | 0.54 dB pp（7–17 kHz） | 0.00 dB |

> 0.54 dB pp 是 12 kHz tap 行在基带 ±5 kHz 的固有通带起伏；30 Hz 隔直在 1 kHz 以上频段几乎无影响，因此 6/8 kHz 偏置能把 10 kHz 宽带 DRM30 完全放在隔直凹陷之外。

**LOWIF12（12 kHz 中心，10 kHz DRM30 占据 7–17 kHz）**

| AM tap 行 | 基带 ±5 kHz 平坦度 | IF 7–17 kHz 平坦度 | OOB @ 6k / 10k / 12k / 15k / 18k（基带，40,612 Hz 评估） | 半速率 20,306 Hz −3 dB 带宽 | 12 kHz 单音峰值 | 13 kHz 单音 IRR | DRM OFDM 带内保持 |
|---|---:|---:|---|---:|---:|---:|---:|
| 10 kHz（row 11） | 0.23 dB pp | 0.23 dB pp | +0.07 / −2.91 / −12.44 / −47.14 / −61.18 dB | 5015 Hz | 11997 Hz | 139.4 dB | +0.10 dB |
| 12 kHz（row 12） | 0.54 dB pp | 0.54 dB pp | −0.12 / −0.01 / −3.06 / −29.13 / −52.13 dB | 5991 Hz | 11997 Hz | 137.5 dB | −0.30 dB |
| 17 kHz（row 13） | 0.78 dB pp | 0.78 dB pp | −0.14 / −0.05 / −0.54 / 0.00 / −8.45 dB | 8476 Hz | 11997 Hz | 133.4 dB | −0.42 dB |

> 关于 16-tap AM 系数采样率的工程说明：若按题设直接在 40,612 Hz 评估，10/12/17 kHz 行的 −3 dB 点在约 10.0/12.0/17.0 kHz（单边响应）；而按半速率 20,306 Hz 复基带评估时，−3 dB 恰好在约 5.0/6.0/8.5 kHz，正好对应 10/12/17 kHz 双边信道带宽。两种口径下通带平坦度结论一致（10k 行最平、12k 行折中、17k 行余量大但 OOB 最弱）。**推荐默认使用 12 kHz 行**（±5 kHz 内有约 1 kHz 余量），追求最大平坦度可用 10 kHz 行，17 kHz 行仅在需要更宽抗混叠/时延容忍时考虑。TEF 内部实际滤波器采样率与别名抑制需上板用扫频/台架确认。

**16-bit 量化、相位截断与失配敏感度**

| 误差源 | 对 IRR 的影响 |
|---|---|
| 16-bit 对称 round 量化、共享同一 NCO | 单音基波镜像因对称性抵消（仿真数值底噪 >300 dB）；实际限制是两路失配与模拟器件 |
| 16-bit 独立 dither/随机量化噪声底 | 约 137 dB（远低于硬件失配底） |
| 相位表索引 16/12/10/8 bit（I/Q 共用同一索引、Q 精确偏移 1/4 表） | 基波镜像不随表位宽恶化（仍 >300 dB 数值底噪）；但表位宽变窄会增加谐波/杂散与底噪，需用 SNR/SFDR 评估 |
| 16-bit 相位步进截断（8 kHz 偏置） | 残差 −0.423 Hz，1 s 累计 −152° 相位漂移；共享 I/Q 下不产生镜像（实测 IRR 162.3 dB vs 精确步进 329 dB 数值底噪），但会造成中心频率缓慢偏移，主机 LO 可校正 |
| 1 LSB 16-bit 相位误差（0.00549°） | 理论镜像限制 86.4 dB |
| 1 LSB 16-bit 幅度误差 | 理论镜像限制 96.3 dB |
| 0.1% / 0.5% / 1% 幅度失配 | 66.0 / 52.0 / 46.0 dB |
| 0.01° / 0.1° / 0.5° / 1° 相位失配 | 81.2 / 61.2 / 47.2 / 41.2 dB |

**结论**：理想 16-bit 量化不是主要瓶颈；真实系统 IRR 主要由**模拟通道/ADC/耦合电容与 TEF 内部重采样造成的 L/R 幅度/相位失配**决定（0.5% + 0.5° 量级只能得到约 45–50 dB；做成 30–40 dB 的台架验收目标是现实且有余量的）。DSB 检查中实数基带单音的 Q 泄漏为数值底噪，说明 I/Q 通道符号约定在无失配模型中正确。

---

## 4. 硬件接线

### 4.1 音频路径总览

```text
                 ┌───────────────────────────────┐
                 │ TEF6686 (V102 高信昌 / V205)  │
                 │  AM 解调器 + PATCH_IQ         │
                 └───────┬───────────────┬───────┘
        模拟 L/R (隔直/耦合)               数字 I2S (master 48k/16bit)
                         │               │
          ┌──────────────┴────┐     ┌────┴─────────────────┐
          │ 3.5mm AUX 直连 PC │     │ ESP32-S3 I2S 从模式   │
          │ 或 PCM1808 -> ESP │     │ GPIO4/5/6 (WS/BCK/DIN)│
          └───────────────────┘     └────┬─────────────────┘
                                          │ 跳过 enhancer/音量/静音
                                          ▼
                                  USB UAC2 "TEF668X Audio"
                                  48 kHz / 16-bit / stereo
```

### 4.2 三种模块/接口

| 模块/接口 | 引脚与改法 | 可用模式 | 注意事项 |
|---|---|---|---|
| **高信昌 10-pin 金属壳模块** | 常见仅引出模拟 L/R（主载板 J6：`TEF_L_MON / R_MON / GND` → 3.5 mm AUX）；或接 `tef-analog-adc`（PCM1808） | `lowif12`、`stereo_offset`（仅模拟）；**不支持 `zero_if`** | 模拟链路有隔直/耦合电容，近 DC 会被衰减；必须关闭 TEF 低切/高切并旁路 ESP32 enhancer/音量/静音。多数高信昌模块未引出 I2S，需先核对晶振与引脚。 |
| **XF TDQ-230V-186(R) 10-pin** | 同高信昌基础接线；是否引出数字 I2S 需核对具体板型/飞线 | 同高信昌（取决于是否引出 I2S） | 核对晶振类型（4/9.216/12/55 MHz）与 NVS 晶振配置一致。 |
| **XF TDQ-230V-86(R) 19-pin** | 原 N.C 的 Pin6/7/8 改装为 I2S `WS/BCLK/DATA`；TEF I2S 主模式 → ESP32-S3 GPIO4/5/6（`tef-digital-i2s` 默认 profile） | **全部三种模式**（推荐 `zero_if`/`stereo_offset`） | 需要确认改装焊接/电平；TEF 主模式提供 48 kHz 16-bit 立体声，ESP32 从模式接收。 |
| **PCM1808（`tef-analog-adc`）** | TEF 模拟 L/R → PCM1808 `LIN/RIN`；ESP32-S3 主模式输出 `BCLK/WS/MCLK`（MCLK 默认 GPIO7）到 ADC；ESP32 以 48k/32-bit 读 I2S 再转 UAC 16-bit | `lowif12`、`stereo_offset`；**禁止 `zero_if`** | PCM1808 需 5V 模拟与 3.3V 逻辑供电、输入耦合电容/偏置按模块手册；确认板载输入阻抗与电平。此路径多一次 ADC/模拟失配，IRR 预期低于数字 I2S。 |
| **ESP32-S3 内部音频桥** | 现有固定 48 kHz，UAC2 枚举名 `TEF668X Audio`（不要改描述符/名称/VID:PID `1209:6687`） | 所有路径 | IQ 模式必须跳过 `audio_enhancer_process_i16()` 与 `audio_process_buffer()` 的音量/静音/压缩/EQ；16-bit→16-bit 走 bit-exact 直通。 |

### 4.3 TEF6686 侧必须旁路的音频后处理

Phase 3B 进入 IQ 前需要保存当前设置并按下表配置，退出时恢复：

| 项目 | 配置/命令 | 说明 |
|---|---|---|
| Softmute | `tef6686_set_softmute_am(false)` / FM false | 避免弱信号静音/衰减 |
| Highcut Max/Min | `tef6686_set_highcut_max_am(0, ...)` / `set_highcut_min_am(0, ...)`（FM 同理） | 关闭 AM 默认高切 |
| Lowcut Max/Min | `tef6686_set_lowcut_max_am(0, ...)` / `set_lowcut_min_am(0, ...)` | **AM 默认低切开启，必须关闭**，否则零中频/低中频低端被削 |
| Noise Blanker | `tef6686_set_noise_blanker_am(0, 1000)` / `set_noise_blanker_audio_am(0, 1000)` | 脉冲消隐会改时域样本，破坏 IQ |
| CoChannel | `tef6686_set_am_cochannel(0, ...)` | 关闭同频检测 |
| Deemphasis | `tef6686_set_deemphasis(0)` | FM 路径无关，统一关闭 |
| RF/AM AGC | 保持固定设置或现有 RF/AM AGC；**不要加载 `agcPatch`/SSB AGC** | 避免压缩包络 |
| 音频音量/静音 | `tef6686_set_raw_volume_db10(0)`、`tef6686_set_raw_mute(false)` | 绕过 `tuner_controller` 的 +6dB/百分比映射 |
| 输出源 | 默认 processor + 上述全关；`tef6686_set_output_source(33, 4)`（analog radio bypass）仅作为候选实验，不默认开启 | 需实测是否绕过所需 DSP 单元 |
| Audio specials | `tef6686_set_specials(0)` | 关闭 FM MPX special |
| 静噪/seek mute | IQ 模式下暂停 `tuner_controller` 的自动静噪/seek 静音保护 | 防止 `apply_effective_mute_locked` 把 IQ 静音 |

AM 滤波器：`lowif12` 推荐 `tef6686_set_am_filter(13)`（12 kHz 行，choice 13）或 `(12)`（10 kHz 行）在基带滤波；`17 kHz` 行需 `choice 14`。注意上游 AM 通道滤波器宽度字段和实际 DSP 内部采样率需上板确认（见第 3 节说明）。IQ 模式下不要启用 `agcPatch`/SSB tone filter/CW 解码/NFM/SAM 自动跟踪。

---

## 5. 固件入口与状态机（Phase 3B 已接线）

Phase 3B 已把 `tef6686_iq_patch.c` 注册到 `components/tef6686/CMakeLists.txt`，在 `tef6686_patch.c` 接通独占 `TEF_PATCH_IQ` 层合并，在 `tef6686.c` 实现 `tef6686_iq_enter/exit/get_status/poll_ptrs`，并在 `tuner_controller`、`audio`、`xdr_core` 接入安全开关与 raw passthrough：

```text
@CAP                         -> iq_supported / iq_lowif12 / iq_stereo_offset / iq_zero_if / iq_draft_q / iq_modes / iq_offset_choices / disc_supported=1 / mode_parallel_disc_iq=1 / iq_bw_options=12|17 / disc_bw_options=...
@MODE,iq[,12|17]             -> 走 IQ（非 LW/MW/SW 返回 @ERR,iq_am_band_only）；默认 lowif12 + 12 kHz，保持显式 @IQ 子模式
@MODE,disc[,profile]         -> 进入 DISC（默认自动优选 FM->fm28 / VHF/AM->nfm17）；失败回滚 NORMAL
@DISC,<off|nfm12|nfm17|fm28|fm32|fm36|fm42|fm48> -> DISC 精细切换/退出，回显 @DISC,<profile>
@IQ,off                      -> 退出 IQ，重载 TEF_PATCH_NORMAL 并恢复进入前状态；回显 @IQ,off,offset=0,experimental=0,draft=0
@IQ,lowif12[,12|17]          -> V205/V102 可用；偏移固定 +12 kHz；可选 12/17 kHz 带宽；回显 experimental=0,draft=0
@IQ,offset,<hz>[,12|17]      -> 仅 V205，<hz> 仅 6000/8000/12000；DRAFT，回显 experimental=1,draft=1
@IQ,iq0[,12|17]              -> 仅 V205 zero_if；DRAFT；tef-analog-adc 下返回 @ERR,unsupported_profile
```

**进入前置条件与失败恢复**（当前实现）：
1. 拒绝条件：scan/seek 进行中返回 `@ERR,busy`；V102 请求立体声返回 `@ERR,unsupported_chip`；`tef-analog-adc` profile 请求 `iq0` 返回 `@ERR,unsupported_profile`；非普通 AM 解调或当前不在 LW/MW/SW 返回 `@ERR,state`；偏移不在允许列表返回 `@ERR,range`。不静默降级。
2. 进入前：停止 decoder/polar；保存当前波段/频率/解调/filter/音量/静音/后处理状态；置 `audio_set_raw_iq(true)` 后执行 `tef6686_iq_enter(mode, offset, filter)`。驱动内 fast reload 到 `PATCH_IQ`（失败时重试 slow），叠加 `basePatch` + `tef6686_iq_get_patch_tables()` 返回的有序层 + `demodLut`，写 detector LUT `X[0EA0+entry]`（V205 `47=0x824D`，V102 `29=0x421D`；gain/NFM/tone/half 项保持关闭），关闭 Softmute/Highcut Max&Min/Lowcut Max&Min/NoiseBlanker/CoChannel/Deemphasis/Specials，音量 0 dB、取消静音，加载默认 12 kHz AM 滤波器（choice 13，或自定义 1..14），写 mode-5 shift（`tef6686_iq_calc_shift_for_offset_hz()`，MW/SW 按上游 mirror 规则取反），`lowif12` 恢复默认音频源路径，立体声模式把 `X[18FC]/X[18FD]`（V102 `X[0751]/X[0752]`）指向 `X[1A5E]/X[1A5F]`；`tef6686_iq_poll_ptrs()` 在事件任务中每 100 ms 检查并按需重刷立体声指针。
3. 加载/写内存任一失败：驱动自动重载 `TEF_PATCH_NORMAL`（fast 失败重试 slow）并返回具体 `esp_err_t`；控制器在该路径关闭 raw passthrough 并重新应用保存的调谐/滤波/音频状态，保留明确错误日志，绝不停在未初始化补丁态。
4. 退出：`@IQ,off` 先 `tef6686_iq_exit()` 恢复音频指针与 `TEF_PATCH_NORMAL`，恢复保存的波段/频率/模式/滤波器/后处理/音量/静音，最后关闭 `audio_set_raw_iq(false)`，重新允许静噪/seek。
5. **IQ 默认关闭，不写入启动默认 NVS**；重启固定回到普通 FM/AM 默认路径（FM 87.5 MHz / 48 kHz 16-bit stereo / `tef-digital-i2s`）。IQ 激活期间拒绝其他 `@` 状态修改命令（`@ERR,state`）和旧扫描/seek（`E_BUSY`）。
6. 科学诚实标记：V205 `stereo_offset`/`zero_if` 的 Q 路相位 prelude 与输出单元替换仍为 `DRAFT / UNVERIFIED_ON_SILICON`，在代码注释、`@CAP` 的 `iq_draft_q=1`、`@IQ` 回显的 `experimental=1,draft=1` 和本文档中均如实标注。

`tef6686_iq_get_state_cells()` 提供所有地址；`tef6686_iq_get_caps()` 提供能力/草稿状态；`tef6686_iq_calc_shift_for_offset_hz()` 计算 shift；`tef6686_iq_mode_name()` 提供日志/协议文本。

---

## 6. 主机声卡与软件配置

UAC 声卡固定为 `TEF668X Audio`，格式 **48 kHz / 16-bit / stereo**（不要改描述符/采样率）。主机端按模式选择输入方式：

### 6.1 Dream（DRM30）

1. 选择声卡输入 `TEF668X Audio`，采样率 48 kHz，立体声 S16_LE。
2. 输入类型选择 **I/Q（complex）** 用于 `zero_if` / `stereo_offset`；选择 **IF/real**（或使用外部 Hilbert/复数混频）用于 `lowif12`。
3. 中心频率设置：
   - `zero_if`：LO/中心 0 Hz，直接在 DRM 调度器里选 DRM 载波中心；
   - `stereo_offset`：LO 偏移与固件 `@IQ,offset,<hz>` 一致（6/8 kHz）；若实际信号出现在 `offset + f`，把 LO 减去 offset；
   - `lowif12`：IF 中心 12 kHz，主机 LO 设为 12 kHz（或让软件按 12 kHz IF 处理）。
4. 如果频谱左右镜像（DRM 频谱倒置/MSC 无法解码）：先确认 L=I/R=Q 约定，再在软件里勾选 Swap I/Q 或 Invert Q（取决于版本菜单），并用已知单音/镜像测试确认；不要改 UAC 描述符。
5. 关闭 Dream 内置的输入自动增益/降噪/重采样以外的额外音效（若可选），先在固件侧旁路 enhancer/音量。

### 6.2 SDR++

1. 添加/选择音频输入源（Audio/Soundcard），设备选 `TEF668X Audio`，采样率 48 kHz，**2 声道立体声**。
2. `zero_if` / `stereo_offset`：选择 **I/Q（complex）** 模式；L/R 作为 I/Q；中心频率（LO）按模式设 0 / 6 kHz / 8 kHz；必要时启用 Swap I/Q 修正符号。
3. `lowif12`：当前输出是实数 12 kHz IF，不是标准复数 I/Q；可用支持 real IF/希尔伯特变换的 SDR 软件，或先把 L 通道按实数 IF 采集到文件后离线做 Hilbert/复数混频（避免误用缓存 L=R 的 I/Q 模式导致镜像）。若仅做 WEFAX/FT8 等窄带音频，可直接把 L 或 R 当普通音频再做软件解调。
4. 关闭软件侧 DC removal 以外的自动增益/噪声抑制进行基带验收；开启 DC notch 会削掉 zero_if 载波。

### 6.3 HDSDR

1. Soundcard 输入选 `TEF668X Audio`，采样率 48 kHz，输入通道选 **I/Q from soundcard（Quadrature）** 用于立体声模式，或 **IF/real** 用于 `lowif12`。
2. 在 Input/LO 设置中设中心偏移：`zero_if` = 0 Hz，`stereo_offset` = 6 kHz（或 8 kHz），`lowif12` = 12 kHz。
3. 若镜像，使用 Swap I/Q / Invert Q 切换；用单音镜像测试记录校准；带宽/滤波设到 10–12 kHz 左右覆盖 DRM30。
4. 关闭软件 AGC/降噪/DC 阻断（zero_if 时尤其不要开 DC removal）。

### 6.4 WEFAX / FT8 / 其他音频软件

- 直接使用 `lowif12` 并让主机做 USB/LSB/CW 解调，或使用 `stereo_offset` 进入 SDR 软件后级解调；`zero_if` 必须由支持复数 I/Q 的软件处理。
- 记录 WAV 时用主机录音工具按 48 kHz / 16-bit / 2ch 录制，不要经过系统空间音效/EQ/降噪。

---

## 7. 真机验证与回滚清单

### 7.1 宿主仿真验收（无需硬件）

```bash
python3 scripts/host_iq_sim.py
python3 scripts/host_iq_sim.py --json > iq_sim.json
```

必须 exit 0；关注：ZERO_IF 30 Hz 凹陷表、STEREO_OFFSET 6k/8k IRR、LOWIF12 三行平坦度/OOB、16-bit 量化与截断残差。当前基线数字见第 3 节。

### 7.2 台架 WAV 自动验收

录制 10 s 左右的 UAC 48 kHz stereo WAV 后运行：

```bash
# 低中频：注入 12 kHz 附近载波/单音，检查 12 kHz 峰位
python3 scripts/host_iq_sim.py --bench-wav capture_lowif12.wav --mode lowif12

# 零中频/偏置立体声：注入复数 I/Q 单边带单音或 DRM 信号
python3 scripts/host_iq_sim.py --bench-wav capture_zeroif.wav \
  --mode zero_if --offset-hz 0 --tone-hz 1000
python3 scripts/host_iq_sim.py --bench-wav capture_8k.wav \
  --mode stereo_offset --offset-hz 8000 --tone-hz 1000
```

脚本自动输出：FFT 峰值、L/R 直流偏移（LSB 与 dBFS）、I/Q 相位差、IRR、幅度比、L/R 相关系数、7–17 kHz 通带平坦度，并给出 PASS/FAIL（默认阈值：`--min-irr-db 30`、`--phase-tol-deg 10`、`--max-dc-lsb 500`、`--peak-tol-hz 500`，可按硬件基线调整）。注意：
- `--mode auto` 仅在 L/R 几乎相同且 5–19 kHz 峰值接近 12 kHz 时判为 `lowif12`；正式验收请显式加 `--mode`。
- 普通双边带 AM 单音在 `zero_if` 下 Q≈0，不能用来要求 90° 相位差或测 IRR；请用复数 I/Q 源/DRM 激励器或单边带信号。
- `lowif12` 的 7–17 kHz 平坦度对纯单音意义有限（只有主峰），宽带给 DRM 或多音信号更有意义。

### 7.3 真机台架 5 步验收命令

以下命令在已烧录最新固件、TEF6686（优先 V205 + `tef-digital-i2s`）与 PC 通过 USB CDC + UAC2 已连接时执行；`PORT` 为 CDC 串口（Linux 常见 `/dev/ttyACM0`），声卡名称为 `TEF668X Audio`。每步记录输出，失败时按第 7.5 节回滚。

```bash
# 0) 先确认旧路径与能力（普通 FM/AM 应正常，IQ 默认 off）
python3 host/tef_control.py --list-ports
python3 host/tef_control.py PORT --mgmt-command 'VI'
python3 host/tef_control.py PORT --mgmt-command 'AI'
# 进入 XDR 会话后发送 @CAP（可保存在串口终端/自写 CDC 脚本中），确认：
#   iq_supported=1, iq_lowif12=1；V205 另有 iq_stereo_offset=1, iq_zero_if=1, iq_draft_q=1；
#   V102 仅 iq_lowif12=1，其余为 0。
```

```bash
# 1) 旧路径基线回归：FM 87.5 -> AM 999 kHz，确认扬声器/旧 XDR 帧正常
#    （XDR 会话中依次发送 M1、T999，或使用 host/tef_control.py 的 b/t 交互命令）
#    同时记录正常 UAC 录音，确认 audio_enhancer/音量/静音仍生效：
arecord -D hw:$(arecord -l | awk '/TEF668X Audio/{print $2}' | tr -d ':') -f S16_LE -r 48000 -c 2 -d 5 baseline.wav
```

```bash
# 2) 进入 lowif12（V205/V102 均支持）：在 AM 波段发送 @IQ,lowif12
#    XDR 会话内发送：M1 / @BAND,MW / @TUNE,999000 / @IQ,lowif12
#    期望回显：@IQ,lowif12,offset=12000,experimental=0,draft=0
#    同时检查 /api/state：iq_mode="lowif12", iq_offset_hz=12000, iq_audio_profile="tef-digital-i2s|tef-analog-adc"
#    可选：先在 AM 999 kHz 调谐后再发 @IQ,lowif12；确认 TEF 低切/高切/Softmute/NB 已关且 0 dB/unmuted。
```

```bash
# 3) 台架采集与 lowif12 频谱验收：注入 MW 载波/单音，录 10 s UAC 48k stereo WAV
arecord -D hw:$(arecord -l | awk '/TEF668X Audio/{print $2}' | tr -d ':') -f S16_LE -r 48000 -c 2 -d 10 capture_lowif12.wav
python3 scripts/host_iq_sim.py --bench-wav capture_lowif12.wav --mode lowif12 --peak-tol-hz 500
# 期望：RESULT: PASS；5..19 kHz 峰值接近 12 kHz，L/R 相关系数为高、DC 偏移 <= 500 LSB，7..17 kHz 通带可评估（宽带信号更有意义）。
```

```bash
# 4) V205 立体声 DRAFT 候选（仅 V205 + tef-digital-i2s；先确认第 3 步通过）
#    4a) 注入复数 I/Q 单边带单音（或 DRM 激励器，1 kHz 基带），进入 offset 8 kHz：
#        XDR 会话内发送：@IQ,off -> @IQ,offset,8000
#        期望回显：@IQ,offset,offset=8000,experimental=1,draft=1（明确 DRAFT/待硅片校准）
arecord -D hw:$(arecord -l | awk '/TEF668X Audio/{print $2}' | tr -d ':') -f S16_LE -r 48000 -c 2 -d 10 capture_8k.wav
python3 scripts/host_iq_sim.py --bench-wav capture_8k.wav --mode stereo_offset --offset-hz 8000 --tone-hz 1000 --min-irr-db 30 --phase-tol-deg 10 --max-dc-lsb 500

#    4b) 数字 I2S 零中频（DRAFT）：@IQ,off -> @IQ,iq0，注入 1 kHz 复数单边带单音
#        期望回显：@IQ,iq0,offset=0,experimental=1,draft=1；tef-analog-adc 下必须返回 @ERR,unsupported_profile
arecord -D hw:$(arecord -l | awk '/TEF668X Audio/{print $2}' | tr -d ':') -f S16_LE -r 48000 -c 2 -d 10 capture_zeroif.wav
python3 scripts/host_iq_sim.py --bench-wav capture_zeroif.wav --mode zero_if --offset-hz 0 --tone-hz 1000 --min-irr-db 30 --phase-tol-deg 10 --max-dc-lsb 500
# 注意：普通双边带 AM 单音的 Q≈0，不能用于 90° 相位/IRR 验收；需用复数 I/Q/SSB/DRM 激励。
# 4a/4b 若 FAIL 属 DRAFT 微码待校准，不得宣称“已硅片实测通过”；记录 shift/LUT/指针/相位证据后 @IQ,off。
```

```bash
# 5) 退出、恢复与重启回滚验收：
#    5a) XDR 会话发送 @IQ,off，期望回显 @IQ,off,offset=0,experimental=0,draft=0；
#        /api/state 的 iq_mode 回到 "off"、iq_offset_hz=0；旧 AM/FM 音频、音量/静音、滤波器、S/P/R 帧恢复；
#        UAC 声卡仍为 TEF668X Audio / 48 kHz / 16-bit / stereo（描述符未变）。
python3 host/tef_control.py PORT --mgmt-command 'VI'
#    5b) 硬件复位/断电重启：不发送任何 @IQ，确认默认回到 FM 87.5 MHz 且 @CAP 仍报告 IQ 可用但 iq_mode=off
#        （IQ 绝不写入启动默认 NVS）；重复一次 @IQ,lowif12 -> @IQ,off 确认可逆。
```

### 7.4 分阶段上板与已知微码风险

按风险从低到高，**不要一步跳到立体声模式**：

1. **V205 `lowif12`**：复用上游已硅片验证的 `demodPatch205+ssbPatch205+scalePatch205`。先验证 `/tmp` 镜像加载、LUT entry 47 写 `0x824D`、mode 5 shift=19364、AM 调谐/频偏符号、12 kHz 载波峰、AM 解调音频（应听到/解出偏移后的基带）、旁路 enhancer/音量/静音有效、`@IQ,off` 后普通 AM/FM 正常。此阶段不应有任何新微码，若失败优先查 LUT 使能、shift 符号、滤波器和后处理旁路。
2. **输出单元路由验证**：在切换立体声前，先验证写 `X[18FC]/X[18FD]` 指向 `X[1A5E]/X[1A5F]` 是否被调谐/状态任务重写，以及 TEF I2S 重采样对 L/R 是否保持相位/幅度一致（可用测试信号写入两个输出单元或 L=R 验证）。
3. **V205 `zero_if` 立体声候选（DRAFT）**：确认第 1、2 步稳定后，加载 `iqStereoOverlay205`；重点验证：
   - items 903–904 的相位偏移 prelude 是否达到 `−0x4000` 预期；`X[1A40]` phase_q 是否按样本更新且不破坏其他单元；
   - items 47/726–728/903–927 的包装器调用链、I 先落盘、尾跳转 Q 检测器与 `925` 返回是否正常；
   - 输出 `X[1A5E]`/`X[1A5F]` 的 L/R 顺序、符号、幅度；用复数单边带单音测 IRR 和相位差，确认镜像可被 Swap I/Q 修正；
   - 若 Q 恒为 0/噪声/直流，说明 prelude 或 phase_q 路径未按预期工作：立即回退 `@IQ,off`，不要把它当成“已支持”发布。
4. **V205 `stereo_offset`（6/8 kHz，模拟口与 PCM1808）**：在数字 I2S 通过后接入 PCM1808/3.5 mm AUX；验证 30 Hz 隔直对 7–17 kHz（12k 偏置降到 7k；6k 偏置降到 1k）无凹陷、带内平坦度、直流偏移/IRR 台架阈值（模拟口初始目标 IRR ≥ 30–40 dB，视硬件/耦合电容）；确认 TEF 低切/高切/Softmute/NB/CoChannel/Deemphasis 全部关闭。
5. **V102 `lowif12`**：只加载 `demodPatch102+ssbPatch102+scalePatch102` + `demodLut102`，写 LUT entry 29=0x421D、shift 到 `X[07F9]`；验证 65 槽预算下镜像加载成功与低中频输出。V102 立体声模式必须返回不支持，不要尝试塞入 Q 检测器拷贝。
6. **回归**：每一阶段验证 `@IQ,off`/重启后默认 FM 87.5、旧 XDR 命令/`S/P/R` 帧、旧 Web/API 字段无变化；UAC 描述符/名字/采样率不变；IRAM 不增长（补丁表/代码全部在 Flash rodata）；记录 UAC ring under/overflow 诊断；长时间录制确认 40.612k→48k 重采样无 L/R 相位漂移异常。

### 7.5 回滚

- 运行时：`@IQ,off` 立即调用 `tef6686_iq_exit()`（恢复音频指针 + 重载 `TEF_PATCH_NORMAL`）、恢复进入前保存的波段/频率/解调/滤波器/后处理/音量/静音，并最后关闭 `audio_set_raw_iq(false)`；若进入时补丁加载或任一步失败，驱动自动回滚 NORMAL，控制器关闭 raw passthrough 并恢复保存状态。
- 重启：IQ 不持久化到 NVS，任何重启/断电即回到默认旧路径（FM 87.5 MHz、`tef-digital-i2s`、enhancer/音量/静音原行为）。
- 固件升级：保留上一版 release OTA 槽位可回退；Phase 3B 仅在 Phase 1/2 之上接线 IQ，若发现微码风险可仅回退 Phase 3 的接线 commit（`tef6686_iq_patch.*`/IQ 接线）而不影响旧功能。
- 若补丁加载中途异常/看门狗复位：重启后不会自动进入 IQ；也可通过 `SR` 清设置或重新烧写/OTA 回退。上板异常时优先执行 `@IQ,off` 确认 `VI/@CAP` 与普通 FM/AM 恢复，再断电复现。
- 拒绝条件回归：扫描/seek 中 `@IQ,lowif12` 等进入请求必须返回 `@ERR,busy`；V102 立体声返回 `@ERR,unsupported_chip`；`tef-analog-adc` + `@IQ,iq0` 返回 `@ERR,unsupported_profile`；任何失败不得让音频停留在 enhancer 旁路或未加载补丁状态。

---

## 8. 文件与验证入口

- `components/tef6686/tef6686_iq_patch.h/.c`：独占 `PATCH_IQ` 设计、能力/单元查询、shift 计算、V205/V102 有序补丁层（含 DRAFT 标注）。
- `components/tef6686/tef6686.c/.h`：`tef6686_iq_enter/exit/...` 与并列 `tef6686_disc_enter/set_fm_bw/exit/is_disc_active`，共享 raw 后处理旁路与 NORMAL 回滚。
- `components/tuner_frontend/tuner_controller.c/.h`：并列 `tuner_raw_mode_t` / `tuner_disc_profile_t` 状态机、IQ 12/17 kHz 带宽与 DISC 热切换/恢复；`audio.c/.h`：raw passthrough 与 `audio_flush_pipeline()`。
- `scripts/host_iq_sim.py`：纯标准库主机仿真 + `--bench-wav` 台架 WAV 自动验收。
- `docs/iq-over-soundcard.md`：本文档。

Phase 3B/4 及并列 DISC/IQ 已完成接线：`tef6686_iq_patch.c` 已注册进 `components/tef6686/CMakeLists.txt`；`tef6686_patch.c` 放开独占 `TEF_PATCH_IQ` 并合并有序层；`tef6686.c` 提供 `tef6686_iq_enter/exit/get_status/poll_ptrs`、`tef6686_disc_enter/set_fm_bw/exit/is_disc_active`、LUT 使能、后处理旁路与失败回滚；`tuner_controller.c`/`audio.c` 提供状态保存恢复、raw passthrough、缓冲清空与保护；`xdr_core.c`（握手前后共用）注册 `@IQ`、`@DISC`、`@MODE,disc|iq` 与 `@CAP` 字段，`web_server.c` 在 `/api/state` 追加 `iq_mode`/`iq_offset_hz`/`iq_audio_profile`/`raw_mode`/`disc_profile`/`iq_bw_khz` 并让 `/api/tuner-ext` 支持切换；`scripts/check_patch_tables.py` 校验 IQ overlay 索引与互斥，`scripts/test_xdr_compat.py` 覆盖 DISC/IQ 混合流对旧解析器的隔离。真机硅片/信号验收与 V205 DRAFT Q 路校准仍按第 7.3/7.4 节执行。
