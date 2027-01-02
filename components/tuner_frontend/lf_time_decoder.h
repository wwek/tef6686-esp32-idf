#pragma once

// 纯 C 长波授时解码引擎：完全与 ESP-IDF 解耦，可离线主机单测。
// 输入为 100 Hz（每 10 ms 一个样本）的载波包络幅值流。
// 支持 BPC 68.5k / DCF77 77.5k / WWVB 60k / MSF 60k / JJY 40k & 60k。

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LF_TIME_RECENT_MAX 20U
#define LF_TIME_ISO_MAX    32U

typedef enum {
    LF_TIME_STATION_OFF = 0,
    LF_TIME_STATION_BPC,    // 68.5 kHz 中国商丘，UTC+8，20 秒帧
    LF_TIME_STATION_DCF77,  // 77.5 kHz 德国，UTC+1/+2，60 秒帧
    LF_TIME_STATION_WWVB,   // 60.0 kHz 美国，UTC，60 秒帧
    LF_TIME_STATION_MSF,    // 60.0 kHz 英国，UTC+0/+1，60 秒帧
    LF_TIME_STATION_JJY40,  // 40.0 kHz 日本福岛，UTC+9，60 秒帧
    LF_TIME_STATION_JJY60,  // 60.0 kHz 日本九州，UTC+9，60 秒帧
} lf_time_station_t;

typedef enum {
    LF_TIME_STATE_IDLE = 0,
    LF_TIME_STATE_SEARCHING,
    LF_TIME_STATE_SYNCING,
    LF_TIME_STATE_RECEIVING,
    LF_TIME_STATE_LOCKED,
} lf_time_state_t;

typedef struct {
    uint16_t width_ms;
    int8_t symbol;
} lf_time_pulse_t;

typedef struct {
    lf_time_station_t station;
    const char *station_name;
    uint32_t freq_hz;
    lf_time_state_t state;
    const char *state_name;
    uint16_t sec_index;
    uint16_t frame_len;
    uint16_t symbol_count;
    int8_t symbols[LF_TIME_RECENT_MAX];
    uint8_t pulse_count;
    lf_time_pulse_t pulses[LF_TIME_RECENT_MAX];
    float env_high;
    float env_low;
    float mod_depth;
    float snr_db;
    bool carrier_high;
    bool frame_valid;
    bool locked;
    bool dst;
    uint32_t frames;
    uint32_t locked_frames;
    uint32_t errors;
    int64_t candidate_utc;
    int64_t candidate_local;
    int16_t candidate_tz_offset_min;
    int64_t last_utc;
    int64_t last_local;
    int16_t tz_offset_min;
    int64_t locked_utc;
    int64_t locked_local;
    int16_t locked_tz_offset_min;
    uint32_t locked_at_ms;
    char last_time_text[LF_TIME_ISO_MAX];
} lf_time_snapshot_t;

typedef struct lf_time_decoder {
    lf_time_station_t station;
    uint32_t freq_hz;
    bool initialized;

    uint32_t last_ms;
    bool have_sample;
    float env_high;
    float env_low;
    float mod_depth;
    float snr_db;
    bool bin_init;
    bool raw_high;
    bool carrier_high;
    bool pending;
    bool pending_state;
    uint32_t pending_since_ms;
    uint32_t last_edge_ms;

    // 载波低/高脉冲提取（按台区分有效脉冲极性）。
    bool pulse_active;
    uint32_t pulse_start_ms;
    int8_t recent_symbols[LF_TIME_RECENT_MAX];
    uint8_t recent_symbol_count;
    uint8_t recent_symbol_head;
    lf_time_pulse_t recent_pulses[LF_TIME_RECENT_MAX];
    uint8_t recent_pulse_count;
    uint8_t recent_pulse_head;

    // DCF77 / BPC 每秒一个脉冲 + 缺失同步槽。
    bool have_last_pulse;
    uint32_t last_pulse_start_ms;
    int8_t dcf_bits[60];
    int dcf_count;
    int8_t bpc_syms[20];
    int bpc_count;
    bool dcf_bpc_synced;

    // WWVB / JJY 连续 60 槽，通过双标记对齐。
    int8_t wj_syms[60];
    int wj_count;
    bool wj_have_prev;
    uint32_t wj_prev_start_ms;
    int8_t wj_prev_sym;

    // MSF：每秒边界 + 100–200 ms A 窗 / 200–300 ms B 窗采样。
    bool msf_in_second;
    bool msf_have_boundary;
    uint32_t msf_boundary_ms;
    bool msf_sec_marker;
    bool msf_a_seen;
    bool msf_b_seen;
    int8_t msf_a_bit;
    int8_t msf_b_bit;
    int8_t msf_a[60];
    int8_t msf_b[60];
    int msf_count;
    bool msf_synced;

    // 帧确认与时间状态。
    bool frame_valid;
    bool locked;
    bool dst;
    uint32_t frames;
    uint32_t locked_frames;
    uint32_t errors;
    int64_t candidate_utc;
    int64_t candidate_local;
    int16_t candidate_tz_offset_min;
    int64_t last_utc;
    int64_t last_local;
    int16_t tz_offset_min;
    int64_t locked_utc;
    int64_t locked_local;
    int16_t locked_tz_offset_min;
    uint32_t locked_at_ms;
    char last_time_text[LF_TIME_ISO_MAX];
} lf_time_decoder_t;

const char *lf_time_station_name(lf_time_station_t station);
bool lf_time_station_from_name(const char *name, lf_time_station_t *out);
uint32_t lf_time_station_freq_hz(lf_time_station_t station);
int16_t lf_time_station_tz_offset_min(lf_time_station_t station);
const char *lf_time_state_name(lf_time_state_t state);

// 初始化/切换台：清空全部解调与帧状态，防止跨台串帧。
void lf_time_decoder_init(lf_time_decoder_t *dec, lf_time_station_t station,
                          uint32_t now_ms);
void lf_time_decoder_reset(lf_time_decoder_t *dec);
void lf_time_decoder_feed(lf_time_decoder_t *dec, float env_sample, uint32_t now_ms);
void lf_time_decoder_get_snapshot(const lf_time_decoder_t *dec,
                                  lf_time_snapshot_t *out);

// ISO-8601 格式化：local=false 输出 UTC（...Z），local=true 按 offset_min 输出本地带时区。
size_t lf_time_format_iso(int64_t utc_epoch, int16_t offset_min, bool local,
                          char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
