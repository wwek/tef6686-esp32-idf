# Audio Streaming Design: I2S to USB UAC

## 1. System Topology

```
TEF6686 analog L/R or MPX/baseband
    │
    ▼
PCM1808 ADC (I2S slave, 48kHz/32bit/stereo)
    │
    ▼
┌─────────────────────────────────────────────────────┐
│  ESP32-S3 (N16R8: 16MB Flash, 8MB PSRAM)            │
│                                                      │
│  Task_I2S (prio 6)                                   │
│    I2S RX (master or slave clocks by profile)        │
│       │                                              │
│       ├─► 16-bit USB frame ─► DSP enhance ─► Ring    │
│       │                         │                    │
│       │                  feed_usb_audio()             │
│       │                         ▼                    │
│       │                  USB UAC2 ──► Host PC         │
│       │                                              │
│       └─► consumer callback (raw I2S frame)           │
└─────────────────────────────────────────────────────┘
```

## 2. Hardware Facts

| Parameter | Value | Notes |
|-----------|-------|-------|
| I2S role | **Master** | ESP32-S3 drives PCM1808 BCLK/WS/MCLK by default |
| Sample rate | **48000 Hz** | Configured for the PCM1808-based analog audio path and USB UAC |
| I2S bit depth | 32-bit | PCM1808 24-bit samples are transported in a 32-bit I2S slot |
| USB bit depth | 16-bit | UAC exposes S16_LE stereo for host compatibility |
| USB gain | Local DSP enhancement | ESP-DSP biquad EQ, RMS leveling, and soft limiting before UAC output |
| Channels | Stereo (2) | Standard I2S Philips format |
| USB bitrate | 48000 x 2 x 16 = **1.54 Mbps** (192 KB/s) | Fits USB full-speed isochronous stereo 16-bit at 48 kHz |
| CPU | Dual-core Xtensa LX7, 240 MHz | Currently 160 MHz, can increase |
| PSRAM | 8MB (Octal, 80 MHz) | Used for WS ring buffer |
| Flash | 16MB | Dual OTA partitions (4MB each) |
| USB | Full-Speed (12 Mbps) | TinyUSB UAC2 |

## 3. Task Architecture

### 3.1 Task Allocation

| Task | Priority | Stack | Role |
|------|----------|-------|------|
| audio_task | 6 | 4096 | I2S read → USB ring buffer → consumer dispatch (pinned to CPU1 by default) |
| tusb_task | (TinyUSB internal) | 4096 | USB UAC2 endpoint (runs on CPU1) |
| httpd | (system) | 8192 | HTTP request handling |
| wifi_transition | 2 | 4096 | WiFi mode switching |

### 3.2 Design Principle: Independent Tasks, Zero Cross-Blocking

The core design principle is that **no task blocks another task's critical path**:

1. `audio_task` runs at the highest application priority (6). It reads I2S, writes to the USB ring buffer, feeds the shared PCM fanout bus with a non-blocking write, and dispatches data to registered consumers — all non-blocking.
2. Web audio is an optional fanout consumer, not part of the audio producer path: `/ws/audio` (WebSocket binary frames, session-token authenticated, single active connection: a new client safely kicks the old one) starts a low-priority Core 0 sender task that drains its own fanout cursor. The sender defaults to ADPCM when `fmt` is omitted (`?fmt=adpcm` is also accepted explicitly; 10 ms IMA-ADPCM blocks, ~396.8 kbps) and streams lossless PCM only when explicitly requested with `?fmt=pcm` (packet header + 48 kHz S16LE stereo). Network stalls or disconnects only unregister that consumer; they never block I2S, USB UAC, or RTP/RTSP.
3. httpd request handlers and Web audio sender tasks are never involved in USB audio streaming; WS sends are queued onto the httpd task with bounded socket send timeouts.

### 3.3 Why Not Reference Counting

A zero-copy reference counting approach was considered but rejected for this project:

- In the external ADC profile, USB UAC is the only audio streaming consumer. The callback API remains available for future local processing and receives the raw I2S frame before USB down-conversion.
- Per-frame malloc/free introduces heap fragmentation risk in a long-running embedded system.
- The ring buffer approach has predictable memory usage and simple overflow behavior (drop oldest).
- Reference counting adds atomic operation overhead and complex free-timing bugs that are hard to debug.

### 3.4 Clock Domain Constraint

This project has two independent timing sources:

1. `ESP32-S3` drives `BCLK/WS/MCLK` for the `PCM1808` I2S input path
2. The `USB host` schedules isochronous transfers from its own `SOF` clock

Even when both sides are nominally configured for the same sample rate, the ESP32-S3 audio clock and the USB host SOF clock are not the same timing source. A small ppm error is enough to slowly drain or fill the USB ring buffer.

This is the main reason some community USB digital tuner builds are described as sounding worse than the analog path. The failure mode is usually not "digital audio is bad" and not "the MCU brand is bad". The failure mode is that the bridge between the tuner clock domain and the USB host clock domain is implemented with a coarse buffer hack instead of real synchronization.

Design requirements for this repository:

- The USB ring buffer absorbs short-term jitter and scheduling variance. It must not be the primary long-term clock compensation mechanism.
- Normal steady-state playback must not depend on periodic PCM chunk drops or silence insertion.
- The advertised UAC sample rate must match the actual ADC/I2S configuration for the selected audio path.
- If the tuner clock cannot be locked closely enough to the USB side, the design must add an explicit synchronization strategy such as UAC feedback or a controlled resampling stage.

Anti-patterns to avoid:

- Dropping a PCM block whenever the buffer gets too full
- Inserting silence whenever the buffer gets too empty
- Treating rare buffer recovery behavior as acceptable steady-state behavior
- Assuming that matching nominal sample-rate numbers alone solves drift

## 3.5 Local USB Audio Enhancement

The USB output path applies a local ESP-DSP-based enhancement chain after I2S
sample conversion and before the USB ring buffer:

```
I2S frame -> 16-bit USB PCM -> per-channel float buffers
          -> DC removal -> pre-gain -> 3-band EQ
          -> frame RMS leveling -> soft limit -> USB ring buffer
```

Current implementation details:

| Stage | Current behavior | Notes |
|-------|------------------|-------|
| DC removal | Per-channel 20 Hz high-pass via `dsps_biquad_f32` | Prevents DC offset from consuming limiter headroom |
| Pre-gain | Preset-defined float scratch-buffer gain | Current presets keep DSP gain staging explicit |
| EQ | Preset-defined per-channel ESP-DSP biquad stages | `external_adc` keeps the earlier aggressive external-ADC curve; other presets are lighter paths for TEF digital I2S, voice clarity, and weak-signal listening |
| RMS leveling | Per-frame wideband RMS gain smoothing | Attack and release derive from the active sample rate |
| Soft limit | Curved limit above 28000, ceiling 30000 | Avoids hard int16 clipping before USB output |

`CONFIG_AUDIO_ENHANCER_ENABLE` only compiles in the DSP capability. Runtime DSP
is off by default and is controlled from Web UI together with a DSP preset
selection. USB output gain is controlled separately by the UAC digital gain
setting, so tuner gain, UAC gain, and DSP processing remain distinct controls.

This enhancement is not a clock-domain synchronization mechanism. Long-run USB
audio stability still depends on the UAC/I2S timing work described above.

The USB audio ring is intentionally a fixed-watermark FIFO. It no longer drops
quiet PCM frames or inserts synthetic silence as a normal water-level correction
strategy, because those corrections are audible as short mutes or speed changes
when the host and I2S clocks drift. Underflow and overflow are logged so runtime
tests can distinguish USB pacing issues from DSP tone changes.

For macOS A/B checks, use the helper script:

```
scripts/dual_audio_analysis.py --duration 20
```

It records `TEF668X Audio` and `USB Sound Device` at the same time, then writes
the WAV files, `summary.json`, `band_compare.csv`, and `spectrum_compare.svg`
under `analysis_audio/live_dual_capture/<timestamp>/`. Use
`scripts/dual_audio_analysis.py --list-devices` if macOS changes input device
indexes, or pass `--digital-index` / `--analog-index` explicitly.

## 4. Memory Layout

```
Internal SRAM (~300KB available)
├── USB ring buffer: 32KB (FreeRTOS ringbuf, RINGBUF_TYPE_BYTEBUF)
├── Task stacks: ~50KB total
├── HTTP/TCP buffers: ~30KB
└── System overhead: remaining

PSRAM (8MB, enabled via CONFIG_SPIRAM=y, Octal 80MHz)
├── Available for future use: ~7.9MB
└── (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384)
    Allocations > 16KB automatically go to PSRAM
```

### 4.1 Ring Buffer Flow Control

The USB audio ring buffer uses the following overflow strategy:

```
write(data, timeout=0):
  if ring_buffer_full:
    // Drop oldest data to make room
    discard = receive_up_to(data_length)
    return_item(discard)
    write(data, timeout=0)  // guaranteed to succeed
```

This ensures the I2S reader never blocks, and data loss is graceful (oldest dropped first).

## 5. Web Audio Boundary

The primary audio path remains USB UAC2; the Web UI is an optional, bounded
secondary listener:

- `/ws/audio?token=<session token>` (with optional `&fmt=adpcm|pcm`) is the
  **only** WebSocket/HTTP pull audio endpoint (the legacy uncompressed chunked
  WAV HTTP stream has been removed). Omitting `fmt` defaults to **ADPCM**
  (~384 kbps payload); explicit `?fmt=adpcm` is equivalent, and lossless PCM
  requires explicit `?fmt=pcm`. It uses WebSocket binary frames with an 8-byte
  packet header (magic `0x54`, flags, seq, raw_iq, payload_len). PCM frames
  are lossless 16-bit stereo, including RAW IQ/DISC passthrough.
- At most 1 active streaming client is allowed at a time; a new authenticated
  client safely kicks the old active session (its slot/consumer/fd are released
  asynchronously without blocking the httpd task). Unauthenticated requests are
  rejected (`401` / WS close 1008); invalid format returns `400`.
- ADPCM encoding runs in each client's Core 0 low-priority task using
  `ima_adpcm_encode_block()`, never inside `audio_task`. The browser decodes
  blocks statelessly inside an AudioWorklet (with ScriptProcessor fallback and
  a ~120 ms jitter buffer); IQ/DISC streams apply a local 25% audition gain cap.
- `/api/audio-fanout` reports per-consumer `read_frames` / `dropped_frames` /
  `overrun_events` / `buffered_frames`, active client count and codec.

The USB UAC and RTP/RTSP consumers keep their independent paths and are not
affected when the Wi-Fi/HTTP side is disabled or slow.

## 6. WiFi Configuration

### 6.1 Power Save Must Be Disabled

WiFi power save mode (Minimum Retention, `WIFI_PS_MIN_MODEM`) can cause the radio to sleep periodically, adding latency spikes to HTTP status reads and management responses:

```c
esp_wifi_set_ps(WIFI_PS_NONE);
```

This must be called after `esp_wifi_start()`. Power consumption increases by ~30mA but latency becomes more predictable.

## 8. CPU Load Estimate

| Component | CPU Load | Core |
|-----------|----------|------|
| I2S read (DMA → buffer) | 2-3% | Either |
| USB UAC2 (TinyUSB) | 2-3% | CPU1 |
| PCM volume + DSP enhancement | 2-5% | Either |
| WiFi/LWIP stack | 5-8% | System |
| HTTP/XDR | 2-5% | Either |
| **Total** | **~13-21%** | **Both cores** |

Sufficient headroom remains for tuner control, I2C communication, and future features.

## 9. Configuration Requirements

### sdkconfig

```
# PSRAM (ESP32-S3 N16R8 has 8MB)
CONFIG_SPIRAM=y
CONFIG_SPIRAM_MODE_OCT=y
CONFIG_SPIRAM_SPEED_80M=y
CONFIG_SPIRAM_USE_MALLOC=y
CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=16384
CONFIG_SPIRAM_MALLOC_RESERVE_INTERNAL=32768

# HTTP Server
CONFIG_HTTPD_MAX_REQ_HDR_LEN=1024
CONFIG_HTTPD_MAX_URI_LEN=256
CONFIG_HTTPD_WS_SUPPORT=y

# CPU frequency (optional, increase from 160 to 240 for headroom)
# CONFIG_ESP32S3_DEFAULT_CPU_FREQ_240=y
```

### sdkconfig.defaults

```
CONFIG_SPIRAM=y
```

## 10. File Organization

| File | Responsibility |
|------|---------------|
| `components/tuner_frontend/audio.h` | Audio init/start/stop + consumer callback API |
| `components/tuner_frontend/audio.c` | I2S driver, USB ring buffer, consumer dispatch |
| `main/web_server.c` | HTTP server and read-only REST status API |
| `main/wifi_manager.c` | WiFi init, STA/AP management, power save control |
| `main/html/index.html` | Read-only Web status page using low-rate REST polling |

## 11. Implementation Checklist

- [x] PSRAM enabled in sdkconfig
- [x] Audio consumer callback API (audio.h/audio.c)
- [x] Consumer dispatch from audio_task
- [x] Web audio path not registered
- [x] Ring buffer overflow handling (drop oldest)
- [x] Browser audio disabled; audio is exposed through USB UAC only
- [x] WiFi power save disabled
- [ ] UAC clock-domain synchronization strategy verified on real hardware
- [ ] Long-run USB audio capture shows no periodic underflow/overflow artifacts
- [ ] Board-level verification (audio quality, latency, stability)
