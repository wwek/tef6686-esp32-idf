# `display_esp32s3` — ESP32-S3 All-in-One Display + USB/I2S Tuner Board

**English** | [简体中文](README.zh.md)

> **Status: Experimental / Untested on physical hardware.**
> This board profile builds cleanly under ESP-IDF v5.3.1 (`esp32s3`) with verified zero-conflict GPIO assignments and host unit tests, but **has not yet been verified on physical hardware**. Double-check your display voltage/pinout and power rails before powering on.

## Hardware Positioning

`display_esp32s3` targets an **ESP32-S3 N16R8** (16 MB Flash + 8 MB Octal PSRAM) paired with an **NXP TEF6686** tuner module, a **320×240 SPI TFT** (ST7789 default, switchable to ILI9341), an **EC11 rotary encoder + 6 tactile buttons**, and **100% pin-compatible I2S + I2C + Native USB-C** with [`headless_esp32s3`](../headless_esp32s3/README.md):

- **Full-featured dual-mode tuner**: Local 320×240 instrument UI **and** full headless capabilities simultaneously (USB-C composite CDC XDR-GTK + UAC 48 kHz 16-bit stereo audio, Wi-Fi Web UI / IQ Waterfall / WebSocket / RTP / RTSP, XDR-TCP `:7373`, BLE SPP).
- **16 MB Flash partition table** (`boards/display_esp32s3/partitions.csv`): Dual 4 MiB OTA slots (`ota_0` / `ota_1`), NVS/otadata/phy_init/coredump aligned with `headless_esp32s3`, plus a **1 MiB LittleFS `storage` partition** for EiBi schedules and DX Logbook.
- **Zero-conflict N16R8 pinout**: Strictly avoids Octal Flash/PSRAM (`GPIO 26–37`), UART0 (`GPIO 43/44`), and boot/VDD_SPI strapping pins (`GPIO 0/45/46`).

## Complete GPIO Wiring Table (ESP32-S3 N16R8)

### 1. I2S Digital Audio (`headless_esp32s3` Compatible)

| Function | ESP32-S3 GPIO | Target Module Pin | Notes & Pitfalls |
| --- | --- | --- | --- |
| I2S WS (LRCLK) | `GPIO 4` | TEF6686 `I2S_WS` (or PCM1808 `LRCK`) | Default: TEF6686 master -> ESP32-S3 slave (`48 kHz / 16-bit`) |
| I2S BCLK (SCK) | `GPIO 5` | TEF6686 `I2S_BCLK` (or PCM1808 `BCK`) | Keep leads short; avoid parallel routing next to RF antenna |
| I2S DATA (DIN) | `GPIO 6` | TEF6686 `I2S_SDO` (or PCM1808 `DOUT`) | Digital audio input to ESP32-S3 |
| I2S MCLK *(Optional)* | `GPIO 7` | External ADC `SCKI` (e.g. PCM1808) | Active only in `AUDIO_SOURCE_EXTERNAL_I2S` mode; leave unconnected for native TEF6686 I2S |

### 2. Shared I2C Bus (TEF6686 + Optional RTC / PCA9555)

| Function | ESP32-S3 GPIO | Target Module Pin | Notes & Pitfalls |
| --- | --- | --- | --- |
| I2C SDA | `GPIO 8` | TEF6686 `SDA` (+ optional RTC/PCA9555 `SDA`) | 400 kHz bus; requires 4.7 kΩ pull-up to 3.3 V |
| I2C SCL | `GPIO 9` | TEF6686 `SCL` (+ optional RTC/PCA9555 `SCL`) | Auto-probes `PCF8563@0x51`, `DS3231@0x68`, `RX8010SJ@0x32` at boot (`CONFIG_TEF_RTC_AUTODETECT=y`); degrades cleanly to `None` if unpopulated |

### 3. Native USB-C OTG (CDC + UAC Audio)

| Function | ESP32-S3 GPIO | Target Module Pin | Notes & Pitfalls |
| --- | --- | --- | --- |
| USB D- | `GPIO 19` | USB-C `D-` | Native USB OTG (TinyUSB composite CDC + UAC) |
| USB D+ | `GPIO 20` | USB-C `D+` | Use UART0 (`GPIO 43/44`) or hold `BOOT` (`GPIO 0`) for flashing/serial console |

### 4. 320×240 SPI TFT (`SPI2_HOST` / FSPI, ST7789 Default / ILI9341 Optional)

| Function | ESP32-S3 GPIO | Target Module Pin | Notes & Pitfalls |
| --- | --- | --- | --- |
| TFT CS | `GPIO 10` | LCD `CS` | Native FSPI `FSPICS0` IOMUX pin |
| TFT MOSI | `GPIO 11` | LCD `SDA` / `SDI` / `MOSI` | Native FSPI `FSPID` IOMUX pin (20 MHz default) |
| TFT SCLK | `GPIO 12` | LCD `SCL` / `SCK` | Native FSPI `FSPICLK` IOMUX pin |
| TFT DC | `GPIO 13` | LCD `DC` / `RS` / `A0` | Data/Command select |
| TFT RST | `GPIO 14` | LCD `RES` / `RST` | Hardware reset output (set `-1` in Kconfig if tied to `EN`) |
| TFT Backlight (PWM) | `GPIO 21` | LCD `BLK` / `LED` (via transistor/MOSFET) | LEDC 5 kHz 10-bit PWM; **do not** drive high-current LED backlight directly from GPIO |

### 5. EC11 Rotary Encoder, Buttons & Amp Mute

| Function | ESP32-S3 GPIO | Target Module Pin | Notes & Pitfalls |
| --- | --- | --- | --- |
| Rotary A | `GPIO 15` | EC11 `A` (GND on common `C`) | IRAM ISR, internal pull-up; `GPIO 15/16` are XTAL_32K pins (safe on standard N16R8 boards without 32.768 kHz crystal) |
| Rotary B | `GPIO 16` | EC11 `B` (GND on common `C`) | Add 100 nF RC debounce caps if encoder bounces heavily |
| Rotary Push (`ROT_SW`) | `GPIO 17` | EC11 `SW` -> GND | Active-low, internal pull-up |
| `BTN_BAND` | `GPIO 1` | Tactile switch -> GND | Active-low, internal pull-up |
| `BTN_MODE` | `GPIO 2` | Tactile switch -> GND | Active-low, internal pull-up |
| `BTN_BW` | `GPIO 38` | Tactile switch -> GND | **Caveat**: Some older DevKitC-1 **v1.0** boards wire the onboard WS2812 RGB LED to `GPIO 38` (v1.1 moved it to `GPIO 48`); check/remove RGB jumper if needed |
| `BTN_MENU / BACK` | `GPIO 39` | Tactile switch -> GND | **JTAG pin (`MTCK`)** — see ESP32-S3 GPIO caveats below |
| `BTN_VOL_DOWN` | `GPIO 40` | Tactile switch -> GND | **JTAG pin (`MTDO`)** — see ESP32-S3 GPIO caveats below |
| `BTN_VOL_UP` | `GPIO 41` | Tactile switch -> GND | **JTAG pin (`MTDI`)** — see ESP32-S3 GPIO caveats below |
| `MUTE_CTRL` | `GPIO 42` | Audio amp `MUTE` / `SD` pin | **JTAG pin (`MTMS`)**; High = Active/Unmuted, Low = Muted. Add a 10 kΩ pull-down on the amp mute line to avoid power-on pop |

### Reserved / Avoided Pins (ESP32-S3 N16R8)

| GPIO Range | Reason Reserved |
| --- | --- |
| `GPIO 0`, `GPIO 45`, `GPIO 46` | Boot / `VDD_SPI` / ROM log strapping pins (avoided) |
| `GPIO 26–37` | **Octal Flash & Octal PSRAM** on N16R8 — **never connect external signals** |
| `GPIO 43`, `GPIO 44` | UART0 TXD / RXD debug log & serial flashing |
| `GPIO 48` | Onboard WS2812 RGB LED on DevKitC-1 v1.1 (avoided) |
| `GPIO 3`, `GPIO 18`, `GPIO 47` | Spare GPIOs (e.g. `GPIO 3` is `ADC1_CH2` if you later add a battery divider via `CONFIG_TEF_UI_BAT_ADC_PIN`, keeping in mind `GPIO 3` is also the JTAG signal source strapping pin) |

> **Notes on `GPIO 38 / 39 / 40 / 41 / 42` (JTAG & Board Revision Caveats)**:
> 1. `GPIO 39–42` (`MTCK`, `MTDO`, `MTDI`, `MTMS`) are ESP32-S3 external JTAG pins. By default (with eFuse `DIS_USB_JTAG=0`), ESP32-S3 routes JTAG to USB Serial/JTAG, so `GPIO 39–42` work normally as plain GPIOs once configured by `gpio_config()`. However, you **cannot** attach an external JTAG adapter (e.g. ESP-Prog) while these buttons/mute lines are connected.
> 2. Because active-low buttons are open at power-on (and `MUTE_CTRL` should have a 10 kΩ pull-down), they do not interfere with normal boot strapping.
> 3. On DevKitC-1 **v1.0**, `GPIO 38` drives the onboard RGB LED; verify your DevKitC revision before soldering `BTN_BW`.

## Local Controls

| Control | Short Press / Turn | Long Press (>= 650 ms) |
| --- | --- | --- |
| **EC11 Rotary Turn** | Tune frequency (1x/2x/5x accel), adjust VOL/SQL in quick mode, or scroll lists/menus | — |
| **Rotary Push (`ROT_SW`)** | Cycle tuning step / Confirm selection | Toggle Mute (TEF + `MUTE_CTRL` GPIO 42) |
| **`BTN_BAND` (`GPIO 1`)** | Cycle band (`FM -> LW -> MW -> SW`) / Rescan in Spectrum | Auto Seek Up (press again to abort) |
| **`BTN_MODE` (`GPIO 2`)** | Cycle view (`Main -> Presets -> Spectrum -> Main`) | Open / Close Settings Menu |
| **`BTN_BW` (`GPIO 38`)** | Cycle IF bandwidth | Toggle Quick Volume Mode (or clear preset in Presets view) |
| **`BTN_MENU/BACK` (`GPIO 39`)** | Main view: Open Settings Menu; Sub-views: Back | Toggle Settings Menu |
| **`BTN_VOL_DOWN` (`GPIO 40`)** | Volume `-5%` | Volume `-15%` |
| **`BTN_VOL_UP` (`GPIO 41`)** | Volume `+5%` | Volume `+15%` |
| **Combos** | Hold `BAND + MODE` (1.5 s): Key Lock toggle; Hold `BW + BAND` (0.4 s): FM MPX Spectrum toggle | — |

## Switching Display Driver: ST7789 (Default) vs ILI9341

Both drivers share the exact same SPI pins (`CS=10`, `MOSI=11`, `SCLK=12`, `DC=13`, `RST=14`, `BL=21`) and `MUTE_CTRL=42`, selected at build time via `CONFIG_TEF_UI_PANEL_ST7789`:

- **ST7789 320×240 (default)**: `CONFIG_TEF_UI_PANEL_ST7789=y`, `CONFIG_TEF_UI_TFT_INVERT=y` (standard for IPS ST7789 glass; set `CONFIG_TEF_UI_TFT_INVERT=n` if colors appear inverted).
- **ILI9341 320×240**: Disable `CONFIG_TEF_UI_PANEL_ST7789` (and set `CONFIG_TEF_UI_TFT_INVERT=n` for standard non-inverted ILI9341 panels):

```bash
# Option A: interactive menuconfig
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 menuconfig
# -> Board Configuration -> [ ] Use ST7789 320x240 display driver instead of ILI9341
# -> Board Configuration -> Local TFT UI & Input Pins -> [ ] Invert TFT display colors

# Option B: build with an overlay defaults file
printf "CONFIG_TEF_UI_PANEL_ST7789=n\nCONFIG_TEF_UI_TFT_INVERT=n\n" > /tmp/display_s3_ili9341.defaults
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3_ili9341 \
  -DSDKCONFIG=sdkconfig.display_esp32s3_ili9341 \
  -DSDKCONFIG_DEFAULTS="boards/display_esp32s3/sdkconfig.defaults;/tmp/display_s3_ili9341.defaults" \
  build
```

## Build & Flash

```bash
# Activate ESP-IDF v5.3.1 first
source ~/esp/esp-idf-v5.3.1/export.sh

# One-line build (produces output/display_esp32s3/*_app.bin and merged *_flash.bin)
./scripts/build_board.sh display_esp32s3

# Or direct idf.py build & flash
idf.py -DBOARD=display_esp32s3 -B build/display_esp32s3 -DSDKCONFIG=sdkconfig.display_esp32s3 build flash monitor
```
