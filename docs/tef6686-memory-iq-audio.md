# TEF6686 内存 IQ 直出音频（`@SIG,iq,mem`）研究与实现记录

> 状态：**代码已接线并通过主机测试与 `headless_esp32s3` 编译；全部微码改动均未在本机硅片上上板测量。** 本文区分“已有补丁字据”与“待上板验证”。
>
> 术语：本路径（`@SIG,iq,mem` / `TEF_IQ_MEMORY`）是 **audio-path memory IQ stream**（`tap=i2s_mem`, `mode=stream`）；通过 I2C 按需读回 DSP RAM 环的 128 对快照称为 **DSP Ring IQ snapshot**（`tap=dsp_ring`, `mode=snapshot`，即 `@IQ` / `/api/spectrum/dsp-ring-iq`）。

## 1. 结论速览

- 新增 `TEF_IQ_MEMORY` 模式（`@SIG,iq,mem`）：把 DSP 现有 40 kHz 级抽取环里的原始复数样本按每个样本一对写入**固定单元** `X[1EF0]`（I）和 `X[1EF1]`（Q），再把音频源指针重定向到这两个单元：
  - V102：`X[0751]/X[0752]` → `X[1EF0]/X[1EF1]`，退出恢复 `X[08F9]/X[08FA]`。
  - V205：`X[18FC]/X[18FD]` → `X[1EF0]/X[1EF1]`，退出恢复 `X[18AD]/X[18AE]`。
- 数字 I2S 和模拟 DAC L/R 共用同一组音频源指针；`TEF_IQ_MEMORY` 使用 `TEF_ROUTE_MODE_IQ_STEREO` 原样路由并旁路 TEF 后处理/音量/静音。模拟口存在隔直/耦合，近直流会被削弱；需要保留 0 Hz 附近复数 IQ 时请优先使用数字 I2S。
- 已接线的模式：**非 FM/OIRT/WFM、非 polar、非 iq_active/disc_active 的 AM/NFM/SSB/CW/RTTY/PSK/SAM/AIR 路径**，即现有 L15 DSP Ring IQ 挂钩能工作的路径。
- 明确不做/拒绝：FM/WFM/OIRT、polar、已有 `iq_active`（lowif12/offset/iq0 检测器路径）、`disc_active`。原因和槽位/指令冲突见第 3 节。
- **没有把 `lowif12` 或检测器输出说成内存 IQ**：`lowif12` 仍是实数 12 kHz 中频；`TEF_IQ_MEMORY` 走的是新加的连续 live-hook 变体，样本来自 DSP 环，不是 AM/SSB 检测器音频单元。

## 2. 微码做法与每条改动的出处

L15 live 挂钩本身已经能读取环里的 I/Q，但只把 128 对写到 `0x1EF0` 环形缓冲后停住，给 I2C 快照用。连续音频变体只对原有 hook 做两处**最小改动**，不新增操作码：

### 2.1 V102（`liveAudioAm102` / `liveAudioNfm102`）

来源：`components/tef6686/tef6686_patch.c` 的 `TEF_RFHOOK_102` / `liveAm102` / `liveNfm102`（与 `.local/dxchat-team-L15/dp666/TEF6686_ESP32/src/LivePatch.h` 的 `RFHOOK` 一致，条目分别为 entry 36/start 683/tail 647 与 entry 33/start 92/tail 110）。

| 改动 | 新字（6 字节） | 原字与表项出处 |
| --- | --- | --- |
| 把环偏移掩码清零 | `90 C3 00 00 60 02` | 指令形式来自 live hook `start+4`: `90 C3 00 7F 60 02`（`tef6686_patch.c` `TEF_RFHOOK_102`，`LivePatch.h` 第 15 行）；仅把掩码立即数 `0x007F` 改为 `0x0000`，使 masked counter 恒为 0，目的地址固定为 `0x1EF0`。`6002` 的 `MOVI r2, imm` 形式同时把 r2 置 0。 |
| 去掉 count==0 提前返回 | `F0 00 70 00 F0 00` | 原字为 `F0 00 <3800+tail+5> D1 80`（`TEF_RFHOOK_102` `start+5`，`LivePatch.h` 第 16 行）；新字是原样 NOP，出自 `components/tef6686/tef6686_patch.c` `basePatch205[936]`（`{F0 00 70 00 F0 00}`，同表 `basePatch102[89]` 等也有）。 |

其余字逐字节保持原 L15 live 字：`9F3C 1EF0 6003`、`C310 7000 F000`、`8000 7000 F000`、`8018 7000 F000` 等（`tef6686_patch.c` `TEF_RFHOOK_102`；`LivePatch.h` 第 12-34 行）。没有新造 `9F3C/C310/8018` 之外的操作码。

### 2.2 V205（`liveAudio205` / `liveAudioSsb205`）

来源：`components/tef6686/tef6686_patch.c` 的 `TEF_IQ205_HEAD` / `live205` / `liveSsb205`（与 `.local/dxchat-team-L15/dp666/TEF6686_ESP32/src/LivePatch205.h` 一致，entry 49/start 708/tail 722 与 entry 49/start 813/tail 746）。

| 改动 | 新字（6 字节） | 原字与表项出处 |
| --- | --- | --- |
| 把计数掩码清零 | `F0 00 00 00 60 02` | 指令形式来自 live205/ liveSsb205 `start+2`: `F0 00 00 7F 60 02`（`tef6686_patch.c` `TEF_IQ205_HEAD`；`LivePatch205.h` 第 20 行）；仅把加载到 r2 的掩码 `0x007F` 改为 `0x0000`。`90C3 200A F000` 保持原样。 |
| 去掉 count==0 提前返回 | `F0 00 70 00 F0 00` | 原字为 `F0 00 <6000+tail+5> D1 80`（`TEF_IQ205_HEAD` `start+6`；`LivePatch205.h` 第 24 行）；新字为 `basePatch205[936]` 的 NOP。 |

其余字逐字节保持原 L15 live 字：`9F3C 1EF0 6003`、`C310 2089 F000`、`8000 202A F000`、`8018 2019 F000`、`3200/2020/220A`、`2011/1020/1021/320A/3304`（`tef6686_patch.c` `TEF_IQ205_HEAD`/`TEF_IQ205_STORE`；`LivePatch205.h` 第 17-37 行）。

### 2.3 为什么固定单元是 `X[1EF0]/X[1EF1]`

L15 live 环从 `0x1EF0` 起，128 对样本连续存放，目的地址由 masked counter 得出（`LivePatch.h` 注释与 `tef6686_dsp_ring_iq.c` 的 `LIVE_CELL_FIRST=0x1EF0`/count 协议均对应）。把掩码清零后 masked offset 恒 0，每个 hook 调用的 I/Q 对这一对字就固定写入 `0x1EF0`/`0x1EF1`。原快照表 `liveAm102/liveNfm102/live205/liveSsb205` 没有改动，原有 `/api/spectrum/dsp-ring-iq` 行为不变；新连续表单独按 `TEF_PATCH_LIVE_AUDIO` 变体加载。

## 3. 逐模式核对：环与挂钩入口

| 模式 | V102 | V205 | 结论 |
| --- | --- | --- | --- |
| AM（LW/MW/SW） | 环在；LUT 入口 36，`liveAudioAm102`，槽 647-652/683-700 | 环在；LUT 入口 49，`liveAudio205`，槽 708-727 | 已接连续 IQ，音频指针指 `1EF0/1EF1` |
| AIR AM | 环在；LUT 入口 36（`PATCH_AIR\|LIVE_AUDIO`），`liveAudioAm102` | 环在；LUT 入口 49（`PATCH_AIR\|LIVE_AUDIO`），`liveAudio205` | 已接连续 IQ；AIR AM 走 NFM/AM 检测器但环同源 |
| NFM（LW/MW/SW/AIR） | 环在；LUT 入口 33，`liveAudioNfm102`，槽 92-115 | 环在；LUT 入口 49，`liveAudio205`（非 SSB 布局） | 已接连续 IQ；V102 NFM 槽覆盖 `ssbPatch102[92..115]`，NFM 下该 SSB 检测器本来不启用 |
| USB/LSB/CW/RTTY/PSK/SAM | 环在；LUT 入口 36，`liveAudioAm102` | 环在；LUT 入口 49，`liveAudioSsb205`，槽 813-826/746-751 | 已接连续 IQ；V205 SSB 槽覆盖 `nfmPatch205[746..749,813..826]`，SSB 下 NFM 检测器本来不启用 |
| FM/OIRT WFM | **拒绝** | **拒绝** | `tef_fm_demod_path()` 为真且 DSP Ring IQ guard 拒绝；FM 路径用的是 MPX hook（`X[0EA0]` 入口 0 写 `0x5753`/`0x998E`），不是 live hook 的入口 36/49；live 表的 `F000 3AAB D080`（V102）/`F000 62C4 D280`（V205）不会被 FM 路径执行，环读指令 `C310/8000/8018` 也不会被调用，不能假装成立。 |
| polar | **拒绝** | **拒绝** | `s_polar_active` guard；V102 `polarPatch102` 直接占用 `683-700`，与 `liveAudioAm102` 的 `683-700` 冲突（例：`polarPatch102[683]=A010 1053 F000`，live hook 同槽是 `F000 1EE0 6008`）；V205 polar 是独占 FM MPX 解码变体，不走 AM/NFM 环入口。 |
| iq_active（lowif12/offset/iq0） | **拒绝** | **拒绝** | `s_iq_active` guard；`TEF_PATCH_IQ` 是独占镜像，V102 使用 `ssbPatch102[92..118,409..429,655..666,727]` 等检测器/滤波器槽，V205 使用 `ssbPatch205[708..728,903..934]`（例：`ssbPatch205[726]=F000 0518 6008`、`[728]=F000 3005 8DC2`）和 `scalePatch205`；live hook 与这些检测器槽/输出单元语义冲突，不能与检测器 IQ 同时加载。 |
| disc_active | **拒绝** | **拒绝** | `s_disc_active`/raw_mode guard；DISC 的 FM 档走 FM/MPX 路径，无 live 环入口；AM/VHF 档用 NFM 检测器变体（V102 `nfmPatch102[683..699]`、V205 `nfmPatch205[746..749,813..826]`），且当前 raw_mode 保护显式拒绝 DSP Ring IQ。 |

补充槽位预算：
- V102 `basePatch102` 之外约 65 个可替换槽；新 `liveAudioAm102` 与现有 `liveAm102` 同占 `647-652`、`683-700`，`liveAudioNfm102` 同占 `92-115`。它们只在互斥的 variant 中覆盖原表（与旧 live 逻辑一致），没有新增槽位；因此与 `polarPatch102`（占用 683-700）和 `ssbPatch102`（占用 92-118）的冲突已在加载策略中通过“按当前模式选表 + polar/iq/disc 拒绝”规避。
- V205 `liveAudio205` 与 `ssbPatch205` 的 708-728 检测器槽重叠，`liveAudioSsb205` 与 `nfmPatch205` 的 746-749/813-826 重叠；均沿用现有 L15 live 变体的覆盖顺序，功能上只覆盖当前模式不用的检测器副本。

## 4. 接入方式

- `TEF_PATCH_LIVE_AUDIO`（`tef6686_patch.h`）为新增 variant 位；`tef6686_patch.c` 在 `tef_patch_collect()` 中按当前 `SSB/NFM/AIR` 位选择连续变体，校验拒绝 `LIVE` 与 `LIVE_AUDIO` 同时出现。
- `tef_dsp_ring_iq_audio_begin()`（`tef6686_dsp_ring_iq.c`）复用原 live 挂钩的时钟/槽位/V205 动态环定位/guard 检查，但不做 128 对 trial（连续 hook 不再停住）。
- `TEF_IQ_MEMORY`（`tef6686_iq_patch.c`）提供 `memory_iq_i_cell=0x1EF0`、`memory_iq_q_cell=0x1EF1` 与能力位；`tef6686_iq_enter()` 走连续内存路径，重定向音频源指针，`tef6686_iq_exit()` 先恢复默认音频源指针并重载 NORMAL 卸载 hook。
- 控制入口：`@SIG,iq,mem`（`main/xdr_core.c` + `main/xdr_proto_util.c`），成功回显 `@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1`（与 `@IQ,meta` 的 `tap=dsp_ring` 成对对应；旧固件不含 `tap=` 时上位机兜底识别为 `i2s_mem`）；`@SIG,off` 退出。Web/旧插件的 `@CAP` 字段保持原样，避免破坏既有客户端；新命令与 `@SIG`/`@IQ` 职责边界均在文档 `docs/xdr-protocol-compatibility.md` 中登记。

## 5. 采样率、模拟口与“原样”边界

- 环采样率约 **40625 Hz**（`X[0BF8]/X[0CA6]=0x4839`）或 **42187.5 Hz**（`0x4B00`）；TEF6686 音频出口（I2S / 模拟 DAC）由芯片音频处理器固定送到 **48 kHz / 16-bit**。DSP 写入 `X[1EF0]/X[1EF1]` 的样本对是从环里逐样本原样搬出的 16-bit I/Q；经过 TEF 音频处理器时会被其内部重采样到 48 kHz，**样本值是否在重采样后逐点数值不变需要在硅片上用波形/FFT 验证**，目前不能宣称逐样本 bit-exact。旁路了 TEF 的 softmute/高低切/去加重/音量/静音等后处理（`tef_disable_postprocessing_for_raw(TEF_ROUTE_MODE_IQ_STEREO)`）。
- 模拟 DAC（`DAC_L/DAC_R`）与数字 I2S（`IIS_SD_1`）共用 `X[0751]/X[0752]` 或 `X[18FC]/X[18FD]`。模拟口有隔直/耦合电容，近 0 Hz（零中频/载波附近）会被衰减；若需要保留近直流复数谱，**用数字 I2S**。本模式没有把 `lowif12` 的 12 kHz 实数中频当作 L=I/R=Q；`lowif12` 是另一条检测器路径，与 `mem` 不同。

## 6. 验证结果

已运行（均通过）：

- `python3 scripts/check_patch_tables.py`
- `python3 scripts/test_nvs_guard.py --check`
- `python3 scripts/test_xdr_compat.py`（153 passed）
- `scripts/test_dsp_ring_iq_spectrum.c`（含 `tef6686_dsp_ring_iq.c` + `iq_spectrum.c` 主机测试）
- `scripts/test_audio_route.c`（33 passed）
- `scripts/test_cw_decoder.c`
- `scripts/test_audio_fanout.c`
- `source ../esp-idf-v5.3.1/export.sh && ./scripts/build_board.sh headless_esp32s3`：编译成功，app bin `0x1729c0`，分区剩余 `0x28d640`（64%），IRAM `16383/16384`，DIRAM `156011`。

未做/未验证：

- **没有刷机，没有在真实 TEF6686 V102/V205 硅片上测量**；连续 hook 的掩码清零/去掉停止分支是静态推导与主机结构验证，实际音频样本顺序（I/Q 是否确为 `X[1EF0]=I/X[1EF1]=Q`）、V205 动态环定位下的连续写、48 kHz 重采样后的采样值一致性均待上板确认。
- `scripts/test_board_ui` 按 `AGENTS.md` 中的最小链接命令在当前 main 基线会缺少 `presets_store/rds_raw/ui_audiocues/ui_games` 符号（与本次改动无关，未改 UI 代码）。

## 7. 上板前最小检查清单

1. 先烧 `headless_esp32s3`，在 AM/SSB 下用 `@SIG,iq,mem` 进入，确认回显 `@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1`，用 I2S 采集 48 kHz stereo：L 应随 I、R 随 Q 变化，DC/相位关系用复数单边带源验证；模拟口对比近 DC 衰减。
2. 读出 `X[1EF0]/X[1EF1]` 与 `X[0751]/X[0752]`（V102）或 `X[18FC]/X[18FD]`（V205），确认进入时指向 `1EF0/1EF1`，退出后恢复默认 `08F9/08FA` 或 `18AD/18AE`。
3. 切 NFM/SSB/AIR/AM 分别验证对应连续表覆盖了正确槽位；FM/OIRT、polar、lowif12/offset/iq0、DISC 确认返回拒绝状态且不影响原音频。
4. 若 V205 连续输出不稳定，优先记录 ring 定位值、`0x0ECE`/`0x1923`/槽位回读和音频指针回读，再决定是否修 V205 live hook。
