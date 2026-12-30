# fm-satip-gateway 设计文档

主机侧 SAT>IP 网关。把 TEF6686 调谐器的音频透传给 tvheadend 等 SAT>IP 客户端，让 FM 广播以"DVB-S radio"形态被识别和录制。

`docs/rtp-udp-network-audio-design.md` 已经约定：ESP32-S3 不做压缩编码和 MPEG-TS，只发 `RTP L16/48000/2` PCM。压缩、TS 复用、SAT>IP 信令全部由本网关承担。

ESP32 可选的极简 RTSP（`rtsp_audio`）只用于按需启动同一路 PCM RTP，**不是** SAT>IP，也不替代本网关。

## 目标

- 在 Linux/macOS 主机上以单进程 CLI 运行。
- 提供 SAT>IP server 能力，tvheadend 可发现并接入。
- 音频来自 TEF6686 调谐器，编码为 MP2 后封装 MPEG-TS，通过 RTP/PT=33 推送。
- 控制面（调谐、带宽、去加重、立体声模式、扫描）通过现有 XDR 协议下发到 ESP32。
- 支持两种音频输入模式：
  - **模式 A**：ESP32 通过 RTP/UDP 推 PCM，网关监听
  - **模式 B**：ESP32 通过 USB UAC2 暴露为声卡，网关从主机音频栈抓 PCM

非目标：

- 不在网关里做加扰（`libdvbcsa`、CSA、CA descriptor）。
- 不支持 AM 频段暴露给 SAT>IP（XDR AM 波段映射 DVB-S 不自然，先只做 FM）。
- 不做 transcode 重编码（输入必须是 PCM，不接收已编码音频）。
- 不在第一版做 Windows、Web UI、systemd/launchd 服务化。
- 不做多调谐器聚合（单 TEF6686 单实例）。

## 范围与边界

```text
            ┌─────────────────────────────────────────────────────┐
            │ ESP32-S3 firmware (out of scope, unchanged)         │
            │                                                      │
            │   TEF6686 ── I2S ──> audio_task                      │
            │      ↑                    │                          │
            │      │ I2C                ├─ USB UAC2 ─────► Host    │
            │      │                    └─ RTP/UDP PCM ──► Host    │
            │      │                                                │
            │   XDR reactor ◄── USB CDC / BLE / TCP:7373 ── Host    │
            └─────────────────────────────────────────────────────┘
                                │          │
                控制面 (XDR) ───┘          └─── 音频面 (PCM)
                   │                              │
                   ▼                              ▼
            ┌─────────────────────────────────────────────────────┐
            │ host/fm-satip-gateway (this design)                  │
            │                                                      │
            │   xdr_client ──► tuner_state                         │
            │      │                                               │
            │      │      ┌─── mode A: RTP/UDP PCM receiver        │
            │      │      │       (binds host:5004)                │
            │      │      │                                       │
            │      │      ├─── mode B: host audio capture          │
            │      │      │       (ALSA/CoreAudio/PulseAudio)      │
            │      │      │                                       │
            │      │      ▼                                       │
            │      │   PCM ring ──► libtwolame ──► MP2 frames     │
            │      │                      │                        │
            │      │                      ▼                        │
            │      │              libmpegts (PAT/PMT/PES/PCR/CC)   │
            │      │                      │                        │
            │      │                      ▼                        │
            │      │              RTP PT=33 packetizer             │
            │      │                      │                        │
            │      ▼                      ▼                        │
            │   rtsp_server ◄──── SETUP/PLAY/TEARDOWN              │
            │      │                                               │
            │      ▼                                               │
            │   SAT>IP client (tvheadend, ...)                     │
            └─────────────────────────────────────────────────────┘
```

## 技术栈

| 层 | 选型 | 理由 |
|----|------|------|
| 实现语言 | C99 | 跨平台一致；不引入 Python/Node 运行时依赖 |
| 构建 | CMake | Linux/macOS 通用；与 ESP-IDF 工具链不耦合 |
| MP2 编码 | `libtwolame` (≥ 0.4.0) | 主机 CPU 充足，double 软浮点无压力；tvheadend PMT `stream_type=0x04` 直通 `SCT_MPEG2AUDIO` |
| MPEG-TS 复用 | `libmpegts` | tvheadend / VDR / minisatip / mumudvb 同款；T-STD 合规；~1000 行成熟代码 |
| RTSP | 自写（SAT>IP 子集） | SAT>IP 只用 `OPTIONS/DESCRIBE/SETUP/PLAY/TEARDOWN`，标准 RTSP 库过重 |
| RTP PT=33 | 自写（RFC 2250） | MPEG-TS over RTP，~150 行；标准 RTP 库（如 live555）依赖过重 |
| XDR 客户端 | 自写 TCP 客户端 | 接 ESP32:7373，SHA1(salt+password) 鉴权；USB 串口作为模式 B 备选 |
| 模式 B 音频 | ALSA / CoreAudio / PulseAudio | 按平台编译开关，避免引入跨平台抽象层 |

**不引入的依赖**：

- `libavformat` / `libavcodec`（FFmpeg 全家桶）—— 体积大、API 不稳定、跨平台二进制分发复杂
- `live555` —— RTSP/RTP 库，过重且 SAT>IP 子集自写更清晰
- `libdvbcsa` —— FM 明文广播不需要加扰
- GStreamer —— 进程模型，跨平台二进制分发复杂

## 模块划分

```text
host/fm-satip-gateway/
├── README.md
├── CMakeLists.txt
├── cmake/
│   ├── FindTwolame.cmake
│   └── FindMpegts.cmake
├── include/                    # 公共头（内部 API）
│   ├── gateway.h               # 网关主对象 + 生命周期
│   ├── pcm_source.h            # 音频输入抽象
│   ├── tuner_link.h            # XDR 控制链路抽象
│   ├── encoder.h               # PCM -> MP2
│   ├── ts_mux.h                # MP2 -> MPEG-TS
│   ├── rtp_ts.h                # MPEG-TS -> RTP PT=33
│   ├── rtsp_server.h           # SAT>IP RTSP 子集
│   ├── satip_map.h             # SAT>IP <-> XDR 参数映射
│   ├── pcm_ring.h              # 无锁单读单写环形缓冲
│   └── log.h
└── src/
    ├── main.c                  # CLI 入口、配置加载、生命周期
    ├── gateway.c               # 主对象，串起 source/encoder/mux/rtp/rtsp
    ├── pcm_source_rtp.c        # 模式 A：RTP/UDP PCM 接收
    ├── pcm_source_uac.c        # 模式 B：UAC2 声卡采集
    ├── tuner_link_tcp.c        # XDR over TCP:7373
    ├── tuner_link_serial.c     # XDR over USB CDC 串口（模式 B）
    ├── encoder.c               # libtwolame 包装
    ├── ts_mux.c                # libmpegts 包装
    ├── rtp_ts.c                # RFC 2250 打包
    ├── rtsp_server.c           # RTSP 协议解析与响应
    ├── satip_map.c             # 频率/带宽/极化 <-> XDR 命令翻译
    ├── pcm_ring.c
    └── log.c
```

**职责约束**（与固件 `AGENTS.md` 一致的纪律）：

- 每个 `.c` 文件单一职责，跨模块状态通过显式参数传递，不引入全局可变状态
- 失败路径用返回值暴露，不静默吞错
- 日志带模块名 + 足够上下文，便于定位协议和硬件问题

## 接口契约

### `gateway.h` — 网关主对象

```c
typedef struct gateway gateway_t;

typedef struct gateway_config {
    /* RTSP/SAT>IP server bind */
    const char *rtsp_bind_addr;   /* default "0.0.0.0" */
    int         rtsp_bind_port;   /* default 554; >1024 for non-root */
    const char *satip_friendly;   /* "TEF6686 FM Tuner" */
    int         satip_tuners;     /* always 1 for now */

    /* Audio source selection */
    enum {
        GATEWAY_SRC_NONE = 0,
        GATEWAY_SRC_RTP,          /* mode A: receive PCM RTP from ESP32 */
        GATEWAY_SRC_UAC,          /* mode B: capture from host audio backend */
    } source_mode;
    /* mode A params */
    int         rtp_listen_port;  /* default 5004 */
    /* mode B params */
    const char *uac_device;       /* NULL = default device */
    int         uac_channels;     /* default 2 */
    int         uac_sample_rate;  /* default 48000 */

    /* Tuner link selection */
    enum {
        GATEWAY_LINK_NONE = 0,
        GATEWAY_LINK_TCP,         /* connect ESP32 xdr_tcp on :7373 */
        GATEWAY_LINK_SERIAL,      /* open /dev/cu.usbmodem* as XDR serial */
    } link_mode;
    /* TCP params */
    const char *tuner_host;       /* default "tef6686.local" or IP */
    int         tuner_port;       /* default 7373 */
    const char *tuner_password;   /* SHA1 challenge response; NULL = no auth */
    /* Serial params */
    const char *serial_port;      /* "/dev/cu.usbmodem12345" */
    int         serial_baud;      /* default 115200 */

    /* Encoder params */
    int         mp2_bitrate_kbps; /* default 192; allowed 32..384 */
    int         mp2_sample_rate;  /* default 48000; libtwolame supported rates */
    int         mp2_channels;     /* 1 or 2; default 2 */

    /* TS/RTP params */
    int         audio_pid;        /* default 0x100 */
    int         pmt_pid;          /* default 0x66, per SAT>IP convention */
    int         pcr_pid;          /* default = audio_pid (audio-only service) */
    int         rtp_payload_type; /* default 33 (MP2T) */
    int         rtp_target_bitrate_kbps; /* for mux pacing */
} gateway_config_t;

esp_compat_err_t gateway_open(const gateway_config_t *cfg, gateway_t **out);
void             gateway_close(gateway_t *gw);

/* Drive all I/O. Blocks until gateway_close() or fatal error.
 * Single-threaded reactor; internal modules use non-blocking I/O. */
int gateway_run(gateway_t *gw);
```

> 说明：固件侧用 `esp_err_t`，主机侧无 ESP-IDF，但保留同风格的 `int` 返回 0 成功 / 负数错误码。具体常量在 `log.h` 定义。

### `pcm_source.h` — 音频输入抽象

```c
typedef struct pcm_source pcm_source_t;

typedef struct {
    int  sample_rate;       /* fixed 48000 for SAT>IP target */
    int  channels;          /* 1 mono / 2 stereo */
    int  bytes_per_sample;  /* 2 (S16LE) */
} pcm_format_t;

typedef struct pcm_source_ops {
    const char *name;
    int  (*open)(pcm_source_t *s, const pcm_format_t *fmt);
    /* Non-blocking read; returns bytes read or 0 if no data, <0 on error. */
    int  (*read)(pcm_source_t *s, int16_t *dst, int samples);
    void (*close)(pcm_source_t *s);
} pcm_source_ops_t;

struct pcm_source {
    const pcm_source_ops_t *ops;
    pcm_format_t fmt;
    void *impl;
};
```

**两种实现**：
- `pcm_source_rtp.c`：bind UDP `rtp_listen_port`，解析 RTP 头（12 字节），取 S16LE 立体声 payload。只接受 PT=96 + L16，其它丢弃并计数。
- `pcm_source_uac.c`：按平台编译开关链接 ALSA / CoreAudio / PulseAudio，从 `uac_device` 抓 S16LE 立体声。

**模式选择**：`source_mode` 决定使用哪个实现。模式 A 不需要主机音频栈，跨平台一致；模式 B 必须按平台编译。

### `tuner_link.h` — XDR 控制链路

```c
typedef struct tuner_link tuner_link_t;

typedef struct {
    int fm_freq_khz;        /* last reported, e.g. 98100 */
    int fm_bandwidth_hz;    /* last reported */
    int deemphasis;         /* 0=50us, 1=75us, -1=off */
    int stereo_mode;        /* 0=auto, 1=forced mono, 2=MPX */
    int agc_step;           /* 0..3 */
    int squelch_db;         /* 0=off, >0 threshold */
    int signal_level_db;    /* from S frame */
    int stereo_locked;      /* from S frame */
    int usn, wam, bw;       /* from S frame */
    uint16_t pi_code;       /* from P frame */
    int rds_valid;          /* set when P frame received */
} tuner_state_t;

typedef struct tuner_link_ops {
    const char *name;
    int  (*open)(tuner_link_t *l, const char *target, const char *password);
    /* Non-blocking command dispatch. Returns 0 on accepted, <0 on link error.
     * Confirmation arrives via tuner_state_t update pushed from reader. */
    int  (*tune_fm)(tuner_link_t *l, int freq_khz);
    int  (*set_bandwidth)(tuner_link_t *l, int hz);
    int  (*set_deemphasis)(tuner_link_t *l, int mode);
    int  (*set_stereo_mode)(tuner_link_t *l, int mode);
    int  (*set_agc)(tuner_link_t *l, int step);
    int  (*set_squelch)(tuner_link_t *l, int db);
    int  (*poll)(tuner_link_t *l, tuner_state_t *out_snapshot);
    void (*close)(tuner_link_t *l);
} tuner_link_ops_t;

struct tuner_link {
    const tuner_link_ops_t *ops;
    tuner_state_t state;
    void *impl;
};
```

**两种实现**：
- `tuner_link_tcp.c`：TCP `tuner_host:tuner_port`，发送 `salt` 请求 → 计算 SHA1 → 回复 → 等 `o1,0` → 发 `x` 握手。复用固件 `xdr_tcp.c` 握手序列。
- `tuner_link_serial.c`：打开 `serial_port`（CDC ACM），直接发 `x` 握手（无 SHA1）。

**状态推送**：每帧 `S...` 解析到 `state.signal_level_db` 等；`P....` 解析到 `pi_code`。`poll()` 返回 snapshot 的深拷贝，避免 RTSP 线程和 reader 线程共享可变状态。

### `encoder.h` — libtwolame 包装

```c
typedef struct encoder encoder_t;

int  encoder_open(encoder_t **out, int sample_rate, int channels, int bitrate_kbps);
/* Feed interleaved S16LE. Output MP2 frames into dst. Returns bytes written. */
int  encoder_encode(encoder_t *e, const int16_t *src, int frames,
                    uint8_t *dst, int dst_cap);
int  encoder_flush(encoder_t *e, uint8_t *dst, int dst_cap);
void encoder_close(encoder_t *e);
```

**关键约束**：libtwolame 每次调用消费 1152 samples / channel，输出一帧 MP2。`pcm_ring` 容量必须 ≥ 1152 samples，否则 encoder 等待。

### `ts_mux.h` — libmpegts 包装

```c
typedef struct ts_mux ts_mux_t;

int  ts_mux_open(ts_mux_t **out, int audio_pid, int pmt_pid, int pcr_pid);
/* Wrap one MP2 frame into PES, let libmpegts emit TS packets.
 * Calls back per 188-byte TS packet. */
int  ts_mux_push_audio(ts_mux_t *m, const uint8_t *mp2, int len,
                       int64_t pts_ms,
                       void (*emit)(void *ctx, const uint8_t *ts188, int n),
                       void *ctx);
/* Force PAT/PMT re-issue. Called periodically (per RFC 2250 / SAT>IP practice). */
int  ts_mux_pat_pmt_refresh(ts_mux_t *m,
                            void (*emit)(void *ctx, const uint8_t *ts188, int n),
                            void *ctx);
void ts_mux_close(ts_mux_t *m);
```

**PMT 约束**（电视头端侧验证基线）：

| 字段 | 值 | 理由 |
|------|-----|------|
| `stream_type` | `0x04` | `SCT_MPEG2AUDIO` in tvheadend (`src/input/mpegts/dvb_psi_pmt.c:329`) |
| `elementary_pid` | `audio_pid` (0x100) | 任意非保留 |
| `PCR_PID` | `audio_pid` | 音频专用服务，PCR 跟随音频 |
| `stream_id` (PES) | `0xC0` (MPEG-2 Audio) | 标准 |
| PAT/PMT 周期 | 400 ms | libmpegts 默认 |

### `rtp_ts.h` — RFC 2250 打包

```c
typedef struct rtp_ts_packer rtp_ts_packer_t;

int  rtp_ts_open(rtp_ts_packer_t **out, uint32_t ssrc, int payload_type);
/* Consume N TS packets (188 bytes each). Packetize into RTP/UDP frames of
 * MTU-friendly size (7 TS packets = 1316 + 12 RTP hdr = 1328 bytes, safe for
 * 1500 MTU). Calls back per complete RTP frame. */
int  rtp_ts_push(rtp_ts_packer_t *p, const uint8_t *ts188, int ts_count,
                 void (*emit)(void *ctx, const uint8_t *rtp, int len),
                 void *ctx);
void rtp_ts_close(rtp_ts_packer_t *p);
```

**约束**：
- 每个 RTP 包 payload 必须是 188 的整数倍（RFC 2250 §2.1）
- 7 TS packets / RTP 包是默认值，可通过配置下调到 4
- RTP timestamp 增量 = 由 PCR 推导（90 kHz clock）。每个 RTP 包 timestamp = 包内首字节的 PCR 等价值；包间增量 ≈ `ts_count * 188 * 8 / mp2_bitrate * 90000`（按音频码率换算 TS 字节承载时长）。简化实现可用：基于 libmpegts 推入时传入的 `pts_ms` 直接转 90 kHz 单位（`pts_ms * 90`）

### `rtsp_server.h` — SAT>IP 子集

```c
typedef struct rtsp_server rtsp_server_t;

typedef struct {
    /* SAT>IP RTSP request. URL example:
     *   rtsp://host/stream=?freq=981000&msys=dvbs&sr=27500&pids=0,100,101
     * Gateway only consumes: freq, pol (ignored), sr (ignored),
     * msys=dvbs (required), pids (validated, all accepted as "audio").
     */
    int  freq_mhz_x10;       /* parsed from freq=, kHz/100 */
    int  audio_pids[8];      /* from pids= */
    int  audio_pid_count;
    int  client_rtp_port;    /* from Transport: client_port= */
    const char *session;     /* assigned by server */
} satip_request_t;

typedef struct rtsp_server_ops {
    /* Server delegates setup decision to gateway. Returns 0 to accept. */
    int  (*on_setup)(void *ctx, const satip_request_t *req);
    int  (*on_play)(void *ctx, const char *session);
    int  (*on_teardown)(void *ctx, const char *session);
} rtsp_server_ops_t;

int  rtsp_server_open(rtsp_server_t **out, const char *bind, int port,
                      const rtsp_server_ops_t *ops, void *ctx);
int  rtsp_server_step(rtsp_server_t *s, int timeout_ms);  /* single iteration */
void rtsp_server_close(rtsp_server_t *s);
```

**实现的 RTSP 方法子集**：

| 方法 | 用途 | 备注 |
|------|------|------|
| `OPTIONS` | 协商能力 | 静态返回 `Public:` 列表 |
| `DESCRIBE` | SDP 响应 | 静态 SDP 模板，描述 1 个调谐器 |
| `SETUP` | 分配会话 + Transport 协商 | 客户端 `client_port=` 指定 RTP 接收端口 |
| `PLAY` | 开始推 RTP | 触发 `on_play`，gateway 开始往 client RTP port 推 |
| `TEARDOWN` | 结束会话 | 触发 `on_teardown`，停止 RTP |

**不实现**：`ANNOUNCE/RECORD/PAUSE/GET_PARAMETER/SET_PARAMETER`（SAT>IP 不要求）。

### `satip_map.h` — 参数翻译

```c
/* SAT>IP freq= is in MHz * 1000 (kHz). TEF6686 wants kHz directly.
 * Examples:
 *   freq=981000  -> 98100 kHz (98.1 MHz FM)
 *   freq=87500   -> error, below FM band (87.5 MHz lower edge handled)
 */
int satip_freq_khz_from_query(const char *query, int *out_khz);
int satip_pids_from_query(const char *query, int *pids, int cap, int *count);

/* Issue XDR tune via tuner_link. Returns 0 on dispatch, <0 on invalid. */
int satip_apply_to_tuner(tuner_link_t *l, const satip_request_t *req);
```

## SAT>IP <-> XDR 映射

完整映射表，所有值基于 `docs/xdr-protocol-compatibility.md` 已支持命令。

| SAT>IP 参数 | 取值 | 翻译到 XDR | 备注 |
|------------|------|-----------|------|
| `msys` | `dvbs` | (无操作) | 网关只认 `dvbs`，其它返回 400 |
| `freq` | kHz | `T<freq>` | 直接用 XDR 的频率命令，单位 kHz |
| `pol` | (忽略) | — | FM 无极化概念，但 SAT>IP 客户端通常会发 |
| `sr` | (忽略) | — | FM 无符号率 |
| `ro` | (忽略) | — | 滚降不适用 |
| `pids` | `0,17,<audio>` | (无操作) | PAT=0, PMT=17 (SDT=17 in SAT>IP)，其余视为音频 PID；PMT 内部固定 |
| `addpids`/`delpids` | | (无操作) | 第一版不支持动态 PID，仅保持初始 pids |
| `bw` | MHz | `W<val>` | 用 XDR 带宽命令（兼容 Hz/kHz 输入） |

**不支持**的 SAT>IP 参数（客户端发了不报错，但忽略）：

- `plts`、`plp`、`t2id`、`sm` —— DVB-S2/T2 扩展，FM 不适用
- `fe` —— 第一版只有一个 frontend

**客户端兼容矩阵**（参考基线）：

| 客户端 | 兼容性预期 |
|--------|-----------|
| tvheadend | 主要目标。PMT `0x04` 直通 `parse_pes_mpa`，开箱即用 |
| minisatip | 同协议家族，应兼容 |
| VLC | 通过 SAT>IP channel list 或 SDP 描述接入 |
| 第三方 SAT>IP 客户端 | 不保证；通过抓 RTP 流验证 |

## 模式 A：RTP/UDP PCM 输入

### 数据流

```text
ESP32 net_audio_task
    │ 每 5ms 采集一次 PCM L16/48k/stereo = 240 samples * 2ch * 2B = 960 B
    │ 加 12 B RTP 头 -> 1 UDP 包
    │ 200 包/秒
    ▼
LAN (WIFI_PS_NONE, rtp-udp-network-audio-design.md)
    │
    ▼
host:5004 (gateway.pcm_source_rtp)
    │ parse RTP header
    │ strip 12 B header
    │ S16LE 立体声 payload -> pcm_ring
    │
    ▼
encoder (libtwolame, 192 kbps)
    │ 每 1152 samples * 2ch 进 -> 1 个 MP2 frame 出
    │ 帧率约 41.67 Hz
    ▼
ts_mux (libmpegts, audio_pid=0x100)
    │ 每 MP2 frame 包装成 PES -> TS packets
    │ PAT/PMT 每 400 ms 重发
    ▼
rtp_ts (RFC 2250)
    │ 每 7 TS packets (1316 B) 拼一帧 RTP
    │ 加 12 B RTP 头 -> UDP
    ▼
tvheadend:client_rtp_port
```

### 时序约束

| 项 | 值 |
|---|---|
| PCM 输入帧时长 | 5 ms (240 samples) |
| MP2 编码帧时长 | 24 ms (1152 samples / 48000 Hz) |
| PCM 环缓冲深度 | ≥ 48 ms (2 MP2 frames) 吸收 UDP 抖动 |
| TS PCR 间隔 | ≤ 40 ms (DVB 推荐) |
| PAT/PMT 间隔 | 400 ms |
| RTP 包节奏 | 由编码器输出驱动，不按时钟 |

**关键不变量**：网关是**事件驱动**而非**时钟驱动**。RTP 包只在 libtwolame 出帧时发送，不强行维持固定码率。tvheadend 的 PCR/PTS 容错足够吸收这种 bursty 推送。

### PCM 环缓冲设计

```c
/* SPMC: 1 writer (pcm_source reader thread), 1 reader (gateway main thread).
 * No locks; uses atomic load/store of head/tail with memory barriers. */
typedef struct pcm_ring {
    int16_t *buf;            /* capacity * channels */
    int capacity_samples;
    int channels;
    _Atomic int head;        /* writer increments */
    _Atomic int tail;        /* reader increments */
    int drop_count;
} pcm_ring_t;
```

满了丢**老数据**（覆盖式写入），不丢新数据——因为 SAT>IP 客户端对 RTP 序号跳变比延迟更敏感。

## 模式 B：UAC2 + 串口 XDR

### 数据流

```text
ESP32 USB UAC2
    │ TinyUSB UAC2 立体声 16-bit 48 kHz
    │ 暴露为 host 声卡 (CoreAudio / ALSA / PulseAudio)
    ▼
host audio backend
    │ pcm_source_uac 抓 S16LE 立体声
    │
    ▼
pcm_ring ──► encoder ──► ts_mux ──► rtp_ts ──► SAT>IP
                                            ▲
ESP32 USB CDC (XDR serial)                  │
    │ xdr_link_serial 握手                   │
    │ tuner_state 推送 ◄── S/P frames       │ satip_map 把
    │                                        │ SETUP/PLAY 翻译
    ▼                                        │
tuner_link.poll() ────────────────────────► satip_apply_to_tuner
```

### 平台音频后端

| 平台 | 后端 | CMake 选项 | 多客户端共享 |
|------|------|-----------|------------|
| Linux | ALSA (`libasound2`) | `GATEWAY_AUDIO_BACKEND=alsa` | ❌ 独占（hw 设备单开） |
| Linux | PulseAudio (`libpulse-simple`) | `GATEWAY_AUDIO_BACKEND=pulse` | ✅ daemon 共享读 |
| macOS | CoreAudio (`AudioUnit`) | `GATEWAY_AUDIO_BACKEND=coreaudio` | ✅ |

**默认**：Linux 用 ALSA，macOS 用 CoreAudio。PulseAudio 是可选编译，避免强制依赖。

**为什么需要 PulseAudio**：Linux ALSA `hw:N,M` 是独占的——如果 `fm-dx-webserver` 已经打开了同一个 UAC2 设备，网关再 open 会得到 `-EBUSY`。PulseAudio daemon 独占 hw 设备，但允许多个客户端通过 record stream API 共享读取。**部署场景同时跑 `fm-dx-webserver` 和本网关时，必须用 PulseAudio 后端**。

**音频设备枚举**：模式 B 启动时打印可用设备列表，用户通过 `uac_device` 配置项指定。空值回落默认设备。PulseAudio 后端不支持枚举（`pcm_source_pulse_list_devices` 返回 0，提示用 `PULSE_SOURCE` 环境变量或 `pavucontrol` 配置）。

### 模式 A 与模式 B 的取舍

| 维度 | 模式 A (RTP) | 模式 B (UAC2+串口) |
|------|-------------|------------------|
| 主机音频栈依赖 | 无 | 有（平台特定） |
| 跨平台编译 | 完全一致 | 按平台编译开关 |
| 控制面 | TCP:7373 | USB CDC 串口 |
| 主机要接 USB | 否（可放机房） | 是（占用一个 USB 口） |
| 延迟 | 受 Wi-Fi 抖动影响 | USB UAC2 固定延迟 |
| 实现复杂度 | RTP 解析简单 | 平台音频抽象 + 串口 |

**默认推荐模式 A**，除非：(1) Wi-Fi 不稳定、(2) 主机就在调谐器旁边、(3) 需要 USB 直连备份路径。

## 配置模型

CLI + 配置文件（INI 或 TOML，第一版用 INI 避免引入 toml 依赖）。

```ini
# /etc/fm-satip-gateway.conf or ~/.fm-satip-gateway.conf
[rtsp]
bind = 0.0.0.0
port = 554
friendly_name = TEF6686 FM Tuner

[source]
mode = rtp                # rtp | uac
# mode A
rtp_listen_port = 5004
# mode B
uac_device =
uac_channels = 2
uac_sample_rate = 48000

[tuner]
link = tcp               # tcp | serial
host = 192.168.4.1
port = 7373
password =
# serial fallback
serial_port = /dev/cu.usbmodem12345
serial_baud = 115200

[encoder]
bitrate_kbps = 192
sample_rate = 48000
channels = 2

[ts]
audio_pid = 0x100
pmt_pid = 0x66
pcr_pid = 0x100
rtp_payload_type = 33
```

**配置原则**（与固件 NVS 纪律一致）：

- 缺失 key 是合法状态，回落默认值
- 非法值打印 warning 并回落，不退出
- 配置不写回文件（CLI 改配置只通过编辑文件或命令行参数）

**命令行覆盖**：`--rtsp.port=8554`、`--source.mode=uac`、`--tuner.host=192.168.1.50` 等覆盖配置文件。

## 线程模型

```text
┌─────────────────────────────────────────────────┐
│ main thread (gateway_run)                       │
│  - epoll/kqueue reactor                         │
│  - rtsp_server_step                             │
│  - 读 pcm_ring -> encoder -> ts_mux -> rtp_ts   │
│  - tuner_link.poll()                            │
└─────────────────────────────────────────────────┘
        ▲                          ▲
        │ atomic ring              │ mutex-protected state
        │                          │
┌───────┴────────┐         ┌──────┴─────────────┐
│ pcm reader     │         │ tuner link reader  │
│ (1 thread)     │         │ (1 thread)         │
│ - RTP/UDP recv │         │ - TCP/serial recv  │
│ - UAC capture  │         │ - XDR frame parse  │
│ - write ring   │         │ - update state     │
└────────────────┘         └────────────────────┘
```

- **单 reactor 主线程**：所有协议事件驱动，避免锁
- **2 个被动 reader 线程**：因为 RTP UDP 和 TCP/serial 都是流式 I/O，阻塞读最简单
- **跨线程通信**：PCM 用原子环形队列；tuner state 用 mutex 保护 snapshot
- **不引入线程池**：第一版只服务一个 SAT>IP 客户端，没有并发需求

## 日志与诊断

| 模块 | 关键日志点 |
|------|-----------|
| pcm_source_rtp | UDP 包速率、payload 长度异常、PT 不匹配 |
| pcm_source_uac | 设备打开/关闭、采样率不匹配、underrun |
| tuner_link | 握手成功/失败、状态推送频率、协议错误 |
| encoder | 编码错误、入参 frames 不足 |
| ts_mux | PCR/PAT/PMT 发出、PID 配置 |
| rtp_ts | RTP 包发出、seq/timestamp 跳变 |
| rtsp_server | 方法、URL、session 创建/销毁、异常断连 |

**统计计数器**（通过 SIGUSR1 或 CLI 子命令打印）：

- `rtp_in_packets` / `rtp_in_bytes`
- `pcm_ring_drops`
- `mp2_frames_encoded`
- `ts_packets_emitted`
- `rtp_out_packets` / `rtp_out_bytes`
- `xdr_state_pushes`

## 验证策略

| 阶段 | 验证手段 | 通过标准 |
|------|---------|---------|
| 编码层 | 喂 1 kHz 正弦 PCM，存盘 MP2，用 ffprobe 验证 | `ffprobe` 显示 `Audio: mp2 (MP2), 48000 Hz, stereo, s16p, 192 kb/s` |
| TS 复用 | `ffprobe` TS 文件 | `Program 1` 含音频流，`stream_type=0x04` |
| RTP 打包 | `tcpdump -w` 后用 `ffplay` 解 RTP | ffplay 能放出 1 kHz |
| RTSP | `curl` 模拟 SETUP/PLAY | 返回 `200 OK` + 正确 session header |
| tvheadend | 接入网关 | tvh mux 列表显示，调台后声音出来 |
| 长时间 | 24 小时连续 | 无内存增长（valgrind），无 PCR/PTS 中断 |

**回归基线**：模式 A + tvheadend 跑通后，录制 10 分钟 FM 节目，用 `ffprobe` 验证音频流完整性。

## 依赖管理

| 依赖 | 来源 | 版本 |
|------|------|------|
| `libtwolame` | 系统包管理器或 submodule | ≥ 0.4.0 |
| `libmpegts` | git submodule（仓库社区镜像） | 最新 master |
| `libasound2` (Linux) | 系统包 | — |
| `libpulse-simple` (Linux 可选) | 系统包 | — |
| CoreAudio framework (macOS) | 系统自带 | — |
| OpenSSL (for SHA1) | 系统包 | ≥ 1.1 |

**submodule 还是系统包**：
- `libtwolame`：Debian/Ubuntu/Homebrew 都有包，优先系统包
- `libmpegts`：多数发行版无包，作为 git submodule 引入 `third_party/libmpegts/`，源码编译

## 实施顺序

| 阶段 | 工作 | 通过标准 |
|------|------|---------|
| 1 | CMake 骨架 + libtwolame 编码单元测试 | 喂 PCM 出 MP2 文件，`ffprobe` 通过 |
| 2 | libmpegts 集成，PCM -> MP2 -> TS 文件 | `ffprobe` 看到 PAT/PMT/audio |
| 3 | RTP PT=33 packetizer，TS -> UDP 推送 | 本地 `ffplay` 接 RTP 放出声 |
| 4 | RTSP server 子集（OPTIONS/DESCRIBE/SETUP/PLAY/TEARDOWN） | `curl` 模拟客户端能 SETUP/PLAY |
| 5 | pcm_source_rtp，接 ESP32 模式 A | ffplay 通过 RTSP 接入放出 FM 广播 |
| 6 | tuner_link_tcp，SAT>IP SETUP 翻译为 XDR `T` | 从客户端调台时 ESP32 实际切频 |
| 7 | SAT>IP server 验证 + tvheadend 接入 | tvheadend 自动发现 SAT>IP tuner，`Add Network` 后 mux 列表正常；调谐器切频正确 |
| 8 | pcm_source_uac + tuner_link_serial（模式 B） | USB UAC2 输入路径可用 |
| 9 | 长时间稳定性测试、valgrind、回归基线 | 24 小时无中断 |

**第一里程碑**（阶段 1-5）：模式 A 端到端跑通，能用 ffplay 通过 RTSP 听到 FM。这是验证整套架构是否成立的最低门槛。

**第二里程碑**（阶段 6-7）：客户端接入。这是产品意义上的"成功"。

**第三里程碑**（阶段 8-9）：模式 B 补全 + 稳定性。这是"完成"。

### tvheadend 接入路径（阶段 7 说明）

本网关只做"符合 SAT>IP 规范的 server"。tvheadend 不需要任何代码适配：

1. tvh Web UI → `Configuration → DVB Inputs → Networks → Add → SAT>IP`
2. 自动发现局域网内 SAT>IP server（mDNS `_rtsp._tcp`），或手填 `rtsp://gateway-ip:554/`
3. tvh 自己负责 `DESCRIBE/SETUP/PLAY/TEARDOWN` 全套 RTSP 协商
4. 网关 PMT 声明 `stream_type=0x04` → tvh 自动映射 `SCT_MPEG2AUDIO` → `parse_pes_mpa` 直通（`tvheadend/src/input/mpegts/dvb_psi_pmt.c:329-331`）
5. mux 加入后，tvh 内扫描发现音频 PID，services 自动建出来

阶段 7 的实际工作是**用 tvh 验证网关实现正确**，不是"为 tvh 做适配"。如果 tvh 接入失败，**问题在网关侧的 SAT>IP 实现**，不在 tvh 侧。

## 估算

| 阶段 | 预计工时 |
|------|---------|
| 1-2 编码 + TS | 2 天 |
| 3 RTP 打包 | 1 天 |
| 4 RTSP server | 3 天（细节最多） |
| 5 pcm_source_rtp | 1 天 |
| 6 tuner_link_tcp | 2 天 |
| 7 SAT>IP 验证 + tvh 自动发现 | 0.5 天（仅测试，无开发） |
| 8 模式 B | 3 天 |
| 9 稳定性 | 2 天 |
| **合计** | **~14.5 工时日** |

按一人全职算约 3 周。不算第三方库踩坑时间。

## 风险与降级

| 风险 | 影响 | 降级 |
|------|------|------|
| libmpegts 项目维护活跃度低 | 修 bug 难 | 必要时 fork 进 `third_party/` 自维护 |
| tvheadend 客户端实际行为偏离规范 | SETUP 失败 | 抓真实 SAT>IP server（minisatip）和 tvh 的交互，按真实行为对齐 |
| libtwolame 编码音质 | FM 高频段劣化 | 切换 256 kbps 或引入 LAME MP3（要换 PMT stream_type 为 0x03） |
| SAT>IP SDP/RTSP 客户端兼容性差 | tvh 不识别 | 回退直接暴露 RTP PT=33 流，用 SDP 文件手工接入 |
| 模式 B 平台音频 API 差异大 | 编译复杂度高 | 第一版只做 ALSA + CoreAudio，PulseAudio 推后 |

## 附：协议契约速查

| 内容 | 路径 / 值 |
|------|----------|
| ESP32 PCM RTP 输出 | `docs/rtp-udp-network-audio-design.md` |
| ESP32 XDR TCP server | `main/xdr_tcp.c` (port 7373, SHA1 auth) |
| ESP32 XDR 命令矩阵 | `docs/xdr-protocol-compatibility.md` |
| ESP32 USB UAC2 | `docs/audio-streaming-design.md` |
| tvheadend PMT 解析 | `src/input/mpegts/dvb_psi_pmt.c:329-331` (stream_type 0x04 → SCT_MPEG2AUDIO) |
| tvheadend AAC parser | `src/parsers/parsers.c:2051-2054` (LATM via SCT_AAC) |
| RFC 2250 | RTP Format for MPEG1/MPEG2 |
| RFC 3550 | RTP base |
| SAT>IP Specification | v1.2.2 |
