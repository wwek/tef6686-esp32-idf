# STM32F072C8T6 TEF6686 v3.0.0 SSB / CW / SAM / NFM + IQ Firmware

Standalone STM32F072C8T6 (Cortex-M0, 64 KB Flash, 16 KB RAM) firmware bringing
**PE5PVB v3.0.0 unlocked DSP modes** (SSB / CW / SAM / NFM + Airband + 14-step
AM IF filters + LOWIF12 / Stereo IQ) together with full **USB CDC control**
(XDR-GTK + `@` extended commands) and **USB UAC2 48 kHz 16-bit stereo audio**
over SPI1 I2S Slave.

> **Verification Posture (Experimental / Pending Hardware Verification)**
> Cross-compilation, ELF Flash/RAM sizing, symbol audits, canonical byte-for-byte
> patch parity, and host streaming sender tests are **verified**. On-board
> flashing and RF/I2S/USB runtime verification on physical STM32F072C8T6 +
> TEF6686 hardware are **pending**.

## Hardware Wiring (STM32F072C8T6 LQFP48)

Matches `docs/stm32-tef6686-接线参考.md`:

| Bus | STM32F072C8T6 | TEF6686 | Notes |
|---|---|---|---|
| I2C1 | `PB6` (SCL), `PB7` (SDA) | SCL, SDA | AF1 Open-Drain, 100 kHz default (`TEF_I2C_CLOCK_HZ`, verified stable on perfboard) |
| I2S1 | `PA4` (WS), `PA5` (BCLK), `PA7` (SDATA) | WS, BCLK, SDATA | AF0, STM32 Slave RX, 16-bit Philips 48 kHz (TEF Master) |
| USB | `PA11` (D-), `PA12` (D+) | Host PC | On-board USB connector (CDC + UAC2 composite) |
| Clock | 8 MHz HSE (default) | 9.216 MHz XTAL | Set `STM32_USE_INTERNAL_CLOCK=1` for crystal-less boards |

## Engineering Techniques Used to Fit 64 KB Flash

Compared to the 64,460 B upstream `FM-DX-Tuner` baseline (which shipped dual
V102+V205 factory patches without v3.0.0 SSB/IQ), this build cuts Flash usage
down to **~37.5 KB (57.3%)**, leaving **~28 KB Flash** and **~10.5 KB RAM**
free:

1. **Single-chip compile-time selection (`TEF_CHIP_V205` vs `TEF_CHIP_V102`)**:
   links only one chip's factory payload + v3.0.0 overlays and fails fast at
   startup (`E_INIT`) if the connected chip version mismatches.
2. **Canonical raw patch payloads (zero redundant 24 B I2C headers)**:
   `src/tef6686_patch_data.c` directly `#include`s `components/tef6686/tef6686_patch_v205.h`
   or `tef6686_patch_v102.h` via `-Icomponents/tef6686`.
3. **Low-stack streaming block merger (`src/tef6686_patch_stream.c`)**:
   merges factory bytes + ordered v3.0.0 overlay layers chunk-by-chunk using a
   **49 B stack buffer** (`1 B 0x1B header + <=48 B payload`, or `25 B` in slow
   mode; full `send_blocks` ARM stack frame <= 104 B), never allocating a 6 KB
   RAM buffer.
4. **Bare-metal STM32F0 I2C1 master (`src/stm32_i2c.c`)**:
   replaces Arduino `Wire` + `twi.c` + `HAL_I2C` (~8.8 KB) with ~400 B direct
   register access on PB6/PB7 with official RM0091 48 MHz `TIMINGR` presets and
   bus-timeout recovery.
5. **Toolchain & HAL trimming**:
   `xserial=disabled`, `opt=oslto` (`-Os -flto`), `hal_conf_extra.h` disabling
   unused HAL modules (UART/I2C/TIM/ADC/DAC/RTC/SPI/CRC/EXTI), non-virtual USB
   CDC formatter (zero `snprintf`/`printf`/`Print`), and fixed-point integer
   `iatan2_turn16()` SAM carrier lock (zero `libm` soft-float).

## Measured STM32F072C8T6 ELF Budgets

Measured with `arduino-cli` + `STMicroelectronics:stm32 2.12.0` +
`xpack-arm-none-eabi-gcc 14.2.1` (`arm-none-eabi-size`):

| Profile | Chip | Feature Set | `text` | `data` | `bss` | Flash (`text+data`) | Flash Free | RAM (`data+bss`) | RAM Free |
|---|---|---|---:|---:|---:|---:|---:|---:|---:|
| Baseline (`FM-DX-Tuner`) | V102+V205 | FM/AM only (no SSB/IQ) | 64,260 | 200 | 7,664 | 64,460 B (98.36%) | 1,076 B | 7,864 B (48.00%) | 8,520 B |
| **`v205-full`** | **V205** | CDC + UAC2 48k I2S + SSB/CW/SAM/NFM + AIR + 14 AM filters + LOWIF12 + 232 B Stereo IQ + Diag | 37,508 | 48 | 6,088 | **37,556 B (57.31%)** | **27,980 B** | **6,136 B (37.45%)** | **10,248 B** |
| **`v205-slim`** | **V205** | CDC + UAC2 48k I2S + SSB/CW/SAM/NFM + 14 AM filters + LOWIF12 + 232 B Stereo IQ (no AIR/Diag) | 36,880 | 48 | 6,064 | **36,928 B (56.35%)** | **28,608 B** | **6,112 B (37.30%)** | **10,272 B** |
| **`v102-full`** | **V102** | CDC + UAC2 48k I2S + SSB/CW/SAM/NFM + AIR + 14 AM filters + LOWIF12 + Diag | 38,536 | 48 | 6,088 | **38,584 B (58.87%)** | **26,952 B** | **6,136 B (37.45%)** | **10,248 B** |
| **`v102-slim`** | **V102** | CDC + UAC2 48k I2S + SSB/CW/SAM/NFM + 14 AM filters + LOWIF12 (no AIR/Diag) | 37,804 | 48 | 6,064 | **37,852 B (57.76%)** | **27,684 B** | **6,112 B (37.30%)** | **10,272 B** |

## Build & Verification Commands

```bash
# 1. Verify 100% byte-for-byte patch parity with components/tef6686/
python3 other/firmware-stm32/verify_patches.py --verify

# 2. Run host C streaming-sender unit tests (V205 + V102)
cc -Wall -Wextra -Werror -O2 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 \
  -Iother/firmware-stm32/tef6686-stm32-ssb \
  -Iother/firmware-stm32/tef6686-stm32-ssb/src \
  -Icomponents/tef6686 \
  other/firmware-stm32/test_patch_stream_host.c \
  other/firmware-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
  other/firmware-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
  -o /tmp/test_stm32_patch_v205 && /tmp/test_stm32_patch_v205

cc -Wall -Wextra -Werror -O2 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 \
  -Iother/firmware-stm32/tef6686-stm32-ssb \
  -Iother/firmware-stm32/tef6686-stm32-ssb/src \
  -Icomponents/tef6686 \
  other/firmware-stm32/test_patch_stream_host.c \
  other/firmware-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
  other/firmware-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
  -o /tmp/test_stm32_patch_v102 && /tmp/test_stm32_patch_v102

# 3. Cross-compile for STM32F072C8T6 (requires TinyUSB 0.19.0 via TINYUSB_LIB or ~/Documents/Arduino/libraries/TinyUSB)
./other/firmware-stm32/build.sh all

# 4. Flash via DFU (BOOT0=1 + RESET -> 0483:df11)
dfu-util -a 0 -s 0x08000000 -D other/firmware-stm32/build/v205-full/tef6686-stm32-ssb.ino.bin -d 0483:df11
```

## Control Protocol Summary

- **Legacy XDR-GTK**: `x`, `X`, `M0/M1`, `T<khz>` (auto-switches WFM/AM/Airband), `D<0..2>`, `A<0..3>`, `V<att>`, `W<hz>`, `Y<0..100>`, `Q<val>`, `B<0..2>`, `G<eq><ims>`, `G?`, `G?i`, `G?s`. Note: spectrum scan (`S`) is intentionally omitted in this build.
- **Extended `@` commands (aligned with main ESP-IDF firmware)**:
  - `@CAP`, `@INFO`, `@DIAG` (I2C clock/error/ISR, PB6/PB7 line levels, bus scan, init stage, TEF state and raw ID)
  - `@MODE,<wfm|am|usb|lsb|cw|sam|nfm>`
  - `@TUNE,<freq_hz>` (10 Hz resolution in SSB/CW/SAM/NFM)
  - `@BW,<hz>`, `@FILTER,am:<1..14>`
  - `@SSB_AGC,<fast|slow>`, `@SAM_SIDE,<both|usb|lsb>`, `@CW_NARROW,<0|1>`
  - `@IQ,<off|lowif12|iq0|offset[,<6000|8000|12000>][,<12|17>]>`, `@SIG,<off|if12|iq,...>`
  - Note: V205 stereo IQ (`offset` / `iq0`) uses the 29-entry `iqStereoOverlay205` marked `draft=1` (UNVERIFIED_ON_SILICON), matching `components/tef6686/tef6686_iq_patch.c`.
