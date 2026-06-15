# ESP32 TEF6686 Tuner

[![CI](https://github.com/wwek/tef-headless-tuner/actions/workflows/ci.yml/badge.svg)](https://github.com/wwek/tef-headless-tuner/actions/workflows/ci.yml)
[![Release](https://github.com/wwek/tef-headless-tuner/actions/workflows/release.yml/badge.svg)](https://github.com/wwek/tef-headless-tuner/actions/workflows/release.yml)
![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)
![Target](https://img.shields.io/badge/Target-ESP32--S3-00979d)
[![License](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[中文说明](README.zh-CN.md)

ESP32-S3 firmware for a headless TEF6686-based tuner with multiple control interfaces:

- **USB CDC ACM** — XDR-GTK serial protocol (compatible with kkonradpl/xdr-gtk, fm-dx-webserver, and similar tools)
- **USB Audio Class (UAC)** — audio input streaming to host
- **Wi-Fi Web UI** — browser-based control with REST API and real-time SSE updates
- **I2C** — TEF6686 tuner control

Wi-Fi supports AP mode (direct connection) and STA mode (join existing network), with automatic fallback.

The default repository configuration targets an `ESP32-S3` board with `16MB` flash
(for example an `N16R8` module or equivalent). If you use a smaller flash variant,
you must adjust `sdkconfig` and `partitions.csv` before flashing.

## Disclaimer & Compliance Notice

This project is open-source DIY firmware and a reference implementation. It is not a certified commercial product and is not legal advice. Before using, modifying, selling, deploying, or networking the device, you are responsible for checking the radio, broadcasting, telecom, cybersecurity, data, copyright, import/export, and other rules that apply in your jurisdiction.

The author publishes only open-source firmware source code and reference materials. The author does not sell hardware kits, flashing services, finished devices, cloud services, remote access services, or any commercial service, and does not appoint, authorize, or designate any third party to sell, deploy, or operate related products or services on the author's behalf.

Publishing this project as open source does not mean that the authors participate in, control, endorse, or warrant any third-party use, modification, flashing, sale, deployment, networking, relay, integration, or derivative project. Any person who acts based on this project does so by their own decision and at their own risk. To the maximum extent permitted by applicable law, the authors and contributors are not responsible for unlawful use, infringement, interference, security incidents, data leakage, device damage, business loss, or any other direct or indirect consequence caused by third-party use of this project.

The open-source license grants rights only at the software copyright level, such as copying, modification, and distribution. It does not grant any radio frequency authorization, radio station license, radio transmitting equipment type approval, sales filing, product certification, network access permit, broadcasting authorization, content copyright permission, network service permission, or other administrative or civil permission. This disclaimer does not exclude any liability that applicable law does not allow to be excluded, and it does not mean that any particular use case is lawful by default.

Any third party that uses this project for hardware kits, flashing services, finished devices, commercial sales, cloud services, remote access services, public demonstrations, or derivative projects must complete its own product compliance, radio compliance, platform compliance, consumer protection, import/export, and after-sales responsibility review. The authors and contributors of this project do not participate in, control, or warrant those third-party activities.

The default product boundary is a receive-only tuner with local control: `TEF6686` receives radio signals, while the Web UI is intended only for control and status access on a trusted local network. The primary audio path is `USB UAC`. Unless you have confirmed that you have the required permission, qualifications, and lawful purpose, do not expose the device, control APIs, REST/SSE endpoints, received audio, RDS, spectrum, or signal data to the public Internet through port forwarding, reverse proxies, cloud services, remote desktop, Internet relays, or similar mechanisms. Do not use it to publicly rebroadcast, relay, publish, record, or commercially exploit received radio content.

In mainland China and other jurisdictions, radio equipment and radio signal reception, publication, use, forwarding, networking, sale, and import may be subject to specific regulation. Public official materials for China state that radio frequency use, radio stations, and radio transmitting equipment are regulated, and that accidentally received information must not be disseminated, published, or used; amateur radio and other services also have additional licensing, callsign, logging, purpose, and forwarding restrictions. This project does not grant any radio station license, frequency authorization, equipment type approval, network access permit, broadcasting authorization, copyright permission, or other administrative or civil authorization.

Do not use this project for interference, protected-communication monitoring, bypassing encryption or access control, connecting transmitters or power amplifiers for unauthorized transmission, providing services over public communication networks, supplying sensitive spectrum parameters across borders, or any unlawful, infringing, or unsafe purpose. If a use case is unclear, keep the device offline or limited to USB/local AP use, and consult the relevant authority or a qualified professional.

## Status

This project is still in active development.

Current repository scope:

- `ESP-IDF` firmware for `ESP32-S3`
- TEF6686 initialization, patch loading, and tuner control
- USB composite device descriptors for `CDC + UAC`
- XDR-GTK serial protocol over USB CDC (compatible with kkonradpl/TEF6686_ESP32, xdr-gtk, fm-dx-webserver)
- Wi-Fi AP/STA with automatic mode switching and NVS credential persistence
- HTTP REST API + SSE real-time status streaming
- Embedded web control page (dark theme, responsive)
- A host-side Python CLI for XDR-GTK over USB CDC

## Repository Layout

- `main/`
  Firmware sources
- `docs/`
  Design notes and reference guidance
- `host/`
  Host-side tools
- `.local/`
  Locally cloned reference projects, ignored by Git

## Main Components

- `components/tef6686/`
  TEF6686 driver component, patch loading, clock setup, and tuner-facing API
- `components/tuner_frontend/`
  Frontend service layer for audio input, RDS decoding, seek logic, and unified tuner control
- `main/usb_cdc.*`
  USB CDC transport primitives
- `main/usb_descriptors.*`
  USB composite descriptor definitions
- `main/xdr_core.*`
  XDR-GTK protocol core (command dispatch, status push, scan task)
- `main/xdr_usb.*`
  USB CDC transport for XDR-GTK (read task, 15Hz status tick, attach/detach)
- `main/wifi_manager.*`
  Wi-Fi AP/STA mode management, NVS credential storage
- `main/web_server.*`
  HTTP REST API, SSE streaming, embedded web UI
- `main/html/`
  Embedded HTML pages (index.html, wifi.html)

## Requirements

- ESP-IDF 5.x or a compatible environment with `idf.py`
- An `ESP32-S3` board with native USB device support and `16MB` flash for the default repository configuration
- A TEF6686 or compatible TEF668X tuner module wired over I2C
- Audio wiring that matches the configured I2S input path if USB audio is enabled

## Configuration

Project options are defined in `menuconfig` under:

- `TEF6686 Configuration`
- `USB XDR-GTK Configuration`
- `Audio Configuration`
- `Tuner Defaults`
- `WiFi Manager Configuration`

Key settings include:

- I2C pins and bus frequency
- TEF chip patch version: `0` auto-detect, or manual `102`/`205`; the 高信昌 metal-can module identifies as `hw=0100/sw=0200` and should resolve to `102`. Auto-detect fails explicitly if the tuner identification cannot be read.
- Crystal type through `CONFIG_TEF_XTAL_TYPE`: `4 MHz`, `9.216 MHz`, `12 MHz`, or `55 MHz`
- I2S pins and sample format
- Default startup band and volume
- Wi-Fi AP SSID prefix, channel, and STA connect timeout

## Wiring

Default GPIO assignments (configurable via `menuconfig`):

```
                       USB-C
                         |
    +--------------------+---------------------+
    |              ESP32-S3 DevKit            |
    |                                         |
    |  GND  ------------------- GND  TEF6686  |
    |  GPIO  8 (SDA)  ------- SDI      (24)  |
    |  GPIO  9 (SCL)  ------- SCL      (23)  |
    |              4.7k pull-up to 3V3        |
    |                                         |
    |  GPIO  7 (MCLK) ------ SCKI   PCM1808  |
    |  GPIO  4 (BCLK) ------ BCK             |
    |  GPIO  5 (WS)   ------ LRCK            |
    |  GPIO  6 (DATA) <----- DOUT            |
    |  5V/VBUS/VIN --------- 5V              |
    |  3V3 ----------------- 3.3V            |
    |  GND  ---------------- GND             |
    |                                         |
    |  TEF LCH/RCH/GND ---> PCM1808 LIN/RIN  |
    |  GPIO 19 (D-)  ---+                    |
    |  GPIO 20 (D+)  ---+ USB-C              |
    +-----------------------------------------+
                          |
                     ANT --- 天线口
```

### Pin Reference

| Function | ESP32-S3 GPIO | Target | Notes |
|----------|--------------|--------|-------|
| I2C SDA | 8 | TEF6686 SDI / 10-pin SDA | 4.7k pull-up to 3.3V |
| I2C SCL | 9 | TEF6686 SCL / 10-pin SCL | 4.7k pull-up to 3.3V |
| I2S MCLK | 7 | PCM1808 SCKI/MCLK | Required unless the ADC board has its own clock |
| I2S BCLK | 4 | PCM1808 BCK | ESP32-S3 is I2S master by default |
| I2S WS | 5 | PCM1808 LRCK/WS | ESP32-S3 is I2S master by default |
| I2S Data | 6 | PCM1808 DOUT | Audio data to ESP32-S3 |
| ADC analog supply | 5V/VBUS/VIN | PCM1808 5V | Analog supply on the common purple module |
| ADC digital supply | 3V3 | PCM1808 3.3V | Digital supply and I/O level |
| USB D- | 19 | USB-C | Native USB |
| USB D+ | 20 | USB-C | Native USB |

### 高信昌铁壳 TEF6686 10 针模块

这类模块正面靠近铁壳一侧为 1 脚，向右依次到 10 脚：

| 模块脚位 | 模块标注 | 功能 | ESP32-S3 默认连接 | 说明 |
|----------|----------|------|-------------------|------|
| 1 | ANT | 天线输入 | 天线 | 接 FM/AM 天线 |
| 2 | GND | 电源地 | GND | 与 ESP32-S3 共地 |
| 3 | 空 | NC | 不接 | 保持悬空 |
| 4 | SDA | I2C 数据 | GPIO8 | I2C 上拉必须到 3.3V |
| 5 | SCL | I2C 时钟 | GPIO9 | I2C 上拉必须到 3.3V |
| 6 | GND | 电源地 | GND | 与 ESP32-S3 共地 |
| 7 | LCH | 左声道模拟输出 | PCM1808 LIN | MPX mode may use this as MPX/baseband input |
| 8 | RCH | 右声道模拟输出 | PCM1808 RIN | Stereo audio or a duplicate/unused channel in MPX mode |
| 9 | GND | 音频/电源地 | PCM1808 GND / ESP32-S3 GND | All audio grounds must be common |
| 10 | B+5V | 模块电源 | 5V/VBUS/VIN | 不要接 ESP32-S3 的 3V3 |

最小控制接线只需要 `B+5V`、`GND`、`SDA`、`SCL` 和 `ANT`。也就是电源 2 根、I2C 2 根，再加天线。

当前默认音频 profile 是给高信昌 10 针这类无 TEF 数字 I2S 引脚模块准备的独立 ADC 方案：`TEF6686 LCH/RCH` 模拟输出进入 `PCM1808`，再由 `PCM1808 DOUT` 输出 I2S 到 ESP32-S3。固件默认使用 `CONFIG_AUDIO_SOURCE_PCM1808`：ESP32-S3 I2S master、`96000 Hz`、`32-bit stereo`、MCLK 输出到 PCM1808，并且不配置 TEF6686 数字 I2S 输出。

常见紫色 PCM1808 模块需要同时接 `5V` 模拟电源和 `3.3V` 数字电源。只接 `3.3V` 可能导致 ADC 工作不稳定或模拟性能下降。

如果改用直接 TEF6686 数字 I2S 接线，在 `menuconfig` 的 `Audio input source` 中选择 `CONFIG_AUDIO_SOURCE_TEF6686_I2S`。该 profile 会自动切换为 TEF6686 I2S master、ESP32-S3 I2S slave、`48000 Hz`、`16-bit stereo`、禁用 MCLK，并配置 TEF6686 数字 I2S 输出。

### External Components

- **I2C pull-up resistors**: 4.7kΩ on both SDA and SCL to 3V3 (only if not already present)

I2C bus needs pull-up resistors, but only one set total — not one per device. Most TEF6686 modules and ESP32-S3 DevKits may or may not have them onboard. Check with a multimeter in resistance mode: measure between SDA/SCL and VCC on each module. If either side reads ~4.7kΩ, the pull-ups are already present and no external resistors are needed. On 5V-powered modules, verify that SDA/SCL are not pulled up to 5V before connecting them to ESP32-S3 GPIOs.

For 3.3V TEF6686 modules, the ESP32-S3 DevKit onboard 3V3 output can power the module directly. For modules labeled `B+5V`, such as the 高信昌铁壳 10 针模块 above, power the module from the DevKit 5V/VBUS/VIN pin instead.

## Build

After sourcing the ESP-IDF environment:

```bash
idf.py set-target esp32s3
idf.py build
```

### TEF Crystal Build Parameter

The firmware configures the TEF6686 reference clock from `CONFIG_TEF_XTAL_TYPE` during initialization. This value must match the tuner module hardware. If it is wrong, I2C may still respond, but tuning, signal quality, and scan results can be invalid.

| Module crystal | `CONFIG_TEF_XTAL_TYPE` | Notes |
|----------------|------------------------|-------|
| `4 MHz` | `0` | Default; used by the 高信昌铁壳 TEF6686 10-pin module |
| `9.216 MHz` | `1` | Used by some TEF6686 modules |
| `12 MHz` | `2` | Used by some TEF6686 modules |
| `55 MHz` | `3` | External high-frequency reference clock setup |

Recommended configuration path:

```bash
idf.py menuconfig
# Component config -> TEF6686 Configuration -> Crystal type
idf.py build
```

You can also set the value directly in `sdkconfig`:

```ini
CONFIG_TEF_XTAL_TYPE=0
```

To make a fresh checkout or CI build use a specific crystal by default, put the same line in `sdkconfig.defaults`. If `sdkconfig` already exists, changing `sdkconfig.defaults` requires regenerating configuration, or updating `sdkconfig` as well.

After flashing, verify the built firmware parameters through the host tool:

```bash
python3 host/tef_control.py --version-info
```

`xtal=0` in the output means the firmware was built for `4 MHz`. `chip=102` or `chip=205` shows the patch version actually selected at runtime.

Flash and monitor:

```bash
idf.py flash
idf.py monitor
```

## GitHub Automation

This repository includes GitHub Actions workflows under `.github/workflows/`:

- `ci.yml`
  Builds the ESP32-S3 firmware on every push and pull request, then uploads build artifacts.
- `release.yml`
  Builds release firmware on tags matching `v*`, packages binaries, and publishes GitHub Release assets.

Build artifacts produced by CI include:

- `esp32-tef6686-tuner.bin`
- `bootloader.bin`
- `partition-table.bin`
- `flash_args`
- `flasher_args.json`
- `SHA256SUMS.txt`

Recommended release flow:

1. Push changes to a branch and let `ci.yml` validate the build.
2. Create and push a version tag such as `v0.1.0`.
3. Let `release.yml` generate the release binaries and publish the GitHub Release automatically.

## USB Interfaces

The firmware is intended to enumerate as a composite USB device with:

- `CDC ACM`
  Control, status, and command channel
- `UAC`
  Audio input device on the host

The default USB identifiers are defined in [main/usb_descriptors.h](main/usb_descriptors.h).

## USB XDR-GTK Protocol

The USB CDC interface implements the headless XDR-GTK control path used by
`fm-dx-webserver`/`xdr-gtk`. Compatibility is defined by the serial command
path that `fm-dx-webserver` actually uses for direct XDR control. The
`kkonradpl/TEF6686_ESP32` USB path is used as the hardware-behavior reference
for TEF6686-specific commands, while `kkonradpl/FM-DX-Tuner` is used as a clean
protocol reference where its semantics match the Webserver path.

The firmware intentionally does not implement reference-firmware UI, screen,
preset, logbook, or unrelated controller-management commands. It also does not
aim to be a byte-for-byte implementation of every `FM-DX-Tuner` controller
semantic when that semantic is not part of the Webserver direct-control path.
No authentication is required over USB — a client opens the CDC port, sends a
single `x\n` line to start a session, and the firmware replies with `OK\n`, the
current tune state (`T<freq>,<step>`), and the output mode (`B..`).

Subsequent command lines use a single-character prefix:

- `T<freq>`    — tune (kHz; FM if 64000–108000, AM if 144–27000)
- `M0` / `M1`  — band switch (FM / last AM)
- `C1` / `C2`  — seek up / seek down (`C0` is auto-pushed on completion)
- `B0/1/2`     — auto-stereo / forced-mono / MPX
- `D0/1/2`     — de-emphasis 50µs / 75µs / off
- `F<idx>`     — FM filter index
- `G<eq><ims>` — EQ + iMS flags (two digits, 0/1 each; 1 = enabled)
- `W<hz>`      — FM bandwidth in Hz (0 = auto)
- `Q<db>`      — squelch in dB (`0` / `-1` = off, `>0` = threshold)
- `Y<0-255>`   — volume (0 = mute)
- `A<0-3>`     — AGC index
- `V<0-36>`    — antenna alignment/attenuation in dB, rounded to 6 dB steps
- `Z<0-3>`     — antenna select
- `H/J/K/I`    — auto-squelch / DX-scan / scan-hold / scan-sensitivity
- `Sa/Sb/Sc/Sf/Sw/S` — scanner range setup + start (results pushed as `U` frames)
- `x`          — re-send `OK`, tune state (`T`), and output mode (`B`)
- `X`          — disconnect

The firmware pushes status at ~15 Hz:

- `S<stereo><level>,<wam>,<usn>,<bw>` — live signal frame
- `P<PI>` — RDS PI (hex) on change
- `R<BBBB><CCCC><DDDD><EE>` — RDS group blocks B/C/D + packed error bits

Reference implementation: [main/xdr_core.c](main/xdr_core.c).

## Wi-Fi & Web Control

The firmware starts a Wi-Fi access point by default (`TEF6686-XXXX`, IP `192.168.4.1`). Open the IP in a browser for the control page. You can also join an existing network via the `/wifi` provisioning page.

### REST API

| Endpoint | Method | Description |
|----------|--------|-------------|
| `/` | GET | Web control page |
| `/wifi` | GET | Wi-Fi provisioning page |
| `/api/status` | GET | Tuner status (band, freq, level, etc.) |
| `/api/quality` | GET | Signal quality metrics |
| `/api/rds` | GET | RDS decoded data |
| `/api/events` | GET | SSE stream (real-time status, quality, RDS) |
| `/api/tune` | POST | Tune to frequency (`{"freq":95000,"band":"FM"}`) |
| `/api/seek` | POST | Start seek (`{"direction":"UP","band":"FM"}`) |
| `/api/seekstop` | POST | Abort seek |
| `/api/volume` | POST | Set volume 0-30 |
| `/api/mute` | POST | Mute/unmute |
| `/api/wifi` | POST | Set STA credentials |

### SSE Events

Connect to `/api/events` for real-time updates:
- `event: status` — band, frequency, signal, seek state
- `event: quality` — level, USN, WAM, bandwidth, modulation, SNR
- `event: rds` — PI, PS, RT, PTY, TP/TA/MS flags

## Host CLI

A Python CLI is available at [host/tef_control.py](host/tef_control.py). It speaks the XDR-GTK serial protocol over USB CDC and is interoperable with the firmware's USB interface.

Install dependency:

```bash
pip install pyserial
```

Run it:

```bash
python host/tef_control.py
```

The CLI auto-detects the TEF6686 control CDC device. You can still pass a port explicitly:

```bash
python host/tef_control.py /dev/ttyACM0
python host/tef_control.py COM3
```

Scan FM signal candidates:

```bash
python host/tef_control.py --scan-fm
python host/tef_control.py --scan-fm --scan-start 76000 --scan-end 108000 --scan-step 100 --scan-min-level 30
python host/tef_control.py --scan-fm --scan-raw
```

## Design Notes

Project design notes and implementation guidance are collected in:

- [docs/项目设计.md](docs/项目设计.md)

That document also points to the local reference projects under `.local/`.

## Notes

- This repository prioritizes a headless user path over UI features.
- Reference projects were used for TEF patch data, tuner behavior, and overall headless product direction.
- USB and ESP32-S3 device behavior should be validated against official Espressif documentation when implementation details differ from community projects.
