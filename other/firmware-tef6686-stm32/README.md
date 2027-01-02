# STM32F072 + TEF6686 v3.0.0 SSB / CW / SAM / NFM / AIR / IQ Firmware

English | [简体中文](./README.zh.md)

Standalone **STM32F072C8T6 / STM32F072CB (Cortex-M0, 64/128 KB Flash, 16 KB RAM) + NXP TEF6686** receiver firmware. This is the single canonical non-ESP32 firmware directory under `other/` (legacy AVR Arduino Nano sketches have been retired and remain accessible in Git history).

Adapted and maintained for STM32 + TEF6686 by **wwek**, building upon [FM-DX Tuner](https://github.com/kkonradpl/FM-DX-Tuner) (GPL-3.0, Konrad Kosmatka), [PE5PVB/TEF6686_ESP32 v3.0.0](https://github.com/PE5PVB/TEF6686_ESP32) (GPL-3.0), and the canonical patch tables in `components/tef6686/`.

Two board profiles are supported from one codebase:
- **`TEF_BOARD_DIY_C8T6` (default, `diy-c8t6`)**: STM32F072C8 perfboard, `PB6/PB7` I2C 100 kHz, 9.216 MHz crystal, single-SMA `Z0..Z3` placeholder.
- **`TEF_BOARD_FMDX` (`-DTEF_BOARD_FMDX=1`, target `fmdx`)**: FMDX headless official board (STM32F072CB, 128 KB Flash), `PB8/PB9` I2C 400 kHz, 55.46667 MHz crystal, `PA15/PA8` status LEDs, `PB6` push-pull antenna switch (F2972NEGK, LOW=RF1/Z0, HIGH=RF2/Z1). One image covers both the FMDX single-antenna Lite board (PB6 is NC on the Lite schematic; default LOW is harmless) and the FMDX dual-antenna standard board. Optional `-DTEF_ANTENNA_COUNT=1` disables Z1/`Sz1` switching for single-antenna deployments (default is 2).

> **Verification Posture (Early Preview / Experimental)**
> - **Verified on physical DIY STM32F072C8T6 + TEF6686 V102 hardware (prior baseline)**: USB CDC + UAC2 (`1209:6687`) composite enumeration, 100 kHz I2C1 communication (`PB6/PB7`), TEF6686 cold-boot initialization (`x -> OK`, `det=V102`, `tef_state=0003`), `@CAP`/`@INFO`/`@DIAG`, and live FM signal/stereo telemetry.
> - **Verified via cross-build & host tests**: `auto-full` (dual V102+V205 in one 64 KB image), `auto-slim`, `v205-full`, `v102-full` (F072C8 64 KB) and `fmdx` (F072CBTx 128 KB) compile with zero errors and zero warnings via `./build.sh all`; 100% byte-for-byte patch parity with `components/tef6686/` (including `TEF_PATCH_LIVE` reusing `liveAudio*` + 2-word snapshot deltas), AUTO chip detection/fallback, auto-IQ routing, real `xdr_proto.c` `@CAP`/`@INFO`/`@DIAG`/`@IQ` host tests, FMDX PB8/PB9 + 55.46667 MHz + LED config, PB6 Z0/Z1 switch with 50 ms delay/RDS clear/Z2 reject/x Z echo/Sz scan restore, and `TEF_ANTENNA_COUNT=1` single-antenna host tests all pass.
> - **Pending physical verification on hardware**: FMDX board (`PB8/PB9` 400 kHz I2C on real PCB, 55.46667 MHz TEF crystal init, `PA15`/`PA8` LEDs, `PB6` F2972NEGK RF1/RF2 switching and RDS restart, single-antenna Lite board with PB6 NC) has only been cross-compiled and host-tested so far and has **not** been flashed on a physical FMDX board. On DIY hardware: Dual-chip `auto-full` cold boot on V102 & V205, hardened I2S WS alignment sync under restart/recovery, `TEF_RF_SPLIT_HZ=2300000L` SW < 10 MHz SSB sideband check, UAC2 audio playback, V205 stereo IQ (`draft=1`) silicon calibration, `@SIG,iq,mem` left=I / right=Q, and `@IQ` DSP Ring IQ on real silicon (V102 fixed ring / V205 dynamic probe, 100 kHz & 400 kHz I2C block/stream latency, and zero `i2s_ovr` while listening to UAC2 audio and streaming `@IQ`) remain pending retest.

---

## Directory Layout

```text
other/firmware-tef6686-stm32/
├── README.md                    # English documentation
├── README.zh.md                 # Simplified Chinese documentation
├── build.sh                     # Cross-build script (auto-full default + auto/v102/v205 + fmdx)
├── verify_patches.py            # Canonical patch byte-parity & chunk-stream verifier
├── test_patch_stream_host.c     # Host C unit test (AUTO + V102 + V205 + FMDX + real xdr_proto.c)
├── wiring-tef6686-ref.jpg       # Historical TEF6686 module pinout reference photo
└── tef6686-stm32-ssb/           # Arduino STM32duino sketch
    ├── tef6686-stm32-ssb.ino    # Main lifecycle & I2S/XDR loop
    ├── Config.h                 # Board selection / chip / feature / clock / pin flags
    ├── hal_conf_extra.h         # Trimmed STM32 HAL module selection
    ├── tusb_config.h            # TinyUSB 0.19.0 CDC + UAC2 stereo descriptor
    └── src/                     # Bare-metal I2C1, antenna/LED HAL, SPI1 I2S DMA, UAC2/CDC, DSP & XDR/@
        ├── stm32_antenna.c/.h   # DIY placeholder or FMDX PB6 F2972NEGK switch
        └── ...
```

---

## Hardware Wiring

### DIY C8T6 perfboard (`diy-c8t6`, STM32F072C8T6 LQFP48, 64 KB Flash)

Follow this table and [docs/stm32-tef6686-接线参考.md](../../docs/stm32-tef6686-接线参考.md):

| Bus | STM32F072C8T6 | TEF6686 | Notes |
| --- | --- | --- | --- |
| I2C1 | `PB6` (SCL), `PB7` (SDA) | SCL, SDA | AF1 (`GPIOB->AFR[0]`) Open-Drain, 100 kHz default (`TEF_I2C_CLOCK_HZ`) |
| I2S1 | `PA4` (WS), `PA5` (BCLK), `PA7` (SDATA) | WS, BCLK, SDATA | AF0, STM32 Slave RX, 16-bit Philips 48 kHz (TEF6686 Master; no MCLK needed) |
| USB | `PA11` (D-), `PA12` (D+) | Host PC | On-board USB connector (CDC control + UAC2 48 kHz stereo capture IN EP `0x81`) |
| Power | `5V` / `3V3` / `GND` | VCC / VDDIO / GND | Verify module silkscreen (typically 5 V main supply, 3.3 V logic IO, solid common GND) |
| Clock | 8 MHz HSE (default) | 9.216 MHz XTAL | Set `-DSTM32_USE_INTERNAL_CLOCK=1` for crystal-less F072 boards (HSI48 + USB CRS) |
| Antenna | none | none | Protocol placeholder `Z0..Z3` only; no GPIO driven |
| LEDs | none | none | Disabled (PA13 SWDIO is never touched) |

> **TEF6686 module reference photo** (historical bench photo showing the TEF6686 breakout pin labels; connect module pins to STM32 per the table above):
>
> ![TEF6686 module wiring reference](./wiring-tef6686-ref.jpg)

### FMDX official board (`fmdx`, single-antenna Lite & dual-antenna standard, STM32F072CB LQFP48, 128 KB Flash)

| Bus | STM32F072CB | TEF6686 / peripheral | Notes |
| --- | --- | --- | --- |
| I2C1 | `PB8` (SCL), `PB9` (SDA) | TEF6686 SCL, SDA | AF1 (`GPIOB->AFR[1]` bits 0..7), Open-Drain, 400 kHz default |
| I2S1 | `PA4` (WS), `PA5` (BCLK), `PA7` (SDATA) | TEF6686 WS, BCLK, SDATA | AF0, STM32 Slave RX, 16-bit Philips 48 kHz |
| USB | `PA11` (D-), `PA12` (D+) | Host PC | Same `1209:6687` composite device |
| Clock | 8 MHz HSE (`Y2` on PF0/PF1) | 55.46667 MHz XTAL (`TEF_REF_CLOCK_HZ=55466670UL`) | `APPL_Set_ReferenceClock` sends `40 04 01 03 4E 5A AE 00 00` (hi word `0x034E`, lo word `0x5AAE`, `0x0000`) |
| Antenna switch | `PB6` (push-pull, default LOW) | `F2972NEGK` VCTL (`LOW=RF1/Z0`, `HIGH=RF2/Z1`) | Both FMDX schematics: single-antenna Lite has `PB6` NC (default LOW harmless); standard board uses PB6 for RF1/RF2. 50 ms settle delay and RDS clear on switch |
| LEDs | `PA15` (BLUE Power), `PA8` (RED Command) | on-board LEDs | Active high; PA15 constant on after init, PA8 non-blocking ~40 ms pulse per serial command |

---

## Measured Flash / RAM Budgets

Measured with `arduino-cli` + `STMicroelectronics:stm32 2.12.0` + `xpack-arm-none-eabi-gcc 14.2.1` (`arm-none-eabi-size`, `-Os -flto -flto-partition=one`, `--warnings all` zero warnings from `./build.sh all`):

| Profile | Board / Chip | Features | `text` | `data` | `bss` | Flash (`text+data`) | RAM (`data+bss` / 16,384 B) |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| **`auto-full` (default)** | **AUTO (V102 + V205)** | Single universal firmware: auto-detects V102/V205 via `Get_Identification`, CDC + UAC2 Line-In 48k I2S + WFM/AM/SSB/CW/SAM/NFM + AIR + 14 AM filters + Auto-IQ (V102 `real_if` / V205 `complex_iq` draft with safe `lowif12` fallback) + continuous `@SIG,iq,mem` draft + `@IQ` DSP Ring IQ (V102 fixed ring / V205 dynamic probe) + `S*` scan + `@DIAG` | 62300 | 60 | 7100 | **62,360 B / 65,536 B (95.15%)**, free 3,176 B | **7,160 B (43.70%)**, free 9,224 B |
| **`auto-slim`** | **AUTO (V102 + V205)** | Same as `auto-full` minus AIR & `@DIAG` counters (`TEF_SLIM_BUILD=1`) | 59324 | 56 | 7072 | **59,380 B / 65,536 B (90.61%)**, free 6,156 B | **7,128 B (43.51%)**, free 9,256 B |
| **`v205-full`** | V205 (F8605) | Single-chip V205 full feature set (for minimal Flash footprint) | 50952 | 60 | 7100 | **51,012 B / 65,536 B (77.84%)**, free 14,524 B | **7,160 B (43.70%)**, free 9,224 B |
| **`v102-full`** | V102 (F8602) | Single-chip V102 full feature set (for minimal Flash footprint) | 50744 | 60 | 7100 | **50,804 B / 65,536 B (77.52%)**, free 14,732 B | **7,160 B (43.70%)**, free 9,224 B |
| **`fmdx`** | `fmdx` / F072CB | AUTO dual-chip V102+V205 full features (`@SIG,iq,mem`, `@IQ` DSP Ring IQ), `PB8/PB9` 400 kHz, 55.46667 MHz, `PA15/PA8` LEDs, `PB6` F2972NEGK dual-antenna switch | 62756 | 60 | 7108 | **62,816 B / 131,072 B (47.92%)**, free 68,256 B | **7,168 B (43.75%)**, free 9,216 B |

> Direct inclusion of raw V102 + V205 payloads from `components/tef6686/`, a <= 49 B stack streaming block merger (`tef6686_patch_stream.c`), `TEF_PATCH_LIVE` reusing `liveAudio*` plus 2-word snapshot deltas for `@IQ`, bare-metal I2C1, board-level `stm32_antenna.c` switching, and LTO + HAL trimming keep all C8T6 profiles strictly below 65,536 B and the FMDX F072CB profile strictly below 131,072 B. The unified `auto-full` / `fmdx` firmware fits both TEF6686 chip patches and the complete v3.0.0 SSB/CW/SAM/NFM/AIR/IQ DSP stack plus FMDX compatibility fixes (UAC2 Line-In `0x0603`, RDS `err_a==3` filter, band frequency memory, T→V0 reset, `H` autosquelch + mute refcount, `Q<0` stereo squelch, `B1` `SS/SM`). `v205-slim` / `v102-slim` remain selectable single-chip targets in `build.sh`.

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
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/stm32_antenna.c \
  -o /tmp/test_stm32_patch_auto && /tmp/test_stm32_patch_auto

# FMDX board host tests (dual default, and single-antenna override)
cc -Wall -Wextra -Werror -O2 -DTEF_HOST_TEST=1 -DTEF_PATCH_AUTO=1 -DTEF_BOARD_FMDX=1 \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb \
  -Iother/firmware-tef6686-stm32/tef6686-stm32-ssb/src \
  -Icomponents/tef6686 \
  other/firmware-tef6686-stm32/test_patch_stream_host.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_data.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_patch_stream.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/tef6686_dsp.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/xdr_proto.c \
  other/firmware-tef6686-stm32/tef6686-stm32-ssb/src/stm32_antenna.c \
  -o /tmp/test_stm32_patch_fmdx && /tmp/test_stm32_patch_fmdx
# Add -DTEF_ANTENNA_COUNT=1 to the compile line above for the single-antenna test.

# 3. Cross-compile (requires TinyUSB 0.19.0 via TINYUSB_LIB or ~/Documents/Arduino/libraries/TinyUSB)
./other/firmware-tef6686-stm32/build.sh auto-full  # default DIY; or: auto-slim / v102-full / v205-full
./other/firmware-tef6686-stm32/build.sh fmdx       # FMDX F072CB 128 KB, single+dual antenna
./other/firmware-tef6686-stm32/build.sh all        # auto-full, auto-slim, v205-full, v102-full, fmdx

# 4. Flash via ROM DFU (hold BOOT0=1, press RESET -> USB 0483:df11; then set BOOT0=0 and RESET)
dfu-util -a 0 -s 0x08000000 -D other/firmware-tef6686-stm32/build/auto-full/tef6686-stm32-ssb.ino.bin -d 0483:df11
dfu-util -a 0 -s 0x08000000 -D other/firmware-tef6686-stm32/build/fmdx/tef6686-stm32-ssb.ino.bin -d 0483:df11
```

> **Windows UAC2 cache note**: This firmware exposes USB VID:PID `1209:6687` with a **Capture (Line-In, terminal type `0x0603`, IO Box function)** 48 kHz 16-bit stereo IN endpoint (`0x81`, interface string `"TEF6686 Audio"`), avoiding host microphone AGC/noise-suppression processing. If the same board previously ran an older firmware, Windows may still cache the old device class/name until the device is uninstalled/re-enumerated.

---

## Control Protocol (`fm-dx-webserver` + `TEFDeck` Default)

### Standard XDR-GTK Commands (Modern `fm-dx-webserver` Semantics)

- Session: `x` (start & initialize TEF6686 -> `OK`, `T<khz>,<step>`, `B<0..2>`, and on FMDX `Z<current>`), `X` (standby/shutdown), blank line (silently cancel active scan and restore state)
- Tuning & mode: `M0` (WFM), `M1` (AM), `T<khz>` (auto-exits `@SIG` and emits `@SIG,off,...` if `@` was used; auto-selects WFM / AM / Airband)
- RF & Audio: `D<0..2>` (50us / 75us / off), `A<0..3>` (RF AGC), `V<0..100>` (RF attenuation applied to TEF6686 `FM/AM_Set_Antenna`, 6 dB step `0..36`; reset to `V0` after `T`), `W<hz|khz>` (bandwidth; `0`=auto, `<1000`=kHz, `>=1000`=Hz), `Y<0..100>` (volume), `Q<val>` (squelch; `<0` stereo squelch forces mono without pilot and restores stereo with pilot, `0`=off, `>0`=level squelch with 250 ms close debounce), `B<0..2>` (stereo / mono / MPX; `B1` reports `SS` with pilot / `SM` without)
- **Standard spectrum scan (`S*`)**: `Sa<start_khz>`, `Sb<end_khz>`, `Sc<step_khz>`, `Sw<bw_hz>`, `Sz<ant>`, `S` (single sweep), `Sm` (continuous sweep) outputting standard XDR single-line `U<f1>=<dbf1>,<f2>=<dbf2>,...\n` (`+10.875 dB`, 1 decimal place); any incoming command or blank line cleanly aborts the sweep and restores previous frequency/bandwidth/mute state. On `diy-c8t6` `Sz` is a no-op placeholder; on `fmdx` `Sz0`/`Sz1` (up to `TEF_ANTENNA_COUNT`) temporarily switches to that antenna during the scan and restores the previous antenna when the scan finishes or is cancelled.
- **Antenna selector `Z<0..3>`**: On `diy-c8t6` legacy single-SMA placeholder echoes `Z0..Z3` without driving any GPIO. On `fmdx` (default `TEF_ANTENNA_COUNT=2`), `Z0` drives `PB6=LOW` (RF1), `Z1` drives `PB6=HIGH` (RF2), waits 50 ms, echoes `Z0`/`Z1` and clears the RDS cache (matching `FM-DX-Tuner` `AntennaBCD::cbRequest`); `Z>=2` and malformed values are ignored without changing state or GPIO. With `-DTEF_ANTENNA_COUNT=1`, only `Z0` is accepted and `PB6` stays LOW.
- **Status LEDs (`fmdx` only)**: `PA15` blue power LED is driven high at boot; `PA8` red command LED pulses high for ~40 ms per valid serial command (non-blocking, polled in the main loop).
- **`fm-dx-webserver` defaults**: `G<eq><ims>` (strict 2-bit `G00..G11` cEQ & iMS control), `F<-1..15>` (FM filter index), `H[0|1]` (autosquelch: FM USN<300/WAM<230/|offset|<100 with 1 s close, AM USN<300/|offset|<2 with 50 ms close; mute refcount avoids Q/H conflicts), `I<31..1000>` (status push interval in ms). RDS frames filter Block A `err_a==3`; switching band remembers the last FM/AM frequency. Note: `C1/C2/C0`, `J`, `K`, and `Sf` are intentionally omitted on 64 KB Flash (and never move the tuning frequency).

### Extended `@` Commands (Aligned with [docs/xdr-protocol-compatibility.md](../../docs/xdr-protocol-compatibility.md))

| Command | Example | Response / Behavior |
| --- | --- | --- |
| `@CAP` | `@CAP` | 5-line `proto=1` burst (`|`-separated lists) ending with `@CAP,END` (`http_port=0`, `rtp_fmt=none`, `feat=cw_narrow\|dsp_ring_iq`, dynamic `paths`/`iq_modes`/`sig_bw`/`iq_draft`; line 2 adds `board_id=diy-c8t6\|fmdx,antennas=<n>`). TX ring is 512 B so the full burst never truncates. |
| `@INFO` | `@INFO` | Dynamic runtime snapshot: `@INFO,band=<BAND>,mode=<demod>,freq=<hz>,bw=<hz>,sig=<off\|if\|iq>,fmt=<off\|real_if\|complex_iq>,draft=<0\|1>,stage=<n>` |
| `@DIAG` | `@DIAG` | Gated by `TEF_ENABLE_DIAG` (`@ERR,unsupported` when disabled): `board=diy-c8t6\|fmdx`, I2C clock, `i2c_pins=PB6/PB7\|PB8/PB9` and matching `scl`/`sda` levels, error/ISR, bus scan, `ref=<hz>`, `ant=<current>,cnt=<count>`, TEF state/raw ID, `det=V102\|V205`, `exp=AUTO` (or `V102`/`V205`), plus I2S/UAC2 audio counters. STM32 diagnostic subcommands: `@DIAG,mem,<addr>` reads DSP X memory (addr hex) and replies `@DIAG,mem=<AAAA>:<WWWW>`; `@DIAG,mem,<addr>,<value>` writes (value decimal, or hex with `0x`) then echoes the readback in the same format; `@DIAG,memq` prints one-line continuous-IQ snapshot `@DIAG,memq,1EE2=…,1EE4=…,1EF0=…,1EF1=…,mode=<off\|lowif12\|offset\|iq0\|mem>,armed=<0\|1>,slot=<AAAA>`. Range is the 16-bit X-memory space accepted by `tef_read_mem`/`tef_write_mem`. |
| `@BAND,<band>` | `@BAND,AIR`, `@BAND,FM`, `@BAND,SW`, `@BAND,MW` | Supports `FM` (`64..108 MHz`), `OIRT` (`65..74 MHz`), `LW`, `MW` (`AM` alias), `SW`, `AIR` -> `@BAND,<NAME>,<freq_hz>` (`@ERR,state` while `@SIG` is active). |
| `@MODE,<demod>` | `@MODE,usb`, `@MODE,lsb`, `@MODE,cw`, `@MODE,sam`, `@MODE,nfm`, `@MODE,wfm`, `@MODE,am` | Switches demodulator & loads v3.0.0 DSP patch as needed -> `@MODE,<demod>` (safely exits active `@SIG` first; rejects `iq`/`disc`). |
| `@SIG,<mode>` | `@SIG,if`, `@SIG,if,12`, `@SIG,iq,offset8,12`, `@SIG,iq,mem`, `@SIG,off` | Unified baseband output over 48 kHz UAC2. Detector `if`/`iq` allow the unlocked AM range (`5,000..32,766,000 Hz`, otherwise `@ERR,band,iq_am_band_only`). `@SIG,iq,mem` is continuous DSP-memory IQ on V102/V205, echoing `tap=i2s_mem`, `bw=40000`, `draft=1`, with no bandwidth argument; WFM/FM returns `@ERR,band,iq_memory_not_fm`. `@SIG,disc` and `TEF_ENABLE_IQ=0` return `@ERR,unsupported`. Restores prior demod/freq/bw on exit or failure rollback. Active raw mode is mutually exclusive with `@IQ` (`@ERR,state,dsp_ring_iq_raw_active`). |
| `@IQ,<read\|stream\|stop>` | `@IQ,read,3`, `@IQ,read`, `@IQ,stream,2`, `@IQ,stream`, `@IQ,stop` | DSP Ring IQ in-chip capture (`tap=dsp_ring`, advertised via `@CAP` `feat=dsp_ring_iq`): in non-WFM/FM/OIRT and non-`@SIG` states loads the `TEF_PATCH_LIVE` snapshot patch without touching audio output pointers, gain or mute, allowing 40 kHz complex IQ capture while listening to broadcast audio. `read` accepts optional `pairs` (default 128, 1..128) and emits `@IQ,meta,seq=…,tap=dsp_ring,mode=snapshot,pairs=…,fs=<40625\|42187>,center=…,inverted=…` + `@IQ,data,<seq>,<chunk>,<hex>` (16 pairs/line, little-endian interleaved I/Q) + `@IQ,END,<seq>`; `stream` accepts optional `blocks` (default 8, 1..64), emits per-block `@IQ,meta,…mode=stream,block=…,blocks=…,t_ms=…,pairs=128,…` and summary `@IQ,stream,end,ok=…,failed=…,elapsed_ms=…,avg_block_ms=…,blocks=…`, polling serial input between blocks to abort immediately on `@IQ,stop` or any new tuning command; `@IQ,stop` exits the LIVE patch and restores demod/frequency, echoing `@IQ,stop`. WFM/FM/OIRT returns `@ERR,state,dsp_ring_iq_requires_non_wfm`; band/mode/`@SIG` changes auto-exit and restore. |
| `@TUNE,<hz>` | `@TUNE,7074000`, `@TUNE,118100000` | Unlocked Hz tuning (AM `5k..32.766M`, FM/VHF/UHF `46M..327.1M`, AIR `108M..327.1M`) -> `@TUNE,<effective_hz>` (`@ERR,state` while `@SIG` is active). |
| `@BW,<hz>` | `@BW,500`, `@BW,2400`, `@BW,114000` | Unique bandwidth/filter entry: `0`=auto, CW `<1000 Hz` maps to `500 Hz` narrow, WFM picks nearest step, AM matches nearest of 14 custom FIR filters -> `@BW,<effective_hz>` (`@ERR,state` while `@SIG` is active). |
| `@OPT,<key>,<val>` | `@OPT,ssb_agc,fast`, `@OPT,sam_side,usb` | Supported keys: `ssb_agc` (`slow\|fast`) and `sam_side` (`both\|usb\|lsb`); unsupported keys return `@ERR,unsupported,<key>`. |
