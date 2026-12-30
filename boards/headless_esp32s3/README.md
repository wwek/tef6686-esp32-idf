# `headless_esp32s3` — ESP32-S3 Headless Tuner Board

> **Status**: **Experimental / Verification** — primary headless target for USB-C composite CDC + UAC audio and network tuner deployments (hardware-tested with **NXP TEF6686**; `TEF6687/6688/6689` are register-compatible in theory but untested on hardware).

## Overview

`headless_esp32s3` pairs an **ESP32-S3 (`N16R8` 16MB Flash or `N8R8` 8MB Flash, 8MB Octal PSRAM)** with an **NXP TEF6686** tuner module (`CONFIG_TEF_UI_ENABLED=n`, zero local display/input object files compiled).

Default architecture (`BOARD_HAS_I2S_AUDIO=1`, reported via `@CAP` as `i2s=1`):
- **TEF6686 native digital I2S audio** -> ESP32-S3 **USB-C composite CDC (XDR-GTK + V3 `@`) + UAC 48 kHz 16-bit stereo audio**
- Wi-Fi responsive Web UI, REST API, **XDR-GTK TCP (`:7373`)**, BLE SPP
- Network audio streaming (**WebSocket / RTP / RTSP**)

## Default Pinout (ESP32-S3)

| Function | ESP32-S3 GPIO | Target / Notes |
| --- | --- | --- |
| I2C SDA / SCL | `GPIO 8` / `GPIO 9` | TEF6686 `SDA` / `SCL` (4.7 kΩ pull-up to 3.3 V) |
| I2S WS / BCLK / DATA | `GPIO 4` / `GPIO 5` / `GPIO 6` | TEF6686 digital I2S audio input (TEF6686 master -> ESP32-S3 slave) |
| Native USB D- / D+ | `GPIO 19` / `GPIO 20` | USB-C composite CDC + UAC |

## Module Pinout & Bench Wiring Reference

### TEF6686HN QFN32 Pinout (I2C / I2S / Analog DAC)

![TEF6686HN QFN32 Pinout](../../docs/assets/tef6686-pin.png)

### Common TEF6686 Modules & ESP32-S3 Bench Wiring

- **19-pin module (with digital I2S breakout, e.g. XF TDQ-230V-86R)**:

![XF TDQ-230V-86R 19-pin Module](../../docs/assets/xf-tdq-230v-86r-19pin-module.png)

- **ESP32-S3-N16R8 + bare TEF6686 perfboard wiring example**:

![ESP32-S3 and TEF6686 Perfboard Wiring Reference](../../docs/assets/gaoxinchang-tef6686-esp32s3-wiring.jpg)

## Optional External Analog ADC (`tef-analog-adc`, Secondary Fallback)

> Building with a bare 10-pin TEF6686 module that exposes **analog L/R only** (no digital I2S breakout pins)? Use an external **PCM1808** I2S ADC board and follow the full bilingual guide: [docs/DIY_ANALOG_ADC.md](../../docs/DIY_ANALOG_ADC.md) ([中文指南](../../docs/DIY_ANALOG_ADC.zh.md)).
>
> Note: The wiring diagram below illustrates the signal topology (`TEF analog L/R -> 3.5 mm -> PCM1808 -> ESP32-S3 I2S`); follow the firmware GPIO table in [docs/DIY_ANALOG_ADC.md](../../docs/DIY_ANALOG_ADC.md) (`WS=GPIO4`, `BCLK=GPIO5`, `DATA=GPIO6`, `MCLK=GPIO7`).

![PCM1808 to ESP32-S3 Wiring Reference](../../docs/assets/pcm1808-esp32s3-wiring-reference.png)

## Build & Flash

```bash
# 16MB N16R8 (default)
./scripts/build_board.sh headless_esp32s3

# 8MB N8R8
./scripts/build_board.sh headless_esp32s3 --flash8m

# Direct idf.py build & flash
idf.py -DBOARD=headless_esp32s3 -B build/headless_esp32s3 -DSDKCONFIG=sdkconfig.headless_esp32s3 build flash
```

## Related Hardware Docs

- [External PCM1808 Analog ADC DIY Guide](../../docs/DIY_ANALOG_ADC.md) ([中文](../../docs/DIY_ANALOG_ADC.zh.md))
- [Audio Streaming Design](../../docs/audio-streaming-design.md)
