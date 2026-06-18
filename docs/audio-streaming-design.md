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

1. `audio_task` runs at the highest application priority (6). It reads I2S, writes to the USB ring buffer, and dispatches data to registered consumers — all non-blocking.
2. Web audio is intentionally not implemented. The firmware does not register `/api/audio`, does not create a WebSocket sender task, and does not attach a web audio consumer callback.
3. httpd worker threads are never involved in USB audio streaming.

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
| Pre-gain | Float scratch-buffer gain, default Q8 value 576 | About +7 dB; intentionally lower than the earlier external ADC-only gain |
| EQ | Per-channel ESP-DSP biquad stages: 110 Hz low shelf at -4 dB, 750 Hz peak at +8 dB, 2.2 kHz peak at +16 dB, 3.5 kHz high shelf at +22 dB, 10.5 kHz peak at +10 dB | Aggressive spectrum-match tuning from simultaneous digital/analog captures where the ESP UAC path had enough bass but weaker 500 Hz-15 kHz energy |
| RMS leveling | Per-frame wideband RMS gain smoothing | Attack and release derive from the active sample rate |
| Soft limit | Curved limit above 28000, ceiling 30000 | Avoids hard int16 clipping before USB output |

The enhancer is enabled by `CONFIG_AUDIO_ENHANCER_ENABLE`. When it is enabled,
the legacy `CONFIG_AUDIO_EXTERNAL_USB_GAIN_Q8` path is bypassed during 32-bit
external ADC to 16-bit USB conversion, so the enhancer owns the output gain
staging for both `tef-digital-i2s` and `tef-analog-adc`.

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

It records `FM Tuner Audio` and `USB Sound Device` at the same time, then writes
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

The ESP32 web server does not carry audio. Audio is exposed through USB UAC only.
The embedded Web UI is a read-only status page using low-rate REST polling.

This keeps the Wi-Fi and HTTP paths out of the audio critical path and avoids long-lived browser audio sockets competing with USB CDC and tuner control.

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
