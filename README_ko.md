# tef6686-esp32-idf

[![Status](https://img.shields.io/badge/Status-Early%20Preview%20%2F%20Experimental-amber)](#하드웨어-보드-지원-현황-매트릭스)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.3.1-ff6a00)](https://github.com/espressif/esp-idf)
[![Targets](https://img.shields.io/badge/Targets-ESP32--S3%20%7C%20ESP32-00979d)](#하드웨어-보드-지원-현황-매트릭스)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)

[English](README.md) | [简体中文](README_zh.md) | [繁體中文](README_zh-Hant.md) | [日本語](README_ja.md) | **한국어**

> **초기 프리뷰 / 실험 단계 안내 (Early Preview / Experimental)**: `tef6686-esp32-idf`의 모든 보드 타깃은 현재 **초기 개발 및 하드웨어 검증 단계**에 있으며 아직 성숙 단계가 아닙니다. 인터페이스나 설정이 변경될 수 있습니다. 실물 보드 테스트 피드백, 핀맵 제보, Issue 및 PR 참여를 환영합니다!

**NXP TEF6686** 튜너용 네이티브 **ESP-IDF** 멀티보드 수신 펌웨어입니다(실물 하드웨어 검증은 **TEF6686** 기준이며, `TEF6687/6688/6689`는 이론상 동일 계열 레지스터 호환이나 **실보드 미검증**). Arduino 의존성 없이 단일 코어로 **헤드리스 USB-C / 네트워크 튜너(`ESP32-S3`)** 부터 **디스플레이 및 로터리 엔코더가 탑재된 휴대용/데스크톱 라디오(`ESP32` + ILI9341: `PE5PVB/TEF6686_ESP32` 호환 보드 및 Deepelec `DP-666`)** 까지 지원합니다.

---

## 주요 기능

| 분류 | 지원 내용 |
| --- | --- |
| **지원 튜너 칩셋** | NXP **`TEF6686`** *(실보드 검증 완료; 부팅 시 `V102/p224`·`V205/p512` 자동 감지; `4 / 9.216 / 12 / 55 MHz` 크리스털 NVS 저장)*. `TEF6687/6688/6689`는 이론상 동일 계열 레지스터 호환이나 **실보드 미검증**입니다. |
| **RF 대역 및 복조** | `FM` (65–108 MHz), `OIRT`, `AIR` (108–137+ MHz), `LW`, `MW`, `SW`; WFM / AM / USB / LSB / CW / RTTY / PSK / SAM / NFM / Polar Stereo; 실험적 IQ 및 검파(DISC) 출력 |
| **DSP 및 신호 처리** | 자동/수동 IF 대역폭, 사용자 정의 FM/AM 필터, 디엠퍼시스(`50/75 us`), RF AGC, iMS 다중경로 억제, Channel EQ, FMSI, 소프트 뮤트, FM 피크 편이 및 MPX 스펙트럼 |
| **RDS / RBDS 디코딩** | `PI`, `PS`, 스크롤 `RadioText (RT)`, `PTY` / `PTYN`, `TP` / `TA` / `M/S`, `CT`, `AF` 대체 주파수 카운트 |
| **원격 제어 프로토콜** | USB CDC / `xdrd` 호환 TCP(`:7373`) / BLE SPP 기반 `XDR-GTK` 및 V3 `@` 확장 프로토콜, 내장 반응형 Web UI 및 REST API |
| **오디오 경로** | `headless_esp32s3`: TEF668x 네이티브 디지털 I2S -> USB-C UAC(48 kHz 16-bit 스테레오) + WebSocket / RTP / RTSP; `pe5pvb_esp32_ili9341`·`dp666`: TEF668x 아날로그 L/R 직결 + 앰프 뮤트 GPIO 제어 |
| **4계층 분리 로컬 계측기 UI** | 네이티브 `esp_lcd` ILI9341 320×240 드라이버(`ui_display_ops_t`, 핑퐁 DMA 동기화), 시맨틱 입력 액션(`ui_action_t`), 공용 `ui_presenter` + `ui_layout_320x240`, 로컬 볼륨/뮤트, 자동 절전 및 첫 입력 깨우기 가드(Off/30s/60s/5m), DP-666 PCA9555 숫자 키패드 직접 주파수 입력, 16슬롯 NVS 프리셋, 대역 스펙트럼 스캔, 설정 메뉴 |
| **로컬/원격 양방향 동기화** | 로컬 로터리/버튼/키패드와 USB / XDR-TCP(`TEFDeck`) / Web UI 원격 명령이 하나의 스레드 안전 `tuner_controller` 상태를 공유하여 데드락 없이 즉시 동기화 |

---

## TEFDeck 연동 아키텍처

`tef6686-esp32-idf`는 **[TEFDeck](https://github.com/wwek/tef-deck)** (데스크톱/모바일 정밀 DX 콘솔) 및 `xdr-gtk`, `fm-dx-webserver`와 연동되는 통합 임베디드 수신 엔진입니다.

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

> **4계층 분리 아키텍처**: Radio Core / Board BSP & HAL / 공용 UI 로직 / 해상도별 레이아웃 경계와 새 보드 추가 가이드는 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) ([중국어판](docs/ARCHITECTURE.zh.md))을 참고하세요.

---

## 하드웨어 보드 지원 현황 매트릭스

`-DBOARD=<board_id>` 또는 `./scripts/build_board.sh <board_id>`로 타깃 MCU와 핀맵을 전환합니다. 헤드리스 빌드는 UI 코드를 전혀 컴파일하지 않습니다(`CONFIG_TEF_UI_ENABLED=n`).

| Board ID | MCU | 디스플레이 | 로컬 입력 | 오디오 경로 | 통신 및 제어 | 원라인 빌드 명령 | 현재 상태 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| `headless_esp32s3` ([상세 가이드](boards/headless_esp32s3/README.md)) | ESP32-S3 (`N16R8` 16MB / `--flash8m` `N8R8` 8MB, 8MB PSRAM) | 없음 (Headless) | 없음 | TEF668x 디지털 I2S -> USB-C UAC, RTP, RTSP, WS | USB CDC, Wi-Fi Web UI, XDR-TCP, BLE SPP | `./scripts/build_board.sh headless_esp32s3` | **Experimental / Verification (검증 단계)** |
| `pe5pvb_esp32_ili9341` | ESP32 (`WROOM-32`, 4MB Flash, PSRAM 불필요) | ILI9341 320×240 SPI TFT + PWM 백라이트 | 로터리 엔코더 + 4버튼 (ENC/BAND/BW/MODE) + 배터리 ADC | 아날로그 L/R 출력 + 앰프 뮤트 GPIO | 로컬 TFT UI, Wi-Fi Web UI, XDR-TCP (`TEFDeck`) | `./scripts/build_board.sh pe5pvb_esp32_ili9341` | **Experimental / 빌드 검증 완료 · 실보드 테스트 대기** |
| `dp666` | ESP32 (Deepelec DP-666, 4MB Flash) | ILI9341 320×240 SPI TFT (`INVON`, 180°) + PWM 백라이트 | 반전 로터리 엔코더 + 4버튼 + PCA9555 I2C 12키 숫자 키패드 + 배터리 ADC | 아날로그 L/R 출력 + 앰프 뮤트 GPIO | 로컬 TFT UI, Wi-Fi Web UI, XDR-TCP (`TEFDeck`) | `./scripts/build_board.sh dp666` | **Experimental / 빌드 검증 완료 · 실보드 테스트 대기** |
| `esp32s3_st7789` / `esp32_oled_ssd1306` | ESP32-S3 / ESP32 (커스텀·소형 보드) | ST7789 (320×240 / 240×240) 또는 SSD1306 (128×64 OLED) | 엔코더 / 버튼 / I2C 키패드 | 아날로그 / I2S | 로컬 UI, USB/Wi-Fi Web UI, XDR-TCP | *예정* | **Planned (계획 중)** |

> **지원 범위 및 검증 안내**: 현재 모든 보드는 초기 프리뷰 및 검증 단계입니다. `headless_esp32s3`는 실물 보드 검증이 진행 중이며, `pe5pvb_esp32_ili9341` 및 `dp666`은 ESP-IDF v5.3.1(`esp32`) 빌드와 호스트 단위 테스트를 통과했고 실보드 테스트를 기다리고 있습니다. 비(非) ESP32 기반의 폐쇄형 상용 수신기(예: Qodosen DX-286 / SR-286)는 하드웨어 아키텍처가 달라 본 펌웨어 지원 범위에 포함되지 않습니다.

---

## 빠른 빌드

**ESP-IDF v5.3.1** 환경을 활성화하고 `gzip` 및 `python3`가 준비된 상태에서 실행합니다:

```bash
# 헤드리스 ESP32-S3 (16MB N16R8, 8MB는 --flash8m 추가)
./scripts/build_board.sh headless_esp32s3

# PE5PVB 호환 ESP32 + ILI9341 320x240
./scripts/build_board.sh pe5pvb_esp32_ili9341

# Deepelec DP-666 (ESP32 + ILI9341 + PCA9555 12키 숫자 키패드)
./scripts/build_board.sh dp666
```

빌드 산출물은 `output/<variant>/` 아래에 `app.bin`, 병합 플래시 이미지 `flash.bin`, `MANIFEST.txt`, `SHA256SUMS.txt`로 생성됩니다. 상세 핀맵은 [README.md](README.md#board-pinouts) 및 [boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)를 참고하세요.

---

## 문서 및 보안 정책

- 4계층 아키텍처 및 새 보드 포팅 가이드: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | [docs/ARCHITECTURE.zh.md](docs/ARCHITECTURE.zh.md)
- 헤드리스 ESP32-S3 보드 가이드: [boards/headless_esp32s3/README.md](boards/headless_esp32s3/README.md)
- 베어 모듈 DIY 외장 PCM1808 아날로그 ADC 가이드: [docs/DIY_ANALOG_ADC.md](docs/DIY_ANALOG_ADC.md) | [docs/DIY_ANALOG_ADC.zh.md](docs/DIY_ANALOG_ADC.zh.md)
- 보안 정책 및 네트워크 노출 경계: [SECURITY.md](SECURITY.md) | [SECURITY.zh.md](SECURITY.zh.md)
- 변경 이력: [CHANGELOG.md](CHANGELOG.md) | [CHANGELOG_zh.md](CHANGELOG_zh.md)

---

## 수신 전용(RX-Only) 준수 및 면책 조항

본 프로젝트는 NXP TEF668x 방송 수신 IC용 오픈소스 **수신 전용(RX-Only)** DIY 펌웨어이며, **어떠한 RF 송신 기능도 포함하지 않습니다**.

- 빌드, 플래싱, 개조, 운용 및 네트워크 연결 전 해당 지역의 전파·방송·통신·개인정보·저작권 관련 법규 준수는 전적으로 사용자 책임입니다.
- 기본 운용 경계는 로컬 수신 및 신뢰할 수 있는 LAN/USB 제어입니다. 제어 포트(`:7373`, `:80`)나 오디오 스트림을 공용 인터넷에 직접 노출하지 마시고, 원격 접속 시 Tailscale / VPN / SSH 터널을 사용하세요([SECURITY.md](SECURITY.md) 참고).
- 본 소프트웨어는 **GNU General Public License v3.0 (GPL-3.0)** 라이선스에 따라 보증 없이 "있는 그대로(AS IS)" 제공됩니다. 자세한 내용은 [LICENSE](LICENSE) 및 [NOTICE](NOTICE)를 참조하세요.

## 감사

- **[PE5PVB / TEF6686_ESP32](https://github.com/PE5PVB/TEF6686_ESP32)** (GPL-3.0)
- **[kkonradpl / xdr-gtk & xdrd](https://github.com/kkonradpl/xdr-gtk)** (GPL-3.0)
- **[NoobishSVK / fm-dx-webserver](https://github.com/NoobishSVK/fm-dx-webserver)**
- **[TEFDeck](https://github.com/wwek/tef-deck)**
