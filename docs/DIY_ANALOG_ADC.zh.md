# 裸模组 DIY 指南：外置 PCM1808 模拟 ADC（`tef-analog-adc`）

[English](DIY_ANALOG_ADC.md) | **简体中文**

> **何时需要阅读本指南？**
> 主流 `headless_esp32s3` 方案直接连接 TEF668x 原生数字 I2S 引脚（默认 `tef-digital-i2s`）。**仅当你手上的 TEF668x 裸模组未引出数字 I2S 引脚、只有模拟 `L/R` 音频输出**，且希望通过外置 **PCM1808** 模拟 ADC 采集音频并转发至 ESP32-S3 USB UAC / 网络音频流时，才需要参考本文。

---

## 1. 音频 Profile 对照

| Profile 名称（`audio.profile`） | ESP32-S3 I2S 角色 | I2S 位深与采样率 | `MCLK` 引脚 | 硬件信号路径 |
| --- | --- | --- | --- | --- |
| `tef-digital-i2s` *(默认)* | 从机（Slave） | 16-bit @ 48 kHz | 不启用（`-1`） | TEF668x 原生数字 I2S -> ESP32-S3 |
| `tef-analog-adc` *(可选 DIY 兼容)* | **主机（Master）** | 32-bit @ 48 kHz（转 16-bit USB UAC） | `GPIO 7` | TEF668x 模拟 `L/R` -> 外置 `PCM1808` ADC -> ESP32-S3 |

---

## 2. 接线参考（ESP32-S3 + TEF668x 裸模组 + PCM1808）

### I2C 控制线（ESP32-S3 <-> TEF668x）

| 信号 | ESP32-S3 GPIO | TEF668x 引脚 | 说明 |
| --- | --- | --- | --- |
| I2C SDA | `GPIO 8` | `SDA` | 建议 4.7 kΩ 上拉至 3.3 V |
| I2C SCL | `GPIO 9` | `SCL` | 建议 4.7 kΩ 上拉至 3.3 V |

### 模拟音频线（TEF668x -> PCM1808）

| TEF668x 输出 | PCM1808 输入 | 说明 |
| --- | --- | --- |
| `LCH`（模拟左声道） | `LIN` | 模拟走线尽量短，远离高频数字/USB 线 |
| `RCH`（模拟右声道） | `RIN` | 模拟走线尽量短 |
| `GND` | `AGND` / `GND` | 推荐单点共地，降低数字底噪串扰 |

### 数字 I2S 线（PCM1808 <-> ESP32-S3）

| 信号 | ESP32-S3 GPIO | PCM1808 引脚 | 方向（`tef-analog-adc`） |
| --- | --- | --- | --- |
| I2S MCLK | `GPIO 7` | `SCKI` | ESP32-S3 -> PCM1808（主时钟） |
| I2S BCLK | `GPIO 5` | `BCK` | ESP32-S3 -> PCM1808 |
| I2S WS (LRCK) | `GPIO 4` | `LRCK` | ESP32-S3 -> PCM1808 |
| I2S DATA | `GPIO 6` | `DOUT` | PCM1808 -> ESP32-S3 |

### PCM1808 模式跳线（从机 + 24-bit I2S）

将 PCM1808 配置为 **从机模式 + 标准 I2S 格式**：
- `MD0 = GND`，`MD1 = GND`（从机模式，由 ESP32-S3 提供 `SCKI`/`BCK`/`LRCK`）
- `FMT = GND`（I2S 格式）
- 供电遵循芯片手册：`VCC = 5 V`（模拟供电）、`VDD = 3.3 V`（数字 I/O 供电）。

> **防总线冲突警告**：切勿将 TEF668x 的数字 I2S 时钟线与 PCM1808 同时并联在 `GPIO 4/5` 上。启用 `tef-analog-adc` 后，ESP32-S3 会作为 I2S 主机主动驱动 `WS` 和 `BCLK`。

---

## 3. 启用 `tef-analog-adc` 的两种方式

### 方式一：运行时切换（推荐，写入 NVS 持久生效）

直接刷写标准 `headless_esp32s3` 固件，然后切换音频 Profile：
1. 在设备 **Web UI -> 设置 -> 音频 Profile** 选择 `tef-analog-adc`（或在 XDR 握手前通过串口发送管理命令 `AS,tef-analog-adc`）；
2. **重启** ESP32-S3，使 I2S 驱动切换为主机模式并在 `GPIO 7` 输出 `MCLK`。

### 方式二：编译期设为默认配置

编译时叠加 `sdkconfig.defaults.audio-tef-analog-adc`：

```bash
idf.py -DBOARD=headless_esp32s3 \
  -DSDKCONFIG_DEFAULTS="boards/headless_esp32s3/sdkconfig.defaults;sdkconfig.defaults.audio-tef-analog-adc" \
  -B build/headless_esp32s3_adc \
  -DSDKCONFIG=sdkconfig.headless_esp32s3_adc \
  build flash
```

叠加项内容如下：
```ini
CONFIG_AUDIO_SOURCE_EXTERNAL_I2S=y
# CONFIG_AUDIO_SOURCE_TEF6686_I2S is not set
CONFIG_AUDIO_EXTERNAL_I2S_MCLK_PIN=7
```

---

## 4. 实战折腾经验与注意事项

- **电源与底噪处理**：USB 5 V 直接给 PCM1808 模拟端供电往往会带入高频开关杂音，给模拟供电加一级 LC 滤波或独立低噪声 LDO 可明显改善底噪。
- **模拟电平匹配**：适当控制 TEF668x 输出音量，避免 PCM1808 输入削波失真；如需补益，可在 Web UI 中微调数字增益。
- **不建议通过模拟 ADC 做零中频 IQ 实验**：多数 TEF668x 模组的 `LCH`/`RCH` 带有隔直电容，会衰减直流及近直流基带分量；实验性零中频 IQ 请使用引出原生数字 I2S 的模组（`tef-digital-i2s`）。
- **安全默认回落**：NVS 中未保存 `audio/profile` 键时，固件默认以最安全的 `tef-digital-i2s`（ESP32-S3 I2S 从机、不驱动 MCLK）启动，避免在原生数字 I2S 硬件上造成驱动冲突。
