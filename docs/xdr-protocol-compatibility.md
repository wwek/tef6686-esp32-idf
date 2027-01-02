# XDR 协议规范与兼容矩阵（唯一权威定稿）

> **状态声明**：本文档为 **TEF 家族三端（`ESP32-IDF`、`STM32F072`、`TEFDeck`）协议修改的唯一权威规范（Single Source of Truth）**。当前阶段零历史包袱、不设双别名过渡期；所有代码改造均以本定稿为准。任何涉及 `XDR`、`USB CDC`、`XDR-TCP`、`BLE SPP` 或 `@` 扩展协议的修改，必须先阅读并同步维护本文档。

---

## 1. 协议三层边界总览

| 层级 | 归属 | 命令 / 帧 | 设计原则 |
| --- | --- | --- | --- |
| **Layer A — 开放标准** | `XDR-GTK` / `FM-DX-Tuner` / `fm-dx-webserver` 主路径 | `x`、`X`、空行取消、`T`、`M0`/`M1`、`A`、`B`、`D`、`W`、`Y`、`Q`、`V`、`Z`、`S`/`Sm`/`Sa`/`Sb`/`Sc`/`Sw`/`Sz`、`G00..G11`、`C1`/`C2`/`C0`、`F`、`H`、`I<31..1000>`、`J`、`K`、`Sf`、推送帧 `S`/`P`/`R`/`U` | 严格保语义、保格式、保严格数值校验；**绝不被私有扩展劫持或污染** |
| **Layer B — 本仓自研扩展** | 正交 `@` 命名空间（**7 Core + 3 Optional，永久封顶 10 条**） | Core：`@CAP`、`@INFO`、`@BAND`、`@MODE`、`@TUNE`、`@BW`、`@SIG`<br>Optional：`@OPT`（统一运行期选项与解码开关/推送）、`@DIAG`（底层诊断）、`@SYS`（本地管理） | 逗号分隔 `key=value`、同名回显、统一 `@ERR,<code>[,<detail>]`；未发 `@` 的旧客户端绝不会收到任何 `@` 推送 |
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
| `Q<val>` | 静噪（`0`/`-1`=关且解静音，`>0`=门限） | 回 `Q<v>` |
| `V<0..100>` | RF 电平对齐偏移（按 6 dB 步进对齐 `0..36`） | 严格数字解析，回 `V<aligned>` |
| `Z<0..3>` | 天线索引（单 SMA 硬件做占位回显） | 回 `Z<0..3>` |
| `S` / `Sm` / `Sa` / `Sb` / `Sc` / `Sw` / `Sz` | 频谱扫描（单次 / 重复 / 起点 / 终点 / 步进 / 带宽 / 天线） | 输出 `U<freq>=<level>` 流；结束补换行 |

### 3.2 `fm-dx-webserver` 事实兼容命令

| 命令 | 说明 | 约束 |
| --- | --- | --- |
| `G<eq><ims>` | `G00`/`G01`/`G10`/`G11` 开关 `cEQ/iMS` | 严格 2 位二进制，拒 `GDFU`、3 位数字与 `G?` |
| `C1` / `C2` / `C0` | seek 上/下搜台与完成通知 | 复用为 seek（注：原 `xdr-gtk` 为 rotator） |
| `F<idx>` | FM 滤波器索引 | 仅 Layer A 兼容入口 |
| `H[0\|1]` | 自动静噪（无参 toggle） | 严格数字或空参 |
| `I<31..1000>` | 状态推送间隔（ms） | **只保留推送间隔语义，砍掉 `I<1..30>` 双语义** |
| `J[0\|1]` | DX 扫描标志（无参 toggle） | 严格数字或空参 |
| `K<0..30>` | 扫描保持时间 | 严格数字 |
| `Sf<code>` | 扫描滤波器代码 | 仅 Layer A 兼容入口 |

> **STM32F072 差异说明（64 KB Flash）**：STM32F072 完整实现了 `G00..G11`、`F<idx>` 与 `I<31..1000>`；其余依赖异步搜台任务/额外扫描状态机的 `C1/C2/C0`、`H`、`J`、`K`、`Sf` 因 64 KB Flash 资源约束有意裁剪省略（不静默产生误动作）。

### 3.3 状态推送帧

| 帧 | 格式 | 说明 |
| --- | --- | --- |
| `S` | `S<s\|m\|M><level>,<wam>,<usn>,<bw>\n` | `s`=立体声、`m`=单声道、`M`=强制单声道；客户端需兼容 `v3.0.0` 末尾双换行 `\n\n` |
| `P` | `P<4-hex>\n` | **严禁追加 `?` 等错误后缀**（确保 `TEFDeck` 与第三方解析器兼容） |
| `R` | `R<BBBB><CCCC><DDDD><EE>\n` | 14-hex RDS B/C/D 块与错误位 |
| `U` | `U<freq>=<level>...` | 扫频结果流 |

---

## 4. Layer B — 自研 `@` 扩展层（7 Core + Optional）

### 4.1 三条语法与卫生铁律

1. **强制同名回显**：发送 `@CMD,...` 成功时，回应前缀必须为 **`@CMD,...`**（例如发 `@SIG,...` 必回 `@SIG,...`，绝不允许回 `@IQ,...`）。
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

### 4.3 Core 核心命令（7 条，三端必须 100% 一致）

#### 1) `@CAP` — 静态身份与能力自描述（我能做什么）

- 统一 **5 行分段帧 `proto=1` + `@CAP,END`**，每行严格 `< 220 B`，**列表一律用 `|` 分隔（严禁逗号）**。
- 客户端收到 `@CAP,proto=1,...` 时清空旧缓存增量合并，收到 `@CAP,END` 标志协商完成。
- 芯片支持的基带带宽（如 `V102`: `12|17`；未来其他 TEF 芯片可扩展至 `40` 等）**全部由 `sig_bw` / `iq_bw` 动态声明**，不在文法中写死。

```text
@CAP,proto=1,fw=<ver>,board=<board_id>,chip=<TEF6686|...>,patch=<102|205|auto>,rtc=<none|RX8010SJ>
@CAP,rx,bands=fm|lw|mw|sw|oirt|air,demod=wfm|nfm|am|sam|usb|lsb|cw|rtty|psk,am_flt=14,fm_flt=5,feat=<none|fmsi_unlocked|fmsi_locked|mpx|sweep|polar|dec|cw_narrow|...>
@CAP,sig,i2s=<0|1>,fs=48000,paths=af|disc|if|iq,disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,iq_modes=zero_if|offset6|offset8|offset12,sig_bw=12|17,iq_draft=<0|1>
@CAP,net,http_port=<0|80>,audio_http=</audio|>,audio_ws=</ws/audio|>,rtsp_port=<0|port>,rtp_push=<0|1>,rtp_port=<port>,rtp_fmt=<l16_48k_2ch|none>
@CAP,END
```

#### 2) `@INFO` — 动态运行态快照（我现在在哪）

- 仅需 `READ` 权限，**只做请求-响应，绝不主动推送**（高频信号表仍走 Layer A 的 `S`/`P`/`R`）。
- **不再重复 `@CAP` 中的静态硬件字段**；用于重连恢复与一键同步完整 UI 状态。
- 成功回显：
  `@INFO,band=<BAND>,mode=<demod>,freq=<hz>,bw=<hz>,sig=<off|disc|if|iq>,fmt=<off|real_disc|real_if|complex_iq>,draft=<0|1>[,stage=<n>]`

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
- AM 侧映射硬件 14 档自定义滤波器（含 12 kHz / 17 kHz）；CW 窄带（如 `200`/`500` Hz）直接由 `@BW` 表达；FM 侧支持 `28000/32000/36000/42000/48000` Hz 与标准 `56000..311000` Hz。
- 失败：`@ERR,range`

#### 7) `@SIG` — 唯一基带直出入口（扁平，最多 3 段）

合并原 `@IQ`、`@DISC`、`@MODE,iq|disc`。**`<bw_khz>` 为开放正整数 kHz**，合法集合由 `@CAP` 的 `sig_bw` 动态声明；省略 `<bw_khz>` 时自动取当前芯片允许的最大带宽。

| 命令格式 | 语义 | 输出 `fmt=` |
| --- | --- | --- |
| `@SIG,off` | 退出基带直出，恢复普通解调音频（AF）与后处理 | `off` |
| `@SIG,disc,<profile>` | 鉴频器原始基带直出（`nfm12\|nfm17\|fm28\|fm32\|fm36\|fm42\|fm48`） | `real_disc` |
| `@SIG,if[,<bw_khz>]` | 实信号低中频（Low-IF，`L=R`，单声道麦克风可用；中心频率由固件回显 `center=`，TEF6686 当前为 `12000`） | `real_if` |
| `@SIG,iq,<mem\|zero_if\|offset6\|offset8\|offset12>[,<bw_khz>]` | 双声道复数正交 I/Q（`L=I, R=Q`）。`mem` 为 DSP 内存环连续 IQ，无带宽参数，仅非 WFM；STM32 已接线，ESP32 本分支尚未接线 | `complex_iq` |

- **统一回显**（砍掉重复键 `offset=` 与 `experimental=`）：
  `@SIG,<off|disc|if|iq>[,<profile|submode>][,tap=<source>],fmt=<off|real_disc|real_if|complex_iq>,fs=<hz>,center=<hz>,bw=<hz>,draft=<0|1>`
  （其中 `tap=` 为可选信号抽头来源标识，例如 STM32 `@SIG,iq,mem` 回显 `tap=i2s_mem`，与 ESP32 `@IQ,meta` 的 `tap=dsp_ring` 成对对应；其余 `@SIG` 分支不带 `tap=`）
- **安全边界**：
  - `@SIG` 状态**绝不持久化到 NVS**，重启固定为 `off`。
  - 仅在 LW/MW/SW（AM 段）允许探测器式 `if`/`iq`（否则回 `@ERR,band,iq_am_band_only`）。STM32 的 `iq,mem` 允许 AM 段与 AIR，当前解调为 WFM 或频率落在 FM/OIRT 时回 `@ERR,band,iq_memory_not_fm`。
- `disc` 波段门控：`fm28|fm32|fm36|fm42|fm48` 仅适用于 FM/OIRT/VHF/UHF 族（`46..327.1 MHz`，否则回 `@ERR,band,disc_fm_only`）；`nfm12|nfm17` 仅适用于 AM/LW/MW/SW（`5 kHz..32.766 MHz`）及 AIR（`108..327.1 MHz`，否则回 `@ERR,band,disc_am_only`）。频率对齐错误仍回 `@ERR,range`。
  - 硬件不支持探测器式复数 I/Q（如 TEF6686 V102 请求 `@SIG,iq,zero_if|offset6|offset8|offset12`）时回 `@ERR,unsupported,chip`。STM32 的 `@SIG,iq,mem` 在 V102/V205 均接受，回显 `@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1`；连续内存 IQ 尚未硅片实测。
  - 进入失败必须完整回滚内部状态并恢复常规解调路径。
  - `V205` 实验复数 I/Q 补丁在回显与 `@CAP` 中如实标记 `draft=1`。

### 4.4 Optional 可选扩展（严格经 `@CAP` 门控，禁止再新增零碎顶级 `@` 命令）

> **防膨胀铁律**：所有运行期可选项、开关与调谐参数**一律挂在 `@OPT,<key>[,<val>]` 下**（不承诺落 NVS；系统级 NVS 持久化一律走 `@SYS`），不再新增零碎顶级 `@` 命令。小 Flash 固件（如 `STM32F072`）按 `@CAP` 实现子集，不支持的 `key` 统一回 `@ERR,unsupported,<key>`。

| 命令 | 权限 | 说明 |
| --- | --- | --- |
| **`@OPT,<key>[,<val>]`** | `TUNER_WRITE`（无 `<val>` 查询仅需 `READ`） | **统一可选参数入口**，回显 `@OPT,<key>,<applied_val>`：<br>• `step,<hz>` — 细步进偏好（FM `1000`、AIR `8330`/`8333`、SSB/CW `10`/`100`）<br>• `mute_tune,<0\|1>` — 无静音调谐开关<br>• `ssb_agc,<slow\|fast>` — SSB AGC 速度<br>• `sam_side,<both\|usb\|lsb>` — SAM 边带模式<br>• `polar,<0\|1\|mono>` — OIRT 极化立体声（仅 WFM，V102 限 ≤74 MHz）<br>• `fmsi[,<0\|1>]` — FMSI 双通道扩展开关<br>• `decoder,<off\|cw\|rtty\|psk>[,<rtty_mode>,<reverse>,<pitch_hz>]` — 可选 MCU 端无头解码开关（仅 `feat=dec` 固件开启）<br>• 异步推送帧：`@OPT,decoder_text,<mode>,<text>`（仅向显式开启 `decoder` 的会话推送） |
| `@DIAG` | `LOCAL_ADMIN` | 唯一底层诊断快照（合并原 ESP32 `@DBG` 与 STM32 `@DIAG`）：I2C/I2S/UAC/TEF 寄存器与错误计数。STM32 在 `TEF_ENABLE_DIAG` 下另提供 `@DIAG,mem,<addr>[,<value>]`（读写 16 位 X 内存，addr 十六进制，value 十进制或 `0x` 十六进制，回显 `@DIAG,mem=<addr>:<readback>`）与 `@DIAG,memq`（连续内存 IQ 单元与 armed/slot 快照），属于同一 `@DIAG` 的本地诊断子命令 |
| `@SYS,<domain>,<op>[,...]` | `LOCAL_ADMIN` | 本地 USB 管理（`audio`/`xtal`/`settings`/`auth`/`wifi`/`ble`/`tcp`/`net_audio`/`rtsp`）；无同义词（已清理 `ble enable`、`tcp set`、`tcp password`；各域现行操作：`get`/`set`/`reset` 及域专有 `diag`/`power`/`mode`/`clear`/`sta`/`enable`/`pass`/`port`/`host`/`tone`） |

---

## 5. Layer C — 明确拒绝与已废弃清单

以下项在规范中**正式封禁/删除**，不得重新引入：

- **BH7IHB 等第三方私有魔改**：`M2..M5`、`GDFU`、3 位 `G<EQ><MPH><NR>`、`UB`/`U=`/`UE`、`O`/`O?`/`E`/`L`/`N`/`Y?`
- **历史冗余/合并命令**：`@IQ`、`@DISC`、`@MODE,iq|disc`、`@FILTER`、`@CW_NARROW`、`@DBG`、`@STEP`、`@MUTE_TUNE`、`@SSB_AGC`、`@SAM_SIDE`、`@POLAR`、`@FMSI`、`@DECODER`、`@DEC`、`I<1..30>`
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
| **ESP32-IDF** (`main/xdr_*`) | 5 行 `proto=1`（含 `audio_http`/`rtsp_port`/`rtp_push`，无网络板卡置 `0`/空） | 全量 `step`/`mute_tune`/`ssb_agc`/`sam_side`/`polar`/`fmsi`/`decoder`（均支持无参只读查询） | 仅物理 USB CDC（`LOCAL_ADMIN`）开放；TCP/BLE 拒回 `@ERR,denied` | 完整实现（`I` 严格 `31..1000`） | `@SIG,if/iq` 允许从 AM 段任意解调进入并恢复原解调+Hz；三路传输复用 `xdr_line_framer_t` 并透传空行取消 |
| **STM32F072** (`other/firmware-tef6686-stm32/`) | 5 行 `proto=1`（`http_port=0`, `rtp_fmt=none`, `feat=cw_narrow`） | `ssb_agc`/`sam_side`（其余回 `@ERR,unsupported,<key>`） | `@DIAG` 受 `TEF_ENABLE_DIAG` 门控（含 `@DIAG,mem,...` / `@DIAG,memq` 本地诊断子命令）；无 `@SYS`（回 `@ERR,unknown`） | 实现 `G00..G11`、`F<idx>`、`I<31..1000>`；`C/H/J/K/Sf` 因 64 KB Flash 裁剪 | 不支持 `@SIG,disc`（回 `@ERR,unsupported`）；`@SIG,iq,mem` 已接线且回显 `tap=i2s_mem` 与 `draft=1`；`CDC_TX_SIZE=512 B` 防止 5 行 `@CAP` 截断 |
| **TEFDeck**（`core/` + `app/` + `android/`） | `x` + `400 ms` `@CAP` 自动协商（`Extended` vs `Standard XDR`） | 按 `@CAP` 门控发送；保留 `@OPT,decoder_text` 含逗号文本 | 替换 `V?`/`VQ` 为 `@DIAG`；日志脱敏 `@SYS,tcp,pass,` 与 `@SYS,wifi,sta,` | 严格兼容 `PE5PVB v3.0.0` | 接收 `U` 扫频行需支持完整单轮长行 |
