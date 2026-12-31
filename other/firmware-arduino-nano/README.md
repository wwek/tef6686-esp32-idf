# Arduino Nano Firmware (`tef6686-nano-xdr`)

English | [简体中文](./README.zh.md)

This directory contains the reference firmware for **Arduino Nano (ATmega328P) + NXP TEF6686** modules. It is not the primary ESP-IDF firmware path; it is mainly used for quick TEF6686 module bring-up, `xdr-gtk` / `fm-dx-webserver` cross-checking, and temporary bench flashing.

Upstream reference: <https://www.hackster.io/mircemk/simple-tef6686-arduino-pc-am-fm-radio-receiver-227a38>

![Arduino Nano + TEF6686 wiring reference](./wiring-nano-tef6686.jpg)

---

## Directory Layout (Single Source of Truth)

The 5 legacy split directories (`TEF6686-arduino-F8602/`, `TEF6686-arduino-F8602-plus/`, `TEF6686-arduino-F8605/`, `TEF6686GTK102/`, `TEF6686GTK102-pro/`) have been consolidated into a single canonical directory **`tef6686-nano-xdr/`** (legacy copies remain accessible in Git history):

```text
other/firmware-arduino-nano/
├── README.md                        # English documentation
├── README.zh.md                     # Simplified Chinese documentation
├── wiring-nano-tef6686.jpg          # Nano + TEF6686 wiring reference photo
└── tef6686-nano-xdr/
    ├── tef6686-nano-xdr.ino         # Unified sketch (built on hardware-verified F8602-plus)
    ├── config.h                     # Compile-time flags (patch / crystal / G&Z mode / I2S)
    ├── tef_patch_v102.h             # Raw V102 p224 (F8602) patch + LUT (-520 B I2C headers)
    ├── tef_patch_v205.h             # Raw V205 p512 (F8605) patch + LUT (-492 B I2C headers)
    └── tef_init_presets.h           # Shared INIT_SET1..4 and AMFilterMap / FMFilterMap
```

---

## `config.h` Compile-Time Flags

All options can be edited directly in [`tef6686-nano-xdr/config.h`](./tef6686-nano-xdr/config.h) or overridden via `arduino-cli`'s `--build-property "compiler.cpp.extra_flags=..."` without modifying source files:

| Macro | Default | Options | Description |
| --- | --- | --- | --- |
| `TEF_PATCH_V102` / `TEF_PATCH_V205` | `TEF_PATCH_V102=1` | Choose one | `TEF_PATCH_V102` targets F8602 / V102 p224 (hardware-verified default); `TEF_PATCH_V205` targets F8605 / V205 p512. |
| `TEF_XTAL_KHZ` | `9216UL` | `9216UL` / `4000UL` / `12000UL`, etc. | TEF6686 reference crystal frequency in kHz (default `9216`). Pair with `TEF_XTAL_TYPE` (`0`=crystal, `1`=external clock). |
| `TEF_G_CMD_MODE` | `0` (`TEF_G_CMD_MODE_IF_RF`) | `0` / `1` | `0` (F8602-plus / classic TEF-GTK): `G<rf><if>` sets IF+/RF+ gain offsets; `Z0..Z3` switches `INIT_SET1..4`.<br>`1` (`TEF_G_CMD_MODE_EQ_IMS`, `fm-dx-webserver` / canonical): `G<eq><ims>` controls cEQ (`0x16`) and iMS (`0x14`); `Z0..Z3` echoes as a single-SMA antenna placeholder and strips `INIT_SET2..4` to save Flash. |
| `ENABLE_I2S_OUT` | `0` | `0` / `1` | Enables TEF6686 `IIS_SD_1` I2S master digital audio output (16-bit I2S, 48 kHz) after init. Disabled by default so analog-only Nano boards do not drive floating I2S pins. |

---

## Build & Upload Commands

Old-bootloader Arduino Nano boards (ATmega328P) use `--fqbn arduino:avr:nano:cpu=atmega328old`:

```sh
# 1. Default variant: V102 (F8602) + 9216 kHz + classic IF/RF mode (F8602-plus equivalent)
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  other/firmware-arduino-nano/tef6686-nano-xdr

# 2. V205 variant: V205 (F8605) + 9216 kHz (F8605 upgrade equivalent)
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  --build-property "compiler.cpp.extra_flags=-DTEF_PATCH_V205=1" \
  other/firmware-arduino-nano/tef6686-nano-xdr

# 3. fm-dx-webserver + I2S variant: V102 + 9216 kHz + I2S out + G<eq><ims>/Z placeholder
arduino-cli compile --fqbn arduino:avr:nano:cpu=atmega328old \
  --build-property "compiler.cpp.extra_flags=-DENABLE_I2S_OUT=1 -DTEF_G_CMD_MODE=1" \
  other/firmware-arduino-nano/tef6686-nano-xdr
```

Upload to a board (check the serial port first via `arduino-cli board list`):

```sh
arduino-cli upload -p <serial_port> --fqbn arduino:avr:nano:cpu=atmega328old \
  other/firmware-arduino-nano/tef6686-nano-xdr
```

---

## Consolidation Notes & Fixed `GTK102-pro` Bugs

Built on the hardware-verified `TEF6686-arduino-F8602-plus` baseline, retaining all board fixes:

- **Line-ending compatibility**: Startup handshake accepts `x\n`, `x\r\n`, and `x\r`; command parsing ignores `\r` across Linux, macOS, and Windows serial tools.
- **TEF6686 active-state fix**: Explicitly calls `APPL_Set_OperationMode(0)` after init to enter FM active (`state=3`); reads 6-word FM quality and outputs `0,0,0` when status is `0xFFFA`.
- **FMDX scan compatibility**: Supports `Sa`/`Sb`/`Sc`/`Sf`/`Sw`/`Sz`/`H`/`J`/`K`; scans are interruptible and restore the previous frequency and filter settings.
- **Explicit `INIT_SET1` load**: After stripping raw patch headers, `tef_boot_init()` explicitly sends `INIT_SET1` (including DAC L/R routing), eliminating the legacy reliance on linker-adjacent arrays without a `0x00` terminator.

Useful enhancements absorbed from `GTK102-pro`:

- `I<ms>` dynamically adjusts signal-quality reporting interval (default `66 ms`).
- `E` (last I2C write error code & byte count) and `e` (7-bit I2C bus scan) diagnostics, with `Wire.setWireTimeout(10000, true)`.
- `G<eq><ims>` and `Z` antenna placeholder as an opt-in mode (`TEF_G_CMD_MODE=1`).
- Optional `ENABLE_I2S_OUT` master digital audio output switch.

4 known `GTK102-pro` bugs explicitly **removed / fixed**:

1. **Wrong default crystal**: Legacy `GTK102-pro` defaulted to `4000 kHz`; restored to `9216 kHz` (`TEF_XTAL_KHZ=9216UL`).
2. **Bandwidth overflow & 10x unit error**: Legacy `GTK102-pro` stored `scan_bandwidth_hz` in `uint16_t` (truncating >65,535 Hz) and divided by `1000` instead of `100`; fixed to `uint32_t` with TEF API **`0.1 kHz` (`/ 100`)** units.
3. **Negative filter index OOB read**: Legacy `GTK102-pro` indexed `FMFilterMap`/`AMFilterMap` directly when `current_filter == -1`; now routed through bounds-checked helpers.
4. **Runtime `x` typo**: Legacy `GTK102-pro` replied `"OB"` on runtime `x`; fixed to reply `"OK"`.

---

## Build Size Verification (`arduino:avr:nano:cpu=atmega328old`)

Measured with `arduino-cli --warnings all` (zero sketch warnings) against the legacy `F8602-plus` baseline (`19,756 B` Flash / `517 B` RAM):

| Build Variant | Flash (max 30,720 B) | RAM (max 2,048 B) | Status |
| --- | --- | --- | --- |
| Legacy `F8602-plus` baseline | `19,756 B` (64%) | `517 B` (25%) | Hardware-verified (historical baseline) |
| Default: V102 + 9216 kHz (`F8602-plus` equiv.) | `19,842 B` (64%) | `520 B` (25%) | Compiled cleanly (0 warnings); pending board retest |
| V205 + 9216 kHz (`F8605` upgrade equiv.) | `19,498 B` (63%) | `520 B` (25%) | Compiled cleanly (0 warnings); pending board test |
| V102 + 9216 kHz + `ENABLE_I2S_OUT=1` + `TEF_G_CMD_MODE=1` | `18,134 B` (59%) | `516 B` (25%) | Compiled cleanly (0 warnings); pending board test |

> Note: Stripping I2C patch headers saves 520 B (V102) and 492 B (V205) of Flash, offsetting the added `I`/`E`/`e` and I2C timeout logic. Under `TEF_G_CMD_MODE=1`, unused `INIT_SET2..4` tables are also dropped, saving 1,622 B vs. baseline.

---

## Notes

- Old-bootloader Arduino Nano boards require `arduino:avr:nano:cpu=atmega328old`.
- Do not judge TEF6686 demodulation health purely by echoed frequency commands. If I2C responds but there is no signal, verify `TEF_XTAL_KHZ` and `TEF_PATCH_V102` / `TEF_PATCH_V205`, and use `e` / `E` to inspect I2C communication.
- When pairing with `fm-dx-webserver` (which sends `G00..G11` for cEQ/iMS), compile with `TEF_G_CMD_MODE=1`.
