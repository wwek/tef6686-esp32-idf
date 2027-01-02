// Layer 3 Common UI Presenter (board- and panel-agnostic pure C).
// Owns view state machines (Main, Presets, Spectrum, FM MPX, Grouped Settings),
// BW live-preview selector overlay, squelch + fixed-squelch policy, V3 demod/
// band/filter/step orchestration, CW/RTTY/PSK31 decoder formatting, key lock,
// volume quick-mode, auto-sleep/wake, direct numeric entry, and bidirectional
// sync with Layer 1 Radio Core through injected callbacks.
#pragma once

#include "ui_action.h"
#include "ui_audiocues.h"
#include "ui_games.h"
#include "ui_storage.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define UI_SWEEP_MAX_POINTS        512U
#define UI_SWEEP_LEVEL_NONE        (-32768)
#define UI_MPX_DISPLAY_BINS        292U
#define UI_DSP_RING_IQ_POINTS          501U
#define UI_DSP_RING_IQ_WIDTH           318U
#define UI_DSP_RING_IQ_WF_ROWS         64U
#define UI_DSP_RING_IQ_WF_PACKED_BYTES ((UI_DSP_RING_IQ_WIDTH + 1U) / 2U)
#define UI_DSP_RING_IQ_STALE_MS        1500U
#define UI_DIRECT_MAX_DIGITS       6U
#define UI_DIRECT_TIMEOUT_MS       4000U
#define UI_VOL_MODE_TIMEOUT_MS     3500U
#define UI_SQUELCH_MODE_TIMEOUT_MS 3500U
#define UI_BW_PREVIEW_TIMEOUT_MS   5000U
#define UI_PEAK_HOLD_MS            1500U
#define UI_PEAK_DECAY_STEP_MS      100U
#define UI_PEAK_DECAY_DB10         30
#define UI_LOCK_FLASH_MS           750U
#define UI_DECODER_TEXT_MAX        192U
#define UI_FM_FILTER_COUNT         17U
#define UI_AM_FILTER_COUNT         14U
#define UI_NFM_FILTER_COUNT        5U
#define UI_SQUELCH_OFF             (-1)
#define UI_SQUELCH_MAX_DB          80
#define UI_SW_BAND_COUNT           24U
#define UI_DXSCAN_PI_WAIT_MS       2500U
#define UI_DXSCAN_HOLD_MS          5000U
#define UI_DXMARK_NONE             0U
#define UI_DXMARK_SIGNAL           1U
#define UI_DXMARK_PI_CONFIRMED     2U
#define UI_RDS_AF_MAX              50U
#define UI_RDS_EON_MAX             12U
#define UI_RDS_GROUP_SLOTS         32U
#define UI_LOGBOOK_VIEW_MAX        8U

// Long PS display policy: 0=PS only, 1=Long PS preferred, 2=PS+Long PS scroll
#define UI_LONG_PS_OFF             0U
#define UI_LONG_PS_PREFER          1U
#define UI_LONG_PS_SCROLL          2U

// Polar stereo mode matches app_settings_set_ext_polar_mode()
#define UI_POLAR_OFF               0U
#define UI_POLAR_STEREO            1U
#define UI_POLAR_MONO              2U

// RDS decode mode matches tuner_rds_mode_t in components/tuner_frontend/rds_decoder.h
#define UI_RDS_MODE_STANDARD       0U
#define UI_RDS_MODE_FAST           1U
#define UI_RDS_MODE_RAW_DX         2U

// Band numeric values match tef_band_t in components/tef6686/tef6686.h
#define UI_BAND_FM                 0U
#define UI_BAND_LW                 1U
#define UI_BAND_MW                 2U
#define UI_BAND_SW                 3U
#define UI_BAND_OIRT               4U
#define UI_BAND_AIR                5U

// Demodulator numeric values match tef_demod_t in components/tef6686/tef6686.h
#define UI_DEMOD_WFM               0U
#define UI_DEMOD_AM                1U
#define UI_DEMOD_USB               2U
#define UI_DEMOD_LSB               3U
#define UI_DEMOD_CW                4U
#define UI_DEMOD_RTTY              5U
#define UI_DEMOD_PSK               6U
#define UI_DEMOD_SAM               7U
#define UI_DEMOD_NFM               8U

// Decoder numeric values match cw_decoder_mode_t in cw_decoder.h
#define UI_DECODER_OFF             0U
#define UI_DECODER_CW              1U
#define UI_DECODER_RTTY            2U
#define UI_DECODER_PSK31           3U

// SAM sideband selection matches tef6686_set_sam_sideband()
#define UI_SAM_SIDE_BOTH           0U
#define UI_SAM_SIDE_USB            1U
#define UI_SAM_SIDE_LSB            2U

typedef enum {
    UI_VIEW_MAIN = 0,
    UI_VIEW_PRESETS,
    UI_VIEW_SPECTRUM,
    UI_VIEW_MPX,
    UI_VIEW_MENU,
    UI_VIEW_SW_GRID,
    UI_VIEW_RDS_STATS,
    UI_VIEW_AF_LIST,
    UI_VIEW_EON_LIST,
    UI_VIEW_ABOUT,
    UI_VIEW_LOGBOOK,
    UI_VIEW_NETWORK,
    UI_VIEW_THEME_EDITOR,
    UI_VIEW_GAMES_MENU,
    UI_VIEW_GAME_PLAY,
    UI_VIEW_DSP_RING_IQ,
    UI_VIEW_INFO_DETAIL,
} ui_view_t;

typedef enum {
    UI_MENU_GRP_ROOT = 0,
    UI_MENU_GRP_TUNER,
    UI_MENU_GRP_FM_RDS,
    UI_MENU_GRP_AM_SW,
    UI_MENU_GRP_DISPLAY,
    UI_MENU_GRP_DEVICE,
    UI_MENU_GRP_COUNT,
} ui_menu_group_t;

typedef enum {
    // Root group launchers
    UI_MENU_OPEN_TUNER = 0,
    UI_MENU_OPEN_FM_RDS,
    UI_MENU_OPEN_AM_SW,
    UI_MENU_OPEN_DISPLAY,
    UI_MENU_OPEN_DEVICE,
    // Action / setting items across groups
    UI_MENU_DEMOD,
    UI_MENU_NO_MUTE_TUNE,
    UI_MENU_SQUELCH_THRESH,
    UI_MENU_AUTO_SQUELCH,
    UI_MENU_FIXED_SQUELCH,
    UI_MENU_VOLUME,
    UI_MENU_SEEK_UP,
    UI_MENU_SEEK_DOWN,
    UI_MENU_OPEN_SPECTRUM,
    UI_MENU_OPEN_MPX,
    UI_MENU_OPEN_RDS_STATS,
    UI_MENU_OPEN_AF_LIST,
    UI_MENU_OPEN_EON_LIST,
    UI_MENU_RDS_MODE,
    UI_MENU_LONG_PS_MODE,
    UI_MENU_RAW_RT,
    UI_MENU_EON_TA_AUTO,
    UI_MENU_PI_SQUELCH,
    UI_MENU_POLAR_STEREO,
    UI_MENU_FMSI,
    UI_MENU_DEEMPHASIS,
    UI_MENU_AGC,
    UI_MENU_IMS,
    UI_MENU_EQ,
    UI_MENU_STEREO_MODE,
    UI_MENU_AM_NR,
    UI_MENU_AM_NB,
    UI_MENU_AM_COCHANNEL,
    UI_MENU_OPEN_SW_GRID,
    UI_MENU_CW_NARROW,
    UI_MENU_SAM_SIDE,
    UI_MENU_SSB_AGC,
    UI_MENU_BACKLIGHT,
    UI_MENU_SLEEP_TIMEOUT,
    UI_MENU_ROTATION,
    UI_MENU_THEME,
    UI_MENU_OPEN_THEME_EDITOR,
    UI_MENU_BATTERY_DISPLAY,
    UI_MENU_AUDIO_CUES,
    UI_MENU_KEY_LOCK,
    UI_MENU_WIFI,
    UI_MENU_XDR_TCP,
    UI_MENU_RTC_INFO,
    UI_MENU_OPEN_ABOUT,
    UI_MENU_OPEN_NETWORK,
    UI_MENU_TIMEZONE,
    UI_MENU_OPEN_LOGBOOK,
    UI_MENU_EIBI_DOWNLOAD,
    UI_MENU_LOGBOOK_UDP,
    UI_MENU_OPEN_GAMES,
    UI_MENU_OPEN_DSP_RING_IQ,
    UI_MENU_OPEN_PRESETS,
    UI_MENU_FACTORY_RESET,
    UI_MENU_BACK_ROOT,
    UI_MENU_EXIT,
    UI_MENU_COUNT,
} ui_menu_item_t;

typedef enum {
    UI_CONFIRM_NONE = 0,
    UI_CONFIRM_CLEAR_PRESET,
    UI_CONFIRM_OVERWRITE_PRESET,
    UI_CONFIRM_CLEAR_LOGBOOK,
    UI_CONFIRM_FACTORY_RESET,
} ui_confirm_kind_t;

typedef struct {
    bool active;
    ui_confirm_kind_t kind;
    bool confirm_yes;       // safe default: false (NO)
    uint8_t target_index;
    char title[32];
    char detail[48];
} ui_confirm_modal_t;

typedef struct {
    char utc_short[14];     // "MM-DD HH:MM"
    char band[6];
    uint32_t freq_khz;
    int16_t level_dbf;
    char pi[5];
    char label[28];
} ui_logbook_row_t;

typedef struct {
    bool mounted;
    uint16_t record_count;
    uint16_t max_records;
    uint32_t file_bytes;
    uint32_t max_bytes;
    bool quota_full;
    uint8_t row_count;
    ui_logbook_row_t rows[UI_LOGBOOK_VIEW_MAX];
} ui_logbook_vm_t;

typedef struct {
    char ssid[33];
    char ap_ssid[33];
    char ip[16];
    char ipv6[48];
    char mdns_host[24];
    bool mdns_active;
    bool static_ip_enabled;
    bool wifi_connected;
    bool storage_mounted;
    uint16_t storage_used_kb;
    uint16_t storage_total_kb;
    bool eibi_available;
    bool eibi_syncing;
    uint8_t eibi_sync_pct;
    uint32_t eibi_records;
    char eibi_season[12];
    char eibi_error[32];
    bool logbook_udp;
} ui_network_vm_t;

typedef enum {
    UI_BW_KIND_FM = 0,   // 17-step FM: AUTO + 56..311 kHz
    UI_BW_KIND_AM,       // 14-step AM/SSB: 1.8..17 kHz
    UI_BW_KIND_NFM,      // 5-step NFM: 28..48 kHz
} ui_bw_preview_kind_t;

typedef struct {
    uint16_t pi;
    char pi_hex[5];
    char ps[17];
    uint32_t mapped_freq_khz; // 0 = unknown
    uint8_t pty;
    bool has_pty;
    bool tp;
    bool ta;
} ui_rds_eon_item_t;

typedef struct {
    uint16_t block_a;
    uint16_t block_b;
    uint16_t block_c;
    uint16_t block_d;
    uint16_t dec_error;
    bool valid;
} ui_rds_group_frame_t;

typedef struct {
    uint32_t total_groups;
    uint32_t group_counts[UI_RDS_GROUP_SLOTS];
    uint32_t block_total[4];
    uint32_t block_err_bins[4][4];
    ui_rds_group_frame_t last_frame[UI_RDS_GROUP_SLOTS];
} ui_rds_stats_vm_t;

typedef struct {
    bool frozen;
    uint8_t origin_band;
    uint32_t origin_freq_khz;
    char origin_ps[17];
    char origin_pi[5];
    bool method_b;
    uint8_t count;
    uint32_t freqs_khz[UI_RDS_AF_MAX];
    bool is_regional[UI_RDS_AF_MAX];
    uint8_t cursor;
    uint32_t audition_khz; // 0 = still on origin frequency
} ui_af_view_vm_t;

typedef struct {
    char chip_name[16];     // e.g. "TEF6686", "TEA685x", "TEF6688"
    uint16_t chip_model_id; // original silicon ID
    uint16_t active_dev_id; // post-patch/unlock device ID
    uint16_t patch_version; // 102 or 205
    bool supports_fmsi;
    bool fmsi_unlocked;
    bool fmsi_enabled;
    char rtc_chip[12];      // "DS3231" / "PCF8563" / "None"
    char board_id[24];      // "dp666" / "pe5pvb_esp32_ili9341"
    char fw_version[24];
    char fw_commit[16];
    char xtal_name[16];
    char repo_short[48];
} ui_about_info_t;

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
    int16_t squelch_db;       // -1=OFF, 0..80 dBf
    bool auto_squelch;
    bool fixed_squelch;       // true: manual tuning keeps squelch threshold
    // V3 extended DSP state
    uint8_t am_filter;        // 0=legacy am_bw_khz, 1..14 custom AM/SSB filter
    uint16_t fm_custom_bw_khz;// 0=off, 28/32/36/42/48 kHz (NFM / narrow FM)
    uint32_t step_hz;         // 0=use active band/mode step table
    bool no_mute_tuning;      // true: audio stays unmuted while tuning
    bool ssb_agc_fast;        // false=SLOW, true=FAST
    uint8_t sam_side;         // UI_SAM_SIDE_BOTH / USB / LSB
    bool cw_narrow;           // true: 200 Hz CW DSP tone filter active
    bool am_nr;               // true: AM/SSB dynamic noise reduction active
    uint16_t am_nb;           // 0=OFF or 50..150 (%) hardware AM noise blanker
    uint16_t am_cochannel;    // 0=OFF or 50..150 (%) hardware AM co-channel detector
    int16_t am_nr_cut_db10;   // Current dynamic AM/SSB NR attenuation (0.1 dB)
    uint8_t rds_mode;         // UI_RDS_MODE_STANDARD / FAST / RAW_DX
    uint8_t polar_mode;       // UI_POLAR_OFF / STEREO / MONO
    bool polar_active;
    bool polar_locked;
    bool fmsi_supported;
    bool fmsi_unlocked;
    bool fmsi_enabled;
    bool pi_squelch_enabled;
    char pi_squelch_target[5];
    uint8_t long_ps_mode;     // UI_LONG_PS_OFF / PREFER / SCROLL
    bool raw_rt_enabled;
    bool eon_ta_enabled;
    bool eon_ta_switched;
    uint32_t eon_ta_origin_khz;
    uint32_t eon_ta_target_khz;
    uint16_t eon_ta_target_pi;
    uint8_t eon_ta_rem_sec;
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
    bool rds_has_long_ps;
    bool rds_has_rt;
    bool rds_has_pty;
    bool rds_has_ms;
    bool rds_has_ecc;
    bool rds_pi_sure;         // true when PI came from coherent RdsRaw summation
    char rds_pi[5];
    char rds_ps[33];
    char rds_long_ps[33];
    char rds_rt[193];
    char rds_rt_raw[129];
    uint8_t rds_pty;
    uint8_t rds_ecc;
    bool rds_tp;
    bool rds_ta;
    bool rds_ms;
    uint8_t rds_af_count;
    bool rds_af_method_b;
    uint32_t rds_af_list_khz[UI_RDS_AF_MAX];
    bool rds_af_is_regional[UI_RDS_AF_MAX];
    uint8_t rds_eon_count;
    ui_rds_eon_item_t rds_eon[UI_RDS_EON_MAX];
    // Clock & detected RTC chip snapshot
    bool time_valid;
    uint8_t time_hour;
    uint8_t time_minute;
    char rtc_chip[12];
    // EiBi shortwave schedule on-air match (LW/MW/SW)
    bool eibi_has_match;
    char eibi_station[28];
    char eibi_window[12];
    char eibi_meta[20];
    // Optional active antenna index (0=default/internal, >0=external) & RDS RT+ summary
    uint8_t antenna_index;
    char rds_rt_plus[64];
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
    bool valid;
    bool polar;
    uint32_t freq_hz;
    uint16_t peak_dev_khz10;  // 0.1 kHz
    uint16_t pilot_khz10;     // 0.1 kHz
    uint16_t rds_khz10;       // 0.1 kHz
    bool mpx_power_valid;
    int16_t mpx_power_dbr10;  // signed 0.1 dBr (ITU-R BS.412)
    uint8_t range_db;         // e.g. 60 or 80 dB
    uint8_t bins[UI_MPX_DISPLAY_BINS]; // 1..201 covering 0..73 kHz @ 250 Hz/bin
} ui_mpx_vm_t;

typedef enum {
    UI_DSP_RING_IQ_IDLE = 0,
    UI_DSP_RING_IQ_LIVE,
    UI_DSP_RING_IQ_PENDING,
    UI_DSP_RING_IQ_REQUIRES_NON_WFM,
    UI_DSP_RING_IQ_UNSUPPORTED,
    UI_DSP_RING_IQ_ERROR,
    UI_DSP_RING_IQ_NO_MEM,
} ui_dsp_ring_iq_status_t;

// Host-testable DSP Ring IQ frame passed from Layer 1 snapshot into Layer 3 presenter.
typedef struct {
    bool inverted;
    bool experimental;     // true when backend marks capture path experimental (e.g. V205)
    bool has_view_start;   // true when view_start_hz comes from Layer 1 iq_scope_view_start_hz()
    uint16_t patch_version;
    uint32_t sample_rate_hz;
    int32_t center_hz;
    int32_t dial_hz;
    int32_t span_hz;
    int32_t origin_hz;
    int32_t view_start_hz; // explicit left edge of visible viewport (anchor - span / 2)
    int16_t cursor_px;
    int8_t sideband;       // -1=LSB, 0=DSB/AM, +1=USB
    int32_t filter_hz;
    uint8_t zoom;          // 0=40k, 1=20k, 2=10k, 3=5k
    int16_t peak_snr_db10; // strongest bin above noise floor (0.1 dB)
    int16_t floor_dbfs10;  // estimated noise floor (0.1 dBFS)
    uint8_t wf_row[UI_DSP_RING_IQ_POINTS]; // 4-bit color index (0..15)
    uint8_t trace[UI_DSP_RING_IQ_WIDTH];   // zoomed 318 px trace (0..255)
} ui_dsp_ring_iq_frame_t;

typedef enum {
    UI_SCOPE_KNOB_TUNE = 0,
    UI_SCOPE_KNOB_ZOOM,
    UI_SCOPE_KNOB_BW,
    UI_SCOPE_KNOB_COUNT,
} ui_scope_knob_mode_t;

typedef struct {
    ui_dsp_ring_iq_status_t status;
    bool valid;
    bool inverted;
    bool reset_pending;
    bool experimental;     // true on V205 where hook uses dynamic decimator probe
    bool wf_alloc_failed;  // true when RAM cannot hold waterfall history buffer
    uint16_t patch_version;
    uint32_t sample_rate_hz;
    int32_t center_hz;
    int32_t dial_hz;
    int32_t span_hz;
    int32_t origin_hz;
    int16_t cursor_px;
    int8_t sideband;
    int32_t filter_hz;
    int16_t peak_snr_db10;
    int16_t floor_dbfs10;
    uint8_t zoom;          // 0=40k, 1=20k, 2=10k, 3=5k
    uint8_t theme;         // 0=classic, 1=cobalt, 2=amber
    uint8_t knob_mode;     // ui_scope_knob_mode_t (TUNE / ZOOM / BW)
    int32_t error_code;
    uint32_t frame_count;
    uint32_t last_frame_ms;
    int32_t view_start_hz;
    uint8_t trace[UI_DSP_RING_IQ_WIDTH];
    // Compact 4-bit packed waterfall ring buffer injected by ui_app.c (PSRAM-first)
    // or host unit tests. NULL degrades gracefully to spectrum-only rendering.
    uint8_t *wf_packed;
    uint16_t wf_capacity;
    uint16_t wf_head;
    uint16_t wf_count;
} ui_dsp_ring_iq_vm_t;

typedef struct {
    bool active;
    uint8_t kind;             // ui_bw_preview_kind_t
    uint8_t count;            // 17 (FM), 14 (AM/SSB), or 5 (NFM)
    uint8_t cursor_idx;
    uint8_t orig_idx;
    uint16_t orig_fm_bw_khz;
    uint16_t orig_fm_custom_bw_khz;
    uint8_t orig_am_filter;
    uint16_t orig_am_bw_khz;
    uint32_t expires_ms;
} ui_bw_preview_t;

typedef struct {
    bool active;
    char digits[UI_DIRECT_MAX_DIGITS + 1U];
    uint8_t len;
    uint32_t last_digit_ms;
    uint32_t preview_khz;
    bool preview_valid;
} ui_direct_entry_t;

typedef struct {
    uint16_t meters;
    bool amateur;
    uint16_t lo_khz;
    uint16_t hi_khz;
    uint16_t default_khz;
    const char *label;
} ui_sw_band_def_t;

typedef enum {
    UI_DXSCAN_IDLE = 0,
    UI_DXSCAN_SCANNING,
    UI_DXSCAN_WAIT_PI,
    UI_DXSCAN_HOLD,
} ui_dxscan_state_t;

typedef struct {
    ui_dxscan_state_t state;
    uint16_t cursor_idx;
    uint32_t tuned_khz;
    int16_t threshold_db10;
    int16_t dwell_level_db10;
    uint32_t state_since_ms;
    bool pi_confirmed;
    char pi[5];
    char ps[17];
    uint8_t marks[UI_SWEEP_MAX_POINTS];
} ui_dxscan_vm_t;

typedef struct {
    uint8_t slot;          // 0..UI_THEME_CUSTOM_SLOTS-1
    uint8_t field;         // 0=BG, 1=Card, 2=Accent, 3=Text, 4=Border, 5=Save, 6=Reset
    uint8_t channel;       // 0=R, 1=G, 2=B (when editing a color field)
    bool editing_channel;  // false: select row, true: adjust selected R/G/B channel
    ui_custom_themes_t bank;
} ui_theme_editor_vm_t;

typedef struct {
    ui_view_t view;
    ui_display_cfg_t cfg;
    ui_preset_bank_t presets;
    ui_battery_status_t battery;
    ui_radio_snapshot_t radio;
    ui_sweep_vm_t sweep;
    bool spec_autoscale;
    ui_dxscan_vm_t dxscan;
    uint8_t sw_grid_cursor;
    ui_view_t sw_grid_return_view;
    ui_view_t info_return_view;
    uint16_t sw_band_last_khz[UI_SW_BAND_COUNT];
    ui_mpx_vm_t mpx;
    bool mpx_reset_pending;
    ui_dsp_ring_iq_vm_t dsp_ring_iq;
    ui_bw_preview_t bw_preview;
    ui_direct_entry_t direct;
    bool vol_adjust_mode;
    uint32_t vol_mode_until_ms;
    bool squelch_adjust_mode;
    uint32_t squelch_mode_until_ms;
    bool key_locked;
    uint32_t lock_flash_until_ms;
    uint8_t ssb_step_idx;     // 0=10Hz, 1=100Hz, 2=1kHz, 3=5kHz
    uint8_t air_step_idx;     // 0=8.33k, 1=12.5k, 2=25k, 3=100k, 4=1M
    bool sleeping;
    uint32_t last_activity_ms;
    ui_menu_group_t menu_group;
    uint8_t menu_group_cursor[UI_MENU_GRP_COUNT];
    uint8_t menu_cursor;      // Mirror of active menu group's cursor
    uint8_t preset_cursor;
    uint16_t spec_cursor_idx;
    uint16_t rt_scroll_offset;
    uint16_t ps_scroll_offset;
    uint32_t rt_scroll_tick;
    // Batch 3 RDS deep views & device info
    ui_rds_stats_vm_t rds_stats;
    uint8_t rds_stats_cursor; // 0..31 group slot index
    bool rds_raw_popup;
    ui_af_view_vm_t af_view;
    uint8_t eon_cursor;
    ui_about_info_t about;
    // Batch 4 logbook, network/storage info & destructive-action modal
    ui_logbook_vm_t logbook;
    uint8_t logbook_cursor;
    ui_network_vm_t net;
    ui_confirm_modal_t confirm;
    // Batch 5 audio cues, 3-slot custom theme editor & 6 built-in games
    ui_audiocues_t cues;
    ui_theme_editor_vm_t theme_ed;
    ui_games_vm_t games;
    uint8_t games_cursor;
    bool game_saved_muted;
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
    bool (*set_no_mute_tuning)(void *ctx, bool enabled);
    bool (*set_ssb_agc_fast)(void *ctx, bool fast);
    bool (*set_sam_side)(void *ctx, uint8_t side);
    bool (*set_cw_narrow)(void *ctx, bool enabled);
    bool (*set_am_nr)(void *ctx, bool enabled);
    bool (*set_am_nb)(void *ctx, uint16_t start);
    bool (*set_am_cochannel)(void *ctx, uint16_t start);
    bool (*set_rds_mode)(void *ctx, uint8_t mode);
    bool (*set_polar_mode)(void *ctx, uint8_t mode);
    bool (*set_fmsi)(void *ctx, bool enabled);
    bool (*set_pi_squelch)(void *ctx, bool enabled, const char *target_pi);
    bool (*set_long_ps_mode)(void *ctx, uint8_t mode);
    bool (*set_raw_rt)(void *ctx, bool enabled);
    bool (*set_eon_ta_enabled)(void *ctx, bool enabled);
    bool (*eon_ta_return_now)(void *ctx);
    bool (*set_squelch)(void *ctx, int16_t threshold_db);
    bool (*set_auto_squelch)(void *ctx, bool enabled);
    bool (*set_fixed_squelch)(void *ctx, bool fixed);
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
    bool (*sweep_start_range)(void *ctx, uint8_t band, uint32_t start_khz,
                              uint32_t end_khz, uint32_t step_khz);
    void (*sweep_stop)(void *ctx, bool for_tune);
    bool (*save_cfg)(void *ctx, const ui_display_cfg_t *cfg);
    bool (*save_preset)(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz, const char *label);
    bool (*save_preset_pi)(void *ctx, uint8_t index, uint8_t band, uint32_t freq_khz,
                           const char *label, const char *pi);
    bool (*clear_preset)(void *ctx, uint8_t index);
    bool (*set_wifi_enabled)(void *ctx, bool enabled);
    bool (*set_tcp_enabled)(void *ctx, bool enabled);
    void (*display_set_backlight)(void *ctx, uint8_t pct);
    void (*display_set_rotation)(void *ctx, uint8_t rot);
    void (*display_sleep)(void *ctx);
    void (*display_wake)(void *ctx, uint8_t pct);
    // Batch 4 storage / logbook / EiBi / factory-reset hooks (optional)
    bool (*log_current)(void *ctx, const char *info_override);
    bool (*clear_logbook)(void *ctx);
    bool (*set_logbook_udp)(void *ctx, bool enabled);
    bool (*start_eibi_download)(void *ctx);
    bool (*factory_reset)(void *ctx);
    // Batch 5 audio cues (wavegen) & 3-slot custom theme persistence (optional)
    void (*set_tone)(void *ctx, bool on, int16_t amplitude, uint16_t freq_hz);
    bool (*save_custom_themes)(void *ctx, const ui_custom_themes_t *themes);
    // Optional DSP Ring IQ 40 kHz waterfall lifecycle hook
    void (*dsp_ring_iq_stop)(void *ctx);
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
const char *ui_rds_mode_short_name(uint8_t mode);
const char *ui_long_ps_mode_name(uint8_t mode);
const char *ui_polar_mode_name(uint8_t mode);
const char *ui_rds_group_label(uint8_t group_idx);
const char *ui_battery_mode_name(uint8_t mode);
void ui_apply_tz_offset(uint8_t utc_h, uint8_t utc_m, int16_t offset_min,
                        uint8_t *out_h, uint8_t *out_m);
void ui_format_tz_offset(int16_t offset_min, char *buf, size_t len);
void ui_format_ps_display(const ui_vm_t *vm, char *buf, size_t len);
void ui_format_rds_raw_ascii(const ui_rds_group_frame_t *frame, char out[9]);
const ui_sw_band_def_t *ui_sw_band_get(uint8_t idx);
int8_t ui_sw_band_index_for_freq(uint32_t freq_khz);
void ui_spectrum_compute_scale(const ui_sweep_vm_t *sweep, bool autoscale,
                               int16_t *out_min_db10, int16_t *out_max_db10);
bool ui_demod_is_ssb_family(uint8_t demod);
bool ui_demod_is_text_decoder(uint8_t demod);
bool ui_demod_is_allowed(uint8_t band, uint8_t demod);
uint8_t ui_demod_next_for_band(uint8_t band, uint8_t cur_demod);
uint8_t ui_demod_default_for_band(uint8_t band);
uint8_t ui_decoder_mode_for_demod(uint8_t demod);

uint16_t ui_am_filter_width_x10(uint8_t choice);
uint8_t ui_am_filter_next_choice(uint8_t current_choice);
uint16_t ui_nfm_filter_next_khz(uint16_t current_bw_khz);
uint16_t ui_fm_filter_khz_at(uint8_t idx);
void ui_bw_preview_item_label(uint8_t kind, uint8_t idx, char *buf, size_t len);
void ui_format_bw_short(const ui_radio_snapshot_t *r, char *buf, size_t len);
void ui_format_step_short(uint32_t step_hz, char *buf, size_t len);

// Hierarchical menu group helpers
const char *ui_menu_group_title(ui_menu_group_t grp);
uint8_t ui_menu_group_item_count(ui_menu_group_t grp);
ui_menu_item_t ui_menu_group_item_at(ui_menu_group_t grp, uint8_t index);

uint32_t ui_radio_effective_freq_hz(const ui_radio_snapshot_t *r);
uint32_t ui_presenter_active_step_hz(const ui_vm_t *vm);
void ui_format_freq_str(uint8_t band, uint32_t freq_khz, char *buf, size_t len);
void ui_format_freq_hz_str(uint8_t band, uint8_t demod, uint32_t freq_hz, char *buf, size_t len);
void ui_format_freq_hz_str_step(uint8_t band, uint8_t demod, uint32_t freq_hz,
                                uint32_t step_hz, char *buf, size_t len);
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

// Pure host-testable DSP Ring IQ 40 kHz waterfall ring helpers (zero ESP-IDF deps).
void ui_dsp_ring_iq_attach_wf_buf(ui_vm_t *vm, uint8_t *buf, uint16_t rows);
void ui_dsp_ring_iq_clear_wf(ui_vm_t *vm);
void ui_dsp_ring_iq_push_frame(ui_vm_t *vm, const ui_dsp_ring_iq_frame_t *frame, uint32_t now_ms);
uint8_t ui_dsp_ring_iq_wf_code_at(const ui_vm_t *vm, uint16_t age, uint16_t x);
uint32_t ui_dsp_ring_iq_span_hz(uint8_t zoom);
const char *ui_dsp_ring_iq_theme_name(uint8_t theme);
const char *ui_dsp_ring_iq_knob_mode_name(uint8_t mode);
const char *ui_dsp_ring_iq_status_text(ui_dsp_ring_iq_status_t status);

// Presenter lifecycle & event processing
void ui_presenter_init(ui_vm_t *vm, const ui_display_cfg_t *cfg,
                       const ui_preset_bank_t *presets, uint32_t now_ms);
ui_input_context_t ui_presenter_input_context(const ui_vm_t *vm);
void ui_presenter_handle_action(ui_vm_t *vm, const ui_radio_backend_t *be,
                                ui_action_t act, int16_t value, uint32_t now_ms);
// Periodic tick: checks auto-sleep timeout, vol/squelch/BW-preview timeouts,
// direct-entry timeout, and RT scroll cadence.
void ui_presenter_tick(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms);
