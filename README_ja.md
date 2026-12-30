# tef6686-esp32-idf

[![Status](https://img.shields.io/badge/Status-Early%20Preview%20%2F%20Experimental-amber)](#ハードウェアボード対応状況マトリクス)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#ハードウェアボード対応状況マトリクス)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md) | [简体中文](README_zh.md) | [繁體中文](README_zh-Hant.md) | **日本語** | [한국어](README_ko.md)

> **早期プレビュー・実験段階のお知らせ（Early Preview / Experimental）**：`tef6686-esp32-idf` の全ボードターゲットは現在**初期開発および実機検証フェーズ**にあり、まだ成熟していません。仕様・設定変更が入る可能性があります。実機での検証フィードバック、ピン配置の報告、Issue、PR を歓迎します。

**NXP TEF6686** チューナー向けのネイティブ **ESP-IDF** マルチボード受信ファームウェアです（実機検証済みは **TEF6686** のみ；`TEF6687/6688/6689` は理論上同系列レジスタ互換ですが**実機未検証**です）。Arduino 依存ゼロで、**ヘッドレス USB-C / ネットワークチューナー（`ESP32-S3`）** から **液晶＋ロータリーエンコーダ搭載のポータブル／卓上ラジオ（`ESP32` + ILI9341：`PE5PVB/TEF6686_ESP32` 互換基板および Deepelec `DP-666`）** まで単一コアでサポートします。

---

## 主な機能

| カテゴリ | 機能概要 |
| --- | --- |
| **対応チューナー IC** | NXP **`TEF6686`**（実機検証済み；起動時に `V102/p224`・`V205/p512` を自動判別；`4 / 9.216 / 12 / 55 MHz` 水晶設定を NVS 保存）。`TEF6687/6688/6689` は同系列レジスタ互換想定ですが**実機未検証**です。 |
| **受信バンド・復調** | `FM`（65–108 MHz）、`OIRT`、`AIR`（108–137+ MHz）、`LW`、`MW`、`SW`；WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar Stereo；実験的 IQ・検波（DISC）出力 |
| **DSP・信号処理** | 自動／手動 IF 帯域幅、カスタム FM/AM フィルタ、ディエンファシス（`50/75 us`）、RF AGC、iMS マルチパス低減、Channel EQ、FMSI、ソフトミュート、FM 変調度・MPX スペクトラム |
| **RDS / RBDS デコード** | `PI`、`PS`、スクロール `RadioText (RT)`、`PTY` / `PTYN`、`TP` / `TA` / `M/S`、`CT`、`AF` 代替周波数カウント |
| **リモート制御プロトコル** | USB CDC / `xdrd` 互換 TCP（`:7373`）/ BLE SPP 上の `XDR-GTK` および V3 `@` 拡張プロトコル、内蔵レスポンシブ Web UI・REST API |
| **オーディオ経路** | `headless_esp32s3`：TEF668x ネイティブデジタル I2S -> USB-C UAC（48 kHz 16-bit ステレオ）+ WebSocket / RTP / RTSP；`pe5pvb_esp32_ili9341`・`dp666`：TEF668x アナログ L/R 直結＋アンプミュート GPIO 制御 |
| **4 層分離ローカル計測器 UI** | ネイティブ `esp_lcd` ILI9341 320×240 ドライバ（`ui_display_ops_t`・ピンポン DMA 同期）、抽象入力イベント（`ui_action_t`）、共通 `ui_presenter` + `ui_layout_320x240`、ローカル音量・ミュート、自動スリープ／初回復帰ガード（Off/30s/60s/5m）、DP-666 PCA9555 テンキー直接周波数入力、16 スロット NVS プリセット、帯域スペクトラムスキャン、設定メニュー |
| **ローカル・リモート双方向同期** | ローカルのエンコーダ／キー操作と USB / XDR-TCP（`TEFDeck`）/ Web UI からの制御が単一のスレッドセーフな `tuner_controller` 状態を共有し、デッドロックなしで即時同期 |

---

## TEFDeck との連携アーキテクチャ

`tef6686-esp32-idf` は **[TEFDeck](https://github.com/wwek/tef-deck)**（デスクトップ／モバイル精密 DX コンソール）および `xdr-gtk`、`fm-dx-webserver` と連携する共通受信エンジンとして動作します。

```
                         +---------------------------------------------------+
                         |            TEFDeck / xdr-gtk / Web Browser        |
                         |  (USB CDC + UAC  |  XDR-TCP :7373  |  HTTP API)   |
                         +-------------------------+-------------------------+
                                                   |
         +-----------------------------------------+-----------------------------------------+
         |                        tef6686-esp32-idf  (ESP-IDF v5.3.1)                        |
         |                                                                                   |
         |  +-----------------+   +--------------------+   +------------------------------+  |
         |  | Transports      |   | Layer 1 Radio Core |   | Layers 2-4 Local UI          |  |
         |  | - USB CDC/UAC   |<->| tuner_controller   |<->| (CONFIG_TEF_UI_ENABLED=y)    |  |
         |  | - XDR-TCP :7373 |   | app_settings (NVS) |   | - L2: display_ops/input_ops  |  |
         |  | - BLE SPP       |   | rds_decoder        |   | - L3: ui_presenter (pure C)  |  |
         |  | - Wi-Fi Web UI  |   | tuner_spectrum     |   | - L4: ui_layout_320x240      |  |
         |  +-----------------+   +---------+----------+   +------------------------------+  |
         |                                  | I2C (400 kHz)                                  |
         |                        +---------v----------+                                     |
         |                        |    NXP TEF6686     |                                     |
         |                        +--------------------+                                     |
         +-----------------------------------------------------------------------------------+
```

> **4 層分離アーキテクチャ**：Radio Core・Board BSP/HAL・共通 UI ロジック・解像度別レイアウトの依存境界および新規ボード移植手順は [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)（[中文版](docs/ARCHITECTURE.zh.md)）を参照してください。

---

## ハードウェアボード対応状況マトリクス

`-DBOARD=<board_id>` または `./scripts/build_board.sh <board_id>` でターゲットを切り替えられます。ヘッドレス構成では UI コードを一切コンパイルしません（`CONFIG_TEF_UI_ENABLED=n`）。

| Board ID | MCU | ディスプレイ | ローカル入力 | オーディオ経路 | 通信・制御 | ワンラインビルドコマンド | 現在の状態 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3`（[詳細ガイド](boards/headless_esp32s3/README.md)） | ESP32-S3（`N16R8` 16MB / `--flash8m` `N8R8` 8MB, 8MB PSRAM） | なし（Headless） | なし | TEF668x デジタル I2S -> USB-C UAC, RTP, RTSP, WS | USB CDC, Wi-Fi Web UI, XDR-TCP, BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **Experimental / Verification（検証段階）** |
| `pe5pvb_esp32_ili9341` | ESP32（`WROOM-32`, 4MB Flash, PSRAM 不要） | ILI9341 320×240 SPI TFT + PWM バックライト | ロータリーエンコーダ + 4 ボタン（ENC/BAND/BW/MODE）+ バッテリー ADC | アナログ L/R 出力 + アンプミュート GPIO | ローカル TFT UI, Wi-Fi Web UI, XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **Experimental / ビルド検証済・実機テスト待ち** |
| `dp666` | ESP32（Deepelec DP-666, 4MB Flash） | ILI9341 320×240 SPI TFT（`INVON`, 180°）+ PWM バックライト | 反転エンコーダ + 4 ボタン + PCA9555 I2C 12 キーテンキー + バッテリー ADC | アナログ L/R 出力 + アンプミュート GPIO | ローカル TFT UI, Wi-Fi Web UI, XDR-TCP（`TEFDeck`） | `./scripts/build_board.sh dp666` | **Experimental / ビルド検証済・実機テスト待ち** |
| `esp32s3_st7789` / `esp32_oled_ssd1306` | ESP32-S3 / ESP32（カスタム・小型構成） | ST7789（320×240 / 240×240）または SSD1306（128×64 OLED） | エンコーダ / ボタン / I2C キーパッド | アナログ / I2S | ローカル UI, USB/Wi-Fi Web UI, XDR-TCP | *予定* | **Planned（計画中）** |

> **対象範囲と検証状況**：現在すべての対応ボードは早期プレビュー・検証段階です。`headless_esp32s3` は実機検証を継続中、`pe5pvb_esp32_ili9341` と `dp666` は ESP-IDF v5.3.1（`esp32`）でのビルドとホスト単体テストを完了し実機テスト待ちです。非 ESP32 ベースのクローズド商用受信機（例：Qodosen DX-286 / SR-286）は MCU・ハードウェア構成が異なるためサポート対象外です。

---

## クイックビルド

**ESP-IDF v5.3.1** 環境を有効化し、`gzip` と `python3` が利用可能な状態で実行します：

```bash
# ヘッドレス ESP32-S3（16MB N16R8、8MB は --flash8m 追加）
./scripts/build_board.sh headless_esp32s3

# PE5PVB 互換 ESP32 + ILI9341 320x240
./scripts/build_board.sh pe5pvb_esp32_ili9341

# Deepelec DP-666（ESP32 + ILI9341 + PCA9555 12 キー）
./scripts/build_board.sh dp666
```

生成物は `output/<variant>/` に `app.bin`、結合済み `flash.bin`、`MANIFEST.txt`、`SHA256SUMS.txt` と共に出力されます。詳細なピン配置は [README.md](README.md#board-pinouts) および [boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md) を参照してください。

---

## ドキュメント・セキュリティ

- 4 層アーキテクチャ・ボード追加ガイド：[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)
- ヘッドレス ESP32-S3 ガイド：[boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)
- ベアモジュール DIY 外付け PCM1808 アナログ ADC ガイド：[docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) | [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md)
- セキュリティポリシーとネットワーク公開境界：[SECURITY.md](SECURITY.md) | [SECURITY.zh.md](SECURITY.zh.md)
- 変更履歴：[CHANGELOG.md](CHANGELOG.md) | [CHANGELOG_zh.md](CHANGELOG_zh.md)

---

## 受信専用（RX-Only）コンプライアンスと免責事項

本プロジェクトは NXP TEF668x 放送受信 IC 向けのオープンソース **受信専用（RX-Only）** DIY ファームウェアであり、**いかなる RF 送信機能も有しません**。

- ビルド・書き込み・運用・ネットワーク接続の前に、お住まいの地域の電波法・放送・電気通信・プライバシー・著作権関連法令を各自の責任で遵守してください。
- デフォルトの想定範囲はローカル受信および信頼できる LAN / USB 制御です。`:7373` や `:80` ポートを直接インターネットへ公開しないでください。リモート接続には Tailscale / VPN / SSH トンネルを使用してください（[SECURITY.md](SECURITY.md) 参照）。
- 本ソフトウェアは **GNU General Public License v3.0 (GPL-3.0)** に基づき「現状のまま（AS IS）」無保証で提供されます。詳細は [LICENSE](LICENSE) および [NOTICE](NOTICE) をご覧ください。

## 謝辞

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)**（GPL-3.0）
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)**（GPL-3.0）
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)**
- **[TEFDeck](https://github.com/wwek/tef-deck)**
