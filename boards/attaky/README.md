# Attaky ESP32-S3 Board Profile

> **Status: Experimental / Untested on physical hardware.**
> This BSP skeleton builds cleanly under ESP-IDF v5.3.1, but the SPI display pin mapping and peripheral runtime behavior have **not** yet been verified on a physical Attaky unit.

## Hardware Profile

- **MCU**: ESP32-S3
- **Display**: ST7789 320x240 RGB565 (via `main/ui/ui_display_st7789.c`)
- **Tuner I2C Bus (Port 0)**: SDA GPIO 42, SCL GPIO 41 (400 kHz)
- **Auxiliary I2C Bus (Port 1)**: SDA GPIO 2, SCL GPIO 1 (400 kHz)
  - `AW9523` @ `0x59`: 8-key input matrix on Port 0 + FT6636 reset on P13
  - `FT6636` @ `0x38`: capacitive touch panel (abstracted via `ui_touch_ops_t`)
  - Optional fuel gauge: `INA219` @ `0x44` or `MAX17048` @ `0x36`
- **Direct GPIO Key**: BW button on GPIO 38 (active-low with pull-up)
- **Backlight**: LEDC PWM on GPIO 14 (5 kHz, 10-bit)

## Build

```bash
./scripts/build_board.sh attaky
```

Verify the ST7789 SPI pins (`MOSI=11`, `SCLK=12`, `CS=10`, `DC=9`, `RST=13`) against your specific Attaky hardware revision before flashing.
