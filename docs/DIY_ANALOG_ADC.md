# DIY Bare Module Guide: External PCM1808 Analog ADC (`tef-analog-adc`)

**English** | [简体中文](DIY_ANALOG_ADC.zh.md)

> **When do you need this guide?**
> Most `headless_esp32s3` setups connect directly to the TEF668x native digital I2S pins (`tef-digital-i2s`, default). Use this guide **only** if you are building with a bare TEF668x breakout module that exposes **analog L/R audio only** (no digital I2S pins broken out) and want to feed audio into ESP32-S3 USB UAC / network streaming via an external **PCM1808** I2S ADC board.

---

## 1. Profile Comparison

| Profile Name (`audio.profile`) | ESP32-S3 I2S Role | I2S Bit Depth | `MCLK` Pin | Hardware Path |
| --- | --- | --- | --- | --- |
| `tef-digital-i2s` *(Default)* | Slave | 16-bit @ 48 kHz | Not used (`-1`) | TEF668x native digital I2S -> ESP32-S3 |
| `tef-analog-adc` *(Optional DIY fallback)* | **Master** | 32-bit @ 48 kHz (converted to 16-bit USB UAC) | `GPIO 7` | TEF668x analog `L/R` -> External `PCM1808` ADC -> ESP32-S3 |

---

## 2. Wiring Reference (ESP32-S3 + Bare TEF668x + PCM1808)

### I2C Control (ESP32-S3 <-> TEF668x)

| Signal | ESP32-S3 GPIO | TEF668x Pin | Notes |
| --- | --- | --- | --- |
| I2C SDA | `GPIO 8` | `SDA` | 4.7 kΩ pull-up to 3.3 V |
| I2C SCL | `GPIO 9` | `SCL` | 4.7 kΩ pull-up to 3.3 V |

### Analog Audio (TEF668x -> PCM1808)

| TEF668x Output | PCM1808 Input | Notes |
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

> **Hardware safety warning (bus contention)**: Never wire both TEF668x I2S clock pins (`WS`/`BCLK`) and PCM1808 clock pins to `GPIO 4/5` at the same time. Under `tef-analog-adc`, ESP32-S3 actively drives `WS` and `BCLK` as I2S master.

---

## 3. Enabling `tef-analog-adc`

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

## 4. Practical DIY Notes & Limitations

- **Power & Ground Noise**: USB 5 V rails often carry switching noise into PCM1808's analog 5 V supply. Adding an LC filter or clean LDO for the PCM1808 analog stage significantly reduces the noise floor.
- **Analog Level Matching**: Keep TEF668x output volume below clipping levels to avoid saturating the PCM1808 input stage; fine-tune digital gain in the Web UI if needed.
- **Experimental IQ Not Recommended over Analog ADC**: Most TEF668x breakout boards place DC-blocking coupling capacitors on `LCH`/`RCH`, which distort DC/near-DC baseband signals. For experimental zero-IF I/Q work, use a module with native digital I2S (`tef-digital-i2s`).
- **Return to Default**: If no saved NVS key exists (`audio/profile`), firmware always boots safely into `tef-digital-i2s` (ESP32-S3 I2S slave, no MCLK driven) to prevent bus contention on standard digital boards.
