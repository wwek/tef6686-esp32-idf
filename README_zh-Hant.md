# tef6686-esp32-idf

[![Status](https://img.shields.io/badge/Status-Early%20Preview%20%2F%20Experimental-amber)](#硬體板級支援清單與狀態)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#硬體板級支援清單與狀態)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md) | [简体中文](README_zh.md) | **繁體中文** | [日本語](README_ja.md) | [한국어](README_ko.md)

> **早期預覽與實驗驗證提示（Early Preview / Experimental）**：`tef6686-esp32-idf` 目前所有板級均處於**早期開發與硬體驗證階段**，尚未成熟，後續仍可能有介面與設定調整。誠摯歡迎社群朋友在真實硬體上實測回饋、提交 Issue 或 PR！

面向 **NXP TEF6686** 調諧器的原生 **ESP-IDF** 多板級韌體（僅實測驗證 **TEF6686**；同系列 `TEF6687/6688/6689` 理論相容暫存器但**未經實板驗證**）——零 Arduino 相依，一套核心程式碼同時支援 **無頭 USB-C / 網路調諧器（`ESP32-S3`）** 與 **帶螢幕與旋鈕的可攜式/桌上型收音機（`ESP32` + ILI9341，包含經典 `PE5PVB/TEF6686_ESP32` DIY 參考板與 Deepelec `DP-666`）**。

---

## 核心特性

| 類別 | 能力說明 |
| --- | --- |
| **支援調諧晶片** | NXP **`TEF6686`**（實測驗證；開機自動偵測 `V102/p224` 與 `V205/p512` 補丁；支援 `4 / 9.216 / 12 / 55 MHz` 晶振 NVS 持久化）。`TEF6687/6688/6689` 理論相容同系列暫存器，但**未經實板驗證**。 |
| **波段與解調模式** | `FM`（65–108 MHz）、`OIRT`、`AIR`（航空 108–137+ MHz）、`LW`、`MW`、`SW`；支援 WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar 立體聲；實驗性 IQ 與鑑頻器（DISC）輸出 |
| **訊號與 DSP 處理** | 自動/手動 IF 頻寬、自訂 FM/AM 濾波器、去加重（`50/75 us`）、RF AGC、iMS 多徑抑制、通道 EQ、FMSI、軟靜音、FM 峰值頻偏與 MPX 頻譜擷取 |
| **完整 RDS / RBDS** | `PI`、`PS`、捲動 `RadioText (RT)`、`PTY` / `PTYN`、`TP` / `TA` / `M/S`、`CT` 與 `AF` 備選頻率計數 |
| **遠端控制協定** | USB CDC / `xdrd` 相容 TCP（`:7373`）/ BLE SPP 承載 `XDR-GTK` 與 V3 `@` 擴充指令；內建響應式 Web 控制台與 REST API |
| **音訊通路** | `headless_esp32s3`：TEF668x 原生數位 I2S -> USB-C UAC（48 kHz 16-bit 立體聲）+ WebSocket / RTP / RTSP；`pe5pvb_esp32_ili9341` 與 `dp666`：TEF668x 類比 L/R 直出 + 硬體功放靜音控制 |
| **四層解耦本地精密儀器 UI** | 原生 `esp_lcd` ILI9341 320×240 驅動抽象（`ui_display_ops_t` + 乒乓雙緩衝 DMA 同步）、語意化輸入事件（`ui_action_t`）、跨板級共享 `ui_presenter` + `ui_layout_320x240`、本地音量控制與靜音、可設定自動休眠與首按喚醒（Off/30s/60s/5m）、DP-666 PCA9555 數字鍵盤直輸頻率、16 槽位 NVS 記憶頻道、本地即時頻譜掃描、設定選單 |
| **雙控無縫共存** | 本地旋鈕/按鍵/數字鍵盤與透過 USB / XDR-TCP（`TEFDeck`）/ Web UI 傳入的遠端指令共享同一執行緒安全 `tuner_controller` 狀態來源，雙向即時同步、零死結 |

---

## 與 TEFDeck 協同架構

`tef6686-esp32-idf` 作為統一底層接收引擎，與 **[TEFDeck](https://github.com/wwek/tef-deck)**（桌面/行動裝置精密 DX 控制台）以及 `xdr-gtk`、`fm-dx-webserver` 無縫協同：

```
                         +---------------------------------------------------+
                         |            TEFDeck / xdr-gtk / Web 瀏覽器          |
                         |  (USB CDC + UAC  |  XDR-TCP :7373  |  HTTP API)   |
                         +-------------------------+-------------------------+
                                                   |
         +-----------------------------------------+-----------------------------------------+
         |                        tef6686-esp32-idf  (ESP-IDF v5.3.1)                        |
         |                                                                                   |
         |  +-----------------+   +--------------------+   +------------------------------+  |
         |  | 通訊傳輸層       |   | L1 Radio Core      |   | L2-L4 本地 UI（按需編譯）     |  |
         |  | - USB CDC/UAC   |<->| tuner_controller   |<->| (CONFIG_TEF_UI_ENABLED=y)    |  |
         |  | - XDR-TCP :7373 |   | app_settings (NVS) |   | - L2: display_ops/input_ops  |  |
         |  | - BLE SPP       |   | rds_decoder        |   | - L3: ui_presenter（純 C）    |  |
         |  | - Wi-Fi Web UI  |   | tuner_spectrum     |   | - L4: ui_layout_320x240      |  |
         |  +-----------------+   +---------+----------+   +------------------------------+  |
         |                                  | I2C (400 kHz)                                  |
         |                        +---------v----------+                                     |
         |                        |    NXP TEF6686     |                                     |
         |                        +--------------------+                                     |
         +-----------------------------------------------------------------------------------+
```

> **四層解耦架構設計**：請參閱 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) 與 [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)，內含單向依賴邊界與 **「如何新增板級/新螢幕」** 分步指南。

---

## 硬體板級支援清單與狀態

透過 `-DBOARD=<board_id>` 或 `./scripts/build_board.sh <board_id>` 一鍵切換目標晶片與腳位設定；無頭板級維持 `CONFIG_TEF_UI_ENABLED=n`，**零位元組**螢幕/按鍵程式碼開銷。

| 板級 ID (`BOARD`) | 主控晶片 (MCU) | 螢幕 | 本地輸入 | 音訊通路 | 通訊與控制 | 一行編譯指令 | 目前狀態 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3`（[詳細說明](boards/headless_esp32s3/README.md)） | ESP32-S3（`N16R8` 16MB / `--flash8m` `N8R8` 8MB，8MB PSRAM） | 無（Headless） | 無 | TEF668x 數位 I2S -> USB-C UAC、RTP、RTSP、WS | USB CDC、Wi-Fi Web UI、XDR-TCP、BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **實驗驗證階段（Experimental / Verification）** |
| `pe5pvb_esp32_ili9341` | ESP32（`WROOM-32`，4MB Flash，無需 PSRAM） | ILI9341 320×240 SPI TFT + PWM 背光 | 旋轉編碼器 + 4 按鍵（ENC/BAND/BW/MODE）+ 電池 ADC | TEF 類比 L/R 直出 + 功放靜音 GPIO | 本地精密儀器 UI、Wi-Fi Web UI、XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **實驗驗證 · 編譯通過待實板測試** |
| `dp666` | ESP32（Deepelec DP-666，4MB Flash） | ILI9341 320×240 SPI TFT（反色 `INVON`、180°）+ PWM 背光 | 反轉旋轉編碼器 + 4 按鍵 + PCA9555 I2C 12 鍵數字鍵盤 + 電池 ADC | TEF 類比 L/R 直出 + 功放靜音 GPIO | 本地精密儀器 UI、Wi-Fi Web UI、XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh dp666` | **實驗驗證 · 編譯通過待實板測試** |
| `esp32s3_st7789` / `esp32_oled_ssd1306` | ESP32-S3 / ESP32（通用彩屏 / 精簡 OLED 衍生板） | ST7789（320×240 / 240×240）或 SSD1306（128×64 OLED） | 編碼器 / 按鍵 / I2C 鍵盤 | 類比 / I2S | 本地 UI、USB/Wi-Fi Web UI、XDR-TCP | *規劃中* | **規劃中（Planned）** |

> **支援範圍與驗證說明**：目前所有目標板均處於早期開發與驗證階段。`headless_esp32s3` 正在持續實板驗證；`pe5pvb_esp32_ili9341` 與 `dp666` 已通過 `ESP-IDF v5.3.1 (esp32)` 全量編譯與主機端單元測試，尚待實板聯調。封閉非 ESP32 硬體架構的商業整機（如 Qodosen DX-286 / SR-286）因主控晶片不同，不在本韌體支援範圍內。

---

## 快速編譯與燒錄

需先啟用 **ESP-IDF v5.3.1**、安裝 `gzip` 與 `python3`：

```bash
# 無頭板 ESP32-S3（預設 16MB N16R8；8MB 加 --flash8m）
./scripts/build_board.sh headless_esp32s3

# 經典 PE5PVB 相容帶螢幕板 ESP32 + ILI9341 320x240
./scripts/build_board.sh pe5pvb_esp32_ili9341

# Deepelec DP-666（ESP32 + ILI9341 + PCA9555 12 鍵數字鍵盤）
./scripts/build_board.sh dp666
```

編譯產物輸出至 `output/<variant>/`，包含 `app.bin`、合併映像檔 `flash.bin`、`MANIFEST.txt` 與 `SHA256SUMS.txt`。完整腳位表請參閱 [README.md](README.md#board-pinouts) 與 [boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)。

---

## 文件與安全政策

- 四層解耦架構與新板級移植指南：[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)
- 無頭 ESP32-S3 板級說明：[boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)
- 裸模組 DIY 外置 PCM1808 類比 ADC 指南：[docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) | [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md)
- 安全策略與網路暴露邊界：[SECURITY.md](SECURITY.md) | [SECURITY.zh.md](SECURITY.zh.md)
- 版本更新日誌：[CHANGELOG.md](CHANGELOG.md) | [CHANGELOG_zh.md](CHANGELOG_zh.md)

---

## 純接收（RX-Only）合規與免責聲明

本專案為面向 NXP TEF668x 廣播接收晶片的開源 **純接收（RX-Only）** DIY 韌體與參考實作，**不具備任何射頻發射能力**，亦非商業認證產品或法律意見。

- 建置、燒錄、修改或聯網使用前，使用者應自行遵守所在地無線電頻譜、廣播電視、電信、隱私與著作權等相關法規。
- 預設邊界為本地接收與可信區域網路/USB 控制；切勿將 `:7373` / `:80` 控制介面或音訊串流直接暴露至公網，遠端連線請搭配 Tailscale / VPN / SSH 加密通道（詳見 [SECURITY.md](SECURITY.md)）。
- 本軟體依據 **GNU General Public License v3.0 (GPL-3.0)** 按「現狀（AS IS）」提供，不附帶任何明示或默示擔保。詳見 [LICENSE](LICENSE) 與 [NOTICE](NOTICE)。

## 上游致謝

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)**（GPL-3.0）
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)**（GPL-3.0）
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)**
- **[TEFDeck](https://github.com/wwek/tef-deck)**
