# ESP32 RTP 网络音频调研与实现记录

## 背景

本项目在 ESP32-S3 上实现了一条 RTP/UDP 音频旁路，将 TEF6686 调谐器的 I2S 音频通过局域网推送给 ffplay/sox/VLC 等标准播放器。实现过程中遇到了断音、抖动、全零包等问题，本文记录调试过程、社区方案调研和最终工程决策。

## 协议参数

固定使用未压缩 PCM（设计文档 `docs/rtp-udp-network-audio-design.md`）：

| 字段 | 值 |
|------|----|
| RTP profile | RTP/AVP |
| Payload type | 96 |
| Encoding | L16（big-endian） |
| Sample rate | 48000 Hz |
| Channels | 2（stereo） |
| Packet duration | 5 ms |
| Frames per packet | 240 |
| Payload size | 240 × 2ch × 2 bytes = 960 bytes |
| RTP timestamp step | 240 per packet |
| 包率 | 200 包/秒 |
| 码率 | 1.536 Mbps payload, ~2-3 Mbps 含开销 |

## 架构

```
audio_task (core 1, 每 ~20ms 一轮)
  i2s_channel_read → buf (原始 I2S, 32-bit)
  → consumer callback: net_audio_on_data
      → I2S→S16LE 转换 (按 audio_profile 位深)
      → xStreamBufferSend(ring, timeout=0, 满则丢)
  → USB 路径 (convert+enhance+push, 不变)

rtp_tx_task (core 0/1)
  绝对时间对齐节拍 (esp_timer_get_time)
  → xStreamBufferReceive(ring) 攒满 960 字节
  → S16LE → L16 big-endian 字节序转换
  → 构建 RTP header (12 bytes)
  → sendto UDP
```

关键约束：
- audio_task 绝不调 socket send（只写 ring）
- ring 写 timeout=0，满丢不等待
- network ring 独立于 USB ring
- rtp_tx_task 栈在 PSRAM（内部 RAM 不足）
- ring buffer 在 PSRAM（stream buffer + MALLOC_CAP_SPIRAM）

## 踩过的坑

### 1. PSRAM 栈 + flash 操作崩溃

**症状**：TCP 命令（如 Z0 天线设置）导致设备崩溃重启。
```
assert failed: spi_flash_disable_interrupts_caches_and_other_cpu
cache_utils.c:159 (esp_task_stack_is_sane_cache_disabled())
```

**根因**：BLE/TCP reactor task 栈放 PSRAM，命令处理触发 NVS 写入（flash 操作），flash 操作期间禁用 cache，PSRAM 栈访问触发 assert。

**修复**：涉及 flash/NVS 的 task 栈必须留内部 RAM。NimBLE 缓冲区迁 PSRAM（`CONFIG_BT_NIMBLE_MEM_ALLOC_MODE_EXTERNAL`）释放内部 DRAM。

### 2. net_audio ring alloc 失败

**症状**：`last_error: "ring alloc"`，stream buffer 创建失败。

**根因**：内部 RAM 仅剩 ~14KB，stream buffer 从内部堆分配 ~10KB 失败。

**修复**：`xStreamBufferCreateWithCaps(MALLOC_CAP_SPIRAM)`，ring 数据放 PSRAM。

### 3. rtp_tx_task 栈分配失败

**症状**：`running:false`，task 创建失败但 `last_error` 为空。

**根因**：`xTaskCreate`（内部 RAM 栈）在内存紧张时失败。

**修复**：`xTaskCreateWithCaps(MALLOC_CAP_SPIRAM)`。rtp_tx_task 不做 flash 操作，PSRAM 栈安全。

### 4. 测试音全零包

**症状**：测试音开启后 RTP 包 payload 全零，ffplay 无声。

**根因**：tone_fill_payload 用 `step × fi`（乘法）算 phase，fi 累积后 64 位中间结果溢出截断，phase 不连续。

**修复**：改用 phase 累加器（每步 `+= step`），不用乘法。

### 5. 正常模式全零包（调谐器音频）

**症状**：测试音非零（证明路径通），但切回正常模式后 payload 全零。

**根因**：`xStreamBufferReceive` 的 trigger level 设为 960（必须攒满才读），但 audio_task 每 20ms 只写 192 字节，ring 永远攒不满 960 → receive 超时返回 0 → 发静音包。

**修复**：trigger level 改 1（有数据就读），rtp_tx_task 用累积缓冲（accum）攒满 960 才发包。

### 6. ffplay 断音（听 1-2 秒后停）

**症状**：ffplay 能收包，`aq` 涨到 100KB，但不播放。重启 ffplay 又能听 1-2 秒。

**诊断**：tcpdump 抓包证明 RTP 流完美（seq/ts/ssrc 全连续，1326 包全非零）。问题在 ffplay。

**根因**：ffplay 对无 RTCP 的纯 RTP/UDP 流时钟同步处理不好，累积缓冲但不播放。

**修复**：改用 `ffmpeg 解码 → sox 播放` 管道方案，绕过 ffplay 时钟 bug。

### 7. 声音抖动/卡顿

**症状**：用 sox 能持续播放，但声音抖动。

**诊断**：抓包分析包间隔分布：
```
<2ms:  240   (burst)
2-4ms: 204
4-7ms: 868   (正常 ~5ms)
7-15ms: 139
15ms+: 48    (间隙)
```
间隔从 0ms 到 23ms，极度不均匀。

**根因（发送端）**：`vTaskDelay(pdMS_TO_TICKS(5))` 精度不够，发包时刻受调度抖动影响。

**修复（发送端）**：改用 `esp_timer_get_time()` 绝对时间对齐。每包的目标时刻 = 起始 + N × 5ms，用 `vTaskDelay` 到目标时刻。某次延迟后下一包自动补偿。包率从 177/s 提升到精确 200/s。

**根因（接收端）**：Wi-Fi MAC 层的 CSMA/CA 退避和 beacon 中断导致包到达时间天然不均匀，sox 默认 buffer（8KB ≈ 85ms）太小。

**修复（接收端）**：sox `--buffer 163840`（≈1.7s），吸收 Wi-Fi 物理层抖动。

## 社区方案调研

调研了三个 ESP32 RTP/网络音频实现：

### 方案对比

| 维度 | netham45/esp32-rtp | esp-idf#15345 (h-milz) | ESP32-SIP-Voice |
|------|--------------------|------------------------|-----------------|
| 定时方式 | esp_timer 自旋对齐 6ms | I2S DMA on_sent 回调 | I2S read + vTaskDelayUntil 20ms |
| 发送端 jitter buffer | 无 | 无 | 无 |
| 接收端 jitter buffer | 时间戳门控环形（自适应膨胀） | seq 环形直接索引 | PSRAM seq 取模直接索引 |
| 缓冲深度 | 4→24 包（24→144ms） | 64×60 样本 SPIRAM（87ms） | 50 包（名义 1000ms，pre-roll 500ms） |
| 乱序处理 | 时间戳播放门控 | seq 环形直接索引 | seq 环形直接索引 |
| 丢包处理 | underrun→加大缓冲 | 静音填充 | PLC/静音帧 |

### 关键结论

1. **Espressif 官方确认（esp-idf#15345）**：ESP32 WiFi MAC 层在干扰/温度下会有随机 10-25ms stall，软件层（SO_SNDBUF、关 power save、高优先级 task）都救不了。正确做法是把鲁棒性全放在接收端 jitter buffer。

2. **发送端定时方案**：两条主流路线：
   - esp_timer 绝对对齐（netham45，我们当前方案）
   - I2S/DMA 硬件时钟锚定 + vTaskDelayUntil（SIP-Voice，理论最稳）

3. **接收端 jitter buffer**：所有实现都把抖动吸收放在接收端，不在发送端纠结。最优方案是 seq 取模直接索引的固定数组（SIP-Voice），支持乱序和丢包。

4. **实战经验（h-milz）**：
   - 核心 <30°C 时抖动几乎消失，>30°C 恶化（温度相关）
   - static Tx buffer 加到 40 消除 ENOMEM
   - 欠载时返回静音而非循环上一帧
   - WPA GTK rekey（默认 10 分钟）会造成 ~1s 长延迟

## 我们的方案定位

当前方案与 netham45/esp32-rtp 一致（esp_timer 绝对对齐），是社区两个主流方案之一。

### 已实现
- 发送端：esp_timer 绝对时间对齐，200 包/秒
- 接收端：sox 大缓冲（1.7s）吸收 Wi-Fi 抖动
- ring buffer 在 PSRAM，trigger level = 1
- 测试音和弦旋律（C-G-Am-F），8 秒自动停

### 未来可选优化
- 发送端：改用 `vTaskDelayUntil` 替代 `vTaskDelay`（绝对锚定更精确）
- 接收端：实现 seq 取模的 jitter buffer（替代 sox 哑缓冲），支持自适应膨胀和丢包隐藏
- WiFi：关 A-MPDU、加 static Tx buffer 到 40、监控核心温度

## 参考实现

- [netham45/esp32-rtp](https://github.com/netham45/esp32-rtp/) — ESP32 RTP 收发器，esp_timer 自旋定时 + 时间戳门控 jitter buffer
- [GeorgeBregman/ESP32-SIP-Voice](https://github.com/GeorgeBregman/ESP32-SIP-Voice) — SIP/VoIP，I2S + vTaskDelayUntil + PSRAM seq 环形 jitter buffer
- [espressif/esp-idf#15345](https://github.com/espressif/esp-idf/issues/15345) — 官方确认 WiFi MAC 层抖动无法软件消除
