# XDR 协议兼容矩阵

本文档描述当前 `USB CDC` 控制面暴露的协议命令，并标注每个命令属于以下哪一类：

- `原始对齐`：语义以 `.local/FM-DX-Tuner` 为参考，当前实现已兼容该命令主路径
- `兼容增强`：保留原始命令入口，但在本项目里增加了更宽的参数范围、额外返回或附加能力
- `本项目扩展`：不属于 `.local/FM-DX-Tuner` 原始协议面，是本项目额外提供的能力
- `未对齐保留`：`.local/FM-DX-Tuner` 里有该命令语义，但当前实现因已有扩展占位或产品取舍，未做逐语义对齐

本文档只描述当前事实，不承诺未来兼容面不变。

## 兼容优先级

当前实现的兼容目标按以下优先级取舍：

1. `fm-dx-webserver` 的实际串口命令行为
2. `.local/FM-DX-Tuner` 当前主路径语义
3. `.local/TEF6686_ESP32` 的 TEF/XDR 现实兼容做法
4. `.local/xdr-gtk` 的原始语义

当这些参考之间存在冲突时，优先保证 `fm-dx-webserver` 可用。`G` 命令就是典型例子：`xdr-gtk` 原始语义更接近泛化 gain，而 `fm-dx-webserver` 和 `TEF6686_ESP32` 实际使用的是 `cEQ/iMS` 组合语义，因此本项目保留后者。

## 参考基线

- 原始协议基线：`.local/FM-DX-Tuner/src/Protocol.h`
- 原始命令分发：`.local/FM-DX-Tuner/src/Controllers/Tuner/Tuner.cpp`
- 当前 XDR 核心：`main/xdr_core.c`
- 当前握手前管理命令：`main/xdr_usb.c`

## 会话阶段

### 1. 握手前管理阶段

客户端尚未进入 XDR 会话前，`USB CDC` 接口优先处理本项目管理命令。这些命令不属于 `FM-DX-Tuner` 原始 XDR 协议面。

| 命令 | 分类 | 说明 |
| --- | --- | --- |
| `VI` | 本项目扩展 | 查询固件版本、git 信息、板卡推断、chip、Flash、PSRAM、晶振和 TEF patch |
| `AI` | 本项目扩展 | 查询当前音频 profile、生效采样率、I2S/USB 位深、USB 增益和 I2S 主从角色 |
| `AS,<profile>` | 本项目扩展 | 保存音频 profile 到 NVS，重启后生效 |
| `AS,` | 本项目扩展 | 清除已保存音频 profile，回到默认值 |
| `TI` | 本项目扩展 | 查询当前 TEF 晶振配置、生效值、保存值和是否需重启 |
| `TS,<0|1|2|3>` | 本项目扩展 | 保存 TEF 晶振类型到 NVS，重启后生效 |
| `TS,` | 本项目扩展 | 清除已保存 TEF 晶振值 |
| `SI` | 本项目扩展 | 查询当前应用级调谐器设置和设备设置摘要 |
| `SR` | 本项目扩展 | 清除应用级调谐器设置和设备设置，回到固件默认值 |
| `PI` | 本项目扩展 | 查询本地 Web 管理密码状态 |
| `PR` | 本项目扩展 | 重置本地 Web 管理密码为默认值 |
| `WI` | 本项目扩展 | 查询 Wi-Fi 模式、开启状态、连接状态、保存状态、IP 和 AP SSID |
| `WE,<0|1|2>` | 本项目扩展 | 保存并应用 Wi-Fi 电源状态：`0` 关闭射频并停止 Web，`1` 正常开启，`2` Web 可访问的 modem sleep |
| `WM,<AP|APSTA>` | 本项目扩展 | 保存并切换 Wi-Fi 工作模式；同时重新开启 Wi-Fi |
| `WF,<ssid>,<password>` | 本项目扩展 | 验证并保存 STA 凭据 |
| `WC` | 本项目扩展 | 清除 STA 凭据并回到 AP 恢复路径 |
| `OI` / `OE` / `OH` / `OP` / `OT` | 本项目扩展 | 网络音频（固定 RTP 推送）查询、开关、host/port、测试音 |
| `RI` / `RE,<0\|1>` / `RP,<port>` | 本项目扩展 | 极简 RTSP 查询、开关、监听端口；`PLAY` 后推现有 `RTP L16` |
| `@...` | 本项目扩展 | Phase 2C 扩展命名空间；握手前后均可使用，详见“`@` 扩展协议”章节 |

未识别的握手前命令会被忽略，不会自动进入 XDR 会话。

### 2. XDR 会话阶段

客户端进入会话后，后续行命令全部交给 `main/xdr_core.c`。

| 命令 | 分类 | 当前说明 |
| --- | --- | --- |
| `x` | 原始对齐 | 进入或重新下发当前状态，返回 `OK`，随后推送 `T...` 和 `B...` |
| `X` | 原始对齐 | 请求断开当前会话 |
| 空行 | 原始对齐 | 作为取消命令，静默终止当前异步扫描或 seek |

## 原始命令兼容矩阵

下表按 `.local/FM-DX-Tuner` 原始协议面逐项列出当前状态。

| 命令 | 原始语义参考 | 当前状态 | 分类 | 说明 |
| --- | --- | --- | --- | --- |
| `M<mode>` | 切换 FM / AM | 已支持 | 原始对齐 | 当前 `M0` 切 FM，`M1` 切到上次 AM 波段，并返回 `M..` + `T..` |
| `T<freq>` | 调谐并返回 `T<freq>,<step>` | 已支持 | 原始对齐 | 切 band 时会额外返回 `M..`，随后返回 `T..` 与 `V0` |
| `D<val>` | 去加重 | 已支持 | 兼容增强 | 当前明确采用 `0=50us`、`1=75us`、其他值=off |
| `A<0-3>` | AGC 档位 | 已支持 | 原始对齐 | 当前按 `.local/FM-DX-Tuner` 线性 RFAGC 映射 |
| `V<val>` | alignment | 已支持 | 兼容增强 | 保留原始入口；本项目还支持 `V?` / `VQ` 调试查询 |
| `W<val>` | bandwidth | 已支持 | 兼容增强 | 保留原始 `W` 入口；当前支持更宽的 Hz/kHz 输入并按 FM/AM 自动分派 |
| `Y<0-100>` | 音量 | 已支持 | 原始对齐 | `Y0` 视为静音，其他值解除静音并设置音量 |
| `Q<val>` | 静噪 | 已支持 | 原始对齐 | `Q0` / `Q-1` 关，`Q>0` 为门限 |
| `B<0|1|2>` | 输出模式 | 已支持 | 原始对齐 | `0=自动立体声`、`1=强制单声道`、`2=MPX` |
| `S` | 单次扫描启动 | 已支持 | 原始对齐 | 输出 `U...` 扫描结果流，结束时补换行 |
| `Sm` | 重复扫描启动 | 已支持 | 原始对齐 | 当前会重复整段扫描，每轮以 `U` 开头 |
| `Sa<freq>` | 扫描起点 | 已支持 | 原始对齐 | 设置扫描起始频率 |
| `Sb<freq>` | 扫描终点 | 已支持 | 原始对齐 | 设置扫描结束频率 |
| `Sc<step>` | 扫描步进 | 已支持 | 原始对齐 | 设置扫描步进 |
| `Sw<bandwidth>` | 扫描带宽 | 已支持 | 原始对齐 | 当前以 Hz 输入，内部转为 kHz |
| `Sz<idx>` | 扫描天线占位 | 已支持 | 兼容增强 | 参考实现原本是 TODO；当前补为扫描配置阶段的天线选择别名，复用现有 `Z` 能力 |
| `C<dir>` | rotator / 外设方向控制 | 已复用 | 本项目扩展 | 当前复用为 seek：`C1` / `C2` 触发搜台，完成时推送 `C0` |
| `Z<idx>` | antenna | 已支持 | 原始对齐 | 当前为本地天线选择索引 `0..3` |
| `I<val>` | quality 推送间隔 | 已支持 | 兼容增强 | `31..1000` 按原始 `QUALITY` 语义设置状态推送间隔（毫秒）；`1..30` 仍保留为本项目扫描灵敏度扩展 |
| `G<...>` | custom 透传 | 已复用 | 本项目扩展 | `fm-dx-webserver` 实际使用 `G00/G10/G01/G11` 表示 `cEQ/iMS`，当前实现已对齐该用法，但不支持 `FM-DX-Tuner` 原始 generic custom 透传 |

## 本项目扩展命令

以下命令在 XDR 会话内生效，但不属于 `.local/FM-DX-Tuner` 原始协议面：

| 命令 | 分类 | 说明 |
| --- | --- | --- |
| `F<idx>` | 本项目扩展 | FM 滤波器索引命令 |
| `G<eq><ims>` | 本项目扩展 | EQ + iMS 开关 |
| `H[0|1]` | 本项目扩展 | 自动静噪开关；省略或其他值时做 toggle |
| `I<1-30>` | 本项目扩展 | FM 扫描灵敏度；与 `I<31-1000>` 的原始 quality interval 语义并存 |
| `J<0|1>` | 本项目扩展 | DX 扫描标志 |
| `K<0-30>` | 本项目扩展 | 扫描保持时间 |
| `Sf<idx>` | 本项目扩展 | 扫描滤波器代码，内部映射为扫描带宽 |
| `V?` | 本项目扩展 | 查询固件版本、commit、branch、build date、xtal、chip patch |
| `VQ` | 本项目扩展 | 查询 TEF 调试快照 |

## `@` 扩展协议（Phase 2C）

所有 Phase 2C 新能力都收在 `@` 前缀命名空间内，握手前后均可使用。旧 XDR/FMDX 客户端
不会发送 `@` 行，因此不会触发任何新响应或推送；固件也**只向显式开启解码流的会话**推送
`@DEC`，未发送过 `@` 命令的旧客户端不会收到任何 `@` 帧。

| 命令 | 说明 | 成功回显 | 失败 |
| --- | --- | --- | --- |
| `@CAP` | 查询能力：`chip_version`、`air`、`ssb`、`sam`、`nfm`、`polar`、`am_filters=14`、`fm_own_filters=5`、`decoder=1`、`iq_supported`、`iq_lowif12`、`iq_stereo_offset`、`iq_zero_if`、`iq_draft_q`、`iq_modes`、`iq_offset_choices`、`disc_supported=1`、`mode_parallel_disc_iq=1`、`iq_bw_options=12|17`、`disc_bw_options=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48`、`i2s=0\|1`（对齐 `BOARD_HAS_I2S_AUDIO`：`1` 表示支持数字 I2S 音频/UAC/网络音频的板级如 `headless_esp32s3`，`0` 表示无 I2S 的模拟输出板级如 `dp666`/`pe5pvb_esp32_ili9341`） | `@CAP,key=value,...` | — |
| `@MODE,<wfm\|am\|usb\|lsb\|cw\|rtty\|psk\|sam\|nfm\|disc\|iq>[,<param>]` | 切换解调模式并按需重调当前频率；并列模式 `disc` 可带可选 `disc_profile`，`iq` 可带可选 `12`/`17` kHz 带宽；在 `IQ`/`DISC` 激活时切回普通模式会先静音、退出并恢复后处理/滤波/音量、关闭 raw passthrough，再切目标模式 | `@MODE,<mode>`（`disc`/`iq` 回显 `@MODE,disc`/`@MODE,iq`） | `@ERR,mode` / `@ERR,range` / `@ERR,state` / `@ERR,busy` / `@ERR,iq_am_band_only` |
| `@DISC,<off\|nfm12\|nfm17\|fm28\|fm32\|fm36\|fm42\|fm48>` | 并列 DISC 模式精细切换：`off` 退出；`nfm12`/`nfm17` 走 VHF/AM NFM 前端 + 12/17 kHz AM 滤波；`fm28..fm48` 走 FM 前端 + 28/32/36/42/48 kHz 自定义 FM 滤波 | `@DISC,<profile>` | `@ERR,arg` / `@ERR,busy` / `@ERR,range` / `@ERR,state` |
| `@BAND,<FM\|LW\|MW\|SW\|OIRT\|AIR>` | 切换波段（LW/MW/SW 回到 AM 解调，FM/OIRT 回到 WFM） | `@BAND,<band>,<hz>` | `@ERR,band` / `@ERR,state` |
| `@TUNE,<hz>` | Hz 精度调谐；范围 AM `5k..32.766M`、FM `46M..327.1M`、AIR `108M..327.1M`（按当前解调/波段校验） | `@TUNE,<hz>` | `@ERR,range` / `@ERR,state` |
| `@FILTER,<am:1..14\|fm:28,32,36,42,48>` | 选择 14 档自定义 AM 滤波器或 5 档自定义 FM 滤波器（也接受 `@FILTER,am,7` 形式） | `@FILTER,am:<n>` / `@FILTER,fm:<khz>` | `@ERR,range` / `@ERR,arg` |
| `@BW,<hz>` | 扩展带宽：AM 侧匹配 14 档滤波宽度；FM 侧接受 `28000/32000/36000/42000/48000` 或 stock `56000..311000` Hz | `@BW,<hz>` | `@ERR,range` |
| `@STEP,<hz>` | 细步进偏好：FM/OIRT `1000`、AIR `8330`/`8333`、SSB/CW/RTTY/PSK `10`/`100` | `@STEP,<hz>` | `@ERR,range` |
| `@MUTE_TUNE,<0\|1>` | 无静音调谐开关：`1` 开启（驱动 `mute_while_tuning=false`），`0` 恢复旧静音调谐行为（默认 `0`） | `@MUTE_TUNE,<0\|1>` | `@ERR,arg` |
| `@SSB_AGC,<slow\|fast>` | SSB AGC 速度 | `@SSB_AGC,<slow\|fast>` | `@ERR,arg` |
| `@SAM_SIDE,<both\|usb\|lsb>` | SAM 边带模式 | `@SAM_SIDE,<both\|usb\|lsb>` | `@ERR,arg` |
| `@POLAR,<0\|1\|mono>` | OIRT 极化立体声：`0` 关、`1` 立体声、`mono` 单声道（仅 WFM FM/OIRT；V102 受 ≤74 MHz 限制） | `@POLAR,<0\|1\|mono>` | `@ERR,arg` / `@ERR,mode` / `@ERR,unsupported` |
| `@DECODER,<off\|cw\|rtty\|psk>[,<rtty_mode 0..2>,<reverse 0\|1>,<pitch_hz>]` | 启用/配置无头解码器；仅当显式启用且当前解调匹配时启动独立采样任务，切台/切模式/关闭/断连时停止并 reset | `@DECODER,<mode>[,<rtty_mode>,<reverse>,<pitch_hz>]` | `@ERR,arg` / `@ERR,state` |
| `@IQ,off` | 退出实验 IQ 模式：重载 `TEF_PATCH_NORMAL`，恢复进入前保存的波段/频率/解调/滤波器/音量/静音/后处理，最后关闭 ESP32 raw passthrough | `@IQ,off,offset=0,experimental=0,draft=0` | `@ERR,state` / `@ERR,failed` |
| `@IQ,lowif12[,12\|17]` | 12 kHz 低中频实信号（L=R=IF）；V205/V102 均支持，默认 12 kHz 自定义 AM 滤波器；可选第三参数 `12`/`17` kHz 带宽档位；要求当前为普通 AM 解调且在 LW/MW/SW | `@IQ,lowif12,offset=12000,experimental=0,draft=0` | `@ERR,busy` / `@ERR,unsupported_chip` / `@ERR,range` / `@ERR,state` |
| `@IQ,offset,<hz>[,12\|17]` | V205 DRAFT 立体声偏置 I/Q（L=I, R=Q）；`<hz>` 仅接受 `6000/8000/12000`；可选 `12`/`17` kHz 带宽容差 | `@IQ,offset,offset=<hz>,experimental=1,draft=1` | `@ERR,busy` / `@ERR,unsupported_chip` / `@ERR,range` / `@ERR,state` |
| `@IQ,iq0[,12\|17]` | V205 DRAFT 零中频 I/Q（L=I, R=Q）；可选 `12`/`17` kHz 带宽；`tef-analog-adc` 模拟 profile 拒绝 | `@IQ,iq0,offset=0,experimental=1,draft=1` | `@ERR,busy` / `@ERR,unsupported_chip` / `@ERR,unsupported_profile` / `@ERR,range` / `@ERR,state` |

错误统一为 `@ERR,<code>`，当前 `code` 包括 `range`、`arg`、`mode`、`band`、`state`、`busy`、`unsupported`、`unsupported_chip`、`unsupported_profile`、`iq_am_band_only`、`nomem`、`timeout`、`failed`、`unknown`。

### 并列模式：`WFM | NFM | AM | SAM | USB | LSB | CW | RTTY | PSK31 | DISC | IQ`

- **普通解调模式**沿用 `tef_demod_t` 旧数值与 `@MODE,<wfm|am|usb|lsb|cw|rtty|psk|sam|nfm>`，默认启动仍为 FM 87.5 MHz。
- **`DISC`（鉴频器原始基带直出）** 与 **`IQ`（声卡 IQ 输出）** 是会话级并列动态模式，通过 `@MODE,disc`/`@MODE,iq` 或 `@DISC`/`@IQ` 热切换；**绝不持久化到 NVS**，重启固定回到普通 FM/旧配置恢复路径。
- 任意时刻在 `DISC`/`IQ` 下切回普通 `@MODE` 或旧 `M0/M1`（以及旧 `T`）时，固件先静音并清音频缓冲，退出 `DISC`/`IQ` 并重载 `TEF_PATCH_NORMAL`，恢复原后处理/滤波/音量/静音，关闭 raw passthrough，再切入目标模式，避免爆音、残余静音或卡死。
- 旧 `M0/M1`、`T` 及旧 `S/P/R/U/C0` 帧语义不变；`DISC`/`IQ` 期间旧 `S` 扫描和 `C` seek 返回 `E_BUSY`。
- `/api/state` 仅追加 `raw_mode`（`off|iq|disc`）、`disc_profile`（`off|nfm12|nfm17|fm28|fm32|fm36|fm42|fm48`）、`iq_bw_khz`（`12|17`），旧字段名/类型/语义不变；`/api/tuner-ext` POST 支持 `raw_mode`、`disc_profile`、`iq_bw_khz`。

### `@IQ` 能力与安全边界

- `@CAP` 中 `iq_supported=1`、`iq_lowif12=1`；V205 另有 `iq_stereo_offset=1`、`iq_zero_if=1`、`iq_draft_q=1`、`iq_offset_choices=6000|8000|12000`；V102 立体声能力为 `0`，`iq_offset_choices=12000`；`iq_bw_options=12|17`。
- IQ 带宽 `12`/`17` kHz 映射到 AM 自定义滤波器 choice 13/14；默认 `12` kHz；`17` kHz 为最大 DMR/12.5k 带宽。`@IQ,lowif12,17`、`@IQ,iq0,17`、`@IQ,offset,8000,17`、`@MODE,iq,17` 均可切换，`@MODE,iq` 未显式指定带宽时保持最近一次显式 `@IQ` 子模式与档位。
- V205 的 `stereo_offset` / `zero_if` 使用 `tef6686_iq_patch.c` 中标注 `DRAFT / UNVERIFIED_ON_SILICON` 的 Q 路相位 prelude 与输出单元替换，固件在 `@CAP`（`iq_draft_q`）和 `@IQ` 成功回显（`experimental=1,draft=1`）中均如实标记，不能视为已硅片验证。
- IQ 默认关闭且**不写入任何 NVS 启动默认**；重启后固定 `iq_mode=off`。
- 进入前拒绝：scan/seek 进行中返回 `@ERR,busy`；V102 请求立体声返回 `@ERR,unsupported_chip`；`tef-analog-adc` 请求 `@IQ,iq0` 返回 `@ERR,unsupported_profile`；`@IQ` 非 LW/MW/SW 或非普通 AM 解调返回 `@ERR,state`；`@MODE,iq` 在非 LW/MW/SW 波段返回 `@ERR,iq_am_band_only`（不静默改波段）。
- `IQ`/`DISC` 激活期间拒绝其他 `@` 状态修改命令（返回 `@ERR,state`）、旧 `S` 扫描与 `C` seek（返回 `E_BUSY`）；允许 `@CAP`、`@MODE`、`@IQ`、`@DISC` 以及旧 `M0/M1`/`T` 退出并切回普通模式。
- 进入失败自动重载 `TEF_PATCH_NORMAL` 并恢复保存状态；退出时按“静音→退出→恢复后处理/滤波/音量→关闭 raw passthrough”顺序执行，恢复 `audio_enhancer`/音量/静音与旧 XDR/UAC 行为。

### `@DISC` 能力与安全边界

- `disc_supported=1`、`mode_parallel_disc_iq=1`、`disc_bw_options=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48`。
- `@MODE,disc` 默认自动优选：FM/OIRT 波段选 `fm28`（FM 前端 + 28 kHz）；AM/HF 或 VHF/AIR（含 2 米段）选 `nfm17`（`PATCH_AIR|PATCH_NFM` 或 `PATCH_NORMAL|PATCH_NFM` + 17 kHz AM 滤波）。
- `nfm12`/`nfm17` 推荐 6.25/12.5 kHz DMR/P25/NXDN/C4FM/D-STAR；`fm28..fm48` 推荐 25 kHz NFM、9600 bps APRS、162 MHz AIS、POCSAG 等宽带场景。
- `DISC` 复用上游已硅片验证的 `nfmPatch` 与 28 kHz 自研 FM 滤波器，V102/V205 均可支持；仍需按 `docs/iq-over-soundcard.md` 的真机台架清单做信号验证，未上板前不得声称实测通过。
- `tef-analog-adc` 下允许进入 `DISC`，但隔直电容会影响极低频 4FSK；数字模式优先走 `tef-digital-i2s`。
- 与 IQ 一样，`DISC` 全旁路 TEF 音频后处理（Deemphasis/Softmute/HighCut/LowCut/NoiseBlanker/CoChannel/Specials 全关，音量 0 dB、取消静音），并开启 ESP32 raw passthrough。

### 解码推送帧

| 帧 | 说明 |
| --- | --- |
| `@DEC,<mode>,<text>` | 仅在会话显式执行过 `@DECODER,<cw\|rtty\|psk>` 后按行推送；`mode` 为 `cw`/`rtty`/`psk`。断开或 `@DECODER,off` 后停止 |

### 状态推送兼容红线

- 旧 `S/P/R/U/C0` 帧格式、节拍和触发条件保持不变。
- 未发送 `@` 的客户端不会收到 `@CAP`/`@DEC` 或任何其他 `@` 前缀帧。
- 旧 XDR 命令 switch 未新增/修改任何 case；`@` 行在进入旧命令 switch 前单独分发。
- 握手前 `@` 命令由 `xdr_usb` 的 pre-handshake 路径处理，旧管理命令（`VI/AI/.../RP`）行为不变。
- 旧 NVS `tuner_cfg/settings` v1 blob 结构未改动；V3 偏好保存在独立的 `tuner_ext/ext` v1 blob 中，缺键或版本不符回落安全默认且不擦除旧配置。
- 旧 HTTP `/api/state` 字段名/类型/单位/语义不变，仅追加 `demod`、`ext_band`、`am_filter`、`fm_custom_bw_khz`、`mute_while_tuning`、`decoder`、`decoder_text`、`iq_mode`、`iq_offset_hz`、`iq_audio_profile`、`raw_mode`、`disc_profile`、`iq_bw_khz`、`capabilities`；`capabilities` 中 `iq_supported` 如实反映当前芯片（V102/V205 均支持 `lowif12`，V205 另含 `iq_stereo_offset`/`iq_zero_if`/`iq_draft_q`），`i2s`（布尔）对齐 `BOARD_HAS_I2S_AUDIO`；`/api/system` 同步追加 `has_i2s_audio`，`VI`/`VER` 末尾追加 `i2s=0|1`；新增 `/api/tuner-ext` GET/POST（缺省字段保持现值）。

## 状态推送帧

状态推送并不完全来自 `.local/FM-DX-Tuner` 原始代码结构，但主帧类型保持兼容。

| 帧 | 分类 | 说明 |
| --- | --- | --- |
| `S<stereo><level>,<wam>,<usn>,<bw>` | 原始对齐 | 默认约 15 Hz 推送实时信号状态；收到 `I31..1000` 后按对应毫秒间隔推送 |
| `P<PI>` | 原始对齐 | PI 变化时推送 |
| `R<BBBB><CCCC><DDDD><EE>` | 原始对齐 | RDS B/C/D 块和错误位变化时推送 |
| `U...` | 原始对齐 | 扫描结果流，单次扫描为一段，重复扫描每轮以新 `U` 开头 |
| `C0` | 本项目扩展 | seek 结束时推送；因为当前 `C` 被复用为 seek |

## 当前边界说明

### 已对齐但不追求逐字节完全一致

- `M`、`T`、`A`、`B`、`Y`、`Q`、`S/Sm/Sa/Sb/Sc/Sw`、`Z`、`x`、`X`
- 这些命令的主路径与 `FM-DX-Tuner` 兼容，但某些返回顺序或附加状态帧可能因本项目实现不同而不逐字节一致

### 明确保留本项目语义的命令

- `C`
- `F`
- `G`
- `H`
- `I`
- `J`
- `K`
- `Sf`
- `V?`
- `VQ`
- `@CAP` / `@MODE` / `@BAND` / `@TUNE` / `@FILTER` / `@BW` / `@STEP`
- `@MUTE_TUNE` / `@SSB_AGC` / `@SAM_SIDE` / `@POLAR` / `@DECODER` / `@DEC` / `@DISC` / `@IQ`

### 当前未补齐的原始语义

- `G` 的 generic `CUSTOM` 透传语义

`G` 没有继续向 `.local/FM-DX-Tuner` 的 generic custom 透传靠拢，因为 `fm-dx-webserver` 真实使用的是 `G00/G10/G01/G11` 这套 `cEQ/iMS` 语义，本项目优先对齐该实际客户端行为。
