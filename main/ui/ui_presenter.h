// Layer 3 Common UI Presenter (board- and panel-agnostic pure C).
// Owns view state machines, radio control actions, V3 demod/band/filter/step
// orchestration, CW/RTTY/PSK31 decoder text formatting, key lock, volume
// quick-mode, auto-sleep/wake power saving, direct numeric frequency entry,
// and bidirectional sync with Layer 1 Radio Core through injected callbacks.
#pragma once

#include "ui_action.h"
#include "ui_storage.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_SWEEP_MAX_POINTS     512U
#define UI_SWEEP_LEVEL_NONE     (-32768)
#define UI_DIRECT_MAX_DIGITS    6U
#define UI_DIRECT_TIMEOUT_MS    4000U
#define UI_VOL_MODE_TIMEOUT_MS  3500U
#define UI_PEAK_HOLD_MS         1500U
#define UI_PEAK_DECAY_STEP_MS   100U
#define UI_PEAK_DECAY_DB10      30
#define UI_LOCK_FLASH_MS        750U
#define UI_DECODER_TEXT_MAX     192U
#define UI_AM_FILTER_COUNT      14U
#define UI_NFM_FILTER_COUNT     5U

// Band numeric values match tef_band_t in components/tef6686/tef6686.h
#define UI_BAND_FM              0U
#define UI_BAND_LW              1U
#define UI_BAND_MW              2U
#define UI_BAND_SW              3U
#define UI_BAND_OIRT            4U
#define UI_BAND_AIR             5U

// Demodulator numeric values match tef_demod_t in components/tef6686/tef6686.h
#define UI_DEMOD_WFM            0U
#define UI_DEMOD_AM             1U
#define UI_DEMOD_USB            2U
#define UI_DEMOD_LSB            3U
#define UI_DEMOD_CW             4U
#define UI_DEMOD_RTTY           5U
#define UI_DEMOD_PSK            6U
#define UI_DEMOD_SAM            7U
#define UI_DEMOD_NFM            8U

// Decoder numeric values match cw_decoder_mode_t in cw_decoder.h
#define UI_DECODER_OFF          0U
#define UI_DECODER_CW           1U
#define UI_DECODER_RTTY         2U
#define UI_DECODER_PSK31        3U

// SAM sideband selection matches tef6686_set_sam_sideband()
#define UI_SAM_SIDE_BOTH        0U
#define UI_SAM_SIDE_USB         1U
#define UI_SAM_SIDE_LSB         2U

typedef enum {
    UI_VIEW_MAIN = 0,
    UI_VIEW_PRESETS,
    UI_VIEW_SPECTRUM,
    UI_VIEW_MENU,
} ui_view_t;

typedef enum {
    UI_MENU_DEMOD = 0,
    UI_MENU_SAM_SIDE,
    UI_MENU_SSB_AGC,
    UI_MENU_KEY_LOCK,
    UI_MENU_VOLUME,
    UI_MENU_SEEK_UP,
    UI_MENU_SEEK_DOWN,
    UI_MENU_DEEMPHASIS,
    UI_MENU_AGC,
    UI_MENU_IMS,
    UI_MENU_EQ,
    UI_MENU_STEREO_MODE,
    UI_MENU_BACKLIGHT,
    UI_MENU_SLEEP_TIMEOUT,
    UI_MENU_ROTATION,
    UI_MENU_WIFI,
    UI_MENU_XDR_TCP,
    UI_MENU_RTC_INFO,
    UI_MENU_EXIT,
    UI_MENU_COUNT,
} ui_menu_item_t;

// Compact, ESP-IDF-free radio snapshot consumed by Layer 3 presenter & Layer 4 layouts.
typedef struct {
    uint8_t band;             // UI_BAND_* (0=FM, 1=LW, 2=MW, 3=SW, 4=OIRT, 5=AIR)
    uint8_t demod;            // UI_DEMOD_* (WFM/AM/USB/LSB/CW/RTTY/PSK/SAM/NFM)
    uint32_t freq_khz;        // Rounded kHz (legacy & preset compatibility)
    uint32_t freq_hz;         // Exact Hz (0 => falls back to freq_khz * 1000)
    bool stereo;
    bool seeking;
    int16_t level_db10;       // dBf * 10
    int8_t snr_db;
    uint16_t wam_pct;
    uint16_t usn_pct;
    uint16_t mod_pct;
    int16_t offset_khz;
    uint16_t deviation_khz10; // 0.1 kHz
    // Settings snapshot
    uint8_t volume_pct;       // 0..100
    bool muted;
    bool forced_mono;
    uint16_t deemphasis_us;   // 50 or 75
    uint8_t agc_index;        // 0..3
    bool ims_enabled;
    bool eq_enabled;
    uint16_t fm_bw_khz;       // 0=AUTO or 56..311 (or 28..48 custom)
    uint16_t am_bw_khz;       // legacy 3/4/6/8 kHz
    // V3 extended DSP state
    uint8_t am_filter;        // 0=legacy am_bw_khz, 1..14 custom AM/SSB filter
    uint16_t fm_custom_bw_khz;// 0=off, 28/32/36/42/48 kHz (NFM / narrow FM)
    uint32_t step_hz;         // 0=use active band/mode step table
    bool ssb_agc_fast;        // false=SLOW, true=FAST
    uint8_t sam_side;         // UI_SAM_SIDE_BOTH / USB / LSB
    // Live CW / RTTY / PSK31 decoder snapshot
    bool decoder_running;
    uint8_t decoder_mode;     // UI_DECODER_*
    uint8_t decoder_rtty_mode;// 0=45.45/170, 1=50/450, 2=75/170
    bool decoder_reverse;
    uint16_t decoder_pitch_hz;// Default 700 Hz
    uint16_t decoder_wpm;     // Measured CW WPM (0 = estimating)
    uint16_t decoder_baud100; // RTTY/PSK31 baud * 100 (e.g. 4545, 3125)
    int16_t decoder_offset_hz;// Tone offset in Hz
    char decoder_text[UI_DECODER_TEXT_MAX];
    // Connectivity
    uint8_t wifi_mode;        // 0=OFF, 1=AP, 2=STA, 3=APSTA
    bool tcp_enabled;
    bool tcp_running;
    bool tcp_connected;
    // RDS snapshot
    bool rds_synced;
    bool rds_has_pi;
    bool rds_has_ps;
    bool rds_has_rt;
    bool rds_has_pty;
    bool rds_has_ms;
    bool rds_has_ecc;
    char rds_pi[5];
    char rds_ps[33];
    char rds_rt[193];
    uint8_t rds_pty;
    uint8_t rds_ecc;
    bool rds_tp;
    bool rds_ta;
    bool rds_ms;
    uint8_t rds_af_count;
    // Clock & detected RTC chip snapshot
    bool time_valid;
    uint8_t time_hour;
    uint8_t time_minute;
    char rtc_chip[12];
} ui_radio_snapshot_t;

typedef struct {
    bool running;
    uint8_t band;
    uint32_t start_khz;
    uint32_t step_khz;
    uint16_t total_points;
    uint16_t scanned_points;
    int16_t levels_db10[UI_SWEEP_MAX_POINTS];
} ui_sweep_vm_t;

typedef struct {
    bool active;
    char digits[UI_DIRECT_MAX_DIGITS + 1U];
    uint8_t len;
    uint32_t last_digit_ms;
    uint32_t preview_khz;
    bool preview_valid;
} ui_direct_entry_t;

typedef struct {
    ui_view_t view;
    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_battery_status_t battery;
    ui_radio_snapshot_t radio;
    ui_sweep_vm_t sweep;
    ui_direct_entry_t direct;
    bool vol_adjust_mode;
    uint32_t vol_mode_until_ms;
    bool key_locked;
    uint32_t lock_flash_until_ms;
    uint8_t ssb_step_idx;     // 0=10Hz, 1=100Hz, 2=1kHz, 3=5kHz
    uint8_t air_step_idx;     // 0=8.33k, 1=12.5k, 2=25k, 3=100k, 4=1M
    bool sleeping;
    uint32_t last_activity_ms;
    uint8_t menu_cursor;
    uint8_t preset_cursor;
    uint16_t spec_cursor_idx;
    uint16_t rt_scroll_offset;
    uint32_t rt_scroll_tick;
    // S-Meter 1.5s peak-hold state (32-bit tick wrap-safe)
    bool peak_valid;
    int16_t peak_level_db10;
    uint32_t peak_hold_until_ms;
    uint32_t peak_decay_next_ms;
    uint8_t peak_last_band;
    uint32_t peak_last_freq_khz;
    char toast[36];
    uint32_t toast_until_ms;
    bool force_redraw;
} ui_vm_t;

// Backend interface injected by ui_app.c (or mocked in host unit tests).
typedef struct {
    void *ctx;
    bool (*tune_freq)(void *ctx, uint8_t band, uint32_t freq_khz);
    bool (*tune_freq_hz)(void *ctx, uint8_t band, uint8_t demod, uint32_t freq_hz);
    bool (*switch_band)(void *ctx, uint8_t band);
    bool (*set_demod)(void *ctx, uint8_t demod);
    bool (*set_am_filter)(void *ctx, uint8_t choice);
    bool (*set_fm_custom_bw)(void *ctx, uint16_t bw_khz);
    bool (*set_step_hz)(void *ctx, uint32_t step_hz);
    bool (*set_ssb_agc_fast)(void *ctx, bool fast);
    bool (*set_sam_side)(void *ctx, uint8_t side);
    bool (*set_decoder)(void *ctx, uint8_t decoder_mode, uint8_t rtty_mode,
                        bool reverse, uint32_t pitch_hz);
    bool (*set_volume)(void *ctx, uint8_t volume_pct);
    bool (*set_mute)(void *ctx, bool muted);
    bool (*set_forced_mono)(void *ctx, bool mono);
    bool (*set_bandwidth)(void *ctx, uint8_t band, uint16_t bw_khz);
    bool (*set_deemphasis)(void *ctx, uint16_t us);
    bool (*set_agc)(void *ctx, uint8_t idx);
    bool (*set_ims_eq)(void *ctx, bool ims, bool eq);
    bool (*start_or_abort_seek)(void *ctx, bool up, bool am_mode, bool *started_out);
    bool (*sweep_start)(void *ctx, uint8_t band);
    void (*sweep_stop)(void *ctx, bool for_tune);
    bool (*save_cfg)(void *ctx, const ui_display_cfg_t *cfg);
    bool (*save_preset)(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz, const char *label);
    bool (*clear_preset)(void *ctx, uint8_t index);
    bool (*set_wifi_enabled)(void *ctx, bool enabled);
    bool (*set_tcp_enabled)(void *ctx, bool enabled);
    void (*display_set_backlight)(void *ctx, uint8_t pct);
    void (*display_set_rotation)(void *ctx, uint8_t rot);
    void (*display_sleep)(void *ctx);
    void (*display_wake)(void *ctx, uint8_t pct);
} ui_radio_backend_t;

// Helper utilities (pure C, shared with layouts and host unit tests)
static inline bool ui_time_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static inline bool ui_time_before(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(deadline_ms - now_ms) > 0;
}

bool ui_band_is_fm_like(uint8_t band);
const char *ui_band_short_name(uint8_t band);
void ui_band_limits_khz(uint8_t band, uint32_t *min_khz, uint32_t *max_khz);
void ui_band_limits_hz(uint8_t band, uint32_t *min_hz, uint32_t *max_hz);

// V3 demodulation, filter, step, and sub-band helpers
const char *ui_demod_short_name(uint8_t demod);
const char *ui_sam_side_name(uint8_t sam_side);
bool ui_demod_is_ssb_family(uint8_t demod);
bool ui_demod_is_text_decoder(uint8_t demod);
bool ui_demod_is_allowed(uint8_t band, uint8_t demod);
uint8_t ui_demod_next_for_band(uint8_t band, uint8_t cur_demod);
uint8_t ui_demod_default_for_band(uint8_t band);
uint8_t ui_decoder_mode_for_demod(uint8_t demod);

uint16_t ui_am_filter_width_x10(uint8_t choice);
uint8_t ui_am_filter_next_choice(uint8_t current_choice);
uint16_t ui_nfm_filter_next_khz(uint16_t current_bw_khz);
void ui_format_bw_short(const ui_radio_snapshot_t *r, char *buf, size_t len);
void ui_format_step_short(uint32_t step_hz, char *buf, size_t len);

uint32_t ui_radio_effective_freq_hz(const ui_radio_snapshot_t *r);
uint32_t ui_presenter_active_step_hz(const ui_vm_t *vm);
void ui_format_freq_str(uint8_t band, uint32_t freq_khz, char *buf, size_t len);
void ui_format_freq_hz_str(uint8_t band, uint8_t demod, uint32_t freq_hz, char *buf, size_t len);
bool ui_direct_freq_parse(uint8_t band, const char *digits, uint32_t *out_khz);
// Return character index in freq_str corresponding to the active tuning step, or -1.
int8_t ui_freq_step_digit_index(uint8_t band, const char *freq_str, uint32_t step_khz);
int8_t ui_freq_step_digit_index_hz(uint8_t band, uint8_t demod, const char *freq_str, uint32_t step_hz);
// Return broadcast/amateur meter-band label for LW/MW/SW frequencies (or NULL for FM-like).
const char *ui_am_sw_meter_band_name(uint8_t band, uint32_t freq_khz);
// Return VHF/Airband allocation name for 108-327 MHz.
const char *ui_vhf_air_subband_name(uint32_t freq_khz);
// Return 2-letter ISO/DXCC country code from IEC 62106 (PI country nibble + ECC), or NULL.
const char *ui_rds_ecc_country_code(const char *pi_hex, bool has_ecc, uint8_t ecc);
// Format rolling CW/RTTY/PSK31 decoder text into the latest two display lines.
void ui_decoder_format_two_lines(const char *raw_text,
                                 char *line1, size_t line1_sz,
                                 char *line2, size_t line2_sz,
                                 size_t max_cols);
// Find first valid preset matching (band, freq_khz); returns 0..UI_PRESET_SLOTS-1 or -1.
int8_t ui_presenter_find_preset(const ui_preset_bank_t *presets, uint8_t band, uint32_t freq_khz);
// Update S-Meter 1.5s peak-hold tracker from vm->radio (wrap-safe).
void ui_presenter_update_peak(ui_vm_t *vm, uint32_t now_ms);

// Presenter lifecycle & event processing
void ui_presenter_init(ui_vm_t *vm, const ui_display_cfg_t *cfg,
                       const ui_preset_bank_t *presets, uint32_t now_ms);
ui_input_context_t ui_presenter_input_context(const ui_vm_t *vm);
void ui_presenter_handle_action(ui_vm_t *vm, const ui_radio_backend_t *be,
                                ui_action_t act, int16_t value, uint32_t now_ms);
// Periodic tick: checks auto-sleep timeout, vol-mode timeout, direct-entry timeout,
// and RT scroll cadence.
void ui_presenter_tick(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms);
