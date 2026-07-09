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
- **Wi-Fi Web UI** — local status page and password-protected settings API
- **I2C** — TEF6686 tuner control

Wi-Fi supports AP mode (direct connection) and STA mode (join existing network), with automatic fallback.

The default repository configuration targets an `N16R8` module (`16MB` flash + `8MB` octal PSRAM).
The 8 MB flash `N8R8` module is selected via the
`--board` build profile, with no manual `sdkconfig` or partition-table editing (see [Board profile](#board-profile---board)).

## Disclaimer & Compliance Notice

This project is open-source DIY firmware and a reference implementation. It is not a certified commercial product and is not legal advice. Before using, modifying, selling, deploying, or networking the device, you are responsible for checking the radio, broadcasting, telecom, cybersecurity, data, copyright, import/export, and other rules that apply in your jurisdiction.

The author publishes only open-source firmware source code and reference materials. The author does not sell hardware kits, flashing services, finished devices, cloud services, remote access services, or any commercial service, and does not appoint, authorize, or designate any third party to sell, deploy, or operate related products or services on the author's behalf.

Publishing this project as open source does not mean that the authors participate in, control, endorse, or warrant any third-party use, modification, flashing, sale, deployment, networking, relay, integration, or derivative project. Any person who acts based on this project does so by their own decision and at their own risk. To the maximum extent permitted by applicable law, the authors and contributors are not responsible for unlawful use, infringement, interference, security incidents, data leakage, device damage, business loss, or any other direct or indirect consequence caused by third-party use of this project.

Hardware assembly, wiring, soldering, shorting pads, power modification, and USB connection are done entirely at your own risk. Incorrect wiring, solder bridges, shorts, reverse polarity, back-powering, or feeding multiple power sources into the same board can permanently damage the ESP32-S3, tuner module, ADC board, USB hub, computer USB port, or other connected equipment. If you damage your hardware or computer while building or using this project, do not ask the authors or contributors to repair, replace, compensate, or take responsibility for it.

The open-source license grants rights only at the software copyright level, such as copying, modification, and distribution. It does not grant any radio frequency authorization, radio station license, radio transmitting equipment type approval, sales filing, product certification, network access permit, broadcasting authorization, content copyright permission, network service permission, or other administrative or civil permission. This disclaimer does not exclude any liability that applicable law does not allow to be excluded, and it does not mean that any particular use case is lawful by default.

Any third party that uses this project for hardware kits, flashing services, finished devices, commercial sales, cloud services, remote access services, public demonstrations, or derivative projects must complete its own product compliance, radio compliance, platform compliance, consumer protection, import/export, and after-sales responsibility review. The authors and contributors of this project do not participate in, control, or warrant those third-party activities.

The default product boundary is a receive-only tuner with local control: `TEF6686` receives radio signals, while the Web UI is intended only for status access and password-protected settings on a trusted local network. The primary control path is `USB CDC`, and the primary audio path is `USB UAC`. Unless you have confirmed that you have the required permission, qualifications, and lawful purpose, do not expose the device, control APIs, REST endpoints, received audio, RDS, spectrum, or signal data to the public Internet through port forwarding, reverse proxies, cloud services, remote desktop, Internet relays, or similar mechanisms. Do not use it to publicly rebroadcast, relay, publish, record, or commercially exploit received radio content.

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
- HTTP REST API for status polling and password-protected local settings
- Embedded web status and settings page (dark theme, responsive)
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
  HTTP status/settings REST API, embedded web UI
- `main/html/`
  Embedded HTML pages (index.html, system.html)

## Requirements

- ESP-IDF 5.x or a compatible environment with `idf.py`
- An `ESP32-S3` board with native USB device support; the default configuration targets `N16R8` (`16MB` flash + octal PSRAM), other modules via the `--board` profile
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
- Default crystal type through `CONFIG_TEF_XTAL_TYPE`: `4 MHz`, `9.216 MHz`, `12 MHz`, or `55 MHz`; this can be overridden from NVS at runtime and takes effect after reboot
- I2S pins and sample format
- Default startup band and volume
- Wi-Fi AP SSID prefix, channel, and STA connect timeout

## Wiring

GPIO assignments are configurable via `menuconfig`. The audio wiring depends on the selected profile; use the matching pin table below. The default profile is `tef-digital-i2s`, where TEF6686 drives BCLK/WS and ESP32-S3 receives audio as I2S slave:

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
    |  GPIO  4 (WS)   <------ I2S WS / LRCK   |
    |  GPIO  5 (BCLK) <------ I2S BCLK        |
    |  GPIO  6 (DATA) <------ I2S DATA        |
    |  MCLK           --- not connected       |
    |  5V/VBUS/VIN --------- B+5V             |
    |  GND  ---------------- GND              |
    |                                         |
    |  GPIO 19 (D-)  ---+                    |
    |  GPIO 20 (D+)  ---+ USB-C              |
    +-----------------------------------------+
                          |
                     ANT --- antenna port
```

If the module only exposes analog `LCH/RCH`, or USB audio must come from an external I2S ADC such as PCM1808, use the `tef-analog-adc` example below:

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
    |  GPIO  4 (WS)   ------ LRCK            |
    |  GPIO  5 (BCLK) ------ BCK             |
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
                     ANT --- antenna port
```

Reference wiring photo for the 高信昌 TEF6686 module paired with an ESP32-S3 board:

![高信昌 TEF6686 module paired with ESP32-S3 wiring](docs/assets/gaoxinchang-tef6686-esp32s3-wiring.jpg)

PCM1808 and ESP32-S3 wiring reference:

![PCM1808 and ESP32-S3 wiring reference](docs/assets/pcm1808-esp32s3-wiring-reference.png)

Wire colors, board silkscreens, and module revisions vary. Always verify against the pin tables below before powering the board. Use only the audio table that matches the selected ESP32-S3 I2S input profile.

### Pin Reference

#### Common Control, Power, and USB

| Function      | ESP32-S3 GPIO      | Target                   | Notes                                                                    |
| ------------- | ------------------ | ------------------------ | ------------------------------------------------------------------------ |
| I2C SDA       | 8                  | TEF6686 SDI / 10-pin SDA | 4.7k pull-up to 3.3V                                                     |
| I2C SCL       | 9                  | TEF6686 SCL / 10-pin SCL | 4.7k pull-up to 3.3V                                                     |
| TEF6686 power | 5V/VBUS/VIN or 3V3 | TEF6686 power input      | Use the voltage required by the module; 10-pin 高信昌 modules use `B+5V` |
| Ground        | GND                | TEF6686 GND              | Common ground with ESP32-S3                                              |
| USB D-        | 19                 | USB-C                    | Native USB                                                               |
| USB D+        | 20                 | USB-C                    | Native USB                                                               |

#### Audio: `tef-digital-i2s` Profile

Default profile. TEF6686 drives I2S clocks and ESP32-S3 receives audio as I2S slave.

| Function | ESP32-S3 GPIO | Target                  | Notes                                         |
| -------- | ------------- | ----------------------- | --------------------------------------------- |
| I2S BCLK | 5             | TEF6686 I2S BCLK        | TEF6686 is I2S master                         |
| I2S WS   | 4             | TEF6686 I2S WS/LRCK     | TEF6686 is I2S master                         |
| I2S Data | 6             | TEF6686 I2S data output | Audio data to ESP32-S3                        |
| I2S MCLK | Not connected | -                       | ESP32-S3 does not output MCLK in this profile |

#### Audio: `tef-analog-adc` / External I2S ADC Profile

Use this profile when the TEF6686 module only exposes analog `LCH/RCH`, or when USB audio should come from an external I2S ADC such as PCM1808.

| Function           | ESP32-S3 GPIO | Target                                     | Notes                                           |
| ------------------ | ------------- | ------------------------------------------ | ----------------------------------------------- |
| I2S MCLK           | 7             | PCM1808 SCKI/MCLK                          | Required unless the ADC board has its own clock |
| I2S BCLK           | 5             | PCM1808 BCK                                | ESP32-S3 is I2S master                          |
| I2S WS             | 4             | PCM1808 LRCK/WS                            | ESP32-S3 is I2S master                          |
| I2S Data           | 6             | PCM1808 DOUT                               | Audio data to ESP32-S3                          |
| ADC analog supply  | 5V/VBUS/VIN   | PCM1808 5V                                 | Analog supply on the common purple module       |
| ADC digital supply | 3V3           | PCM1808 3.3V                               | Digital supply and I/O level                    |
| ADC analog input   | -             | TEF6686 LCH/RCH/GND -> PCM1808 LIN/RIN/GND | Keep audio ground common                        |

#### Reference Firmware: Arduino Nano V3.0 + `TEF6686GTK102.ino`

`firmware-arduino-nano/TEF6686GTK102/TEF6686GTK102.ino` is an Arduino Nano V3.0 reference firmware. It only calls `Wire.begin()` and `Serial.begin(115200)`, with no custom GPIO assignment. Wire it using the Arduino Nano V3.0 default I2C pins:

| Function      | Arduino Nano V3.0 | Target           | Notes                                  |
| ------------- | ----------------- | ---------------- | -------------------------------------- |
| I2C SDA       | A4 / SDA          | TEF6686 SDA/SDI  | Default `Wire` data line               |
| I2C SCL       | A5 / SCL          | TEF6686 SCL      | Default `Wire` clock line              |
| TEF6686 power | 5V                | TEF6686 5V/B+5V  | Reference firmware notes 5V Nano test  |
| Ground        | GND               | TEF6686 GND      | Common ground required                 |
| USB serial    | Nano USB          | Host             | 115200 bps command/status transport    |
| Audio output  | -                 | TEF6686 L/R/GND  | Does not enter Nano; connect amp/ADC   |
| Antenna       | -                 | TEF6686 ANT      | Connect FM/AM antenna                  |

If the TEF6686 module pulls I2C up to 3.3V, wire according to the module documentation. If the module only allows 3.3V I/O and the Nano side pulls up to 5V, use level shifting instead of wiring it directly.

The Arduino Nano V3.0 used for this project was verified with the old bootloader. Use `atmega328old` for upload:

```bash
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328 firmware-arduino-nano/TEF6686GTK102
arduino-cli upload -p /dev/cu.usbserial-1141130 --fqbn arduino:avr:nano:cpu=atmega328old firmware-arduino-nano/TEF6686GTK102
```

If upload with `arduino:avr:nano:cpu=atmega328` reports `programmer is not responding` / `not in sync: resp=0x00`, retry with `atmega328old` before suspecting I2C wiring. After flashing, open serial at `115200`, send `x\n`, and wait for `OK` before sending tune commands.

The bundled Nano sketch now initializes the TEF6686 crystal reference as `4 MHz`, matching the common 高信昌 10-pin metal-can module. If the module is an `XF` / `TDQ` variant with a `9.216 MHz` crystal, switch the active `DSP_INIT` crystal-reference line in `firmware-arduino-nano/TEF6686GTK102/TEF6686GTK102.ino` back to `9216 kHz` before flashing.

Nano I2C diagnostics:

- `E` prints the most recent I2C write error and read byte count as `E<write_error>,<read>/<expected>`. `E0,12/12` means the last 12-byte read completed; `E5,0/12` means the bus timed out and no bytes were read.
- `e` scans 7-bit I2C addresses and prints responding addresses in hex, for example `e,64`. A bare `e` means no device ACKed on the bus.

### 高信昌 TEF6686 10-pin Metal-can Module

On this module, pin 1 is on the front side near the metal can. Pin numbers then increase from left to right.

![高信昌 TEF6686 10-pin metal-can module pinout](docs/assets/gaoxinchang-tef6686-10pin-pinout.png)

| Pin | Label | Function                  | Default ESP32-S3 connection | Notes                                                  |
| --- | ----- | ------------------------- | --------------------------- | ------------------------------------------------------ |
| 1   | ANT   | Antenna input             | Antenna                     | Connect FM/AM antenna                                  |
| 2   | GND   | Power ground              | GND                         | Common ground with ESP32-S3                            |
| 3   | Empty | NC                        | Not connected               | Leave floating                                         |
| 4   | SDA   | I2C data                  | GPIO8                       | I2C pull-up must go to 3.3V                            |
| 5   | SCL   | I2C clock                 | GPIO9                       | I2C pull-up must go to 3.3V                            |
| 6   | GND   | Power ground              | GND                         | Common ground with ESP32-S3                            |
| 7   | LCH   | Left analog audio output  | Downstream left audio input | MPX mode may use this as MPX/baseband input            |
| 8   | RCH   | Right analog audio output | Downstream right audio input | Stereo audio or a duplicate/unused channel in MPX mode |
| 9   | GND   | Audio/power ground        | ESP32-S3 GND                | All audio grounds must be common                       |
| 10  | B+5V  | Module power              | 5V/VBUS/VIN                 | Do not connect to ESP32-S3 3V3                         |

Minimum control wiring only needs `B+5V`, `GND`, `SDA`, `SCL`, and `ANT`: two power wires, two I2C wires, and the antenna.

### Known TEF6686 Modules

| Module marking                  | Pins | Notes                                                                      |
| ------------------------------- | ---- | -------------------------------------------------------------------------- |
| 高信昌 TEF6686 metal-can module | 10   | Uses `B+5V`; typical crystal is `4 MHz`                                    |
| 金海威 JHW `XD-6686AF-5` / `XD-6851AF-5` | 10 | Analog `L/R` output, `5V` power, I2C, and antenna on one 10-pin header |
| `XF` / `TDQ-230V-86(R)`         | 19   | Uses a `9.216 MHz` crystal; Pin 6/7/8 are the standard TEF6686 I2S breakout positions |
| `XF` / `TDQ-230V-186(R)`        | 10   | Uses a `9.216 MHz` crystal; see the pinout table below                     |

金海威 JHW `XD-6686AF-5` / `XD-6851AF-5` 10-pin TEF6686 module pin order:

| Pin | Name | Function | Default connection |
| --- | ---- | -------- | ------------------ |
| 1 | `L` | Left analog audio output | Downstream left audio input |
| 2 | `R` | Right analog audio output | Downstream right audio input |
| 3 | `GND` | Audio/power ground | ESP32-S3 / ADC common ground |
| 4 | `5V` | Module power | ESP32-S3 `5V/VBUS/VIN` |
| 5 | `NC` | Not connected | Leave floating |
| 6 | `SDA` | I2C data | ESP32-S3 `GPIO8`, pulled up to 3.3V |
| 7 | `SCL` | I2C clock | ESP32-S3 `GPIO9`, pulled up to 3.3V |
| 8 | `NC` | Not connected | Leave floating |
| 9 | `GND` | Power ground | ESP32-S3 common ground |
| 10 | `ANT` | Antenna input | FM/AM antenna |

XF `TDQ-230V-86(R)` / `160728ND` 19-pin TEF6686 module reference:

![XF TDQ-230V-86(R) 160728ND 19-pin TEF6686 module](docs/assets/xf-tdq-230v-86r-19pin-module.png)

XF `TDQ-230V-86(R)` 19-pin TEF6686 module pinout:

Project convention: when modifying the `TDQ-230V-86(R)` 19-pin module to expose TEF6686 digital I2S, use the original `N.C` Pin 6/7/8 as the standard breakout positions in the physical soldering order: `I2S_WS/LRCK`, `I2S_BCLK`, and `I2S_DATA`.

| Pin | Name | Function | Default connection |
| --- | ---- | -------- | ------------------ |
| 1 | `ANT` | FM/AM antenna input | FM/AM antenna |
| 2 | `RF_GND` | Antenna RF ground | RF ground / GND |
| 3 | `RF_GND` | Antenna RF ground | RF ground / GND |
| 4 | `N.C` | No connect | Leave floating |
| 5 | `N.C` | No connect | Leave floating |
| 6 | `N.C` / `I2S_WS` | Standard modified TEF6686 I2S WS/LRCK breakout | ESP32-S3 `GPIO4` |
| 7 | `N.C` / `I2S_BCLK` | Standard modified TEF6686 I2S BCLK breakout | ESP32-S3 `GPIO5` |
| 8 | `N.C` / `I2S_DATA` | Standard modified TEF6686 I2S DATA breakout | ESP32-S3 `GPIO6` |
| 9 | `SDA` | I2C data | ESP32-S3 `GPIO8`, pulled up to 3.3V |
| 10 | `SCL` | I2C clock | ESP32-S3 `GPIO9`, pulled up to 3.3V |
| 11 | `N.C` | No connect | Leave floating |
| 12 | `N.C` | No connect | Leave floating |
| 13 | `GPIO0` | Module GPIO0 | Leave floating when unused |
| 14 | `GPIO1` | Module GPIO1 | Leave floating when unused |
| 15 | `GND` | Ground | Common ground with ESP32-S3 / ADC |
| 16 | `R_OUT` | AM/FM right analog audio output | Downstream right audio input |
| 17 | `L_OUT` | AM/FM left analog audio output | Downstream left audio input |
| 18 | `GND` | Ground | Common ground with ESP32-S3 / ADC |
| 19 | `VCC_5V` | Module 5V power | `5V/VBUS/VIN` |

XF `TDQ-230V-186(R)` 10-pin TEF6686 module reference:

![XF TDQ-230V-186(R) 10-pin TEF6686 module](docs/assets/xf-tdq-230v-186r-10pin-module.png)

Viewed from the PCB back-side silkscreen of the XF `TDQ-230V-186(R)` 10-pin TEF6686 module, with the pin row at the bottom, the order from left to right is:

| Order | Marking | Function | Default connection |
| ----- | ------- | -------- | ------------------ |
| 1 | `L` | Left analog audio output | Downstream left audio input |
| 2 | `R` | Right analog audio output | Downstream right audio input |
| 3 | `GND` | Ground | Common ground with ESP32-S3 / ADC |
| 4 | `5V` | Module power | `5V/VBUS/VIN` |
| 5 | `NC` | No connect | Leave floating |
| 6 | `SDA` | I2C data | ESP32-S3 `GPIO8`, pulled up to 3.3V |
| 7 | `SCL` | I2C clock | ESP32-S3 `GPIO9`, pulled up to 3.3V |
| 8 | `EN` | Enable pin | Keep the module default unless the hardware requires explicit enable control |
| 9 | `GND` | Ground | Common ground with ESP32-S3 / ADC |
| 10 | `ANT` | Antenna input | FM/AM antenna |

The default firmware profile uses TEF6686 digital I2S as the ESP32-S3 audio input. TEF6686 drives BCLK/WS, ESP32-S3 receives I2S as slave, and the effective USB/I2S format is `48000 Hz`, `16-bit stereo`.

If the module does not expose TEF6686 digital I2S, use the `tef-analog-adc` audio profile instead: TEF6686 `LCH/RCH` analog output goes into an external I2S ADC such as `PCM1808`, then the ADC data output goes to ESP32-S3 I2S. That profile sets ESP32-S3 as I2S master, reads `48000 Hz`, `32-bit stereo` from I2S, exposes `48000 Hz`, `16-bit stereo` over USB UAC, and outputs MCLK to the external I2S source. USB output gain is controlled at runtime by the Web UI UAC digital gain setting.

The common purple PCM1808 board needs both `5V` analog supply and `3.3V` digital supply. Supplying only `3.3V` can make the ADC unstable or degrade analog performance.

TEF6686 digital I2S output is controlled separately by `CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT` and is enabled by default. This means the firmware can configure TEF6686 digital I2S output while still using the external ADC / PCM1808 profile for USB audio capture, if the board exposes both analog L/R and TEF6686 I2S pins.

The firmware can store the ESP32-S3 audio input profile in NVS. Use the USB CDC `AS,<profile>` management command before the XDR-GTK `x` handshake, then reboot for the new USB audio descriptor and I2S role to take effect. If no audio profile is saved in NVS, the firmware uses `tef-digital-i2s`.

### External Components

- **I2C pull-up resistors**: 4.7kΩ on both SDA and SCL to 3V3 (only if not already present)

I2C bus needs pull-up resistors, but only one set total — not one per device. Most TEF6686 modules and ESP32-S3 DevKits may or may not have them onboard. Check with a multimeter in resistance mode: measure between SDA/SCL and VCC on each module. If either side reads ~4.7kΩ, the pull-ups are already present and no external resistors are needed. On 5V-powered modules, verify that SDA/SCL are not pulled up to 5V before connecting them to ESP32-S3 GPIOs.

For 3.3V TEF6686 modules, the ESP32-S3 DevKit onboard 3V3 output can power the module directly. For modules labeled `B+5V`, such as the 高信昌 10-pin metal-can module above, power the module from the DevKit 5V/VBUS/VIN pin instead.

Some ESP32-S3 modules expose USB 5V to the 5V output pin only after shorting the onboard `IN` and `OUT` pads. If you make that short, the device must be powered only from the ESP32-S3 USB port. Do not also feed 5V/VIN/B+5V from another power supply, tuner board, USB adapter, or external regulator, because that creates a back-power path between supplies.

## Build

Build the default TEF6686 digital I2S image for hardware that exposes TEF6686 I2S pins with:

```bash
idf.py set-target esp32s3
scripts/build_firmware.sh
```

That command builds one image with these factory-default parameters:

| Setting                                    | Value                                         |
| ------------------------------------------ | --------------------------------------------- |
| Default audio profile                      | `tef-digital-i2s` when no NVS override exists |
| Factory-default crystal                    | `4 MHz`                                       |
| `CONFIG_AUDIO_SOURCE_*`                    | `CONFIG_AUDIO_SOURCE_TEF6686_I2S=y`           |
| `CONFIG_TEF6686_ENABLE_DIGITAL_I2S_OUTPUT` | `y`                                           |
| `CONFIG_TEF_XTAL_TYPE`                     | `0` (`4 MHz`)                                 |
| `CONFIG_TEF_CHIP_VERSION`                  | `0` (auto-detect)                             |

The output directory is `output/N16R8/`. TEF crystal values are selected at runtime from NVS, so they do not require separate release images.

### Profile Selection

Use build profiles for release and hardware-specific binaries. Audio is no longer a firmware artifact variant: at runtime, the active audio profile is loaded from NVS before USB is installed; when the saved key is absent or invalid, the firmware falls back to `tef-digital-i2s`. Changing the saved audio profile requires a reboot because the USB UAC descriptor and I2S role are fixed for each boot. TEF6686 digital I2S output is a separate startup setting and can stay enabled for both audio profiles.

| Audio profile     | ESP32-S3 I2S input path                               |
| ----------------- | ----------------------------------------------------- |
| `tef-analog-adc`  | TEF6686 analog output -> external ADC -> ESP32-S3 I2S |
| `tef-digital-i2s` | TEF6686 digital I2S -> ESP32-S3 I2S                   |

The TEF crystal value is no longer a required release artifact variant. `CONFIG_TEF_XTAL_TYPE` is the factory default used when no NVS value is saved. The active crystal can be changed from the Web Admin settings page or through USB CDC before the XDR-GTK handshake:

```text
TI
TS,<0|1|2|3>
TS,
```

`TS,` clears the saved value and returns the next boot to the compiled default.

#### Board profile (`--board`)

The `--board` flag selects the ESP32-S3 module model, which sets the flash size and partition table (both supported modules use 8 MB octal PSRAM). The model is always appended to artifact names (e.g. `..._N16R8_app.bin`) so each build target is easy to tell apart. The default is `N16R8`.

| `--board`         | Flash | PSRAM      | Partition table | Typical module              |
| ----------------- | ----- | ---------- | --------------- | --------------------------- |
| `N16R8` (default) | 16 MB | 8 MB octal | 16 MB dual OTA  | ESP32-S3-WROOM-1 N16R8 etc. |
| `N8R8`            | 8 MB  | 8 MB octal | 8 MB dual OTA   | N8R8 module                 |

```bash
# N16R8 (default; --board can be omitted)
scripts/build_firmware.sh
# 8 MB flash N8R8
scripts/build_firmware.sh --board N8R8
```

The script writes artifacts under `output/<board>/`, using names such as:

```text
esp32s3-N16R8-tef6686_v0.1.0_app.bin
esp32s3-N16R8-tef6686_v0.1.0_flash.bin
```

`*_app.bin` is the application image. `*_flash.bin` is a merged full-flash image generated from ESP-IDF flash arguments.

### Crystal Parameter

| Module crystal | Value | Notes                                                       |
| -------------- | ----- | ----------------------------------------------------------- |
| `4 MHz`        | `0`   | Default; used by the 高信昌 TEF6686 10-pin metal-can module |
| `9.216 MHz`    | `1`   | Used by some TEF6686 modules                                |
| `12 MHz`       | `2`   | Used by some TEF6686 modules                                |
| `55 MHz`       | `3`   | External high-frequency reference clock setup               |

The firmware configures the TEF6686 reference clock during TEF initialization. It first reads the saved NVS value, then falls back to `CONFIG_TEF_XTAL_TYPE` when no saved value exists. This value must match the tuner module hardware. If it is wrong, I2C may still respond, but tuning, signal quality, and scan results can be invalid.

If you do not use the Web Admin or CDC command, the compiled default can still be set through `menuconfig` or directly in `sdkconfig`:

```ini
CONFIG_TEF_XTAL_TYPE=0
```

To make a fresh checkout or CI build use a specific crystal by default, put the same line in `sdkconfig.defaults`. If `sdkconfig` already exists, changing `sdkconfig.defaults` requires regenerating configuration, or updating `sdkconfig` as well.

For manual development builds, `menuconfig` is still available:

```bash
idf.py menuconfig
# Component config -> TEF6686 Configuration -> Crystal type
# Component config -> Audio Configuration -> Enable TEF6686 digital I2S output
idf.py build
```

### Flash and Verify

For development, flash the profile build directory:

```bash
idf.py -B build/N16R8 flash
idf.py -B build/N16R8 monitor
```

For a generated full-flash image, write it at offset `0x0`:

```bash
esptool.py --chip esp32s3 write_flash 0x0 output/N16R8/*_flash.bin
```

After flashing, verify the built firmware parameters through the host tool:

```bash
python3 host/tef_control.py --version-info
```

`xtal=0` in the output means the current boot is using `4 MHz`. `chip=102` or `chip=205` shows the patch version actually selected at runtime.

## GitHub Automation

This repository includes GitHub Actions workflows under `.github/workflows/`:

- `ci.yml`
  Builds the ESP32-S3 firmware on every push and pull request, then uploads build artifacts.
- `release.yml`
  Builds release firmware on tags matching `v*`, packages binaries, and publishes GitHub Release assets.

Build artifacts produced by CI include:

- `esp32s3-<board>-tef6686_<version>_app.bin`
- `esp32s3-<board>-tef6686_<version>_flash.bin`
- `<board>_MANIFEST.txt`
- `SHA256SUMS.txt`

Recommended release flow:

1. Push changes to a branch and let `ci.yml` validate the build.
2. Create and push a version tag such as `v0.1.0`.
3. Let `release.yml` generate the release binaries and publish the GitHub Release automatically.

## USB Interfaces

The firmware is intended to enumerate as a composite USB device with:

- `CDC ACM`
  Control, status, and command channel, shown as `TEF668X Serial`
- `UAC`
  Audio input device on the host, shown as `TEF668X Audio`

The default USB product string is `TEF668X Headless USB Tuner`, and the default USB ID is `1209:6687`. These identifiers are defined in [main/usb_descriptors.h](main/usb_descriptors.h).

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

- `T<freq>` — tune (kHz; FM if 64000–108000, AM if 144–27000)
- `M0` / `M1` — band switch (FM / last AM)
- `C1` / `C2` — seek up / seek down (`C0` is auto-pushed on completion)
- `B0/1/2` — auto-stereo / forced-mono / MPX
- `D0/1/2` — de-emphasis 50µs / 75µs / off
- `F<idx>` — FM filter index
- `G<eq><ims>` — EQ + iMS flags (two digits, 0/1 each; 1 = enabled)
- `W<hz>` — FM bandwidth in Hz (0 = auto)
- `Q<db>` — squelch in dB (`0` / `-1` = off, `>0` = threshold)
- `Y<0-100>` — volume percent (0 = mute)
- `A<0-3>` — AGC index
- `V<0-36>` — antenna alignment/attenuation in dB, rounded to 6 dB steps
- `Z<0-3>` — antenna select
- `H/J/K/I` — auto-squelch / DX-scan / scan-hold / scan-sensitivity
- `Sa/Sb/Sc/Sf/Sw/S` — scanner range setup + start (results pushed as `U` frames)
- `x` — re-send `OK`, tune state (`T`), and output mode (`B`)
- `X` — disconnect

The firmware pushes status at ~15 Hz:

- `S<stereo><level>,<wam>,<usn>,<bw>` — live signal frame
- `P<PI>` — RDS PI (hex) on change
- `R<BBBB><CCCC><DDDD><EE>` — RDS group blocks B/C/D + packed error bits

Reference implementation: [main/xdr_core.c](main/xdr_core.c).

## Wi-Fi & Web Status

The firmware starts a Wi-Fi access point by default (`TEF6686-XXXX`, IP `192.168.4.1`). Open the IP in a browser for the local status and settings page.

First use:

1. Power on the device and wait for the Wi-Fi AP named `TEF6686-XXXX` to appear. `XXXX` is derived from the device MAC address, for example `TEF6686-0D19`.
2. Connect your phone or computer to that AP.
3. Open `http://192.168.4.1` in a browser.
4. Log in with the default Web admin password `tef6686`, then configure your router Wi-Fi SSID and password from the Settings page.
5. After STA validation succeeds, the device saves the credentials and switches to STA mode. The `TEF6686-XXXX` AP may disappear; use the new LAN IP shown by the page or the USB CDC `WI` command.

Tuner status APIs remain available without login. System/runtime details, OTA upgrade, settings writes, and Wi-Fi writes require the local Web admin password. The factory default Web admin password is `tef6686`; change it from the System / Security page after first login. This password protects local management actions only and is not a substitute for network-level security. USB CDC can reset the Web admin password back to the firmware default.

Wi-Fi STA credentials can be configured from the Web UI after Web admin login. The firmware validates candidate credentials in APSTA mode before saving them to NVS; if validation fails, the AP recovery path remains available. The same operations are also available through USB CDC management commands. These commands are firmware extensions, not XDR-GTK commands. They are accepted only before the `x` XDR-GTK handshake. After a client enters an XDR session, all command lines go to the XDR core, so normal XDR `W<hz>` bandwidth commands are never intercepted by Wi-Fi management.

Use `WE` over USB CDC before the XDR handshake to choose one Wi-Fi power state: `WE,0` persists Wi-Fi radio-off mode, stops the embedded Web server, and keeps USB CDC/UAC plus TEF control running; `WE,1` enables normal low-latency Wi-Fi/Web; `WE,2` enables Wi-Fi modem sleep so Web/TCP stays reachable while STA mode can sleep between traffic bursts. Use `WE,1` or `WM,AP`/`WM,APSTA` to leave radio-off mode.

| Command                                | Description                                                                              |
| -------------------------------------- | ---------------------------------------------------------------------------------------- |
| `VI`                                   | Query firmware version, git build, board profile, chip, flash, PSRAM, crystal, TEF patch |
| `WI`                                   | Query Wi-Fi mode, enabled state, connection state, saved-state flag, IP, and AP SSID     |
| `WE,<0\|1\|2>`                         | Save and apply Wi-Fi power state: `0` radio off, `1` normal, `2` Web-reachable modem sleep |
| `WM,<AP\|APSTA>`                       | Save and switch the Wi-Fi operating mode; also re-enables Wi-Fi                          |
| `WF,<ssid>,<password>`                 | Set and validate STA credentials, then save them to NVS                                  |
| `WC`                                   | Clear saved STA credentials and return to AP mode                                        |
| `AI`                                   | Query active audio profile, sample rate, bit depth, I2S role, and MCLK GPIO              |
| `AS,<tef-digital-i2s\|tef-analog-adc>` | Save the audio input profile to NVS; reboot is required before it becomes active         |
| `AS,`                                  | Clear the saved audio input profile; reboot to use the default `tef-digital-i2s` profile |
| `SI`                                   | Query persisted app-level tuner/device settings summary                                  |
| `SR`                                   | Reset app-level tuner/device settings to firmware defaults                               |
| `PI`                                   | Query Web admin password state without returning the password                            |
| `PR`                                   | Reset the Web admin password to the firmware default by deleting only auth keys          |

### REST API

| Endpoint             | Method | Description                                                                                                                                                                                      |
| -------------------- | ------ | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| `/`                  | GET    | Tuner status and local settings page                                                                                                                                                             |
| `/system`            | GET    | System status, security, and OTA page; Web Admin login required in the page before details are shown                                                                                             |
| `/api/wifi`          | GET    | Wi-Fi status                                                                                                                                                                                     |
| `/api/wifi`          | POST   | Set or clear Wi-Fi STA credentials; requires `Authorization: Bearer <token>`                                                                                                                     |
| `/api/system`        | GET    | System and runtime status; requires `Authorization: Bearer <token>`                                                                                                                              |
| `/api/state`         | GET    | Aggregated tuner status, signal quality, and RDS for the embedded page                                                                                                                           |
| `/api/tuner-settings`  | GET    | Current tuner settings                                                                                                                                                                         |
| `/api/tuner-settings`  | POST   | Update tuner settings; requires `Authorization: Bearer <token>`                                                                                                                                |
| `/api/device-settings` | GET    | Current device-side settings such as antenna routing                                                                                                                                           |
| `/api/device-settings` | POST   | Update device-side settings; requires `Authorization: Bearer <token>`                                                                                                                         |
| `/api/audio-profile` | POST   | Save audio input profile; requires auth and reboot                                                                                                                                               |
| `/api/ota`           | POST   | Upload an OTA app image (`*_app.bin` or a raw app image), write it to the next OTA slot, and set it as the next boot partition; requires auth; do not upload the merged full-flash `*_flash.bin` |
| `/api/reboot`        | POST   | Reboot the device; requires auth                                                                                                                                                                 |
| `/api/auth/status`   | GET    | Web admin password state                                                                                                                                                                         |
| `/api/auth/login`    | POST   | Create a RAM-only Web admin session token                                                                                                                                                        |
| `/api/auth/password` | POST   | Change Web admin password; requires auth                                                                                                                                                         |
| `/api/version`       | GET    | Firmware version metadata                                                                                                                                                                        |

## Host CLI

A Python CLI is available at [host/tef_control.py](host/tef_control.py). It separates this firmware's pre-handshake CDC management commands from XDR-GTK tuner control.

Install dependency:

```bash
pip install pyserial
```

List serial ports:

```bash
python host/tef_control.py --list-ports
```

CDC management mode is the default and does not send the XDR `x` handshake:

```bash
python host/tef_control.py
python host/tef_control.py /dev/ttyACM0 --cdc
python host/tef_control.py /dev/ttyACM0 --mgmt-command 'WF,ssid,password'
python host/tef_control.py /dev/ttyACM0 --reset-config
```

XDR-GTK tuner mode sends the `x` handshake and is intended for tuner control:

```bash
python host/tef_control.py --xdr
python host/tef_control.py /dev/ttyACM0 --xdr
python host/tef_control.py --scan-fm
```

## Design Notes

Project design notes and implementation guidance are collected in:

- [docs/项目设计.md](docs/项目设计.md)

That document also points to the local reference projects under `.local/`.

## Notes

- This repository prioritizes a headless user path over UI features.
- Reference projects were used for TEF patch data, tuner behavior, and overall headless product direction.
- USB and ESP32-S3 device behavior should be validated against official Espressif documentation when implementation details differ from community projects.
