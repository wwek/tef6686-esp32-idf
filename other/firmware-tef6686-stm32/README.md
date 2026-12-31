# STM32F072C8T6 + TEF6686 v3.0.0 SSB / CW / SAM / NFM / AIR / IQ Firmware

English | [简体中文](./README.zh.md)

Standalone **STM32F072C8T6** (Cortex-M0, 64 KB Flash, 16 KB RAM) + **NXP TEF6686** receiver firmware. This is the single canonical non-ESP32 firmware directory under `other/` (legacy AVR Arduino Nano sketches have been retired and remain accessible in Git history).

Adapted and maintained for `STM32F072C8T6 + TEF6686` by **wwek**, building upon [FM-DX Tuner](https://github.com/kkonradpl/FM-DX-Tuner) (GPL-3.0, Konrad Kosmatka), [PE5PVB/TEF6686_ESP32 v3.0.0](https://github.com/PE5PVB/TEF6686_ESP32) (GPL-3.0), and the canonical patch tables in `components/tef6686/`.

> **Verification Posture (Early Preview / Experimental)**
> - **Verified on physical STM32F072C8T6 + TEF6686 V102 hardware (prior baseline)**: USB CDC + UAC2 (`1209:6687`) composite enumeration, 100 kHz I2C1 communication (`PB6/PB7`), TEF6686 cold-boot initialization (`x -> OK`, `det=V102`, `tef_state=0003`), `@CAP`/`@INFO`/`@DIAG`, and live FM signal/stereo telemetry.
> - **Verified via cross-build & host tests**: `auto-full` (dual V102+V205 in one 64 KB image), `auto-slim`, `v205-full`, and `v102-full` compile cleanly with zero sketch warnings well within 64 KB Flash / 16 KB RAM; 100% byte-for-byte patch parity with `components/tef6686/`, AUTO chip detection/fallback, auto-IQ routing, and real `xdr_proto.c` `@CAP`/`@INFO`/`@DIAG` host tests pass.
> - **Pending physical retest on hardware**: Dual-chip `auto-full` cold boot on V102 & V205, hardened I2S WS alignment sync under restart/recovery, `TEF_RF_SPLIT_HZ=2300000L` SW < 10 MHz SSB sideband check, UAC2 audio playback, and V205 stereo IQ (`draft=1`) silicon calibration.

---

## Directory Layout

```text
other/firmware-tef6686-stm32/
├── README.md                    # English documentation
├── README.zh.md                 # Simplified Chinese documentation
├── build.sh                     # Cross-build script (auto-full default + auto-slim + v102/v205)
├── verify_patches.py            # Canonical patch byte-parity & chunk-stream verifier
├── test_patch_stream_host.c     # Host C unit test (AUTO + V102 + V205 + real xdr_proto.c)
├── wiring-tef6686-ref.jpg       # Historical TEF6686 module pinout reference photo
└── tef6686-stm32-ssb/           # Arduino STM32duino sketch
    ├── tef6686-stm32-ssb.ino    # Main lifecycle & I2S/XDR loop
    ├── Config.h                 # Compile-time chip/feature/clock flags
    ├── hal_conf_extra.h         # Trimmed STM32 HAL module selection
    ├── tusb_config.h            # TinyUSB 0.19.0 CDC + UAC2 stereo descriptor
    └── src/                     # Bare-metal I2C1, SPI1 I2S Slave DMA, UAC2/CDC, v3.0.0 DSP & XDR/@ protocol
```

---

## Hardware Wiring (STM32F072C8T6 LQFP48)

Follow the table below and [docs/stm32-tef6686-接线参考.md](../../docs/stm32-tef6686-接线参考.md) for STM32F072C8T6 wiring:

| Bus | STM32F072C8T6 | TEF6686 | Notes |
| --- | --- | --- | --- |
| I2C1 | `PB6` (SCL), `PB7` (SDA) | SCL, SDA | AF1 Open-Drain, 100 kHz default (`TEF_I2C_CLOCK_HZ`, stable on perfboard/jumper wires) |
| I2S1 | `PA4` (WS), `PA5` (BCLK), `PA7` (SDATA) | WS, BCLK, SDATA | AF0, STM32 Slave RX, 16-bit Philips 48 kHz (TEF6686 Master; no MCLK needed) |
| USB | `PA11` (D-), `PA12` (D+) | Host PC | On-board USB connector (CDC control + UAC2 48 kHz stereo capture IN EP `0x81`) |
| Power | `5V` / `3V3` / `GND` | VCC / VDDIO / GND | Verify module silkscreen (typically 5 V main supply, 3.3 V logic IO, solid common GND) |
| Clock | 8 MHz HSE (default) | 9.216 MHz XTAL | Set `-DSTM32_USE_INTERNAL_CLOCK=1` for crystal-less F072 boards (HSI48 + USB CRS) |

> **TEF6686 module reference photo** (historical bench photo showing the TEF6686 breakout pin labels; connect the module pins to STM32F072C8T6 per the table above rather than AVR pins):
>
> ![TEF6686 module wiring reference](./wiring-tef6686-ref.jpg)

---

## Measured STM32F072C8T6 ELF Budgets

Measured with `arduino-cli` + `STMicroelectronics:stm32 2.12.0` + `xpack-arm-none-eabi-gcc 14.2.1` (`arm-none-eabi-size`, `-Os -flto`, `--warnings all` zero sketch warnings):

| Profile | Chip | Features | `text` | `data` | `bss` | Flash (`text+data` / 65,536 B) | RAM (`data+bss` / 16,384 B) |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| **`auto-full` (default)** | **AUTO (V102 + V205)** | Single universal firmware: auto-detects V102/V205 via `Get_Identification`, CDC + UAC2 48k I2S + WFM/AM/SSB/CW/SAM/NFM + AIR + 14 AM filters + Auto-IQ (V102 `real_if` / V205 `complex_iq` draft with safe `lowif12` fallback) + `S*` scan + `@DIAG` | 53,652 | 56 | 6,152 | **53,708 B (81.95%)**, free 11,828 B | **6,208 B (37.89%)**, free 10,176 B |
| **`auto-slim`** | **AUTO (V102 + V205)** | Same as `auto-full` minus AIR & `@DIAG` counters (`TEF_SLIM_BUILD=1`) | 52,044 | 56 | 6,128 | **52,100 B (79.50%)**, free 13,436 B | **6,184 B (37.74%)**, free 10,200 B |
| **`v205-full`** | V205 (F8605) | Single-chip V205 full feature set (for minimal Flash footprint) | 42,888 | 56 | 6,152 | **42,944 B (65.53%)**, free 22,592 B | **6,208 B (37.89%)**, free 10,176 B |
| **`v102-full`** | V102 (F8602) | Single-chip V102 full feature set (for minimal Flash footprint) | 43,724 | 56 | 6,152 | **43,780 B (66.80%)**, free 21,756 B | **6,208 B (37.89%)**, free 10,176 B |

> Direct inclusion of raw V102 + V205 payloads from `components/tef6686/`, a <= 49 B stack streaming block merger (`tef6686_patch_stream.c`), bare-metal I2C1, and LTO + HAL trimming fit **both** TEF6686 chip patches and the complete v3.0.0 SSB/CW/SAM/NFM/AIR/IQ DSP stack into 53.7 KB of the 64 KB Flash (~11.9 KB free). Single-chip `v102-full` / `v205-full` profiles remain available via `build.sh`.

---

## Build, Verification & DFU Flashing

```bash
# 1. Verify 100% byte-for-byte patch parity with components/tef6686/
python3 other/firmware-tef6686-stm32/verify_patches.py --verify

# 2. Run host C unit tests (AUTO dual-chip + single-chip V205/V102 + real xdr_proto.c)
cc -Wall -Wextra -Werror -O2 -DTEF_HOST_TEST=1 -DTEF_PATCH_AUTO=1 \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
  -Icomponents/tef6686 \
  other/firmware-tef6686-stm32/test_patch_stream_host.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_dsp.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/xdr_proto.c \
  -o /tmp/test_stm32_patch_auto && /tmp/test_stm32_patch_auto

# 3. Cross-compile for STM32F072C8T6 (requires TinyUSB 0.19.0 via TINYUSB_LIB or ~/Documents/Arduino/libraries/TinyUSB)
./other/firmware-tef6686-stm32/build.sh auto-full  # default; or: auto-slim / v102-full / v205-full / all

# 4. Flash via ROM DFU (hold BOOT0=1, press RESET -> USB 0483:df11; then set BOOT0=0 and RESET)
dfu-util -a 0 -s 0x08000000 -D other/firmware-tef6686-stm32/build/auto-full/tef6686-stm32-ssb.ino.bin -d 0483:df11
```

> **Windows UAC2 cache note**: This firmware exposes USB VID:PID `1209:6687` with a pure **Capture (Microphone)** 48 kHz 16-bit stereo IN endpoint (`0x81`, interface string `"TEF6686 Audio"`). If the same board previously ran `FM-DX-Tuner`, Windows may still display the cached name `"TEF668X Audio"` under Recording / Microphone devices until the device is uninstalled/re-enumerated.

---

## Control Protocol (`fm-dx-webserver` + `TEFDeck` Default)

### Standard XDR-GTK Commands (Modern `fm-dx-webserver` Semantics)

- Session: `x` (start & initialize TEF6686 -> `OK` or `E_INIT`), `X` (standby/shutdown)
- Tuning & mode: `M0` (WFM), `M1` (AM), `T<khz>` (auto-exits IQ if active; auto-selects WFM / AM / Airband)
- RF & Audio: `D<0..2>` (50us / 75us / off), `A<0..3>` (RF AGC), `V<att_db>`, `W<bw_hz>`, `Y<0..100>` (volume), `Q<val>` (squelch), `B<0..2>` (stereo / mono / MPX)
- **Standard spectrum scan (`S*`)**: `Sa<start_khz>`, `Sb<end_khz>`, `Sc<step_khz>`, `Sw<bw_hz>`, `Sz<ant>` (placeholder), `S` (single sweep), `Sm` (continuous sweep) outputting standard XDR single-line `U<f1>=<dbf1>,<f2>=<dbf2>,...\n`; any incoming command cleanly aborts the sweep and restores previous frequency/bandwidth/mute state.
- **`fm-dx-webserver` defaults**: `G<eq><ims>` (strict 2-bit `G00..G11` cEQ & iMS control), `Z<0..3>` (single-SMA antenna placeholder echo), plus diagnostic helpers `G?` (`@INFO`), `G?i` (`DI2S`), `G?s` (`DSCAN`).

### Extended `@` Commands (Aligned with `TEFDeck` & Main ESP-IDF Firmware)

| Command | Example | Response / Behavior |
| --- | --- | --- |
| `@CAP` | `@CAP` | `@CAP,chip=V102\|V205,fw=3.0.0-stm32,patch=auto,bands=fm,oirt,lw,mw,sw,air,demods=wfm,am,usb,lsb,cw,sam,nfm,iq,air=1,am_filters=14,iq=...,iq_fmt=real_if\|complex_iq,iq_max_bw=17000\|40000,iq_bw=12\|17,iq_draft=0\|1,iq_stereo_draft=0\|1,audio=uac2_48k` |
| `@INFO` | `@INFO` | `@INFO,chip=V102\|V205,fw=3.0.0-stm32,mode=wfm,freq=87500000,bw=0,patch=0,ssb_agc=slow,iq=off,iq_fmt=real_if\|complex_iq,iq_max_bw=17000\|40000,iq_bw=0,iq_draft=0\|1,stage=7,i2c_err=ok` (`patch=0` Normal, `1` AIR, `2` SSB, `4` NFM, `16` IQ) |
| `@DIAG` | `@DIAG` | I2C clock/error/ISR, `PB6/PB7` levels, bus scan, TEF state/raw ID, `det=V102\|V205`, `exp=AUTO` (or `V102`/`V205`), plus audio counters `i2s_en`, `i2s_ws_to`, `i2s_dma_cnt`, `i2s_peak`, `i2s_ovr`, `uac_alt`, `uac_tx_cnt`, `i2s_pins` |
| `@BAND,<band>` | `@BAND,AIR`, `@BAND,FM`, `@BAND,SW`, `@BAND,MW` | Supports `FM`, `OIRT`, `LW`, `MW` (`AM` alias), `SW`, `AIR` -> `@BAND,<NAME>,<freq_hz>` (auto-exits IQ) |
| `@MODE,<demod>` | `@MODE,usb`, `@MODE,lsb`, `@MODE,cw`, `@MODE,sam`, `@MODE,nfm`, `@MODE,wfm`, `@MODE,am` | Switches demodulator & loads v3.0.0 DSP patch as needed -> `@MODE,<demod>` |
| `@MODE,iq[,...]` | `@MODE,iq`, `@MODE,iq,auto`, `@MODE,iq,default`, `@MODE,iq,12`, `@MODE,iq,17`, `@MODE,iq,lowif12[,12\|17]`, `@MODE,iq,off` | Enters/exits IQ over 48 kHz UAC2 (`patch=16`). Requires AM/LW/MW/SW frequency (`144..27000 kHz`); otherwise replies `@ERR,iq_am_band_only`. `@MODE,iq` / `auto` / `default` automatically selects each chip's maximum capability: `V102` -> `lowif12` (`real_if`, 12 kHz default / 17 kHz optional, `draft=0`); `V205` -> stereo quadrature IQ (`offset` @ 8 kHz, `complex_iq`, `draft=1`, automatic safe fallback to `lowif12`). |
| `@IQ,<submode>` | `@IQ,lowif12`, `@IQ,lowif12,17`, `@IQ,off` | Direct IQ entry/exit (`@IQ,<mode>,fmt=...,fs=48000,center=...,bw=...,draft=...`); `@SIG,<off\|if12\|iq,...>` alias also supported. |
| `@TUNE,<hz>` | `@TUNE,7074000`, `@TUNE,118100000` | Fine tuning in Hz (10 Hz resolution in SSB/CW/SAM/NFM) -> `@TUNE,<freq_hz>` |
| `@BW,<hz>` | `@BW,2400`, `@BW,114000` | Sets FM or nearest 14-step AM IF bandwidth -> `@BW,<bw_hz>` |
| `@FILTER,am:<1..14>` | `@FILTER,am:5` | Selects custom 14-step AM/SSB IF FIR filter (1.8 kHz – 17 kHz) |
| `@SSB_AGC,<fast\|slow>` | `@SSB_AGC,fast` | Switches SSB AGC decay (V205 hardware cell; tracked on V102) |
| `@SAM_SIDE,<both\|usb\|lsb>` | `@SAM_SIDE,usb` | Selects Synchronous AM sideband reception |
| `@CW_NARROW,<0\|1>` | `@CW_NARROW,1` | Toggles narrow CW audio peaking filter |
