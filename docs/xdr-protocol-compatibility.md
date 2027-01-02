# XDR 协议规范与兼容矩阵（唯一权威定稿）

> **状态声明**：本文档为 **TEF 家族三端（`ESP32-IDF`、`STM32F072`、`TEFDeck`）协议修改的唯一权威规范（Single Source of Truth）**。当前阶段零历史包袱、不设双别名过渡期；所有代码改造均以本定稿为准。任何涉及 `XDR`、`USB CDC`、`XDR-TCP`、`BLE SPP` 或 `@` 扩展协议的修改，必须先阅读并同步维护本文档。

---

## 1. 协议三层边界总览

| 层级 | 归属 | 命令 / 帧 | 设计原则 |
| --- | --- | --- | --- |
| **Layer A — 开放标准** | `XDR-GTK` / `FM-DX-Tuner` / `fm-dx-webserver` 主路径 | `x`、`X`、空行取消、`T`、`M0`/`M1`、`A`、`B`、`D`、`W`、`Y`、`Q`、`V`、`Z`、`S`/`Sm`/`Sa`/`Sb`/`Sc`/`Sw`/`Sz`、`G00..G11`、`C1`/`C2`/`C0`、`F`、`H`、`I<31..1000>`、`J`、`K`、`Sf`、推送帧 `S`/`P`/`R`/`U` | 严格保语义、保格式、保严格数值校验；**绝不被私有扩展劫持或污染** |
| **Layer B — 本仓自研扩展** | 正交 `@` 命名空间（**8 Core + 3 Optional**） | Core：`@CAP`、`@INFO`、`@BAND`、`@MODE`、`@TUNE`、`@BW`、`@SIG`、`@IQ`<br>Optional：`@OPT`（统一运行期选项与解码开关/推送）、`@DIAG`（底层诊断）、`@SYS`（本地管理） | 逗号分隔 `key=value`、同名回显、统一 `@ERR,<code>[,<detail>]`；未发 `@` 的旧客户端绝不会收到任何 `@` 推送 |
| **Layer C — 明确拒绝** | 第三方私有魔改与已废弃遗留 | `BH7IHB` 私有命令（`M2..M5`、`GDFU`、3 位 `G<EQ><MPH><NR>`、`UB`/`U=`/`UE`、`O`/`O?`/`E`/`L`/`N`/`Y?`）、旧双字母管理命令、`V?`/`VQ`、`G?`/`G?i`/`G?s` | **明确不实现、不兼容、直接拒绝** |

---

## 2. 双模自动协商（天然兼容 `PE5PVB v3.0.0`）

`TEFDeck` 等上位机连接串口或 `XDR-TCP` 时，执行固定两步探测，**无需修改一行上游 `v3.0.0` 固件**：

1. 发送 Layer A 标准握手 **`x`** → 所有 XDR 固件回 `OK` 与初始状态。
2. 紧接着发送 **`@CAP`**（最多等待 **`400 ms`**）：
   - 收到 **`@CAP,proto=1,...` … `@CAP,END`** → 进入 **`Extended`（满血模式）**，按 `@CAP` 暴露的能力点亮按钮并启用 Layer B。
   - 超时 / 无响应 / 回 `@ERR,unknown`（如 `PE5PVB v3.0.0`、`FM-DX-Tuner` 会直接忽略 `@` 行）→ 自动进入 **`Standard XDR`（兼容模式）**，全功能走 Layer A（带宽回落发 `W`/`F`），扩展按钮自动置灰提示，绝不瞎发 `@` 命令。

---

## 3. Layer A — 开放标准层

兼容优先级：`fm-dx-webserver` 实际行为 > `FM-DX-Tuner` 主路径 > `TEF6686_ESP32`（`v3.0.0`）现实做法 > `xdr-gtk` 原始语义。

### 3.1 会话控制与基础命令

| 命令 | 说明 | 三端要求 |
| --- | --- | --- |
| `x` | 进入或刷新 XDR 会话 | 必回 `OK\n` + 当前 `T<freq>,<step>\n` + `B<0\|1\|2>\n` |
| `X` | 断开当前 XDR 会话 | 停止状态推送并恢复默认输出状态 |
| 空行 | 取消当前异步扫描或 seek | 静默终止并恢复电台状态 |
| `T<khz>` | 调谐（切带时补推 `M0`/`M1`） | 回 `T<freq>,<step>\n`（AM 步进 1 kHz，FM 步进 10 kHz） |
| `M<0\|1>` | `0`=FM、`1`=AM（上次 AM 波段） | 严格仅接受 `0`/`1`；回 `M<0\|1>\nT<freq>,<step>\n` |
| `A<0..3>` | RF AGC 档位 | 回 `A<v>` |
| `B<0\|1\|2>` | `0`=自动立体声、`1`=强制单声道、`2`=MPX | 回 `B<0\|1\|2>` |
| `D<0\|1\|2>` | `0`=50us、`1`=75us、`2`=off | 回 `D<v>` |
| `W<hz\|khz>` | 标准带宽入口（`0`=自适应） | 供 `Standard XDR` 客户端使用 |
| `Y<0..100>` | 音量（`0`=静音，非 `0`=解静音并设音量） | 回 `Y<v>` |
| `Q<val>` | 静噪（`<0`=立体声静噪：无导频延迟 250 ms 强制单声道、导频恢复立即还原立体声，不触发整机静音；`0`=关；`>0`=电平门限，250 ms 延迟关门） | 严格数字解析 `-120..1000`，回 `Q<v>` |
| `V<0..100>` | RF 衰减硬件下发（按上游 `((v+3)/6)*6` 对齐 6 dB 档 `0..36`，FM/AM 分别调用 `FM/AM_Set_Antenna`） | 严格数字解析，仅硬件成功后回 `V<aligned>`；`T`/`M`/`@TUNE`/`@BAND` 调谐后归零并回 `V0` |
| `Z<0..3>` | 天线索引（单 SMA 硬件做占位回显） | 回 `Z<0..3>` |
| `S` / `Sm` / `Sa` / `Sb` / `Sc` / `Sw` / `Sz` | 频谱扫描（单次 / 重复 / 起点 / 终点 / 步进 / 带宽 / 天线） | 输出 `U<freq>=<level>` 流；结束补换行 |

### 3.2 `fm-dx-webserver` 事实兼容命令

| 命令 | 说明 | 约束 |
| --- | --- | --- |
| `G<eq><ims>` | `G00`/`G01`/`G10`/`G11` 开关 `cEQ/iMS` | 严格 2 位二进制，拒 `GDFU`、3 位数字与 `G?` |
| `C0` / `C1` / `C2` | 天线旋转器停止 / 顺时针 / 逆时针（上游 FMDX / `fm-dx-webserver` 语义） | 无旋转器硬件时原样回显 `C0`/`C1`/`C2`，**绝不触发 seek 或调走当前频率**；本机 Web seek 走 HTTP `/api/seek` |
| `F<idx>` | FM 滤波器索引 | 仅 Layer A 兼容入口 |
| `H[0\|1]` | 自动静噪（无参 toggle；FM USN<300/WAM<230/\|offset\|<100 且 1 s 延迟关门，AM USN<300/\|offset\|<2 且 50 ms 延迟关门） | 严格数字或空参，回 `H0`/`H1` |
| `I<31..1000>` | 状态推送间隔（ms） | **只保留推送间隔语义，砍掉 `I<1..30>` 双语义** |
| `J[0\|1]` | DX 扫描标志（无参 toggle） | 严格数字或空参 |
| `K<0..30>` | 扫描保持时间 | 严格数字 |
| `Sf<code>` | 扫描滤波器代码 | 仅 Layer A 兼容入口 |

> **STM32F072 差异说明（64 KB Flash）**：STM32F072 完整实现了 `G00..G11`、`F<idx>`、`H` 与 `I<31..1000>`；其余依赖异步搜台任务/额外扫描状态机的 `C1/C2/C0`、`J`、`K`、`Sf` 因 64 KB Flash 资源约束有意裁剪省略（不静默产生误动作）。两端 `H`/`Q<0` 判据与去抖语义一致，STM32 另实现切波段记忆上次频率、`T` 后 `V0` 重置与 RDS `err_a==3` 过滤。

### 3.3 状态推送帧

| 帧 | 格式 | 说明 |
| --- | --- | --- |
| `S` | `S<s\|m\|S\|M><level>,<wam>,<usn>,<bw>\n` | B0：`s`=立体声、`m`=单声道；B1 强制单声道：有导频 `S`、无导频 `M`（兼容 `fm-dx-webserver` 导频灯）；B2 MPX：`M`；AM：`m`；客户端需兼容 `v3.0.0` 末尾双换行 `\n\n` |
| `P` | `P<4-hex>\n` | **严禁追加 `?` 等错误后缀**；ESP32 每组有效 `R` 前均伴发对应 `P`（不再对相同 PI 去重），Block A `err_a==3` 时整组过滤 |
| `R` | `R<BBBB><CCCC><DDDD><EE>\n` | 14-hex RDS B/C/D 块与错误位；与 `P` 成对下发以兼容 `fm-dx-webserver` legacy 解析 |
| `U` | `U<freq>=<level>...` | 扫频结果流 |

---

## 4. Layer B — 自研 `@` 扩展层（8 Core + Optional）

### 4.1 三条语法与卫生铁律

1. **强制同名回显**：发送 `@CMD,...` 成功时，回应前缀必须为 **`@CMD,...`**（例如发 `@SIG,...` 必回 `@SIG,...`，绝不允许回 `@CAP,...`；`@IQ` 是独立命令，只回 `@IQ,...`）。
2. **统一错误格式与固定 12 个错误码**：`@ERR,<code>[,<detail>]`
   - 固定集合：`arg`、`range`、`mode`、`band`、`state`、`busy`、`denied`、`unknown`、`unsupported`、`timeout`、`rate_limited`、`failed`
   - 细分原因一律放第 3 段 `<detail>`（如 `@ERR,failed,hw`、`@ERR,unsupported,chip`、`@ERR,unsupported,profile`、`@ERR,band,iq_am_band_only`、`@ERR,band,disc_fm_only`、`@ERR,band,disc_am_only`、`@ERR,band,demod_band_mismatch`、`@ERR,range,line_too_long`、`@ERR,failed,nomem`）。
3. **输入与日志安全红线**：
   - 单行接收缓冲 **≥ 128 B**（ESP32 推荐 256 B，STM32 至少 128 B）；超长行显式丢弃并回 `@ERR,range,line_too_long`，绝不静默截断。
   - 所有数值参数全串严格校验，禁止 `atoi` 导致非数字误动作。
   - 上位机日志对 `@SYS,tcp,pass,`、`@SYS,wifi,sta,` 必须强脱敏。

### 4.2 集中式 RBAC 权限

| 传输 / 角色 | 权限位 | 允许范围 |
| --- | --- | --- |
| **USB CDC（本地物理口）** | `READ \| TUNER_WRITE \| LOCAL_ADMIN` | 全部 Layer A、全部 `@` 扩展、本地 `@DIAG` 与 `@SYS` |
| **XDR-TCP Owner / BLE SPP** | `READ \| TUNER_WRITE` | 全部 Layer A、全部调谐/模式/能力 `@` 命令（禁 `@DIAG`、`@SYS`，一律 `@ERR,denied`） |
| **Guest（预留只读角色）** | `READ` | `x`、`X`、`@CAP`、`@INFO`、无参 `@OPT,fmsi` 及状态推送 |

### 4.3 Core 核心命令（8 条，ESP32 与 STM32 均已实现 `@IQ` 直读快照与连续流；其余三端 100% 一致）

#### 1) `@CAP` — 静态身份与能力自描述（我能做什么）

- 统一 **5 行分段帧 `proto=1` + `@CAP,END`**，每行严格 `< 220 B`，**列表一律用 `|` 分隔（严禁逗号）**。
- 客户端收到 `@CAP,proto=1,...` 时清空旧缓存增量合并，收到 `@CAP,END` 标志协商完成。
- 芯片支持的基带带宽（如 `V102`: `12|17`；未来其他 TEF 芯片可扩展至 `40` 等）**全部由 `sig_bw` / `iq_bw` 动态声明**，不在文法中写死。

```text
@CAP,proto=1,fw=<ver>,board=<board_id>,chip=<TEF6686|...>,patch=<102|205|auto>,rtc=<none|RX8010SJ>
@CAP,rx,bands=fm|lw|mw|sw|oirt|air,demod=wfm|nfm|am|sam|usb|lsb|cw|rtty|psk,am_flt=14,fm_flt=5,feat=<none|fmsi_unlocked|fmsi_locked|mpx|sweep|polar|dec|cw_narrow|rds2|dsp_ring_iq|...>
@CAP,sig,i2s=<0|1>,fs=48000,paths=af|disc|if|iq,disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,iq_modes=<mem|zero_if|offset6|offset8|offset12>,sig_bw=12|17,iq_draft=<0|1>
@CAP,net,http_port=<0|80>,audio_ws=</ws/audio|>,rtsp_port=<0|port>,rtp_push=<0|1>,rtp_port=<port>,rtp_fmt=<l16_48k_2ch|none>
@CAP,END
```

- **`@CAP,rx` 的 `feat=dsp_ring_iq`**：独立的 `@IQ`（DSP RAM Ring 直读快照/连续流）能力位；ESP32 在支持 DSP Ring IQ 的芯片版本（V102/V205）上报，不支持时不输出。客户端判断机内直读能力必须以该能力位为准，**不得再借用 `@CAP,sig` 的 `paths=iq` 推断**（STM32 有 `@SIG,iq` 但不支持 `@IQ`，因此不报 `dsp_ring_iq`）。
- **ESP32 `@CAP,sig` 的 `iq_modes=`**：按芯片能力上报 `mem`（V102 为 `iq_modes=mem`，V205 为 `iq_modes=mem|zero_if|offset6|offset8|offset12`）；`mem` 对应 `@SIG,iq,mem` 连续内存 IQ。无 I2S 硬件的板卡仍如实上报 `i2s=0`，客户端不可仅凭 `iq_modes` 判断能否接收带外 I2S 音频流。

#### 2) `@INFO` — 动态运行态快照（我现在在哪）

- 仅需 `READ` 权限，**只做请求-响应，绝不主动推送**（高频信号表仍走 Layer A 的 `S`/`P`/`R`）。
- **不再重复 `@CAP` 中的静态硬件字段**；用于重连恢复与一键同步完整 UI 状态。
- 成功回显：
  `@INFO,band=<BAND>,mode=<demod>,freq=<hz>,bw=<hz>,sig=<off|disc|if|iq>,fmt=<off|real_disc|real_if|complex_iq>,draft=<0|1>[,stage=<n>],snr=<int>`
- `snr=<int>` 为动态增量键（与 `/api/state` 的 `snr` 同源，单位 dB，可带负号），追加在行末以保持旧解析器向后兼容；上位机可直接从 XDR 读取 SNR，无需额外轮询 HTTP `/api/state`。

#### 3) `@BAND,<FM|OIRT|LW|MW|SW|AIR>` — 波段切换

- 解决 `65.8–74 MHz`（`FM`/`OIRT`）与 `108–137 MHz`（`FM` 扩展 / `AIR`）的频率歧义。
- 成功回显：`@BAND,<BAND>,<hz>`
- 失败：`@ERR,band` / `@ERR,state`

#### 4) `@MODE,<wfm|am|usb|lsb|cw|sam|nfm|rtty|psk>` — 纯解调切换

- **只负责常规解调模式，不再承载 `iq` 或 `disc`**。
- 若当前处于 `@SIG` 非 `off` 状态，先安全退出基带直出再切入目标解调模式。
- 成功回显：`@MODE,<mode>`
- 失败：`@ERR,mode` / `@ERR,band,demod_band_mismatch`（如 FM/OIRT 下切 `nfm`/`sam`/`usb`/`lsb`/`cw`/`rtty`/`psk`）/ `@ERR,unsupported` / `@ERR,state`

#### 5) `@TUNE,<hz>` — Hz 精度调谐

- **全范围默认放开（零解锁指令）**：
  - AM 族总范围 **`5,000 – 32,766,000 Hz`**（额定段：`LW 144–519k`、`MW 520–1710k`、`SW 1711–27000k`；扩展段 `EXT`：`5–143k`、`27001–32766k`）。
  - FM / VHF / UHF 族总范围 **`46,000,000 – 327,100,000 Hz`**（额定段：`OIRT 65–74M`、`FM 64–108M`、`AIR 108–137M`；扩展段 `EXT`：`46–63.9M`、`137–224.9M 2m VHF`、`225–327.1M UHF Mil`）。
  - 界面（机身小屏 / Web UI / `TEFDeck`）不弹窗阻拦，落入扩展段时仅显示克制的 **`EXT`** 角标与子段名；扫频默认区间仍只扫额定段。
- 若 Layer A 兼容命令（`T`/`M` 或 STM32 `S` 扫频）在 `@SIG` 激活态退出基带直出，固件必须向已启用扩展（`ext_enabled`）的客户端广播 `@SIG,off,fmt=off,fs=<hz>,center=0,bw=0,draft=0`，绝不静默中断录波而不通知上位机。
- 若 `@SIG` 处于激活状态（`disc` / `if` / `iq`），Layer B 的 `@BAND`/`@TUNE`/`@BW`/`@OPT` 写操作**一律显式返回 `@ERR,state`**。
- 成功回显：`@TUNE,<hz>`
- 失败：`@ERR,range` / `@ERR,state`

#### 6) `@BW,<hz>` — 唯一带宽 / 滤波入口

- 合并原 `@FILTER` 与 `@CW_NARROW`；`0` = 自适应（auto），非 `0` = 匹配当前模式/硬件的最近档位。
- **强制回显固件实际生效的 `@BW,<effective_hz>`**（不回显原始请求值）。
- AM 侧映射硬件 14 档自定义滤波器（含 12 kHz / 17 kHz）；CW 200 Hz 窄带直接由 `@BW,200` 表达，固件实际开启 `cw_narrow` 并回显 `@BW,200`（切换常规带宽自动关闭）；FM 侧支持 `28000/32000/36000/42000/48000` Hz 与标准 `56000..311000` Hz。
- 失败：`@ERR,range`

#### 7) `@SIG` — 唯一基带直出入口（扁平，最多 3 段）

合并原 `@IQ`、`@DISC`、`@MODE,iq|disc`。**`<bw_khz>` 为开放正整数 kHz**，合法集合由 `@CAP` 的 `sig_bw` 动态声明；省略 `<bw_khz>` 时自动取当前芯片允许的最大带宽。

| 命令格式 | 语义 | 输出 `fmt=` |
| --- | --- | --- |
| `@SIG,off` | 退出基带直出，恢复普通解调音频（AF）与后处理 | `off` |
| `@SIG,disc,<profile>` | 鉴频器原始基带直出（`nfm12\|nfm17\|fm28\|fm32\|fm36\|fm42\|fm48`） | `real_disc` |
| `@SIG,if[,<bw_khz>]` | 实信号低中频（Low-IF，`L=R`，单声道麦克风可用；中心频率由固件回显 `center=`，TEF6686 当前为 `12000`） | `real_if` |
| `@SIG,iq,<mem\|zero_if\|offset6\|offset8\|offset12>[,<bw_khz>]` | 双声道复数正交 I/Q（`L=I, R=Q`）；`mem` 为 DSP 内存环原样/连续 IQ（无带宽参数，仅非 FM/WFM/polar 模式） | `complex_iq` |

- **统一回显**（砍掉重复键 `offset=` 与 `experimental=`）：
  - 一般格式：`@SIG,<off|disc|if|iq>[,<profile|submode>],fmt=<off|real_disc|real_if|complex_iq>,fs=<hz>,center=<hz>,bw=<hz>,draft=<0|1>`
  - 内存环 IQ（`@SIG,iq,mem`）专有字段与示例：`@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=<hz>,center=0,bw=<hz>,draft=<0|1>`（例如 `@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1`）。其中 `tap=i2s_mem` 显式标明取样点为 I2S/音频路内存直出，与 `@IQ,meta` 中的 `tap=dsp_ring` 成对对应，并与 STM32 端保持一致。
  - **旧固件兼容兜底**：若上位机连接早期固件收到不含 `tap=` 的 `@SIG,iq,mem,fmt=complex_iq,...` 回显，应兜底识别为 `tap=i2s_mem`。
- **安全边界**：
  - `@SIG` 状态**绝不持久化到 NVS**，重启固定为 `off`。
  - 仅在 LW/MW/SW（AM 段）允许探测器式 `if`/`iq`（否则回 `@ERR,band,iq_am_band_only`）；`iq,mem` 在非 FM/OIRT 且非 WFM 的当前解调上运行，FM/OIRT 回 `@ERR,band,iq_memory_not_fm`，其余不支持的路径回 `@ERR,state`。STM32 的 `iq,mem` 允许 AM 段与 AIR，当前解调为 WFM 或频率落在 FM/OIRT 时回 `@ERR,band,iq_memory_not_fm`。
- `disc` 波段门控：`fm28|fm32|fm36|fm42|fm48` 仅适用于 FM/OIRT/VHF/UHF 族（`46..327.1 MHz`，否则回 `@ERR,band,disc_fm_only`）；`nfm12|nfm17` 仅适用于 AM/LW/MW/SW（`5 kHz..32.766 MHz`）及 AIR（`108..327.1 MHz`，否则回 `@ERR,band,disc_am_only`）。频率对齐错误仍回 `@ERR,range`。
  - 硬件不支持对应探测器式复数 I/Q 时（如 TEF6686 V102 请求 `@SIG,iq,zero_if|offset6|offset8|offset12`）回 `@ERR,unsupported,chip`；`@SIG,iq,mem` 在 V102/V205 均已接线（STM32 的 `@SIG,iq,mem` 在 V102/V205 均接受，回显 `@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1`），但连续内存 IQ 尚未硅片实测，回显固定 `draft=1`。
  - 进入失败必须完整回滚内部状态并恢复常规解调路径。
  - `V205` 实验复数 I/Q 补丁以及 V102/V205 连续内存 IQ（`mem`）在回显与状态中如实标记 `draft=1`。

#### 8) `@IQ` — 直接 I2C 读取 DSP RAM 原始 IQ 快照与连续多块流（ESP32 / STM32，不走音频路）
- 术语：`@IQ,read[,<pairs>]` 是 **DSP Ring IQ snapshot**（`tap=dsp_ring`，`mode=snapshot`），即通过 I2C 从 TEF6686 DSP RAM 环形缓冲按需读回 128 对样本；`@IQ,stream[,<blocks>]` 是 **DSP Ring IQ stream**（`tap=dsp_ring`，`mode=stream`），即同步连续采集多块 128 对 DSP RAM 环快照。与之相对的 **audio-path memory IQ stream** 是走 I2S/音频路的连续 IQ（`tap=i2s_mem`，`mode=stream`，对应 `@SIG,iq,mem` / `TEF_IQ_MEMORY`）。协议、UI 与文档统一使用上述工程术语，不再沿用历史产品名；L15 源码署名（`LiveLocate.h` / `LiveRadio.cpp`，GPL-3.0）仅作为历史出处保留，不是现行功能命名。
- 复用 L15 DSP Ring IQ 捕获引擎（`X[1EE4]=128`、等归零、从 `X[1EF0]` 四字突发读回 128 对），不依赖 `@SIG`/I2S/UAC，也不改变 `@SIG,iq,mem` 契约。
- 端侧实现：ESP32 与 STM32F072 协议帧完全一致；STM32F072 在 `@CAP,rx` 的 `feat=` 中增量声明 `dsp_ring_iq`（如 `feat=cw_narrow|dsp_ring_iq`），`@IQ` 加载 `TEF_PATCH_LIVE` 快照层（复用 `liveAudio*` 表 + 2 字快照差异表），不修改音频输出指针、不打开 `@SIG,iq,mem` 的 ×256 增益、不切 raw 静音，边听广播边采 ±20 kHz 瀑布；I2C 读环采用 4 字 `0xFA 0x81` 突发（V102 sub=`0x10`，V205 sub=`0x00` 并动态探测环地址与 `0x1923` 向量）逐组读取，不长时间关中断；STM32 `@IQ,stream` 在块间轮询串口输入，收到 `@IQ,stop` 或任意新命令立即中止数据块输出，先输出汇总行再处理该命令。
- 权限：`TUNER_WRITE`（USB CDC 与已认证 TCP Owner/BLE SPP 可用；Guest 拒绝 `@ERR,denied`）。
- 命令：
  - `@IQ,read[,<pairs>]`（`<pairs>` 省略为 128，严格数字范围 1..128；引擎固定捕获 128 对后按请求截取前 `<pairs>` 对）。
  - `@IQ,stream[,<blocks>]`（`<blocks>` 省略为 8，严格数字范围 1..64；一次校验/准备后循环触发捕获 N 个 128 对块，**同步阻塞**直至所有块发送完毕或失败；块间仍可能存在 I2C 传输与主机 TX 造成的间隙，`t_ms` 可用于实测块周期/间隙；每块仍执行引擎时钟/槽位/环守卫安全校验，失败时回滚非 LIVE 补丁）。
  - `@IQ,stop` 立即停流并释放退出 DSP Ring IQ 挂钩（恢复原调制补丁/解调/频点，回显 `@IQ,stop`）。
- 回显分段帧（`ext_send_error_detail` 统一错误风格，字段顺序固定）：
  - snapshot：`@IQ,meta,seq=<n>,tap=dsp_ring,mode=snapshot,pairs=<n>,fs=<hz>,center=<hz>,inverted=<0|1>`（`fs=twice_rate/2` 取整，如 `42187`/`40625`）
  - stream 每块（`block` 从 `0` 开始，`t_ms` 为块起点相对流起点毫秒）：
    - `@IQ,meta,seq=<n>,tap=dsp_ring,mode=stream,block=<i>,blocks=<N>,t_ms=<ms>,pairs=128,fs=<hz>,center=<hz>,inverted=<0|1>`
  - 每块数据：`@IQ,data,<seq>,<chunk_idx>,<hex>`（每行最多 16 对 int16，小端字节序、按 I,Q 交错，128 对固定 8 行，行宽 < 200 B）
  - 每块结束：`@IQ,END,<seq>`（`seq` 跨 `@IQ,read`/`@IQ,stream` 全局递增且唯一）
  - stream 结束汇总（固定一行，`avg_block_ms` 一位小数，按尝试块数 `ok+failed` 平均）：`@IQ,stream,end,ok=<成功块数>,failed=<失败块数>,elapsed_ms=<总耗时>,avg_block_ms=<平均块周期>,blocks=<请求块数>`；若中途硬件失败先发对应 `@ERR,...`，随后仍尽量输出汇总行（`ok`/`failed` 如实）。
  - 错误示例：`@ERR,arg,usage=@IQ,<read|stream|stop>[,<pairs|blocks>]`、`@ERR,arg`、`@ERR,range`、`@ERR,state,dsp_ring_iq_requires_non_wfm`、`@ERR,state,dsp_ring_iq_raw_active`、`@ERR,busy`、`@ERR,unsupported,chip`、`@ERR,failed,no_variation`、`@ERR,failed,hw`。
- 拒绝条件：FM/OIRT/WFM、`@SIG` 非 `off`（含长驻 `@SIG,iq,mem`）、seek/sweep/扫描中、非 V102/V205 芯片返回明确 `@ERR`；普通 AM/SSB/CW 等非 WFM 模式可用。`@IQ,stop` 在 raw 模式下同样拒绝，避免破坏连续内存 IQ 挂钩。切波段/切 WFM/切 `@SIG` 或收到 `@IQ,stop` 时自动退出 `TEF_PATCH_LIVE` 并恢复原解调/频点，不影响正常听音。
- `@IQ,stream` 示例（2 块，同步返回；每块 8 行 data 仅示意首行）：
```text
@IQ,stream,2
@IQ,meta,seq=3,tap=dsp_ring,mode=stream,block=0,blocks=2,t_ms=0,pairs=128,fs=40625,center=7050000,inverted=0
@IQ,data,3,0,0201feff0080ff7f...
@IQ,END,3
@IQ,meta,seq=4,tap=dsp_ring,mode=stream,block=1,blocks=2,t_ms=7,pairs=128,fs=40625,center=7050000,inverted=0
@IQ,data,4,0,0201feff0080ff7f...
@IQ,END,4
@IQ,stream,end,ok=2,failed=0,elapsed_ms=13,avg_block_ms=6.5,blocks=2
```

#### 9) `@TIME` — 长波授时采集与校时（ESP32 Grid / 本仓扩展）

- 权限：`TUNER_WRITE`（USB CDC / XDR-TCP Owner / BLE SPP 可用；Guest 拒绝 `@ERR,denied`）。
- 命令：`@TIME,<off|bpc|dcf77|wwvb|msf|jjy40|jjy60|status|sync>`；不允许省略参数（回 `@ERR,arg`）。
- 会话仅运行期存在，绝不写 NVS，重启默认关闭；进入时保存当前波段/频率/模式并调到对应 VLF 频率（BPC `68.5 kHz`、DCF77 `77.5 kHz`、WWVB/MSF/JJY-60 `60 kHz`、JJY-40 `40 kHz`），`@TIME,off` 或切台/切波段/切模式立即停任务并恢复原状态；与 DSP Ring IQ、扫频、seek 互斥。
- 状态回显（同名 `@TIME,` 前缀，key=value）：
  `@TIME,station=bpc,freq=68500,state=receiving,sec=12/20,locked=0,frames=1,err=0,utc=2024-02-29T05:46:00Z,local=2024-02-29T13:46:00+08:00`
  其中 `state` 为 `idle|searching|syncing|receiving|locked`，`frames` 为通过校验的单帧计数，`err` 为校验失败计数；`sync` 在 `locked=1` 时把 `locked_utc + (now_ms - locked_at_ms)/1000` 写入系统时钟（并同步板载 RTC），未锁定时回 `@ERR,state,not_locked`。
- 未知动作/非法台名回 `@ERR,arg`；不产生任何周期性主动推送，不影响既有 Layer A / `@CAP` / `@INFO` / `@SIG` / `@IQ` 客户端。

### 4.3.1 `@SIG` 与 `@IQ` 职责边界及 IQ 取样术语表

- **职责边界（互补共存，互不替代）**：
  - **`@SIG`（音频 / I2S 输出通路路由）**：负责把基带/中频/内存环复数信号切换到**带外连续音频通路**（I2S / UAC / 网络音频流）。激活期间独占音频出口，**与正常广播解调音频互斥**，并阻塞常规 `@BAND`/`@TUNE`/`@BW`/`@OPT` 写操作，适合需要连续高吞吐基带/IQ 音频流的 SDR 场景。
  - **`@IQ`（控制面带内直读采集）**：提供 `@IQ,read`、`@IQ,stream`、`@IQ,stop`，通过 I2C 直接读取 DSP RAM 环并在控制串口/TCP/BLE 带内返回文本/十六进制帧，**不占用音频/I2S 路由**，适合实时频谱快照、诊断与调试。
  - **互斥与协作**：两者定位互补、在协议中共存。正常收听非 WFM 电台时可按需调用 `@IQ` 采集，不打断音频路由；若已切入 `@SIG`（含 `@SIG,iq,mem`），因共享底层 DSP 挂钩资源，`@IQ` 命令返回 `@ERR,state,dsp_ring_iq_raw_active` 以保护连续流。

| 术语 | 取样点 `tap` | 模式 `mode` | 通道 | 现行命令 / 标识 |
| --- | --- | --- | --- | --- |
| **DSP Ring IQ snapshot** | `dsp_ring` | `snapshot` | 控制面带内（I2C 直读 TEF6686 DSP RAM 环 128 对按需快照，不占音频路由） | `@IQ,read[,<pairs>]`、`POST/GET /api/spectrum/dsp-ring-iq`、`@CAP` 的 `dsp_ring_iq` |
| **DSP Ring IQ stream** | `dsp_ring` | `stream` | 控制面带内（I2C 直读 TEF6686 DSP RAM 环连续多块 128 对快照，同步阻塞，块间可有间隙） | `@IQ,stream[,<blocks>]` |
| **audio-path memory IQ stream** | `i2s_mem` | `stream` | 带外音频/I2S 路由连续 I/Q（回显携带 `tap=i2s_mem`，与正常广播音频互斥） | `@SIG,iq,mem` / `TEF_IQ_MEMORY` |

### 4.4 Optional 可选扩展（严格经 `@CAP` 门控，禁止再新增零碎顶级 `@` 命令）

> **防膨胀铁律**：所有运行期可选项、开关与调谐参数**一律挂在 `@OPT,<key>[,<val>]` 下**（不承诺落 NVS；系统级 NVS 持久化一律走 `@SYS`），不再新增零碎顶级 `@` 命令；`@IQ` 为经维护者拍板的独立直读 DSP IQ 诊断/采集命令，仅此一条。小 Flash 固件（如 `STM32F072`）按 `@CAP` 实现子集，不支持的 `key` 统一回 `@ERR,unsupported,<key>`。

| 命令 | 权限 | 说明 |
| --- | --- | --- |
| **`@OPT,<key>[,<val>]`** | `TUNER_WRITE`（无 `<val>` 查询仅需 `READ`） | **统一可选参数入口**，回显 `@OPT,<key>,<applied_val>`：<br>• `step,<hz>` — 细步进偏好（FM `1000`、AIR `8330`/`8333`、SSB/CW `10`/`100`）<br>• `mute_tune,<0\|1>` — 无静音调谐开关<br>• `ssb_agc,<slow\|fast>` — SSB AGC 速度<br>• `sam_side,<both\|usb\|lsb>` — SAM 边带模式<br>• `polar,<0\|1\|mono>` — OIRT 极化立体声（仅 WFM，V102 限 ≤74 MHz）<br>• `fmsi[,<0\|1>]` — FMSI 双通道扩展开关<br>• `cw_narrow[,<0\|1>]` — CW 200 Hz 窄带音调滤波开关<br>• `am_nr[,<0\|1>]` / `am_nb[,<0\|50..150>]` / `am_cochannel[,<0\|50..150>]` — AM/SSB 降噪、脉冲抑制与同频抑制<br>• `rds_raw[,<0\|1>]` — RDS Raw DX 弱信号解调开关<br>• `pi_squelch[,<0\|1>]` / `eon_ta[,<0\|1>]` — PI 静噪与 EON TA 自动跳转开关<br>• DSP 精调：`fm_nb`、`highcut_level`、`highcut_offset`、`lowcut_on`、`lowcut_max`、`lowcut_min`、`stereo_level`、`st_hiblend_level`、`st_hiblend_offset`、`am_attenuation`、`fm_level_offset`、`am_level_offset`、`fm_extend_bw`（均支持无参只读查询，越界回 `@ERR,range`）<br>• `decoder,<off\|cw\|rtty\|psk>[,<rtty_mode>,<reverse>,<pitch_hz>]` — 可选 MCU 端无头解码开关（仅 `feat=dec` 固件开启）<br>• 异步推送帧：`@OPT,decoder_text,<mode>,<text>`（仅向显式开启 `decoder` 的会话推送） |
| `@DIAG` | `LOCAL_ADMIN` | 唯一底层诊断快照（合并原 ESP32 `@DBG` 与 STM32 `@DIAG`）：I2C/I2S/UAC/TEF 寄存器与错误计数。STM32 在 `TEF_ENABLE_DIAG` 下另提供 `@DIAG,mem,<addr>[,<value>]`（读写 16 位 X 内存，addr 十六进制，value 十进制或 `0x` 十六进制，回显 `@DIAG,mem=<addr>:<readback>`）与 `@DIAG,memq`（连续内存 IQ 单元与 armed/slot 快照），属于同一 `@DIAG` 的本地诊断子命令 |
| `@SYS,<domain>,<op>[,...]` | `LOCAL_ADMIN` | 本地 USB 管理（`audio`/`xtal`/`settings`/`auth`/`wifi`/`ble`/`tcp`/`net_audio`/`rtsp`）；无同义词（已清理 `ble enable`、`tcp set`、`tcp password`；各域现行操作：`get`/`set`/`reset` 及域专有 `diag`/`power`/`mode`/`clear`/`sta`/`enable`/`pass`/`port`/`host`/`tone`） |

---

## 5. Layer C — 明确拒绝与已废弃清单

以下项在规范中**正式封禁/删除**，不得重新引入：

- **BH7IHB 等第三方私有魔改**：`M2..M5`、`GDFU`、3 位 `G<EQ><MPH><NR>`、`UB`/`U=`/`UE`、`O`/`O?`/`E`/`L`/`N`/`Y?`
- **历史冗余/合并命令**：旧音频路 `@IQ,<off|lowif12|offset|iq0>`（已并入 `@SIG`,`@SIG,iq,mem` 承继内存 IQ）、`@DISC`、`@MODE,iq|disc`、`@FILTER`、`@CW_NARROW`、`@DBG`、`@STEP`、`@MUTE_TUNE`、`@SSB_AGC`、`@SAM_SIDE`、`@POLAR`、`@FMSI`、`@DECODER`、`@DEC`、`I<1..30>`（现行 `@IQ,read|stream|stop` 为独立直读 DSP RAM 快照/连续流命令，不复活旧音频路语法）
- **旧调试与裸双字母管理命令**：`V?`、`VQ`、`G?`、`G?i`、`G?s` 以及 `VI`/`AI`/`AS`/`TI`/`TS`/`SI`/`SR`/`PI`/`PR`/`WI`/`WE`/`WM`/`WF`/`WC`/`OI..OT`/`RI..RP`
- **重复回显键**：`offset=`、`experimental=`、`center=` 与 `draft=` 为唯一标准键

---

## 6. 未来生态独立通道规划（P1，不污染 XDR 主干）

效仿 `PE5PVB v3.0.0` 的边界隔离策略，以下生态对接若后续启用，**一律放在独立通道/端口，绝不塞进 XDR 或 `@` 协议**：

- **`RDS Spy` 直通**：在握手前嗅探 `?F`/`*F` 分流，独立通道输出 RDS 原始组。
- **`UDP 9031` 频率同步**：仅在带 Wi-Fi 的 ESP32 板级按需开启，供 `StationList` / `TEF Logger` 同步频率。

---

## 7. 三端实现契约与能力差异总览

| 端 | `@CAP` 形态 | `@OPT` 支持范围 | `@SYS` / `@DIAG` | Layer A §3.2 | 特殊说明 |
| --- | --- | --- | --- | --- | --- |
| **ESP32-IDF** (`main/xdr_*`) | 5 行 `proto=1`（含 `audio_ws`/`rtsp_port`/`rtp_push`，无网络板卡置 `0`/空；`audio_http` 已退休不再输出；`feat=` 含 `rds2`） | 全量 `step`/`mute_tune`/`ssb_agc`/`sam_side`/`polar`/`fmsi`/`cw_narrow`/`am_nr`/`am_nb`/`am_cochannel`/`rds_raw`/`pi_squelch`/`eon_ta`/DSP 精调参数/`decoder`（均支持无参只读查询） | 仅物理 USB CDC（`LOCAL_ADMIN`）开放；TCP/BLE 拒回 `@ERR,denied` | 完整实现（`I` 严格 `31..1000`）；`V` 真实硬件衰减、`Q<0` 立体声静噪、`H` 三因子自动静噪、`C0/C1/C2` 旋转器兼容回显、`B1` `SS/SM` | `@SIG,if/iq` 允许从 AM 段任意解调进入并恢复原解调+Hz，`@SIG,iq,mem` 回显携带 `tap=i2s_mem`；三路传输复用 `xdr_line_framer_t` 并透传空行取消；`@IQ,read[,<pairs>]` / `@IQ,stream[,<blocks>]` 走 L15 引擎控制面带内 I2C 直读 DSP RAM 原始 IQ 快照/连续多块流（`tap=dsp_ring`，非 WFM/非 raw 模式）；`@TIME` 支持 6 局长波授时（BPC/DCF77/WWVB/MSF/JJY40/JJY60）采集、状态回显与可选 `sync` 校时；UAC2 设备类型为 Line-In (`0x0603`) |
| **STM32F072** (`other/firmware-tef6686-stm32/`) | 5 行 `proto=1`（`http_port=0`, `rtp_fmt=none`, `feat=cw_narrow\|dsp_ring_iq`；兼容保留空 `audio_http=` 键；第 2 行追加 `board_id=diy-c8t6\|fmdx,antennas=<n>`） | `ssb_agc`/`sam_side`（其余回 `@ERR,unsupported,<key>`） | `@DIAG` 受 `TEF_ENABLE_DIAG` 门控（含 `board=`、`i2c_pins=`、`ref=`、`ant=,cnt=` 及 `@DIAG,mem,...` / `@DIAG,memq` 本地诊断子命令）；无 `@SYS`（回 `@ERR,unknown`） | 实现 `G00..G11`、`F<idx>`、`H`、`I<31..1000>`、`Q<0` 与 `B1` `SS/SM`；`C/J/K/Sf` 因 64 KB Flash 裁剪；RDS `err_a==3` 过滤、切波段记忆上次频率、`T` 后 `V0` 重置 | 不支持 `@SIG,disc`（回 `@ERR,unsupported`）；`@SIG,iq,mem` 已接线且回显 `tap=i2s_mem` 与 `draft=1`；已实现 `@IQ,read`/`@IQ,stream`/`@IQ,stop`（`tap=dsp_ring`，`TEF_PATCH_LIVE` 非侵入式直采，V102 固定环 + V205 动态探测，`@CAP,rx` `feat=dsp_ring_iq`）；`CDC_TX_SIZE=512 B` 防止 5 行 `@CAP` 截断；`diy-c8t6` 保持 `Z0..Z3` 无 GPIO 占位，`fmdx` 支持 `PB6` Z0/Z1（50 ms 延时 + 清 RDS）、`x` 回显当前 `Z`、`Sz0/Sz1` 扫频临时切天线并恢复（`TEF_ANTENNA_COUNT=1` 仅 Z0）；UAC2 设备类型为 Line-In (`0x0603`) |
| **TEFDeck**（`core/` + `app/` + `android/`） | `x` + `400 ms` `@CAP` 自动协商（`Extended` vs `Standard XDR`） | 按 `@CAP` 门控发送；保留 `@OPT,decoder_text` 含逗号文本 | 替换 `V?`/`VQ` 为 `@DIAG`；日志脱敏 `@SYS,tcp,pass,` 与 `@SYS,wifi,sta,` | 严格兼容 `PE5PVB v3.0.0` | 接收 `U` 扫频行需支持完整单轮长行 |
