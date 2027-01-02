# STM32F072C8T6 + TEF6686 v3.0.0 SSB / CW / SAM / NFM / AIR / IQ Firmware

English | [简体中文](./README.zh.md)

Standalone **STM32F072C8T6** (Cortex-M0, 64 KB Flash, 16 KB RAM) + **NXP TEF6686** receiver firmware. This is the single canonical non-ESP32 firmware directory under `other/` (legacy AVR Arduino Nano sketches have been retired and remain accessible in Git history).

Adapted and maintained for `STM32F072C8T6 + TEF6686` by **wwek**, building upon [FM-DX Tuner](https://github.com/kkonradpl/FM-DX-Tuner) (GPL-3.0, Konrad Kosmatka), [PE5PVB/TEF6686_ESP32 v3.0.0](https://github.com/PE5PVB/TEF6686_ESP32) (GPL-3.0), and the canonical patch tables in `components/tef6686/`.

> **Verification Posture (Early Preview / Experimental)**
> - **Verified on physical STM32F072C8T6 + TEF6686 V102 hardware (prior baseline)**: USB CDC + UAC2 (`1209:6687`) composite enumeration, 100 kHz I2C1 communication (`PB6/PB7`), TEF6686 cold-boot initialization (`x -> OK`, `det=V102`, `tef_state=0003`), `@CAP`/`@INFO`/`@DIAG`, and live FM signal/stereo telemetry.
> - **Verified via cross-build & host tests**: `auto-full` (dual V102+V205 in one 64 KB image), `auto-slim`, `v205-full`, and `v102-full` compile cleanly with zero sketch warnings well within 64 KB Flash / 16 KB RAM; 100% byte-for-byte patch parity with `components/tef6686/`, AUTO chip detection/fallback, auto-IQ routing, and real `xdr_proto.c` `@CAP`/`@INFO`/`@DIAG` host tests pass.
> - **Pending physical retest on hardware**: Dual-chip `auto-full` cold boot on V102 & V205, hardened I2S WS alignment sync under restart/recovery, `TEF_RF_SPLIT_HZ=2300000L` SW < 10 MHz SSB sideband check, UAC2 audio playback, V205 stereo IQ (`draft=1`) silicon calibration, and `@SIG,iq,mem` left=I / right=Q on silicon.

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
| **`auto-full` (default)** | **AUTO (V102 + V205)** | Single universal firmware: auto-detects V102/V205 via `Get_Identification`, CDC + UAC2 Line-In 48k I2S + WFM/AM/SSB/CW/SAM/NFM + AIR + 14 AM filters + Auto-IQ (V102 `real_if` / V205 `complex_iq` draft with safe `lowif12` fallback) + continuous `@SIG,iq,mem` draft + `S*` scan + `@DIAG` | 58,236 | 64 | 6,536 | **58,300 B (88.96%)**, free 7,236 B | **6,600 B (40.28%)**, free 9,784 B |
| **`auto-slim`** | **AUTO (V102 + V205)** | Same as `auto-full` minus AIR & `@DIAG` counters (`TEF_SLIM_BUILD=1`) | 55,460 | 56 | 6,512 | **55,516 B (84.71%)**, free 10,020 B | **6,568 B (40.09%)**, free 9,816 B |
| **`v205-full`** | V205 (F8605) | Single-chip V205 full feature set (for minimal Flash footprint) | 46,828 | 64 | 6,536 | **46,892 B (71.55%)**, free 18,644 B | **6,600 B (40.28%)**, free 9,784 B |
| **`v102-full`** | V102 (F8602) | Single-chip V102 full feature set (for minimal Flash footprint) | 47,068 | 56 | 6,536 | **47,124 B (71.91%)**, free 18,412 B | **6,592 B (40.23%)**, free 9,792 B |

> Direct inclusion of raw V102 + V205 payloads from `components/tef6686/`, a <= 49 B stack streaming block merger (`tef6686_patch_stream.c`), bare-metal I2C1, and LTO + HAL trimming fit **both** TEF6686 chip patches and the complete v3.0.0 SSB/CW/SAM/NFM/AIR/IQ DSP stack plus FMDX compatibility fixes (RDS `err_a==3` filter, band frequency memory, T→V0 reset, `H` autosquelch + mute refcount, `Q<0` stereo squelch, `B1` `SS/SM`) into 58,300 B of the 64 KB Flash (7,236 B free). Single-chip `v102-full` / `v205-full` profiles remain available via `build.sh`.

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

> **Windows UAC2 cache note**: This firmware exposes USB VID:PID `1209:6687` with a **Capture (Line-In, terminal type `0x0603`, IO Box function)** 48 kHz 16-bit stereo IN endpoint (`0x81`, interface string `"TEF6686 Audio"`), avoiding host microphone AGC/noise-suppression processing. If the same board previously ran an older firmware, Windows may still cache the old device class/name until the device is uninstalled/re-enumerated.

---

## Control Protocol (`fm-dx-webserver` + `TEFDeck` Default)

### Standard XDR-GTK Commands (Modern `fm-dx-webserver` Semantics)

- Session: `x` (start & initialize TEF6686 -> `OK`, `T<khz>,<step>`, `B<0..2>`), `X` (standby/shutdown), blank line (silently cancel active scan and restore state)
- Tuning & mode: `M0` (WFM), `M1` (AM), `T<khz>` (auto-exits `@SIG` and emits `@SIG,off,...` if `@` was used; auto-selects WFM / AM / Airband)
- RF & Audio: `D<0..2>` (50us / 75us / off), `A<0..3>` (RF AGC), `V<0..100>` (RF attenuation applied to TEF6686 `FM/AM_Set_Antenna`, 6 dB step `0..36`; reset to `V0` after `T`), `W<hz|khz>` (bandwidth; `0`=auto, `<1000`=kHz, `>=1000`=Hz), `Y<0..100>` (volume), `Q<val>` (squelch; `<0` stereo squelch forces mono without pilot and restores stereo with pilot, `0`=off, `>0`=level squelch with 250 ms close debounce), `B<0..2>` (stereo / mono / MPX; `B1` reports `SS` with pilot / `SM` without)
- **Standard spectrum scan (`S*`)**: `Sa<start_khz>`, `Sb<end_khz>`, `Sc<step_khz>`, `Sw<bw_hz>`, `Sz<ant>` (placeholder), `S` (single sweep), `Sm` (continuous sweep) outputting standard XDR single-line `U<f1>=<dbf1>,<f2>=<dbf2>,...\n` (`+10.875 dB`, 1 decimal place); any incoming command or blank line cleanly aborts the sweep and restores previous frequency/bandwidth/mute state.
- **`fm-dx-webserver` defaults**: `G<eq><ims>` (strict 2-bit `G00..G11` cEQ & iMS control), `F<-1..15>` (FM filter index), `H[0|1]` (autosquelch: FM USN<300/WAM<230/|offset|<100 with 1 s close, AM USN<300/|offset|<2 with 50 ms close; mute refcount avoids Q/H conflicts), `I<31..1000>` (status push interval in ms), `Z<0..3>` (single-SMA antenna placeholder echo). RDS frames filter Block A `err_a==3`; switching band remembers the last FM/AM frequency. Note: `C1/C2/C0`, `J`, `K`, and `Sf` are intentionally omitted on 64 KB Flash (and never move the tuning frequency).

### Extended `@` Commands (Aligned with [docs/xdr-protocol-compatibility.md](../../docs/xdr-protocol-compatibility.md))

| Command | Example | Response / Behavior |
| --- | --- | --- |
| `@CAP` | `@CAP` | 5-line `proto=1` burst (`|`-separated lists) ending with `@CAP,END` (`http_port=0`, `rtp_fmt=none`, `feat=cw_narrow`, dynamic `paths`/`iq_modes`/`sig_bw`/`iq_draft`). TX ring is 512 B so the full ~393 B burst never truncates. |
| `@INFO` | `@INFO` | Dynamic runtime snapshot: `@INFO,band=<BAND>,mode=<demod>,freq=<hz>,bw=<hz>,sig=<off\|if\|iq>,fmt=<off\|real_if\|complex_iq>,draft=<0\|1>,stage=<n>` |
| `@DIAG` | `@DIAG` | Gated by `TEF_ENABLE_DIAG` (`@ERR,unsupported` when disabled): I2C clock/error/ISR, `PB6/PB7` levels, bus scan, TEF state/raw ID, `det=V102\|V205`, `exp=AUTO` (or `V102`/`V205`), plus I2S/UAC2 audio counters. STM32 diagnostic subcommands: `@DIAG,mem,<addr>` reads DSP X memory (addr hex) and replies `@DIAG,mem=<AAAA>:<WWWW>`; `@DIAG,mem,<addr>,<value>` writes (value decimal, or hex with `0x`) then echoes the readback in the same format; `@DIAG,memq` prints one-line continuous-IQ snapshot `@DIAG,memq,1EE2=…,1EE4=…,1EF0=…,1EF1=…,mode=<off\|lowif12\|offset\|iq0\|mem>,armed=<0\|1>,slot=<AAAA>`. Range is the 16-bit X-memory space accepted by `tef_read_mem`/`tef_write_mem`. |
| `@BAND,<band>` | `@BAND,AIR`, `@BAND,FM`, `@BAND,SW`, `@BAND,MW` | Supports `FM` (`64..108 MHz`), `OIRT` (`65..74 MHz`), `LW`, `MW` (`AM` alias), `SW`, `AIR` -> `@BAND,<NAME>,<freq_hz>` (`@ERR,state` while `@SIG` is active). |
| `@MODE,<demod>` | `@MODE,usb`, `@MODE,lsb`, `@MODE,cw`, `@MODE,sam`, `@MODE,nfm`, `@MODE,wfm`, `@MODE,am` | Switches demodulator & loads v3.0.0 DSP patch as needed -> `@MODE,<demod>` (safely exits active `@SIG` first; rejects `iq`/`disc`). |
| `@SIG,<mode>` | `@SIG,if`, `@SIG,if,12`, `@SIG,iq,offset8,12`, `@SIG,iq,mem`, `@SIG,off` | Unified baseband output over 48 kHz UAC2. Detector `if`/`iq` allow the unlocked AM range (`5,000..32,766,000 Hz`, otherwise `@ERR,band,iq_am_band_only`). `@SIG,iq,mem` is continuous DSP-memory IQ on V102/V205, echoing `tap=i2s_mem`, `bw=40000`, `draft=1`, with no bandwidth argument; WFM/FM returns `@ERR,band,iq_memory_not_fm`. `@SIG,disc` and `TEF_ENABLE_IQ=0` return `@ERR,unsupported`. Restores prior demod/freq/bw on exit or failure rollback. |
| `@TUNE,<hz>` | `@TUNE,7074000`, `@TUNE,118100000` | Unlocked Hz tuning (AM `5k..32.766M`, FM/VHF/UHF `46M..327.1M`, AIR `108M..327.1M`) -> `@TUNE,<effective_hz>` (`@ERR,state` while `@SIG` is active). |
| `@BW,<hz>` | `@BW,500`, `@BW,2400`, `@BW,114000` | Unique bandwidth/filter entry: `0`=auto, CW `<1000 Hz` maps to `500 Hz` narrow, WFM picks nearest step, AM matches nearest of 14 custom FIR filters -> `@BW,<effective_hz>` (`@ERR,state` while `@SIG` is active). |
| `@OPT,<key>,<val>` | `@OPT,ssb_agc,fast`, `@OPT,sam_side,usb` | Supported keys: `ssb_agc` (`slow\|fast`) and `sam_side` (`both\|usb\|lsb`); unsupported keys return `@ERR,unsupported,<key>`. |
