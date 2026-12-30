# `headless_esp32s3` — ESP32-S3 Headless Tuner Board

> **Status**: **Experimental / Verification** — primary headless target for USB-C composite CDC + UAC audio and network tuner deployments.

## Overview

`headless_esp32s3` pairs an **ESP32-S3 (`N16R8` 16MB Flash or `N8R8` 8MB Flash, 8MB Octal PSRAM)** with an NXP TEF668x tuner module (`CONFIG_TEF_UI_ENABLED=n`, zero local display/input object files compiled).

Default architecture:
- **TEF668x native digital I2S audio** -> ESP32-S3 **USB-C composite CDC (XDR-GTK + V3 `@`) + UAC 48 kHz 16-bit stereo audio**
- Wi-Fi responsive Web UI, REST API, **XDR-GTK TCP (`:7373`)**, BLE SPP
- Network audio streaming (**WebSocket / RTP / RTSP**)

## Default Pinout (ESP32-S3)

| Function | ESP32-S3 GPIO | Target / Notes |
| --- | --- | --- |
| I2C SDA / SCL | `GPIO 8` / `GPIO 9` | TEF668x `SDA` / `SCL` (4.7 kΩ pull-up to 3.3 V) |
| I2S WS / BCLK / DATA | `GPIO 4` / `GPIO 5` / `GPIO 6` | TEF668x digital I2S audio input (TEF668x master -> ESP32-S3 slave) |
| Native USB D- / D+ | `GPIO 19` / `GPIO 20` | USB-C composite CDC + UAC |

> Building with a bare TEF668x module that has no digital I2S breakout pins? See the standalone external PCM1808 analog ADC DIY guide: [docs/DIY_ANALOG_ADC.md](../../docs/DIY_ANALOG_ADC.md) ([中文指南](../../docs/DIY_ANALOG_ADC.zh.md)).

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
- [Module Interface](../../docs/module-interface.md)
- [Audio Streaming Design](../../docs/audio-streaming-design.md)
- [Carrier PCB Reference](../../hardware/pcb/tef-headless-tuner-carrier/README.md)
