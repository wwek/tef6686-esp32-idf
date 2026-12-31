# DIY Bare Module Guide: External PCM1808 Analog ADC (`tef-analog-adc`)

**English** | [简体中文](DIY_ANALOG_ADC.zh.md)

> **When do you need this guide?**
> Most `headless_esp32s3` and `display_esp32s3` setups connect directly to the **NXP TEF6686** native digital I2S pins (`tef-digital-i2s`, default). Use this guide **only** if you are building with a bare TEF6686 breakout module that exposes **analog L/R audio only** (no digital I2S pins broken out) and want to feed audio into ESP32-S3 USB UAC / network streaming via an external **PCM1808** I2S ADC board. Both `headless_esp32s3` and `display_esp32s3` share the exact same I2S/I2C GPIO mapping (`WS=4`, `BCLK=5`, `DATA=6`, `MCLK=7`, `SDA=8`, `SCL=9`).

---

## 1. Profile Comparison

| Profile Name (`audio.profile`) | ESP32-S3 I2S Role | I2S Bit Depth | `MCLK` Pin | Hardware Path |
| --- | --- | --- | --- | --- |
| `tef-digital-i2s` *(Default)* | Slave | 16-bit @ 48 kHz | Not used (`-1`) | TEF6686 native digital I2S -> ESP32-S3 |
| `tef-analog-adc` *(Optional DIY fallback)* | **Master** | 32-bit @ 48 kHz (converted to 16-bit USB UAC) | `GPIO 7` | TEF6686 analog `L/R` -> External `PCM1808` ADC -> ESP32-S3 |

---

## 2. Wiring Reference (ESP32-S3 + Bare TEF6686 + PCM1808)

### Topology Diagram (`HW-935 PCM1808` -> `ESP32-S3`)

> **GPIO Mapping Note**: The reference diagram below illustrates the analog-to-I2S signal topology (`TEF analog L/R -> PCM1808 -> ESP32-S3`). For the exact GPIO pins used by `tef6686-esp32-idf`, always follow the pinout tables right below (`WS=GPIO4`, `BCLK=GPIO5`, `DATA=GPIO6`, `MCLK=GPIO7`, `SDA=GPIO8`, `SCL=GPIO9`).

![HW-935 PCM1808 to ESP32-S3 Wiring Reference](assets/pcm1808-esp32s3-wiring-reference.png)

### I2C Control (ESP32-S3 <-> TEF6686)

| Signal | ESP32-S3 GPIO | TEF6686 Pin | Notes |
| --- | --- | --- | --- |
| I2C SDA | `GPIO 8` | `SDA` | 4.7 kΩ pull-up to 3.3 V |
| I2C SCL | `GPIO 9` | `SCL` | 4.7 kΩ pull-up to 3.3 V |

### Analog Audio (TEF6686 -> PCM1808)

| TEF6686 Output | PCM1808 Input | Notes |
| --- | --- | --- |
| `LCH` (Analog Left) | `LIN` | Keep analog traces short and shielded from SPI/USB lines |
| `RCH` (Analog Right) | `RIN` | Keep analog traces short |
| `GND` | `AGND` / `GND` | Star-ground analog GND to minimize digital whine |

### Digital I2S (PCM1808 <-> ESP32-S3)

| Signal | ESP32-S3 GPIO | PCM1808 Pin | Direction (`tef-analog-adc`) |
| --- | --- | --- | --- |
| I2S MCLK | `GPIO 7` | `SCKI` | ESP32-S3 -> PCM1808 (master clock) |
| I2S BCLK | `GPIO 5` | `BCK` | ESP32-S3 -> PCM1808 |
| I2S WS (LRCK) | `GPIO 4` | `LRCK` | ESP32-S3 -> PCM1808 |
| I2S DATA | `GPIO 6` | `DOUT` | PCM1808 -> ESP32-S3 |

### PCM1808 Mode Strapping (Slave 24-bit I2S)

Set PCM1808 into **Slave Mode + I2S Format**:
- `MD0 = GND`, `MD1 = GND` (Slave mode, driven by ESP32-S3 `SCKI`/`BCK`/`LRCK`)
- `FMT = GND` (I2S format)
- Supply `VCC = 5 V` (analog rail) and `VDD = 3.3 V` (digital I/O rail), per the PCM1808 datasheet.

> **Hardware safety warning (bus contention)**: Never wire both TEF6686 I2S clock pins (`WS`/`BCLK`) and PCM1808 clock pins to `GPIO 4/5` at the same time. Under `tef-analog-adc`, ESP32-S3 actively drives `WS` and `BCLK` as I2S master.

---

## 3. Reference Bare Modules & Bench Photos

### Gaoxinchang 10-Pin Analog-Only TEF6686 Module (`TES-6686S`)

![Gaoxinchang 10-pin TEF6686 Pinout](assets/gaoxinchang-tef6686-10pin-pinout.png)

### XF `TDQ-230V-186(R)` 10-Pin Analog-Only Module

![XF TDQ-230V-186R 10-pin Module](assets/xf-tdq-230v-186r-10pin-module.png)

### ESP32-S3-N16R8 + Bare TEF6686 Perfboard Bench Reference

![ESP32-S3 and Gaoxinchang TEF6686 Bench Wiring](assets/gaoxinchang-tef6686-esp32s3-wiring.jpg)

### NXP TEF6686HN Chip Pinout Reference

![TEF6686HN QFN32 Pinout](assets/tef6686-pin.png)

---

## 4. Enabling `tef-analog-adc`

### Option A: Switch at Runtime (Recommended, Persisted in NVS)

Keep the standard `headless_esp32s3` firmware and switch the audio profile in NVS:
1. Open the embedded **Web UI -> Settings -> Audio Profile** (or send serial management command `AS,tef-analog-adc` before XDR handshake);
2. **Reboot** the ESP32-S3 so the I2S driver re-initializes in master mode with `MCLK` enabled on `GPIO 7`.

### Option B: Compile with `tef-analog-adc` as Default

Overlay `sdkconfig.defaults.audio-tef-analog-adc`:

```bash
idf.py -DBOARD=headless_esp32s3 \
  -DSDKCONFIG_DEFAULTS="boards/headless_esp32s3/sdkconfig.defaults;sdkconfig.defaults.audio-tef-analog-adc" \
  -B build/headless_esp32s3_adc \
  -DSDKCONFIG=sdkconfig.headless_esp32s3_adc \
  build flash
```

The overlay sets:
```ini
CONFIG_AUDIO_SOURCE_EXTERNAL_I2S=y
# CONFIG_AUDIO_SOURCE_TEF6686_I2S is not set
CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN=7
```

---

## 5. Practical DIY Notes & Limitations

- **Power & Ground Noise**: USB 5 V rails often carry switching noise into PCM1808's analog 5 V supply. Adding an LC filter or clean LDO for the PCM1808 analog stage significantly reduces the noise floor.
- **Analog Level Matching**: Keep TEF6686 output volume below clipping levels to avoid saturating the PCM1808 input stage; fine-tune digital gain in the Web UI if needed.
- **Experimental IQ Not Recommended over Analog ADC**: Most TEF6686 breakout boards place DC-blocking coupling capacitors on `LCH`/`RCH`, which distort DC/near-DC baseband signals. For experimental zero-IF I/Q work, use a module with native digital I2S (`tef-digital-i2s`).
- **Return to Default**: If no saved NVS key exists (`audio/profile`), firmware always boots safely into `tef-digital-i2s` (ESP32-S3 I2S slave, no MCLK driven) to prevent bus contention on standard digital boards.
