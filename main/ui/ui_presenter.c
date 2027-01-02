#include "ui_presenter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Full 17-step FM stock bandwidths matching PE5PVB FMWidths[0..16]: AUTO + 56..311 kHz
static const uint16_t s_fm_bw_steps[UI_FM_FILTER_COUNT] = {
    0, 56, 64, 72, 84, 97, 114, 133, 151, 168, 184, 200, 217, 236, 254, 287, 311
};
// Custom 5-step NFM / narrow FM filter widths matching tef6686_set_fm_filter_custom()
static const uint16_t s_nfm_bw_steps[UI_NFM_FILTER_COUNT] = { 28, 32, 36, 42, 48 };
// 14 custom AM/SSB filter widths (0.1 kHz units) indexed by choice 1..14
static const uint16_t s_am_filter_widths_x10[UI_AM_FILTER_COUNT] = {
    30, 40, 60, 80, 18, 20, 24, 35, 47, 51, 70, 100, 120, 170
};
// Width-sorted choice order (1.8 kHz .. 17 kHz), matching PE5PVB v3 amFilterOrder
static const uint8_t s_am_filter_order[UI_AM_FILTER_COUNT] = {
    5, 6, 7, 1, 8, 2, 9, 10, 3, 11, 4, 12, 13, 14
};
// All 6 supported bands in cycle order
static const uint8_t s_band_cycle[] = {
    UI_BAND_FM, UI_BAND_OIRT, UI_BAND_LW, UI_BAND_MW, UI_BAND_SW, UI_BAND_AIR
};
// PE5PVB v3 SelectorList order
static const uint8_t s_demod_cycle_order[] = {
    UI_DEMOD_AM, UI_DEMOD_SAM, UI_DEMOD_USB, UI_DEMOD_LSB,
    UI_DEMOD_CW, UI_DEMOD_RTTY, UI_DEMOD_PSK, UI_DEMOD_NFM, UI_DEMOD_WFM
};
// Fine step tables for SSB/CW/RTTY/PSK31 and VHF/Airband
static const uint32_t s_ssb_steps_hz[] = { 10U, 100U, 1000U, 5000U };
static const uint32_t s_air_steps_hz[] = { 8333U, 12500U, 25000U, 100000U, 1000000U };
// Hardware AM NB / Co-Channel threshold presets (0=OFF or 50..150%)
static const uint16_t s_am_thresh_steps[] = { 0U, 50U, 75U, 100U, 125U, 150U };

// 24 Shortwave meter bands (broadcast + amateur), aligned with PE5PVB v3 swbands[24]
static const ui_sw_band_def_t s_sw_bands[UI_SW_BAND_COUNT] = {
    { 160U, true,  1800U,  2000U,  1840U,  "160m" },
    { 120U, false, 2300U,  2495U,  2390U,  "120m" },
    {  90U, false, 3200U,  3400U,  3250U,  "90m"  },
    {  80U, true,  3500U,  3800U,  3573U,  "80m"  },
    {  75U, false, 3900U,  4000U,  3950U,  "75m"  },
    {  60U, false, 4750U,  5060U,  4850U,  "60m"  },
    {  60U, true,  5351U,  5367U,  5357U,  "60mH" },
    {  49U, false, 5900U,  6200U,  6000U,  "49m"  },
    {  40U, true,  7000U,  7200U,  7074U,  "40m"  },
    {  41U, false, 7200U,  7450U,  7250U,  "41m"  },
    {  31U, false, 9400U,  9900U,  9550U,  "31m"  },
    {  30U, true,  10100U, 10150U, 10136U, "30m"  },
    {  25U, false, 11600U, 12100U, 11750U, "25m"  },
    {  22U, false, 13570U, 13870U, 13650U, "22m"  },
    {  20U, true,  14000U, 14350U, 14074U, "20m"  },
    {  19U, false, 15100U, 15830U, 15300U, "19m"  },
    {  16U, false, 17480U, 17900U, 17650U, "16m"  },
    {  17U, true,  18068U, 18168U, 18100U, "17m"  },
    {  15U, false, 18900U, 19020U, 18950U, "15m"  },
    {  15U, true,  21000U, 21450U, 21074U, "15mH" },
    {  13U, false, 21450U, 21850U, 21550U, "13m"  },
    {  12U, true,  24890U, 24990U, 24915U, "12m"  },
    {  11U, false, 25670U, 26100U, 25800U, "11m"  },
    {  10U, true,  28000U, 29700U, 28400U, "10m"  },
};

// ---- Hierarchical 5-group menu tables --------------------------------------

static const ui_menu_item_t s_menu_root_items[] = {
    UI_MENU_OPEN_TUNER,
    UI_MENU_OPEN_FM_RDS,
    UI_MENU_OPEN_AM_SW,
    UI_MENU_OPEN_DISPLAY,
    UI_MENU_OPEN_DEVICE,
    UI_MENU_EXIT,
};

static const ui_menu_item_t s_menu_tuner_items[] = {
    UI_MENU_DEMOD,
    UI_MENU_OPEN_SPECTRUM,
    UI_MENU_NO_MUTE_TUNE,
    UI_MENU_SQUELCH_THRESH,
    UI_MENU_AUTO_SQUELCH,
    UI_MENU_FIXED_SQUELCH,
    UI_MENU_VOLUME,
    UI_MENU_SEEK_UP,
    UI_MENU_SEEK_DOWN,
    UI_MENU_OPEN_PRESETS,
    UI_MENU_KEY_LOCK,
    UI_MENU_OPEN_DSP_RING_IQ,
    UI_MENU_BACK_ROOT,
};

static const ui_menu_item_t s_menu_fm_rds_items[] = {
    UI_MENU_RDS_MODE,
    UI_MENU_OPEN_MPX,
    UI_MENU_OPEN_RDS_STATS,
    UI_MENU_OPEN_AF_LIST,
    UI_MENU_OPEN_EON_LIST,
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
    UI_MENU_BACK_ROOT,
};

static const ui_menu_item_t s_menu_am_sw_items[] = {
    UI_MENU_AM_NR,
    UI_MENU_AM_NB,
    UI_MENU_AM_COCHANNEL,
    UI_MENU_OPEN_SW_GRID,
    UI_MENU_CW_NARROW,
    UI_MENU_SAM_SIDE,
    UI_MENU_SSB_AGC,
    UI_MENU_AGC,
    UI_MENU_OPEN_DSP_RING_IQ,
    UI_MENU_BACK_ROOT,
};

static const ui_menu_item_t s_menu_display_items[] = {
    UI_MENU_BACKLIGHT,
    UI_MENU_SLEEP_TIMEOUT,
    UI_MENU_ROTATION,
    UI_MENU_KEY_LOCK,
    UI_MENU_THEME,
    UI_MENU_BATTERY_DISPLAY,
    UI_MENU_OPEN_THEME_EDITOR,
    UI_MENU_BACK_ROOT,
};

static const ui_menu_item_t s_menu_device_items[] = {
    UI_MENU_WIFI,
    UI_MENU_XDR_TCP,
    UI_MENU_RTC_INFO,
    UI_MENU_OPEN_ABOUT,
    UI_MENU_OPEN_NETWORK,
    UI_MENU_TIMEZONE,
    UI_MENU_OPEN_LOGBOOK,
    UI_MENU_EIBI_DOWNLOAD,
    UI_MENU_LOGBOOK_UDP,
    UI_MENU_FACTORY_RESET,
    UI_MENU_AUDIO_CUES,
    UI_MENU_OPEN_GAMES,
    UI_MENU_BACK_ROOT,
};

typedef struct {
    const char *title;
    const ui_menu_item_t *items;
    uint8_t count;
} ui_menu_group_def_t;

static const ui_menu_group_def_t s_menu_groups[UI_MENU_GRP_COUNT] = {
    [UI_MENU_GRP_ROOT]    = { "SETTINGS (5 GROUPS)",    s_menu_root_items,    (uint8_t)(sizeof(s_menu_root_items) / sizeof(s_menu_root_items[0])) },
    [UI_MENU_GRP_TUNER]   = { "SETTINGS > TUNER/MODE",  s_menu_tuner_items,   (uint8_t)(sizeof(s_menu_tuner_items) / sizeof(s_menu_tuner_items[0])) },
    [UI_MENU_GRP_FM_RDS]  = { "SETTINGS > FM / RDS",    s_menu_fm_rds_items,  (uint8_t)(sizeof(s_menu_fm_rds_items) / sizeof(s_menu_fm_rds_items[0])) },
    [UI_MENU_GRP_AM_SW]   = { "SETTINGS > AM / SW",     s_menu_am_sw_items,   (uint8_t)(sizeof(s_menu_am_sw_items) / sizeof(s_menu_am_sw_items[0])) },
    [UI_MENU_GRP_DISPLAY] = { "SETTINGS > DISPLAY",     s_menu_display_items, (uint8_t)(sizeof(s_menu_display_items) / sizeof(s_menu_display_items[0])) },
    [UI_MENU_GRP_DEVICE]  = { "SETTINGS > DEVICE",      s_menu_device_items,  (uint8_t)(sizeof(s_menu_device_items) / sizeof(s_menu_device_items[0])) },
};

const char *ui_menu_group_title(ui_menu_group_t grp)
{
    if (grp >= UI_MENU_GRP_COUNT) {
        grp = UI_MENU_GRP_ROOT;
    }
    return s_menu_groups[grp].title;
}

uint8_t ui_menu_group_item_count(ui_menu_group_t grp)
{
    if (grp >= UI_MENU_GRP_COUNT) {
        grp = UI_MENU_GRP_ROOT;
    }
    return s_menu_groups[grp].count;
}

ui_menu_item_t ui_menu_group_item_at(ui_menu_group_t grp, uint8_t index)
{
    if (grp >= UI_MENU_GRP_COUNT) {
        grp = UI_MENU_GRP_ROOT;
    }
    if (index >= s_menu_groups[grp].count) {
        return UI_MENU_EXIT;
    }
    return s_menu_groups[grp].items[index];
}

bool ui_band_is_fm_like(uint8_t band)
{
    return band == UI_BAND_FM || band == UI_BAND_OIRT || band == UI_BAND_AIR;
}

const char *ui_band_short_name(uint8_t band)
{
    switch (band) {
    case UI_BAND_FM:   return "FM";
    case UI_BAND_LW:   return "LW";
    case UI_BAND_MW:   return "MW";
    case UI_BAND_SW:   return "SW";
    case UI_BAND_OIRT: return "OIRT";
    case UI_BAND_AIR:  return "AIR";
    default:           return "FM";
    }
}

void ui_band_limits_khz(uint8_t band, uint32_t *min_khz, uint32_t *max_khz)
{
    switch (band) {
    case UI_BAND_FM:   *min_khz = 46000U;  *max_khz = 327100U; break;
    case UI_BAND_OIRT: *min_khz = 65000U;  *max_khz = 74000U;  break;
    case UI_BAND_AIR:  *min_khz = 108000U; *max_khz = 327100U; break;
    case UI_BAND_LW:   *min_khz = 5U;      *max_khz = 519U;    break;
    case UI_BAND_MW:   *min_khz = 520U;    *max_khz = 1710U;   break;
    case UI_BAND_SW:
    default:
        *min_khz = 1711U;
        *max_khz = 32766U;
        break;
    }
}

void ui_band_limits_hz(uint8_t band, uint32_t *min_hz, uint32_t *max_hz)
{
    uint32_t min_k = 0U;
    uint32_t max_k = 0U;
    ui_band_limits_khz(band, &min_k, &max_k);
    *min_hz = min_k * 1000U;
    *max_hz = max_k * 1000U;
}

const char *ui_demod_short_name(uint8_t demod)
{
    switch (demod) {
    case UI_DEMOD_WFM:  return "WFM";
    case UI_DEMOD_AM:   return "AM";
    case UI_DEMOD_USB:  return "USB";
    case UI_DEMOD_LSB:  return "LSB";
    case UI_DEMOD_CW:   return "CW";
    case UI_DEMOD_RTTY: return "RTTY";
    case UI_DEMOD_PSK:  return "PSK";
    case UI_DEMOD_SAM:  return "SAM";
    case UI_DEMOD_NFM:  return "NFM";
    default:            return "WFM";
    }
}

const char *ui_sam_side_name(uint8_t sam_side)
{
    switch (sam_side) {
    case UI_SAM_SIDE_USB: return "USB";
    case UI_SAM_SIDE_LSB: return "LSB";
    case UI_SAM_SIDE_BOTH:
    default:              return "BOTH";
    }
}

const char *ui_rds_mode_short_name(uint8_t mode)
{
    switch (mode) {
    case UI_RDS_MODE_FAST:   return "FAST";
    case UI_RDS_MODE_RAW_DX: return "RAW DX";
    case UI_RDS_MODE_STANDARD:
    default:                 return "STD";
    }
}

const char *ui_long_ps_mode_name(uint8_t mode)
{
    switch (mode) {
    case UI_LONG_PS_OFF:    return "PS ONLY";
    case UI_LONG_PS_PREFER: return "LONG PS";
    case UI_LONG_PS_SCROLL:
    default:                return "PS+LPS";
    }
}

const char *ui_polar_mode_name(uint8_t mode)
{
    switch (mode) {
    case UI_POLAR_STEREO: return "STEREO";
    case UI_POLAR_MONO:   return "MONO";
    case UI_POLAR_OFF:
    default:              return "OFF";
    }
}

const char *ui_rds_group_label(uint8_t group_idx)
{
    static const char *const k_names[UI_RDS_GROUP_SLOTS] = {
        "0A",  "0B",  "1A",  "1B",  "2A",  "2B",  "3A",  "3B",
        "4A",  "4B",  "5A",  "5B",  "6A",  "6B",  "7A",  "7B",
        "8A",  "8B",  "9A",  "9B",  "10A", "10B", "11A", "11B",
        "12A", "12B", "13A", "13B", "14A", "14B", "15A", "15B",
    };
    return (group_idx < UI_RDS_GROUP_SLOTS) ? k_names[group_idx] : "--";
}

const char *ui_battery_mode_name(uint8_t mode)
{
    switch (mode) {
    case UI_BAT_DISPLAY_VOLT: return "Voltage (V)";
    case UI_BAT_DISPLAY_OFF:  return "Hidden";
    case UI_BAT_DISPLAY_PCT:
    default:                  return "Percent (%)";
    }
}

void ui_apply_tz_offset(uint8_t utc_h, uint8_t utc_m, int16_t offset_min,
                        uint8_t *out_h, uint8_t *out_m)
{
    int total = (int)(utc_h % 24U) * 60 + (int)(utc_m % 60U) + (int)offset_min;
    total %= 1440;
    if (total < 0) {
        total += 1440;
    }
    if (out_h != NULL) {
        *out_h = (uint8_t)(total / 60);
    }
    if (out_m != NULL) {
        *out_m = (uint8_t)(total % 60);
    }
}

void ui_format_tz_offset(int16_t offset_min, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    char sign = (offset_min < 0) ? '-' : '+';
    int abs_m = (offset_min < 0) ? -(int)offset_min : (int)offset_min;
    snprintf(buf, len, "UTC%c%02d:%02d", sign, abs_m / 60, abs_m % 60);
}

void ui_format_ps_display(const ui_vm_t *vm, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    buf[0] = '\0';
    if (vm == NULL) {
        snprintf(buf, len, "--------");
        return;
    }
    const bool has_ps = vm->radio.rds_has_ps && vm->radio.rds_ps[0] != '\0';
    const bool has_lps = vm->radio.rds_has_long_ps && vm->radio.rds_long_ps[0] != '\0';

    if (vm->radio.long_ps_mode == UI_LONG_PS_OFF || !has_lps) {
        snprintf(buf, len, "%s", has_ps ? vm->radio.rds_ps : "--------");
        return;
    }
    if (vm->radio.long_ps_mode == UI_LONG_PS_PREFER) {
        snprintf(buf, len, "%s", vm->radio.rds_long_ps);
        return;
    }
    // UI_LONG_PS_SCROLL: combined PS + Long PS rolling marquee
    char combined[80];
    if (has_ps && strcmp(vm->radio.rds_ps, vm->radio.rds_long_ps) != 0) {
        snprintf(combined, sizeof(combined), "%s - %s   ", vm->radio.rds_ps, vm->radio.rds_long_ps);
    } else {
        snprintf(combined, sizeof(combined), "%s   ", vm->radio.rds_long_ps);
    }
    size_t clen = strlen(combined);
    if (clen <= 10U) {
        snprintf(buf, len, "%s", combined);
        return;
    }
    size_t off = vm->ps_scroll_offset % clen;
    size_t out_n = (len - 1U < clen) ? (len - 1U) : clen;
    for (size_t i = 0U; i < out_n; i++) {
        buf[i] = combined[(off + i) % clen];
    }
    buf[out_n] = '\0';
}

void ui_format_rds_raw_ascii(const ui_rds_group_frame_t *frame, char out[9])
{
    if (out == NULL) {
        return;
    }
    if (frame == NULL || !frame->valid) {
        memcpy(out, "........", 9);
        return;
    }
    const uint8_t bytes[8] = {
        (uint8_t)(frame->block_a >> 8), (uint8_t)(frame->block_a & 0xFFU),
        (uint8_t)(frame->block_b >> 8), (uint8_t)(frame->block_b & 0xFFU),
        (uint8_t)(frame->block_c >> 8), (uint8_t)(frame->block_c & 0xFFU),
        (uint8_t)(frame->block_d >> 8), (uint8_t)(frame->block_d & 0xFFU),
    };
    for (size_t i = 0U; i < 8U; i++) {
        uint8_t b = bytes[i];
        out[i] = (b >= 0x20U && b <= 0x7EU) ? (char)b : '.';
    }
    out[8] = '\0';
}

const ui_sw_band_def_t *ui_sw_band_get(uint8_t idx)
{
    if (idx >= UI_SW_BAND_COUNT) {
        return NULL;
    }
    return &s_sw_bands[idx];
}

int8_t ui_sw_band_index_for_freq(uint32_t freq_khz)
{
    for (uint8_t i = 0U; i < UI_SW_BAND_COUNT; i++) {
        if (freq_khz >= s_sw_bands[i].lo_khz && freq_khz <= s_sw_bands[i].hi_khz) {
            // 7200 kHz boundary belongs to 40m Amateur; 21450 kHz belongs to 15m Amateur.
            return (int8_t)i;
        }
    }
    return -1;
}

void ui_spectrum_compute_scale(const ui_sweep_vm_t *sweep, bool autoscale,
                               int16_t *out_min_db10, int16_t *out_max_db10)
{
    int16_t def_lo = 0;
    int16_t def_hi = 800;
    if (!autoscale || sweep == NULL || sweep->total_points == 0U) {
        if (out_min_db10 != NULL) *out_min_db10 = def_lo;
        if (out_max_db10 != NULL) *out_max_db10 = def_hi;
        return;
    }

    int16_t lo = 32767;
    int16_t hi = -32768;
    uint16_t limit = sweep->total_points;
    if (limit > UI_SWEEP_MAX_POINTS) {
        limit = UI_SWEEP_MAX_POINTS;
    }
    bool found = false;
    for (uint16_t i = 0; i < limit; i++) {
        int16_t lv = sweep->levels_db10[i];
        if (lv == UI_SWEEP_LEVEL_NONE) {
            continue;
        }
        if (lv < lo) lo = lv;
        if (lv > hi) hi = lv;
        found = true;
    }
    if (!found) {
        if (out_min_db10 != NULL) *out_min_db10 = def_lo;
        if (out_max_db10 != NULL) *out_max_db10 = def_hi;
        return;
    }

    // Floor down and ceil up to 5 dB (50 tenths) grid steps for clean labels.
    int lo_snap = (lo >= 0) ? ((lo / 50) * 50) : (((lo - 49) / 50) * 50);
    int hi_snap = (hi >= 0) ? (((hi + 49) / 50) * 50) : ((hi / 50) * 50);
    if (hi_snap - lo_snap < 150) {
        // Keep at least a 15 dB span so an empty band does not amplify flat noise.
        int mid = (lo_snap + hi_snap) / 2;
        lo_snap = ((mid - 75) / 50) * 50;
        hi_snap = lo_snap + 150;
    }
    if (lo_snap < -100) lo_snap = -100;
    if (hi_snap > 900) hi_snap = 900;
    if (hi_snap <= lo_snap) {
        lo_snap = 0;
        hi_snap = 800;
    }
    if (out_min_db10 != NULL) *out_min_db10 = (int16_t)lo_snap;
    if (out_max_db10 != NULL) *out_max_db10 = (int16_t)hi_snap;
}

bool ui_demod_is_ssb_family(uint8_t demod)
{
    return demod == UI_DEMOD_USB || demod == UI_DEMOD_LSB ||
           demod == UI_DEMOD_CW || demod == UI_DEMOD_RTTY ||
           demod == UI_DEMOD_PSK;
}

bool ui_demod_is_text_decoder(uint8_t demod)
{
    return demod == UI_DEMOD_CW || demod == UI_DEMOD_RTTY || demod == UI_DEMOD_PSK;
}

uint8_t ui_decoder_mode_for_demod(uint8_t demod)
{
    switch (demod) {
    case UI_DEMOD_CW:   return UI_DECODER_CW;
    case UI_DEMOD_RTTY: return UI_DECODER_RTTY;
    case UI_DEMOD_PSK:  return UI_DECODER_PSK31;
    default:            return UI_DECODER_OFF;
    }
}

bool ui_demod_is_allowed(uint8_t band, uint8_t demod)
{
    switch (band) {
    case UI_BAND_FM:
    case UI_BAND_OIRT:
        return demod == UI_DEMOD_WFM || demod == UI_DEMOD_NFM;
    case UI_BAND_LW:
    case UI_BAND_MW:
        return demod == UI_DEMOD_AM || demod == UI_DEMOD_SAM;
    case UI_BAND_SW:
        return demod == UI_DEMOD_AM || demod == UI_DEMOD_SAM ||
               demod == UI_DEMOD_USB || demod == UI_DEMOD_LSB ||
               demod == UI_DEMOD_CW || demod == UI_DEMOD_RTTY ||
               demod == UI_DEMOD_PSK || demod == UI_DEMOD_NFM;
    case UI_BAND_AIR:
        return demod == UI_DEMOD_AM || demod == UI_DEMOD_SAM ||
               demod == UI_DEMOD_USB || demod == UI_DEMOD_LSB ||
               demod == UI_DEMOD_CW || demod == UI_DEMOD_RTTY ||
               demod == UI_DEMOD_NFM || demod == UI_DEMOD_WFM;
    default:
        return demod == UI_DEMOD_WFM;
    }
}

uint8_t ui_demod_default_for_band(uint8_t band)
{
    if (band == UI_BAND_FM || band == UI_BAND_OIRT) {
        return UI_DEMOD_WFM;
    }
    return UI_DEMOD_AM;
}

uint8_t ui_demod_next_for_band(uint8_t band, uint8_t cur_demod)
{
    uint8_t allowed[9];
    size_t count = 0;

    if (band == UI_BAND_FM || band == UI_BAND_OIRT) {
        allowed[count++] = UI_DEMOD_WFM;
        allowed[count++] = UI_DEMOD_NFM;
    } else {
        for (size_t i = 0; i < sizeof(s_demod_cycle_order) / sizeof(s_demod_cycle_order[0]); i++) {
            uint8_t m = s_demod_cycle_order[i];
            if (ui_demod_is_allowed(band, m)) {
                allowed[count++] = m;
            }
        }
    }
    if (count == 0U) {
        return ui_demod_default_for_band(band);
    }
    for (size_t i = 0; i < count; i++) {
        if (allowed[i] == cur_demod) {
            return allowed[(i + 1U) % count];
        }
    }
    return allowed[0];
}

uint16_t ui_am_filter_width_x10(uint8_t choice)
{
    if (choice < 1U || choice > UI_AM_FILTER_COUNT) {
        return 0U;
    }
    return s_am_filter_widths_x10[choice - 1U];
}

uint8_t ui_am_filter_next_choice(uint8_t current_choice)
{
    for (size_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
        if (s_am_filter_order[i] == current_choice) {
            return s_am_filter_order[(i + 1U) % UI_AM_FILTER_COUNT];
        }
    }
    return s_am_filter_order[0];
}

uint16_t ui_nfm_filter_next_khz(uint16_t current_bw_khz)
{
    for (size_t i = 0; i < UI_NFM_FILTER_COUNT; i++) {
        if (s_nfm_bw_steps[i] == current_bw_khz) {
            return s_nfm_bw_steps[(i + 1U) % UI_NFM_FILTER_COUNT];
        }
    }
    return s_nfm_bw_steps[0];
}

uint16_t ui_fm_filter_khz_at(uint8_t idx)
{
    if (idx >= UI_FM_FILTER_COUNT) {
        return 0U;
    }
    return s_fm_bw_steps[idx];
}

void ui_bw_preview_item_label(uint8_t kind, uint8_t idx, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    if (kind == UI_BW_KIND_FM) {
        if (idx >= UI_FM_FILTER_COUNT) idx = 0U;
        uint16_t bw = s_fm_bw_steps[idx];
        if (bw == 0U) {
            snprintf(buf, len, "AUTO");
        } else {
            snprintf(buf, len, "%uk", (unsigned)bw);
        }
        return;
    }
    if (kind == UI_BW_KIND_NFM) {
        if (idx >= UI_NFM_FILTER_COUNT) idx = 0U;
        snprintf(buf, len, "%uk", (unsigned)s_nfm_bw_steps[idx]);
        return;
    }
    if (idx >= UI_AM_FILTER_COUNT) idx = 0U;
    uint16_t w10 = ui_am_filter_width_x10(s_am_filter_order[idx]);
    if (w10 % 10U == 0U) {
        snprintf(buf, len, "%uk", (unsigned)(w10 / 10U));
    } else {
        snprintf(buf, len, "%u.%uk", (unsigned)(w10 / 10U), (unsigned)(w10 % 10U));
    }
}

void ui_format_bw_short(const ui_radio_snapshot_t *r, char *buf, size_t len)
{
    if (r == NULL || buf == NULL || len == 0U) {
        return;
    }
    if (r->demod == UI_DEMOD_CW && r->cw_narrow) {
        snprintf(buf, len, "0.2k");
        return;
    }
    if (r->demod == UI_DEMOD_NFM) {
        uint16_t bw = r->fm_custom_bw_khz;
        if (bw == 0U) {
            bw = (r->fm_bw_khz >= 28U && r->fm_bw_khz <= 48U) ? r->fm_bw_khz : 28U;
        }
        snprintf(buf, len, "%uk", (unsigned)bw);
        return;
    }
    if (r->demod == UI_DEMOD_WFM && ui_band_is_fm_like(r->band)) {
        if (r->fm_custom_bw_khz >= 28U && r->fm_custom_bw_khz <= 48U) {
            snprintf(buf, len, "%uk", (unsigned)r->fm_custom_bw_khz);
        } else if (r->fm_bw_khz == 0U) {
            snprintf(buf, len, "AUTO");
        } else {
            snprintf(buf, len, "%uk", (unsigned)r->fm_bw_khz);
        }
        return;
    }

    uint16_t w10 = ui_am_filter_width_x10(r->am_filter);
    if (w10 == 0U) {
        uint16_t legacy = (r->am_bw_khz > 0U) ? r->am_bw_khz : 4U;
        w10 = (uint16_t)(legacy * 10U);
    }
    if (w10 % 10U == 0U) {
        snprintf(buf, len, "%uk", (unsigned)(w10 / 10U));
    } else {
        snprintf(buf, len, "%u.%uk", (unsigned)(w10 / 10U), (unsigned)(w10 % 10U));
    }
}

void ui_format_step_short(uint32_t step_hz, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    if (step_hz == 8333U || step_hz == 8330U) {
        snprintf(buf, len, "8.33");
    } else if (step_hz == 12500U) {
        snprintf(buf, len, "12.5");
    } else if (step_hz >= 1000000U) {
        snprintf(buf, len, "%uM", (unsigned)(step_hz / 1000000U));
    } else if (step_hz >= 1000U) {
        snprintf(buf, len, "%uk", (unsigned)(step_hz / 1000U));
    } else {
        snprintf(buf, len, "%uH", (unsigned)step_hz);
    }
}

uint32_t ui_radio_effective_freq_hz(const ui_radio_snapshot_t *r)
{
    if (r == NULL) {
        return 0U;
    }
    if (r->freq_hz > 0U) {
        return r->freq_hz;
    }
    return r->freq_khz * 1000U;
}

uint32_t ui_presenter_active_step_hz(const ui_vm_t *vm)
{
    if (vm == NULL) {
        return 100000U;
    }
    if (vm->radio.step_hz > 0U) {
        return vm->radio.step_hz;
    }
    if (vm->radio.band == UI_BAND_AIR) {
        uint8_t idx = vm->air_step_idx;
        if (idx >= (uint8_t)(sizeof(s_air_steps_hz) / sizeof(s_air_steps_hz[0]))) {
            idx = 0U;
        }
        return s_air_steps_hz[idx];
    }
    if (ui_demod_is_ssb_family(vm->radio.demod)) {
        uint8_t idx = vm->ssb_step_idx;
        if (idx >= (uint8_t)(sizeof(s_ssb_steps_hz) / sizeof(s_ssb_steps_hz[0]))) {
            idx = 1U;
        }
        return s_ssb_steps_hz[idx];
    }
    if (ui_band_is_fm_like(vm->radio.band)) {
        return ui_storage_fm_step_khz(vm->cfg.fm_step_idx) * 1000U;
    }
    return ui_storage_am_step_khz(vm->cfg.am_step_idx) * 1000U;
}

void ui_format_freq_str(uint8_t band, uint32_t freq_khz, char *buf, size_t len)
{
    if (band == UI_BAND_AIR || (ui_band_is_fm_like(band) && (freq_khz % 10U) != 0U)) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t rem = freq_khz % 1000U;
        snprintf(buf, len, "%u.%03u", (unsigned)mhz, (unsigned)rem);
    } else if (ui_band_is_fm_like(band)) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t rem = (freq_khz % 1000U) / 10U;
        snprintf(buf, len, "%u.%02u", (unsigned)mhz, (unsigned)rem);
    } else {
        snprintf(buf, len, "%u", (unsigned)freq_khz);
    }
}

void ui_format_freq_hz_str_step(uint8_t band, uint8_t demod, uint32_t freq_hz,
                                uint32_t step_hz, char *buf, size_t len)
{
    if (buf == NULL || len == 0U) {
        return;
    }
    if (band == UI_BAND_AIR) {
        uint32_t khz = (freq_hz + 500U) / 1000U;
        snprintf(buf, len, "%u.%03u", (unsigned)(khz / 1000U), (unsigned)(khz % 1000U));
        return;
    }
    if (ui_band_is_fm_like(band)) {
        uint32_t khz = (freq_hz + 500U) / 1000U;
        if (step_hz == 1000U || (khz % 10U) != 0U) {
            snprintf(buf, len, "%u.%03u", (unsigned)(khz / 1000U), (unsigned)(khz % 1000U));
        } else {
            snprintf(buf, len, "%u.%02u", (unsigned)(khz / 1000U), (unsigned)((khz % 1000U) / 10U));
        }
        return;
    }

    if (ui_demod_is_ssb_family(demod) || demod == UI_DEMOD_SAM || (freq_hz % 1000U) != 0U) {
        uint32_t khz_x10 = (freq_hz + 50U) / 100U;
        snprintf(buf, len, "%u.%u", (unsigned)(khz_x10 / 10U), (unsigned)(khz_x10 % 10U));
    } else {
        snprintf(buf, len, "%u", (unsigned)(freq_hz / 1000U));
    }
}

void ui_format_freq_hz_str(uint8_t band, uint8_t demod, uint32_t freq_hz, char *buf, size_t len)
{
    ui_format_freq_hz_str_step(band, demod, freq_hz, 0U, buf, len);
}

int8_t ui_freq_step_digit_index_hz(uint8_t band, uint8_t demod, const char *freq_str, uint32_t step_hz)
{
    if (freq_str == NULL || freq_str[0] == '\0') {
        return -1;
    }
    size_t len = strlen(freq_str);
    if (len > 15U) {
        return -1;
    }

    const char *dot_ptr = strchr(freq_str, '.');
    if (ui_band_is_fm_like(band)) {
        if (dot_ptr == NULL) {
            return (int8_t)(len - 1U);
        }
        size_t dot = (size_t)(dot_ptr - freq_str);
        size_t frac = len - dot - 1U;
        if (frac >= 3U) {
            // e.g. "100.001" (FM 1 kHz) or "118.400" (VHF Airband)
            if (step_hz <= 8333U) {
                return (int8_t)(dot + 3U); // 1 kHz / 8.33 kHz digit
            }
            if (step_hz < 100000U) {
                return (int8_t)(dot + 2U); // 10 kHz / 12.5 kHz / 25 kHz digit
            }
            if (step_hz < 1000000U) {
                return (int8_t)(dot + 1U); // 50/100/200 kHz digit
            }
            return (dot > 0U) ? (int8_t)(dot - 1U) : 0; // 1 MHz digit
        }
        // Standard 2-decimal MHz string e.g. "103.90"
        if (step_hz <= 10000U) {
            return (int8_t)(len - 1U);
        }
        if (step_hz < 1000000U) {
            return (dot + 1U < len) ? (int8_t)(dot + 1U) : (int8_t)(len - 1U);
        }
        return (dot > 0U) ? (int8_t)(dot - 1U) : 0;
    }

    // LW / MW / SW
    if (dot_ptr != NULL) {
        size_t dot = (size_t)(dot_ptr - freq_str);
        if (step_hz < 1000U) {
            return (dot + 1U < len) ? (int8_t)(dot + 1U) : (int8_t)(len - 1U);
        }
        if (step_hz < 10000U) {
            return (dot >= 1U) ? (int8_t)(dot - 1U) : 0;
        }
        if (step_hz < 100000U) {
            return (dot >= 2U) ? (int8_t)(dot - 2U) : 0;
        }
        return (dot >= 3U) ? (int8_t)(dot - 3U) : 0;
    }

    (void)demod;
    if (step_hz < 10000U) {
        return (int8_t)(len - 1U);
    }
    if (step_hz < 100000U) {
        return (len >= 2U) ? (int8_t)(len - 2U) : 0;
    }
    return (len >= 3U) ? (int8_t)(len - 3U) : 0;
}

int8_t ui_freq_step_digit_index(uint8_t band, const char *freq_str, uint32_t step_khz)
{
    uint8_t demod = ui_band_is_fm_like(band) ? UI_DEMOD_WFM : UI_DEMOD_AM;
    return ui_freq_step_digit_index_hz(band, demod, freq_str, step_khz * 1000U);
}

const char *ui_am_sw_meter_band_name(uint8_t band, uint32_t freq_khz)
{
    if (ui_band_is_fm_like(band)) {
        return NULL;
    }
    if (band == UI_BAND_LW) {
        if (freq_khz < 144U) {
            return "VLF / LF Utility (5-144 kHz)";
        }
        if (freq_khz >= 148U && freq_khz <= 283U) {
            return "LW Broadcast (148-283 kHz)";
        }
        return "LW Band (144-513 kHz)";
    }
    if (band == UI_BAND_MW) {
        return "MW Broadcast (520-1720 kHz)";
    }

    if (freq_khz >= 1800U && freq_khz <= 2000U)   return "160m Amateur (1800-2000 kHz)";
    if (freq_khz >= 2300U && freq_khz <= 2495U)   return "120m Tropical (2300-2495 kHz)";
    if (freq_khz >= 3200U && freq_khz <= 3400U)   return "90m Tropical (3200-3400 kHz)";
    if (freq_khz >= 3500U && freq_khz < 3900U)    return "80m Amateur (3500-3900 kHz)";
    if (freq_khz >= 3900U && freq_khz <= 4000U)   return "75m Broadcast (3900-4000 kHz)";
    if (freq_khz >= 4750U && freq_khz <= 5060U)   return "60m Tropical (4750-5060 kHz)";
    if (freq_khz >= 5900U && freq_khz <= 6200U)   return "49m Broadcast (5900-6200 kHz)";
    if (freq_khz >= 7000U && freq_khz <= 7200U)   return "40m Amateur (7000-7200 kHz)";
    if (freq_khz > 7200U && freq_khz <= 7450U)    return "41m Broadcast (7200-7450 kHz)";
    if (freq_khz >= 9400U && freq_khz <= 9900U)   return "31m Broadcast (9400-9900 kHz)";
    if (freq_khz >= 10100U && freq_khz <= 10150U) return "30m Amateur (10100-10150 kHz)";
    if (freq_khz >= 11600U && freq_khz <= 12100U) return "25m Broadcast (11600-12100 kHz)";
    if (freq_khz >= 13570U && freq_khz <= 13870U) return "22m Broadcast (13570-13870 kHz)";
    if (freq_khz >= 14000U && freq_khz <= 14350U) return "20m Amateur (14000-14350 kHz)";
    if (freq_khz >= 15100U && freq_khz <= 15830U) return "19m Broadcast (15100-15830 kHz)";
    if (freq_khz >= 17480U && freq_khz <= 17900U) return "16m Broadcast (17480-17900 kHz)";
    if (freq_khz >= 18068U && freq_khz <= 18168U) return "17m Amateur (18068-18168 kHz)";
    if (freq_khz >= 18900U && freq_khz <= 19020U) return "15m Broadcast (18900-19020 kHz)";
    if (freq_khz >= 21000U && freq_khz <= 21450U) return "15m Amateur (21000-21450 kHz)";
    if (freq_khz > 21450U && freq_khz <= 21850U)  return "13m Broadcast (21450-21850 kHz)";
    if (freq_khz >= 24890U && freq_khz <= 24990U) return "12m Amateur (24890-24990 kHz)";
    if (freq_khz >= 25670U && freq_khz <= 26100U) return "11m Broadcast (25670-26100 kHz)";
    if (freq_khz >= 26965U && freq_khz <= 27405U) return "CB 11m Citizens Band (27 MHz)";
    if (freq_khz >= 28000U && freq_khz <= 29700U) return "10m Amateur (28.0-29.7 MHz)";
    return "SW Utility / General";
}

const char *ui_vhf_air_subband_name(uint32_t freq_khz)
{
    if (freq_khz >= 108000U && freq_khz < 118000U)  return "VHF VOR / ILS Nav (108-118 MHz)";
    if (freq_khz >= 118000U && freq_khz <= 137000U) return "Civil Airband AM (118-137 MHz)";
    if (freq_khz > 137000U && freq_khz <= 138000U)  return "Weather Satellite (137-138 MHz)";
    if (freq_khz >= 144000U && freq_khz <= 148000U) return "2m Amateur VHF (144-148 MHz)";
    if (freq_khz >= 162400U && freq_khz <= 162550U) return "NOAA Weather Radio (162.5 MHz)";
    if (freq_khz >= 156000U && freq_khz <= 163000U) return "Marine VHF Band (156-163 MHz)";
    if (freq_khz >= 225000U && freq_khz <= 327100U) return "UHF Mil / Airband (225-327 MHz)";
    return "VHF / UHF Wideband (108-327 MHz)";
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

const char *ui_rds_ecc_country_code(const char *pi_hex, bool has_ecc, uint8_t ecc)
{
    if (!has_ecc || ecc == 0x00U || pi_hex == NULL || pi_hex[0] == '\0') {
        return NULL;
    }
    int cc = hex_nibble(pi_hex[0]);
    if (cc <= 0) {
        return NULL;
    }

    switch (ecc) {
    case 0xA0U: return "US";
    case 0xA1U: return "CA";
    case 0xA2U: return "MX";
    case 0xE0U:
        switch (cc) {
        case 0x1: case 0xD: return "DE";
        case 0x5: return "IT";
        case 0x6: return "BE";
        case 0x7: return "RU";
        case 0xA: return "AT";
        case 0xB: return "HU";
        case 0xE: return "ES";
        default:  return NULL;
        }
    case 0xE1U:
        switch (cc) {
        case 0x1: return "GR";
        case 0x4: return "CH";
        case 0x6: return "FI";
        case 0x9: return "DK";
        case 0xC: return "GB";
        case 0xE: return "RO";
        case 0xF: return "FR";
        default:  return NULL;
        }
    case 0xE2U:
        switch (cc) {
        case 0x2: return "CZ";
        case 0x3: return "PL";
        case 0x5: return "SK";
        case 0x8: return "PT";
        case 0x9: return "SI";
        case 0xC: return "LT";
        case 0xD: return "RS";
        case 0xE: return "SE";
        case 0xF: return "NO";
        default:  return NULL;
        }
    case 0xE3U:
        switch (cc) {
        case 0x2: return "IE";
        case 0x3: return "TR";
        case 0x8: return "NL";
        case 0x9: return "LV";
        case 0xC: return "HR";
        case 0xE: return "IS";
        case 0xF: return "BY";
        default:  return NULL;
        }
    case 0xE4U:
        switch (cc) {
        case 0x2: return "EE";
        case 0x6: return "UA";
        default:  return NULL;
        }
    case 0xF0U:
        if (cc >= 0x1 && cc <= 0x8) return "AU";
        switch (cc) {
        case 0xC: return "CN";
        case 0xF: return "MY";
        default:  return NULL;
        }
    case 0xF1U:
        switch (cc) {
        case 0x4: return "ID";
        case 0x5: return "IN";
        case 0x6: return "MO";
        case 0x7: return "VN";
        case 0x9: return "NZ";
        case 0xA: return "SG";
        case 0xB: return "TH";
        case 0xC: return "TW";
        case 0xD: return "PH";
        case 0xE: return "KR";
        case 0xF: return "HK";
        default:  return NULL;
        }
    case 0xF2U:
        if (cc == 0x9 || cc == 0xF) return "JP";
        return NULL;
    default:
        return NULL;
    }
}

void ui_decoder_format_two_lines(const char *raw_text,
                                 char *line1, size_t line1_sz,
                                 char *line2, size_t line2_sz,
                                 size_t max_cols)
{
    if (line1 != NULL && line1_sz > 0U) {
        line1[0] = '\0';
    }
    if (line2 != NULL && line2_sz > 0U) {
        line2[0] = '\0';
    }
    if (raw_text == NULL || raw_text[0] == '\0' || line1 == NULL || line2 == NULL ||
        line1_sz < 2U || line2_sz < 2U || max_cols == 0U) {
        return;
    }

    size_t cap1 = line1_sz - 1U;
    size_t cap2 = line2_sz - 1U;
    size_t limit = max_cols;
    if (limit > cap1) limit = cap1;
    if (limit > cap2) limit = cap2;
    if (limit == 0U) {
        return;
    }

    char rows[2][64];
    memset(rows, 0, sizeof(rows));
    size_t row_limit = limit < 63U ? limit : 63U;
    uint8_t cur_row = 0U;
    size_t cur_len = 0U;

    for (const char *p = raw_text; *p != '\0'; p++) {
        unsigned char uc = (unsigned char)*p;
        if (uc == '\r') {
            continue;
        }
        if (uc == '\n') {
            if (cur_len == 0U && cur_row == 0U) {
                continue;
            }
            if (cur_row == 0U) {
                cur_row = 1U;
                cur_len = 0U;
            } else {
                memcpy(rows[0], rows[1], sizeof(rows[0]));
                rows[1][0] = '\0';
                cur_len = 0U;
            }
            continue;
        }
        if (uc < 0x20U || uc > 0x7EU) {
            continue;
        }
        if (cur_len >= row_limit) {
            size_t split = 0U;
            for (size_t k = cur_len; k > 0U && (cur_len - k) <= 12U; k--) {
                if (rows[cur_row][k - 1U] == ' ') {
                    split = k;
                    break;
                }
            }
            char tail[64];
            size_t tail_len = 0U;
            if (split > 0U && split < cur_len) {
                tail_len = cur_len - split;
                memcpy(tail, rows[cur_row] + split, tail_len);
                tail[tail_len] = '\0';
                rows[cur_row][split - 1U] = '\0';
            }
            if (cur_row == 0U) {
                cur_row = 1U;
            } else {
                memcpy(rows[0], rows[1], sizeof(rows[0]));
            }
            memset(rows[1], 0, sizeof(rows[1]));
            if (tail_len > 0U) {
                memcpy(rows[1], tail, tail_len);
            }
            cur_len = tail_len;
            if (cur_len == 0U && uc == ' ') {
                continue;
            }
        }
        if (cur_len < row_limit) {
            rows[cur_row][cur_len++] = (char)uc;
            rows[cur_row][cur_len] = '\0';
        }
    }

    strncpy(line1, rows[0], cap1);
    line1[cap1] = '\0';
    strncpy(line2, rows[1], cap2);
    line2[cap2] = '\0';
}

int8_t ui_presenter_find_preset(const ui_preset_bank_t *presets, uint8_t band, uint32_t freq_khz)
{
    if (presets == NULL || freq_khz == 0U) {
        return -1;
    }
    for (uint8_t i = 0; i < UI_PRESET_SLOTS; i++) {
        const ui_preset_t *slot = &presets->slots[i];
        if (ui_storage_preset_is_valid(slot) && slot->band == band && slot->freq_khz == freq_khz) {
            return (int8_t)i;
        }
    }
    return -1;
}

void ui_presenter_update_peak(ui_vm_t *vm, uint32_t now_ms)
{
    if (vm == NULL) {
        return;
    }

    int16_t cur = vm->radio.level_db10;
    if (!vm->peak_valid ||
        vm->peak_last_band != vm->radio.band ||
        vm->peak_last_freq_khz != vm->radio.freq_khz) {
        vm->peak_valid = true;
        vm->peak_level_db10 = cur;
        vm->peak_hold_until_ms = now_ms + UI_PEAK_HOLD_MS;
        vm->peak_decay_next_ms = vm->peak_hold_until_ms;
        vm->peak_last_band = vm->radio.band;
        vm->peak_last_freq_khz = vm->radio.freq_khz;
        return;
    }

    if (cur >= vm->peak_level_db10) {
        vm->peak_level_db10 = cur;
        vm->peak_hold_until_ms = now_ms + UI_PEAK_HOLD_MS;
        vm->peak_decay_next_ms = vm->peak_hold_until_ms;
        return;
    }

    if (ui_time_reached(now_ms, vm->peak_hold_until_ms) &&
        ui_time_reached(now_ms, vm->peak_decay_next_ms)) {
        uint32_t elapsed = now_ms - vm->peak_decay_next_ms;
        uint32_t steps = (elapsed / UI_PEAK_DECAY_STEP_MS) + 1U;
        if (steps > 64U) {
            steps = 64U;
        }
        int32_t drop = (int32_t)steps * (int32_t)UI_PEAK_DECAY_DB10;
        int32_t next_peak = (int32_t)vm->peak_level_db10 - drop;
        if (next_peak < (int32_t)cur) {
            next_peak = (int32_t)cur;
        }
        vm->peak_level_db10 = (int16_t)next_peak;
        vm->peak_decay_next_ms = now_ms + UI_PEAK_DECAY_STEP_MS;
    }
}

bool ui_direct_freq_parse(uint8_t band, const char *digits, uint32_t *out_khz)
{
    if (digits == NULL || digits[0] == '\0' || out_khz == NULL) {
        return false;
    }
    size_t len = strlen(digits);
    if (len > UI_DIRECT_MAX_DIGITS) {
        return false;
    }

    uint32_t val = 0U;
    for (size_t i = 0; i < len; i++) {
        if (digits[i] < '0' || digits[i] > '9') {
            return false;
        }
        val = val * 10U + (uint32_t)(digits[i] - '0');
    }
    if (val == 0U) {
        return false;
    }

    uint32_t min_khz = 0U;
    uint32_t max_khz = 0U;
    ui_band_limits_khz(band, &min_khz, &max_khz);

    uint32_t khz = 0U;
    if (!ui_band_is_fm_like(band)) {
        khz = val;
    } else {
        uint32_t candidates[4];
        size_t count = 0;
        if (len <= 2U) {
            candidates[count++] = val * 1000U;
        } else if (len == 3U) {
            candidates[count++] = val * 100U;
            candidates[count++] = val * 1000U;
        } else if (len == 4U) {
            candidates[count++] = val * 100U;
            candidates[count++] = val * 10U;
        } else if (len == 5U) {
            candidates[count++] = val * 10U;
            candidates[count++] = val;
        } else {
            candidates[count++] = val;
        }

        for (size_t i = 0; i < count; i++) {
            if (candidates[i] >= min_khz && candidates[i] <= max_khz) {
                khz = candidates[i];
                break;
            }
        }
    }

    if (khz < min_khz || khz > max_khz) {
        return false;
    }
    *out_khz = khz;
    return true;
}

static void show_toast(ui_vm_t *vm, const char *msg, uint32_t now_ms)
{
    if (vm == NULL || msg == NULL) {
        return;
    }
    strncpy(vm->toast, msg, sizeof(vm->toast) - 1U);
    vm->toast[sizeof(vm->toast) - 1U] = '\0';
    vm->toast_until_ms = now_ms + 1500U;
    vm->force_redraw = true;
}

static void clear_direct_entry(ui_vm_t *vm)
{
    memset(&vm->direct, 0, sizeof(vm->direct));
    vm->force_redraw = true;
}

static void update_direct_preview(ui_vm_t *vm)
{
    uint32_t khz = 0;
    vm->direct.preview_valid = ui_direct_freq_parse(vm->radio.band, vm->direct.digits, &khz);
    vm->direct.preview_khz = vm->direct.preview_valid ? khz : 0U;
}

static void maybe_reset_squelch_on_manual_tune(ui_vm_t *vm, const ui_radio_backend_t *be)
{
    if (!vm->radio.fixed_squelch && vm->radio.squelch_db >= 0) {
        if (be == NULL || be->set_squelch == NULL || be->set_squelch(be->ctx, UI_SQUELCH_OFF)) {
            vm->radio.squelch_db = UI_SQUELCH_OFF;
        }
    }
}

static bool apply_tune_hz(ui_vm_t *vm, const ui_radio_backend_t *be,
                          uint8_t band, uint8_t demod, uint32_t freq_hz)
{
    bool ok = true;
    if (be != NULL && be->tune_freq_hz != NULL) {
        ok = be->tune_freq_hz(be->ctx, band, demod, freq_hz);
    } else if (be != NULL && be->tune_freq != NULL) {
        ok = be->tune_freq(be->ctx, band, (freq_hz + 500U) / 1000U);
    }
    if (ok) {
        vm->radio.band = band;
        vm->radio.demod = demod;
        vm->radio.freq_hz = freq_hz;
        vm->radio.freq_khz = (freq_hz + 500U) / 1000U;
        if (band == UI_BAND_SW) {
            int8_t sw_idx = ui_sw_band_index_for_freq(vm->radio.freq_khz);
            if (sw_idx >= 0 && sw_idx < (int8_t)UI_SW_BAND_COUNT) {
                vm->sw_band_last_khz[sw_idx] = (uint16_t)vm->radio.freq_khz;
            }
        }
    }
    return ok;
}

static uint16_t cycle_am_thresh_step(uint16_t cur)
{
    const size_t n = sizeof(s_am_thresh_steps) / sizeof(s_am_thresh_steps[0]);
    for (size_t i = 0; i < n; i++) {
        if (s_am_thresh_steps[i] == cur) {
            return s_am_thresh_steps[(i + 1U) % n];
        }
    }
    return s_am_thresh_steps[0];
}

// ---- Spectrum DX Scan state machine ----------------------------------------

static void dxscan_stop(ui_vm_t *vm, bool clear_marks)
{
    if (vm == NULL) {
        return;
    }
    vm->dxscan.state = UI_DXSCAN_IDLE;
    vm->dxscan.pi_confirmed = false;
    vm->dxscan.pi[0] = '\0';
    vm->dxscan.ps[0] = '\0';
    if (clear_marks) {
        memset(vm->dxscan.marks, 0, sizeof(vm->dxscan.marks));
    }
    vm->force_redraw = true;
}

static int16_t dxscan_compute_threshold(const ui_sweep_vm_t *sweep)
{
    int16_t lo = 0;
    int16_t hi = 800;
    ui_spectrum_compute_scale(sweep, true, &lo, &hi);
    int thr = (int)lo + 120; // At least +12 dB above band floor
    if (thr < 250) {
        thr = 250; // Minimum 25.0 dBf to reject empty noise bumps
    }
    if (hi > 150 && thr > hi - 30) {
        thr = hi - 30;
    }
    return (int16_t)thr;
}

static bool dxscan_find_next_peak(const ui_vm_t *vm, uint16_t from_idx, uint16_t *out_idx)
{
    uint16_t total = vm->sweep.total_points;
    if (total == 0U || out_idx == NULL) {
        return false;
    }
    if (total > UI_SWEEP_MAX_POINTS) {
        total = UI_SWEEP_MAX_POINTS;
    }
    int16_t thr = vm->dxscan.threshold_db10;
    for (uint16_t i = from_idx; i < total; i++) {
        int16_t lv = vm->sweep.levels_db10[i];
        if (lv == UI_SWEEP_LEVEL_NONE || lv < thr) {
            continue;
        }
        int16_t prev = (i > 0U && vm->sweep.levels_db10[i - 1U] != UI_SWEEP_LEVEL_NONE)
                           ? vm->sweep.levels_db10[i - 1U] : -32768;
        int16_t next = ((uint16_t)(i + 1U) < total &&
                        vm->sweep.levels_db10[i + 1U] != UI_SWEEP_LEVEL_NONE)
                           ? vm->sweep.levels_db10[i + 1U] : -32768;
        if (lv >= prev && lv > next) {
            *out_idx = i;
            return true;
        }
        if (lv >= prev && lv >= next && ((uint16_t)(i + 1U) == total || lv > prev)) {
            *out_idx = i;
            return true;
        }
    }
    return false;
}

static bool dxscan_advance(ui_vm_t *vm, const ui_radio_backend_t *be,
                           uint16_t start_from, uint32_t now_ms)
{
    uint16_t peak_idx = 0U;
    if (!dxscan_find_next_peak(vm, start_from, &peak_idx)) {
        dxscan_stop(vm, false);
        show_toast(vm, "DX Scan complete", now_ms);
        return false;
    }

    if (be != NULL && be->sweep_stop != NULL) {
        be->sweep_stop(be->ctx, true);
    }
    uint32_t freq_khz = vm->sweep.start_khz + (uint32_t)peak_idx * vm->sweep.step_khz;
    uint8_t target_demod = ui_demod_is_allowed(vm->sweep.band, vm->radio.demod)
                               ? vm->radio.demod
                               : ui_demod_default_for_band(vm->sweep.band);
    (void)apply_tune_hz(vm, be, vm->sweep.band, target_demod, freq_khz * 1000U);

    // Clear stale RDS snapshot fields when stepping to a fresh peak.
    vm->radio.rds_has_pi = false;
    vm->radio.rds_has_ps = false;
    vm->radio.rds_pi[0] = '\0';
    vm->radio.rds_ps[0] = '\0';

    vm->spec_cursor_idx = peak_idx;
    vm->dxscan.cursor_idx = peak_idx;
    vm->dxscan.tuned_khz = freq_khz;
    vm->dxscan.dwell_level_db10 = vm->sweep.levels_db10[peak_idx];
    vm->dxscan.pi_confirmed = false;
    vm->dxscan.pi[0] = '\0';
    vm->dxscan.ps[0] = '\0';
    vm->dxscan.state_since_ms = now_ms;
    if (peak_idx < UI_SWEEP_MAX_POINTS && vm->dxscan.marks[peak_idx] < UI_DXMARK_SIGNAL) {
        vm->dxscan.marks[peak_idx] = UI_DXMARK_SIGNAL;
    }

    if (ui_band_is_fm_like(vm->sweep.band) && vm->sweep.band != UI_BAND_AIR) {
        vm->dxscan.state = UI_DXSCAN_WAIT_PI;
        show_toast(vm, "DX Scan: Waiting RDS PI...", now_ms);
    } else {
        vm->dxscan.state = UI_DXSCAN_HOLD;
        show_toast(vm, "DX Scan: Strong Signal Hold", now_ms);
    }
    vm->force_redraw = true;
    return true;
}

static void dxscan_start(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    if (vm->sweep.total_points == 0U) {
        show_toast(vm, "Sweep band first", now_ms);
        return;
    }
    memset(vm->dxscan.marks, 0, sizeof(vm->dxscan.marks));
    vm->dxscan.threshold_db10 = dxscan_compute_threshold(&vm->sweep);
    vm->dxscan.state = UI_DXSCAN_SCANNING;
    vm->dxscan.state_since_ms = now_ms;
    (void)dxscan_advance(vm, be, 0U, now_ms);
}

static void dxscan_tick(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    if (vm->view != UI_VIEW_SPECTRUM || vm->dxscan.state == UI_DXSCAN_IDLE) {
        return;
    }

    if (vm->dxscan.state == UI_DXSCAN_WAIT_PI) {
        if (vm->radio.rds_has_pi && vm->radio.rds_pi[0] != '\0') {
            vm->dxscan.pi_confirmed = true;
            strncpy(vm->dxscan.pi, vm->radio.rds_pi, sizeof(vm->dxscan.pi) - 1U);
            vm->dxscan.pi[sizeof(vm->dxscan.pi) - 1U] = '\0';
            if (vm->radio.rds_has_ps && vm->radio.rds_ps[0] != '\0') {
                strncpy(vm->dxscan.ps, vm->radio.rds_ps, sizeof(vm->dxscan.ps) - 1U);
                vm->dxscan.ps[sizeof(vm->dxscan.ps) - 1U] = '\0';
            }
            if (vm->dxscan.cursor_idx < UI_SWEEP_MAX_POINTS) {
                vm->dxscan.marks[vm->dxscan.cursor_idx] = UI_DXMARK_PI_CONFIRMED;
            }
            vm->dxscan.state = UI_DXSCAN_HOLD;
            vm->dxscan.state_since_ms = now_ms;
            if (be != NULL && be->log_current != NULL) {
                (void)be->log_current(be->ctx, "DX Scan");
            }
            char msg[36];
            snprintf(msg, sizeof(msg), "DX PI:%s Confirmed (Hold)", vm->dxscan.pi);
            show_toast(vm, msg, now_ms);
            return;
        }
        if ((now_ms - vm->dxscan.state_since_ms) >= UI_DXSCAN_PI_WAIT_MS) {
            (void)dxscan_advance(vm, be, (uint16_t)(vm->dxscan.cursor_idx + 1U), now_ms);
        }
        return;
    }

    if (vm->dxscan.state == UI_DXSCAN_HOLD) {
        if (vm->radio.rds_has_ps && vm->radio.rds_ps[0] != '\0' &&
            strncmp(vm->dxscan.ps, vm->radio.rds_ps, sizeof(vm->dxscan.ps) - 1U) != 0) {
            strncpy(vm->dxscan.ps, vm->radio.rds_ps, sizeof(vm->dxscan.ps) - 1U);
            vm->dxscan.ps[sizeof(vm->dxscan.ps) - 1U] = '\0';
            vm->force_redraw = true;
        }
        if ((now_ms - vm->dxscan.state_since_ms) >= UI_DXSCAN_HOLD_MS) {
            (void)dxscan_advance(vm, be, (uint16_t)(vm->dxscan.cursor_idx + 1U), now_ms);
        }
    }
}

static void open_sw_grid(ui_vm_t *vm, ui_view_t return_view)
{
    vm->sw_grid_return_view = (return_view == UI_VIEW_SW_GRID) ? UI_VIEW_MAIN : return_view;
    int8_t idx = (vm->radio.band == UI_BAND_SW)
                     ? ui_sw_band_index_for_freq(vm->radio.freq_khz) : -1;
    vm->sw_grid_cursor = (idx >= 0 && idx < (int8_t)UI_SW_BAND_COUNT) ? (uint8_t)idx : 7U; // 49m default
    vm->view = UI_VIEW_SW_GRID;
    vm->force_redraw = true;
}

static void sync_decoder_for_demod(ui_vm_t *vm, const ui_radio_backend_t *be, uint8_t demod)
{
    uint8_t dec_mode = ui_decoder_mode_for_demod(demod);
    uint16_t pitch = (vm->radio.decoder_pitch_hz >= 50U && vm->radio.decoder_pitch_hz <= 5000U)
                     ? vm->radio.decoder_pitch_hz : 700U;
    if (be != NULL && be->set_decoder != NULL) {
        (void)be->set_decoder(be->ctx, dec_mode, vm->radio.decoder_rtty_mode,
                              vm->radio.decoder_reverse, pitch);
    }
    vm->radio.decoder_mode = dec_mode;
    vm->radio.decoder_running = (dec_mode != UI_DECODER_OFF);
    if (dec_mode == UI_DECODER_OFF) {
        vm->radio.decoder_text[0] = '\0';
        vm->radio.decoder_wpm = 0U;
    }
}

// ---- BW Live-Preview Selector Overlay --------------------------------------

static bool bw_preview_apply_index(ui_vm_t *vm, const ui_radio_backend_t *be, uint8_t idx)
{
    ui_bw_preview_t *bp = &vm->bw_preview;
    if (idx >= bp->count) {
        idx = 0U;
    }
    if (bp->kind == UI_BW_KIND_NFM) {
        uint16_t bw = s_nfm_bw_steps[idx];
        bool ok = true;
        if (be != NULL && be->set_fm_custom_bw != NULL) {
            ok = be->set_fm_custom_bw(be->ctx, bw);
        } else if (be != NULL && be->set_bandwidth != NULL) {
            ok = be->set_bandwidth(be->ctx, vm->radio.band, bw);
        }
        if (ok) {
            vm->radio.fm_custom_bw_khz = bw;
            vm->radio.fm_bw_khz = bw;
            bp->cursor_idx = idx;
        }
        return ok;
    }
    if (bp->kind == UI_BW_KIND_FM) {
        uint16_t bw = s_fm_bw_steps[idx];
        bool ok = true;
        if (be != NULL && be->set_fm_custom_bw != NULL && vm->radio.fm_custom_bw_khz != 0U) {
            (void)be->set_fm_custom_bw(be->ctx, 0U);
        }
        if (be != NULL && be->set_bandwidth != NULL) {
            ok = be->set_bandwidth(be->ctx, vm->radio.band, bw);
        }
        if (ok) {
            vm->radio.fm_custom_bw_khz = 0U;
            vm->radio.fm_bw_khz = bw;
            bp->cursor_idx = idx;
        }
        return ok;
    }

    // AM / SAM / SSB / CW / RTTY / PSK31 (14-step width-sorted filter table)
    uint8_t choice = s_am_filter_order[idx];
    uint16_t w10 = ui_am_filter_width_x10(choice);
    bool ok = true;
    if (be != NULL && be->set_am_filter != NULL) {
        ok = be->set_am_filter(be->ctx, choice);
    } else if (be != NULL && be->set_bandwidth != NULL) {
        ok = be->set_bandwidth(be->ctx, vm->radio.band, (uint16_t)((w10 + 5U) / 10U));
    }
    if (ok) {
        vm->radio.am_filter = choice;
        vm->radio.am_bw_khz = (uint16_t)((w10 + 5U) / 10U);
        bp->cursor_idx = idx;
    }
    return ok;
}

static void bw_preview_open(ui_vm_t *vm, uint32_t now_ms)
{
    ui_bw_preview_t *bp = &vm->bw_preview;
    memset(bp, 0, sizeof(*bp));
    bp->active = true;
    bp->orig_fm_bw_khz = vm->radio.fm_bw_khz;
    bp->orig_fm_custom_bw_khz = vm->radio.fm_custom_bw_khz;
    bp->orig_am_filter = vm->radio.am_filter;
    bp->orig_am_bw_khz = vm->radio.am_bw_khz;
    bp->expires_ms = now_ms + UI_BW_PREVIEW_TIMEOUT_MS;

    if (vm->radio.demod == UI_DEMOD_NFM) {
        bp->kind = UI_BW_KIND_NFM;
        bp->count = UI_NFM_FILTER_COUNT;
        uint16_t cur = vm->radio.fm_custom_bw_khz ? vm->radio.fm_custom_bw_khz : 28U;
        bp->cursor_idx = 0U;
        for (uint8_t i = 0; i < UI_NFM_FILTER_COUNT; i++) {
            if (s_nfm_bw_steps[i] == cur) {
                bp->cursor_idx = i;
                break;
            }
        }
    } else if (vm->radio.demod == UI_DEMOD_WFM && ui_band_is_fm_like(vm->radio.band)) {
        bp->kind = UI_BW_KIND_FM;
        bp->count = UI_FM_FILTER_COUNT;
        bp->cursor_idx = 0U;
        for (uint8_t i = 0; i < UI_FM_FILTER_COUNT; i++) {
            if (s_fm_bw_steps[i] == vm->radio.fm_bw_khz) {
                bp->cursor_idx = i;
                break;
            }
        }
    } else {
        bp->kind = UI_BW_KIND_AM;
        bp->count = UI_AM_FILTER_COUNT;
        bp->cursor_idx = 3U; // 3.0 kHz fallback
        uint8_t target_choice = vm->radio.am_filter;
        if (target_choice == 0U) {
            uint16_t w10 = (uint16_t)((vm->radio.am_bw_khz > 0U ? vm->radio.am_bw_khz : 4U) * 10U);
            for (uint8_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
                if (ui_am_filter_width_x10(s_am_filter_order[i]) == w10) {
                    bp->cursor_idx = i;
                    break;
                }
            }
        } else {
            for (uint8_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
                if (s_am_filter_order[i] == target_choice) {
                    bp->cursor_idx = i;
                    break;
                }
            }
        }
    }
    bp->orig_idx = bp->cursor_idx;
    vm->vol_adjust_mode = false;
    vm->squelch_adjust_mode = false;
    clear_direct_entry(vm);
    vm->force_redraw = true;
}

static void bw_preview_step(ui_vm_t *vm, const ui_radio_backend_t *be, int16_t delta, uint32_t now_ms)
{
    ui_bw_preview_t *bp = &vm->bw_preview;
    if (!bp->active || bp->count == 0U || delta == 0) {
        return;
    }
    int next = (int)bp->cursor_idx + (int)delta;
    while (next < 0) next += (int)bp->count;
    next %= (int)bp->count;
    (void)bw_preview_apply_index(vm, be, (uint8_t)next);
    bp->expires_ms = now_ms + UI_BW_PREVIEW_TIMEOUT_MS;
    vm->force_redraw = true;
}

static void bw_preview_confirm(ui_vm_t *vm, uint32_t now_ms)
{
    if (!vm->bw_preview.active) {
        return;
    }
    char lbl[12];
    char msg[32];
    ui_bw_preview_item_label(vm->bw_preview.kind, vm->bw_preview.cursor_idx, lbl, sizeof(lbl));
    snprintf(msg, sizeof(msg), "BW Saved: %s", lbl);
    vm->bw_preview.active = false;
    show_toast(vm, msg, now_ms);
}

static void bw_preview_revert(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    ui_bw_preview_t *bp = &vm->bw_preview;
    if (!bp->active) {
        return;
    }
    if (bp->kind == UI_BW_KIND_NFM) {
        if (be != NULL && be->set_fm_custom_bw != NULL) {
            (void)be->set_fm_custom_bw(be->ctx, bp->orig_fm_custom_bw_khz);
        }
        vm->radio.fm_custom_bw_khz = bp->orig_fm_custom_bw_khz;
        vm->radio.fm_bw_khz = bp->orig_fm_bw_khz;
    } else if (bp->kind == UI_BW_KIND_FM) {
        if (be != NULL && be->set_fm_custom_bw != NULL && bp->orig_fm_custom_bw_khz != 0U) {
            (void)be->set_fm_custom_bw(be->ctx, bp->orig_fm_custom_bw_khz);
        } else if (be != NULL && be->set_bandwidth != NULL) {
            (void)be->set_bandwidth(be->ctx, vm->radio.band, bp->orig_fm_bw_khz);
        }
        vm->radio.fm_custom_bw_khz = bp->orig_fm_custom_bw_khz;
        vm->radio.fm_bw_khz = bp->orig_fm_bw_khz;
    } else {
        if (be != NULL && be->set_am_filter != NULL) {
            (void)be->set_am_filter(be->ctx, bp->orig_am_filter);
        } else if (be != NULL && be->set_bandwidth != NULL) {
            (void)be->set_bandwidth(be->ctx, vm->radio.band, bp->orig_am_bw_khz);
        }
        vm->radio.am_filter = bp->orig_am_filter;
        vm->radio.am_bw_khz = bp->orig_am_bw_khz;
    }
    bp->active = false;
    show_toast(vm, "BW Reverted", now_ms);
}

static void cycle_demod_mode(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    uint8_t next = ui_demod_next_for_band(vm->radio.band, vm->radio.demod);
    bool ok = true;
    if (be != NULL && be->set_demod != NULL) {
        ok = be->set_demod(be->ctx, next);
    }
    if (!ok) {
        show_toast(vm, "Mode switch unavailable", now_ms);
        return;
    }
    vm->radio.demod = next;
    vm->radio.step_hz = 0U;
    sync_decoder_for_demod(vm, be, next);

    if (next == UI_DEMOD_NFM && vm->radio.fm_custom_bw_khz == 0U) {
        vm->radio.fm_custom_bw_khz = 28U;
        if (be != NULL && be->set_fm_custom_bw != NULL) {
            (void)be->set_fm_custom_bw(be->ctx, 28U);
        }
    } else if (next == UI_DEMOD_WFM && vm->radio.fm_custom_bw_khz != 0U) {
        vm->radio.fm_custom_bw_khz = 0U;
        if (be != NULL && be->set_fm_custom_bw != NULL) {
            (void)be->set_fm_custom_bw(be->ctx, 0U);
        }
    }

    char msg[32];
    if (next == UI_DEMOD_SAM) {
        snprintf(msg, sizeof(msg), "Mode: SAM (%s)", ui_sam_side_name(vm->radio.sam_side));
    } else if (ui_demod_is_text_decoder(next)) {
        snprintf(msg, sizeof(msg), "Mode: %s (Decoder ON)", ui_demod_short_name(next));
    } else {
        snprintf(msg, sizeof(msg), "Mode: %s", ui_demod_short_name(next));
    }
    show_toast(vm, msg, now_ms);
}

static void adjust_squelch(ui_vm_t *vm, const ui_radio_backend_t *be, int16_t delta_db, uint32_t now_ms)
{
    int cur = (int)vm->radio.squelch_db;
    int next = cur;
    if (cur < 0 && delta_db > 0) {
        next = 0;
    } else {
        next = cur + (int)delta_db;
        if (next < 0) next = UI_SQUELCH_OFF;
        if (next > UI_SQUELCH_MAX_DB) next = UI_SQUELCH_MAX_DB;
    }

    if (next >= 0 && vm->radio.auto_squelch) {
        if (be == NULL || be->set_auto_squelch == NULL || be->set_auto_squelch(be->ctx, false)) {
            vm->radio.auto_squelch = false;
        }
    }
    bool ok = (be == NULL || be->set_squelch == NULL) ? true : be->set_squelch(be->ctx, (int16_t)next);
    if (ok) {
        vm->radio.squelch_db = (int16_t)next;
    }

    char msg[28];
    if (vm->radio.squelch_db < 0) {
        snprintf(msg, sizeof(msg), "Squelch: OFF");
    } else {
        snprintf(msg, sizeof(msg), "Squelch: %d dBf", (int)vm->radio.squelch_db);
    }
    show_toast(vm, msg, now_ms);
}

void ui_presenter_init(ui_vm_t *vm, const ui_display_cfg_t *cfg,
                       const ui_preset_bank_t *presets, uint32_t now_ms)
{
    if (vm == NULL) {
        return;
    }
    memset(vm, 0, sizeof(*vm));
    if (cfg != NULL) {
        vm->cfg = *cfg;
        ui_storage_sanitize_cfg(&vm->cfg);
    } else {
        ui_storage_default_cfg(&vm->cfg);
    }
    if (presets != NULL) {
        vm->presets = *presets;
    } else {
        ui_storage_default_presets(&vm->presets);
    }
    vm->view = UI_VIEW_MAIN;
    vm->menu_group = UI_MENU_GRP_ROOT;
    vm->spec_autoscale = true;
    vm->sw_grid_cursor = 7U; // 49m broadcast default
    vm->sw_grid_return_view = UI_VIEW_MAIN;
    vm->info_return_view = UI_VIEW_MAIN;
    vm->ssb_step_idx = 1U; // 100 Hz default for SSB/CW/RTTY/PSK31
    vm->air_step_idx = 0U; // 8.33 kHz default for VHF Airband
    vm->radio.squelch_db = UI_SQUELCH_OFF;
    vm->radio.decoder_pitch_hz = 700U;
    vm->dsp_ring_iq.theme = 1U; // Cobalt dark palette matching Web UI default
    vm->dsp_ring_iq.knob_mode = UI_SCOPE_KNOB_TUNE;
    vm->dsp_ring_iq.cursor_px = (int16_t)(UI_DSP_RING_IQ_WIDTH / 2U);
    vm->dsp_ring_iq.span_hz = 40000;
    ui_audiocues_init(&vm->cues, vm->cfg.audio_cues_mode);
    ui_storage_default_custom_themes(&vm->theme_ed.bank);
    ui_games_init(&vm->games);
    vm->last_activity_ms = now_ms;
    vm->force_redraw = true;
}

// ---- Pure C DSP Ring IQ 40 kHz waterfall ring helpers -------------------------

static inline void dsp_ring_iq_pack_pixel(uint8_t *row, uint16_t x, uint8_t code)
{
    uint8_t c = (uint8_t)(code & 0x0FU);
    uint8_t *slot = &row[x >> 1];
    if (x & 1U) {
        *slot = (uint8_t)((*slot & 0xF0U) | c);
    } else {
        *slot = (uint8_t)((*slot & 0x0FU) | (uint8_t)(c << 4));
    }
}

uint32_t ui_dsp_ring_iq_span_hz(uint8_t zoom)
{
    return 40000U >> (zoom & 3U);
}

const char *ui_dsp_ring_iq_theme_name(uint8_t theme)
{
    static const char *const k_names[3] = { "CLS", "CBL", "AMB" };
    return k_names[theme < 3U ? theme : 1U];
}

const char *ui_dsp_ring_iq_knob_mode_name(uint8_t mode)
{
    static const char *const k_names[UI_SCOPE_KNOB_COUNT] = { "TUNE", "ZOOM", "BW" };
    return k_names[mode < UI_SCOPE_KNOB_COUNT ? mode : 0U];
}

static void dsp_ring_iq_step_bw(ui_vm_t *vm, const ui_radio_backend_t *be, int16_t delta, uint32_t now_ms)
{
    if (vm == NULL || delta == 0) {
        return;
    }
    int step = (delta > 0) ? 1 : -1;
    char msg[32];
    char bbuf[12];
    if (vm->radio.demod == UI_DEMOD_NFM) {
        uint16_t cur = vm->radio.fm_custom_bw_khz ? vm->radio.fm_custom_bw_khz : 28U;
        int idx = 0;
        for (uint8_t i = 0; i < UI_NFM_FILTER_COUNT; i++) {
            if (s_nfm_bw_steps[i] == cur) {
                idx = (int)i;
                break;
            }
        }
        idx = (idx + step + (int)UI_NFM_FILTER_COUNT) % (int)UI_NFM_FILTER_COUNT;
        uint16_t bw = s_nfm_bw_steps[idx];
        bool ok = true;
        if (be != NULL && be->set_fm_custom_bw != NULL) {
            ok = be->set_fm_custom_bw(be->ctx, bw);
        } else if (be != NULL && be->set_bandwidth != NULL) {
            ok = be->set_bandwidth(be->ctx, vm->radio.band, bw);
        }
        if (ok) {
            vm->radio.fm_custom_bw_khz = bw;
            vm->radio.fm_bw_khz = bw;
        }
    } else if (vm->radio.demod == UI_DEMOD_WFM && ui_band_is_fm_like(vm->radio.band)) {
        int idx = 0;
        for (uint8_t i = 0; i < UI_FM_FILTER_COUNT; i++) {
            if (s_fm_bw_steps[i] == vm->radio.fm_bw_khz) {
                idx = (int)i;
                break;
            }
        }
        idx = (idx + step + (int)UI_FM_FILTER_COUNT) % (int)UI_FM_FILTER_COUNT;
        uint16_t bw = s_fm_bw_steps[idx];
        bool ok = true;
        if (be != NULL && be->set_bandwidth != NULL) {
            ok = be->set_bandwidth(be->ctx, vm->radio.band, bw);
        }
        if (ok) {
            vm->radio.fm_custom_bw_khz = 0U;
            vm->radio.fm_bw_khz = bw;
        }
    } else {
        int idx = 3;
        uint8_t target_choice = vm->radio.am_filter;
        if (target_choice == 0U) {
            uint16_t w10 = (uint16_t)((vm->radio.am_bw_khz > 0U ? vm->radio.am_bw_khz : 4U) * 10U);
            for (uint8_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
                if (ui_am_filter_width_x10(s_am_filter_order[i]) == w10) {
                    idx = (int)i;
                    break;
                }
            }
        } else {
            for (uint8_t i = 0; i < UI_AM_FILTER_COUNT; i++) {
                if (s_am_filter_order[i] == target_choice) {
                    idx = (int)i;
                    break;
                }
            }
        }
        idx = (idx + step + (int)UI_AM_FILTER_COUNT) % (int)UI_AM_FILTER_COUNT;
        uint8_t choice = s_am_filter_order[idx];
        uint16_t w10 = ui_am_filter_width_x10(choice);
        bool ok = true;
        if (be != NULL && be->set_am_filter != NULL) {
            ok = be->set_am_filter(be->ctx, choice);
        } else if (be != NULL && be->set_bandwidth != NULL) {
            ok = be->set_bandwidth(be->ctx, vm->radio.band, (uint16_t)((w10 + 5U) / 10U));
        }
        if (ok) {
            vm->radio.am_filter = choice;
            vm->radio.am_bw_khz = (uint16_t)((w10 + 5U) / 10U);
        }
    }
    ui_format_bw_short(&vm->radio, bbuf, sizeof(bbuf));
    snprintf(msg, sizeof(msg), "Scope BW: %s", bbuf);
    show_toast(vm, msg, now_ms);
}

const char *ui_dsp_ring_iq_status_text(ui_dsp_ring_iq_status_t status)
{
    switch (status) {
    case UI_DSP_RING_IQ_LIVE:             return "LIVE";
    case UI_DSP_RING_IQ_PENDING:          return "SYNC";
    case UI_DSP_RING_IQ_REQUIRES_NON_WFM: return "NO WFM";
    case UI_DSP_RING_IQ_UNSUPPORTED:      return "N/A";
    case UI_DSP_RING_IQ_ERROR:            return "ERR";
    case UI_DSP_RING_IQ_NO_MEM:           return "LOW RAM";
    case UI_DSP_RING_IQ_IDLE:
    default:                          return "IDLE";
    }
}

void ui_dsp_ring_iq_attach_wf_buf(ui_vm_t *vm, uint8_t *buf, uint16_t rows)
{
    if (vm == NULL) {
        return;
    }
    vm->dsp_ring_iq.wf_packed = buf;
    vm->dsp_ring_iq.wf_capacity = (buf != NULL) ? rows : 0U;
    vm->dsp_ring_iq.wf_head = 0U;
    vm->dsp_ring_iq.wf_count = 0U;
    vm->dsp_ring_iq.wf_alloc_failed = (buf == NULL);
    if (buf != NULL && rows > 0U) {
        memset(buf, 0, (size_t)rows * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES);
    }
}

void ui_dsp_ring_iq_clear_wf(ui_vm_t *vm)
{
    if (vm == NULL) {
        return;
    }
    vm->dsp_ring_iq.wf_head = 0U;
    vm->dsp_ring_iq.wf_count = 0U;
    if (vm->dsp_ring_iq.wf_packed != NULL && vm->dsp_ring_iq.wf_capacity > 0U) {
        memset(vm->dsp_ring_iq.wf_packed, 0,
               (size_t)vm->dsp_ring_iq.wf_capacity * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES);
    }
}

void ui_dsp_ring_iq_push_frame(ui_vm_t *vm, const ui_dsp_ring_iq_frame_t *frame, uint32_t now_ms)
{
    if (vm == NULL || frame == NULL) {
        return;
    }
    ui_dsp_ring_iq_vm_t *lq = &vm->dsp_ring_iq;
    lq->status = UI_DSP_RING_IQ_LIVE;
    lq->valid = true;
    lq->inverted = frame->inverted;
    lq->patch_version = frame->patch_version;
    lq->experimental = frame->experimental || (frame->patch_version == 205U);
    lq->sample_rate_hz = frame->sample_rate_hz;
    lq->center_hz = frame->center_hz;
    lq->dial_hz = frame->dial_hz;
    lq->span_hz = (frame->span_hz > 0) ? frame->span_hz : (int32_t)ui_dsp_ring_iq_span_hz(frame->zoom);
    lq->origin_hz = frame->origin_hz;
    lq->view_start_hz = frame->has_view_start
                        ? frame->view_start_hz
                        : (frame->dial_hz - lq->span_hz / 2);
    lq->cursor_px = (frame->cursor_px >= 0 && frame->cursor_px < (int16_t)UI_DSP_RING_IQ_WIDTH)
                    ? frame->cursor_px : (int16_t)(UI_DSP_RING_IQ_WIDTH / 2U);
    lq->sideband = frame->sideband;
    lq->filter_hz = frame->filter_hz;
    lq->zoom = (uint8_t)(frame->zoom & 3U);
    lq->peak_snr_db10 = frame->peak_snr_db10;
    lq->floor_dbfs10 = frame->floor_dbfs10;
    lq->error_code = 0;
    lq->frame_count++;
    lq->last_frame_ms = now_ms;
    memcpy(lq->trace, frame->trace, UI_DSP_RING_IQ_WIDTH);

    if (lq->wf_packed == NULL || lq->wf_capacity == 0U) {
        return;
    }

    lq->wf_head = (uint16_t)((lq->wf_head + lq->wf_capacity - 1U) % lq->wf_capacity);
    if (lq->wf_count < lq->wf_capacity) {
        lq->wf_count++;
    }
    uint8_t *dst = lq->wf_packed + (size_t)lq->wf_head * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES;
    memset(dst, 0, UI_DSP_RING_IQ_WF_PACKED_BYTES);

    // Match Layer 1 iq_spectrum.c scope_refresh() Q8 fixed-point axis formula exactly
    // so x=0 maps to -span/2 (bin 0 at 40 kHz) and x=317 maps to +span/2 (bin 500)
    // with zero off-by-one cropping at either edge.
    const int32_t limit_q = (int32_t)(UI_DSP_RING_IQ_POINTS - 1U) * 256;
    const int32_t half_q = limit_q / 2;
    const int32_t w_den = (int32_t)(UI_DSP_RING_IQ_WIDTH - 1U);
    const int32_t denom = w_den << (lq->zoom & 3U);
    const int32_t span = (lq->span_hz > 0) ? lq->span_hz : 40000;
    const int32_t anchor = lq->view_start_hz + span / 2;
    const int32_t far_hz = 40000 + 160;
    int32_t dc = anchor - lq->center_hz;
    if (dc > far_hz) dc = far_hz;
    if (dc < -far_hz) dc = -far_hz;
    const int32_t ref_q = half_q + (dc * 256) / 80;

    const int32_t half_step_q = half_q / denom;
    for (uint16_t x = 0U; x < UI_DSP_RING_IQ_WIDTH; x++) {
        int32_t at = (2 * (int32_t)x - w_den) * half_q;
        int32_t q = ref_q + at / denom;
        uint8_t code = 0U;
        if (q >= 0 && q <= limit_q) {
            if (lq->zoom == 0U && half_step_q > 0) {
                // Max-hold across the pixel footprint prevents single-bin CW/carriers
                // from disappearing when 501 bins map onto 318 px (1.57 bins/px).
                int32_t q_lo = q - half_step_q;
                int32_t q_hi = q + half_step_q;
                if (q_lo < 0) q_lo = 0;
                if (q_hi > limit_q) q_hi = limit_q;
                int32_t i_lo = (q_lo + 128) >> 8;
                int32_t i_hi = (q_hi + 128) >> 8;
                if (i_hi >= (int32_t)UI_DSP_RING_IQ_POINTS) {
                    i_hi = (int32_t)(UI_DSP_RING_IQ_POINTS - 1U);
                }
                for (int32_t i = i_lo; i <= i_hi; i++) {
                    uint8_t v = (uint8_t)(frame->wf_row[i] & 0x0FU);
                    if (v > code) {
                        code = v;
                    }
                }
            } else {
                int32_t idx = (q + 128) >> 8;
                if (idx >= (int32_t)UI_DSP_RING_IQ_POINTS) {
                    idx = (int32_t)(UI_DSP_RING_IQ_POINTS - 1U);
                }
                code = (uint8_t)(frame->wf_row[idx] & 0x0FU);
            }
        }
        dsp_ring_iq_pack_pixel(dst, x, code);
    }
}

uint8_t ui_dsp_ring_iq_wf_code_at(const ui_vm_t *vm, uint16_t age, uint16_t x)
{
    if (vm == NULL || vm->dsp_ring_iq.wf_packed == NULL ||
        age >= vm->dsp_ring_iq.wf_count || age >= vm->dsp_ring_iq.wf_capacity ||
        x >= UI_DSP_RING_IQ_WIDTH) {
        return 0U;
    }
    uint16_t row_idx = (uint16_t)((vm->dsp_ring_iq.wf_head + age) % vm->dsp_ring_iq.wf_capacity);
    const uint8_t *row = vm->dsp_ring_iq.wf_packed + (size_t)row_idx * (size_t)UI_DSP_RING_IQ_WF_PACKED_BYTES;
    uint8_t b = row[x >> 1];
    return (x & 1U) ? (uint8_t)(b & 0x0FU) : (uint8_t)(b >> 4);
}

static void dsp_ring_iq_enter(ui_vm_t *vm)
{
    clear_direct_entry(vm);
    vm->vol_adjust_mode = false;
    vm->squelch_adjust_mode = false;
    vm->dsp_ring_iq.valid = false;
    vm->dsp_ring_iq.error_code = 0;
    vm->dsp_ring_iq.reset_pending = true;
    vm->dsp_ring_iq.status = (ui_band_is_fm_like(vm->radio.band) || vm->radio.demod == UI_DEMOD_WFM)
                         ? UI_DSP_RING_IQ_REQUIRES_NON_WFM : UI_DSP_RING_IQ_PENDING;
    ui_dsp_ring_iq_clear_wf(vm);
    vm->view = UI_VIEW_DSP_RING_IQ;
    vm->force_redraw = true;
}

static void dsp_ring_iq_exit(ui_vm_t *vm, const ui_radio_backend_t *be)
{
    if (be != NULL && be->dsp_ring_iq_stop != NULL) {
        be->dsp_ring_iq_stop(be->ctx);
    }
    vm->dsp_ring_iq.reset_pending = false;
    vm->dsp_ring_iq.status = UI_DSP_RING_IQ_IDLE;
}

ui_input_context_t ui_presenter_input_context(const ui_vm_t *vm)
{
    if (vm == NULL) {
        return UI_INPUT_CTX_MAIN;
    }
    if (vm->confirm.active) {
        return UI_INPUT_CTX_MENU;
    }
    switch (vm->view) {
    case UI_VIEW_PRESETS:   return UI_INPUT_CTX_PRESETS;
    case UI_VIEW_SPECTRUM:  return UI_INPUT_CTX_SPECTRUM;
    case UI_VIEW_MPX:       return UI_INPUT_CTX_MPX;
    case UI_VIEW_DSP_RING_IQ:   return UI_INPUT_CTX_DSP_RING_IQ;
    case UI_VIEW_INFO_DETAIL: return UI_INPUT_CTX_INFO_DETAIL;
    case UI_VIEW_MENU:      return UI_INPUT_CTX_MENU;
    case UI_VIEW_SW_GRID:   return UI_INPUT_CTX_SW_GRID;
    case UI_VIEW_RDS_STATS: return UI_INPUT_CTX_RDS_STATS;
    case UI_VIEW_AF_LIST:   return UI_INPUT_CTX_AF_LIST;
    case UI_VIEW_EON_LIST:  return UI_INPUT_CTX_EON_LIST;
    case UI_VIEW_ABOUT:     return UI_INPUT_CTX_ABOUT;
    case UI_VIEW_LOGBOOK:   return UI_INPUT_CTX_LOGBOOK;
    case UI_VIEW_NETWORK:   return UI_INPUT_CTX_NETWORK;
    case UI_VIEW_THEME_EDITOR:
    case UI_VIEW_GAMES_MENU:
    case UI_VIEW_GAME_PLAY: return UI_INPUT_CTX_MENU;
    case UI_VIEW_MAIN:
    default:                return UI_INPUT_CTX_MAIN;
    }
}

static void adjust_volume(ui_vm_t *vm, const ui_radio_backend_t *be, int16_t delta, uint32_t now_ms)
{
    int next = (int)vm->radio.volume_pct + (int)delta;
    if (next < 0) next = 0;
    if (next > 100) next = 100;
    uint8_t next_u8 = (uint8_t)next;
    if (be != NULL && be->set_volume != NULL) {
        if (be->set_volume(be->ctx, next_u8)) {
            vm->radio.volume_pct = next_u8;
        }
    } else {
        vm->radio.volume_pct = next_u8;
    }
    char msg[24];
    snprintf(msg, sizeof(msg), "Volume: %u%%", (unsigned)vm->radio.volume_pct);
    show_toast(vm, msg, now_ms);
}

static void tune_by_steps(ui_vm_t *vm, const ui_radio_backend_t *be, int16_t steps)
{
    if (steps == 0) {
        return;
    }
    uint8_t band = vm->radio.band;
    uint8_t demod = vm->radio.demod;
    uint32_t min_hz = 0U;
    uint32_t max_hz = 0U;
    ui_band_limits_hz(band, &min_hz, &max_hz);

    uint32_t cur_hz = ui_radio_effective_freq_hz(&vm->radio);
    uint32_t step_hz = ui_presenter_active_step_hz(vm);
    int64_t next_hz = 0;

    if (band == UI_BAND_AIR && (step_hz == 8333U || step_hz == 8330U)) {
        int64_t rel_hz = (int64_t)cur_hz - (int64_t)min_hz;
        int64_t ch = (rel_hz * 3 + 12500) / 25000;
        int64_t next_ch = ch + (int64_t)steps;
        int64_t max_ch = ((int64_t)(max_hz - min_hz) * 3) / 25000;
        if (next_ch < 0) {
            next_ch = max_ch;
        } else if (next_ch > max_ch) {
            next_ch = 0;
        }
        int64_t exact_hz = (int64_t)min_hz + (next_ch * 25000 + 1) / 3;
        next_hz = ((exact_hz + 500) / 1000) * 1000;
    } else {
        next_hz = (int64_t)cur_hz + (int64_t)steps * (int64_t)step_hz;
        if (next_hz < (int64_t)min_hz) {
            next_hz = (int64_t)max_hz;
        } else if (next_hz > (int64_t)max_hz) {
            next_hz = (int64_t)min_hz;
        }
    }

    maybe_reset_squelch_on_manual_tune(vm, be);
    (void)apply_tune_hz(vm, be, band, demod, (uint32_t)next_hz);
    vm->force_redraw = true;
}

static void toggle_key_lock(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    if (vm->bw_preview.active) {
        bw_preview_revert(vm, be, now_ms);
    }
    vm->key_locked = !vm->key_locked;
    vm->vol_adjust_mode = false;
    vm->squelch_adjust_mode = false;
    clear_direct_entry(vm);
    if (vm->key_locked) {
        vm->view = UI_VIEW_MAIN;
        vm->lock_flash_until_ms = now_ms + UI_LOCK_FLASH_MS;
        show_toast(vm, "KEYS LOCKED (Hold BND+MOD)", now_ms);
    } else {
        vm->lock_flash_until_ms = now_ms;
        show_toast(vm, "KEYS UNLOCKED", now_ms);
    }
}

static void open_confirm_modal(ui_vm_t *vm, ui_confirm_kind_t kind, uint8_t target_index,
                               const char *title, const char *detail)
{
    if (vm == NULL) {
        return;
    }
    memset(&vm->confirm, 0, sizeof(vm->confirm));
    vm->confirm.active = true;
    vm->confirm.kind = kind;
    vm->confirm.confirm_yes = false; // Safe default: NO
    vm->confirm.target_index = target_index;
    if (title != NULL) {
        strncpy(vm->confirm.title, title, sizeof(vm->confirm.title) - 1U);
    }
    if (detail != NULL) {
        strncpy(vm->confirm.detail, detail, sizeof(vm->confirm.detail) - 1U);
    }
    vm->force_redraw = true;
}

static void save_preset_slot_now(ui_vm_t *vm, const ui_radio_backend_t *be,
                                 uint8_t slot_idx, uint32_t now_ms)
{
    if (slot_idx >= UI_PRESET_SLOTS) {
        return;
    }
    const char *lbl = vm->radio.rds_has_ps ? vm->radio.rds_ps : ui_band_short_name(vm->radio.band);
    const char *pi = (ui_band_is_fm_like(vm->radio.band) && vm->radio.rds_has_pi)
                     ? vm->radio.rds_pi : "";
    bool ok = false;
    if (be != NULL && be->save_preset_pi != NULL) {
        ok = be->save_preset_pi(be->ctx, slot_idx, vm->radio.band,
                                vm->radio.freq_khz, lbl, pi);
    } else if (be != NULL && be->save_preset != NULL) {
        ok = be->save_preset(be->ctx, slot_idx, vm->radio.band,
                             vm->radio.freq_khz, lbl);
    }
    if (ok) {
        ui_preset_t *dst = &vm->presets.slots[slot_idx];
        dst->band = vm->radio.band;
        dst->freq_khz = vm->radio.freq_khz;
        strncpy(dst->label, lbl, UI_PRESET_LABEL_MAX - 1U);
        dst->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
        ui_storage_sanitize_pi(pi, dst->pi);
        if (dst->pi[0] != '\0') {
            char msg[32];
            snprintf(msg, sizeof(msg), "Saved w/ PI:%s", dst->pi);
            show_toast(vm, msg, now_ms);
        } else {
            show_toast(vm, "Preset saved!", now_ms);
        }
    }
}

static void execute_confirm_modal(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    ui_confirm_kind_t kind = vm->confirm.kind;
    uint8_t idx = vm->confirm.target_index;
    vm->confirm.active = false;
    vm->confirm.kind = UI_CONFIRM_NONE;

    switch (kind) {
    case UI_CONFIRM_CLEAR_PRESET:
        if (idx < UI_PRESET_SLOTS &&
            (be == NULL || be->clear_preset == NULL || be->clear_preset(be->ctx, idx))) {
            memset(&vm->presets.slots[idx], 0, sizeof(vm->presets.slots[idx]));
            show_toast(vm, "Preset cleared", now_ms);
        }
        break;
    case UI_CONFIRM_OVERWRITE_PRESET:
        save_preset_slot_now(vm, be, idx, now_ms);
        break;
    case UI_CONFIRM_CLEAR_LOGBOOK:
        if (be != NULL && be->clear_logbook != NULL && be->clear_logbook(be->ctx)) {
            vm->logbook.record_count = 0U;
            vm->logbook.file_bytes = 0U;
            vm->logbook.quota_full = false;
            vm->logbook.row_count = 0U;
            vm->logbook_cursor = 0U;
            show_toast(vm, "Logbook cleared", now_ms);
        } else {
            show_toast(vm, "Clear logbook failed", now_ms);
        }
        break;
    case UI_CONFIRM_FACTORY_RESET:
        if (be == NULL || be->factory_reset == NULL || be->factory_reset(be->ctx)) {
            ui_storage_default_cfg(&vm->cfg);
            ui_storage_default_presets(&vm->presets);
            if (be != NULL && be->save_cfg != NULL) {
                (void)be->save_cfg(be->ctx, &vm->cfg);
            }
            if (be != NULL && be->display_set_backlight != NULL) {
                be->display_set_backlight(be->ctx, vm->cfg.backlight_pct);
            }
            if (be != NULL && be->display_set_rotation != NULL) {
                be->display_set_rotation(be->ctx, vm->cfg.rotation);
            }
            vm->view = UI_VIEW_MAIN;
            vm->menu_group = UI_MENU_GRP_ROOT;
            show_toast(vm, "Factory defaults restored", now_ms);
        } else {
            show_toast(vm, "Factory reset failed", now_ms);
        }
        break;
    case UI_CONFIRM_NONE:
    default:
        break;
    }
    vm->force_redraw = true;
}

static void open_menu_group(ui_vm_t *vm, ui_menu_group_t grp)
{
    if (grp >= UI_MENU_GRP_COUNT) {
        grp = UI_MENU_GRP_ROOT;
    }
    vm->menu_group = grp;
    uint8_t cnt = ui_menu_group_item_count(grp);
    if (vm->menu_group_cursor[grp] >= cnt) {
        vm->menu_group_cursor[grp] = 0U;
    }
    vm->menu_cursor = vm->menu_group_cursor[grp];
    vm->force_redraw = true;
}

static void handle_menu_confirm(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    ui_menu_item_t item = ui_menu_group_item_at(vm->menu_group, vm->menu_cursor);
    switch (item) {
    case UI_MENU_OPEN_TUNER:   open_menu_group(vm, UI_MENU_GRP_TUNER);   return;
    case UI_MENU_OPEN_FM_RDS:  open_menu_group(vm, UI_MENU_GRP_FM_RDS);  return;
    case UI_MENU_OPEN_AM_SW:   open_menu_group(vm, UI_MENU_GRP_AM_SW);   return;
    case UI_MENU_OPEN_DISPLAY: open_menu_group(vm, UI_MENU_GRP_DISPLAY); return;
    case UI_MENU_OPEN_DEVICE:  open_menu_group(vm, UI_MENU_GRP_DEVICE);  return;
    case UI_MENU_BACK_ROOT:    open_menu_group(vm, UI_MENU_GRP_ROOT);    return;
    case UI_MENU_OPEN_PRESETS:
        vm->view = UI_VIEW_PRESETS;
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_SPECTRUM:
        dxscan_stop(vm, true);
        vm->info_return_view = UI_VIEW_MAIN;
        vm->view = UI_VIEW_SPECTRUM;
        vm->spec_cursor_idx = 0U;
        if (be != NULL && be->sweep_start != NULL) {
            (void)be->sweep_start(be->ctx, vm->radio.band);
        }
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_MPX:
        vm->view = UI_VIEW_MPX;
        vm->mpx_reset_pending = true;
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_DSP_RING_IQ:
        dsp_ring_iq_enter(vm);
        return;
    case UI_MENU_OPEN_RDS_STATS:
        vm->view = UI_VIEW_RDS_STATS;
        vm->rds_raw_popup = false;
        vm->rds_stats_cursor = 0U;
        for (uint8_t i = 0U; i < UI_RDS_GROUP_SLOTS; i++) {
            if (vm->rds_stats.group_counts[i] > 0U) {
                vm->rds_stats_cursor = i;
                break;
            }
        }
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_AF_LIST: {
        memset(&vm->af_view, 0, sizeof(vm->af_view));
        vm->af_view.frozen = true;
        vm->af_view.origin_band = vm->radio.band;
        vm->af_view.origin_freq_khz = vm->radio.freq_khz;
        if (vm->radio.rds_has_ps) {
            strncpy(vm->af_view.origin_ps, vm->radio.rds_ps, sizeof(vm->af_view.origin_ps) - 1U);
        }
        if (vm->radio.rds_has_pi) {
            strncpy(vm->af_view.origin_pi, vm->radio.rds_pi, sizeof(vm->af_view.origin_pi) - 1U);
        }
        vm->af_view.method_b = vm->radio.rds_af_method_b;
        uint8_t cnt = vm->radio.rds_af_count;
        if (cnt > UI_RDS_AF_MAX) cnt = UI_RDS_AF_MAX;
        vm->af_view.count = cnt;
        for (uint8_t i = 0U; i < cnt; i++) {
            vm->af_view.freqs_khz[i] = vm->radio.rds_af_list_khz[i];
            vm->af_view.is_regional[i] = vm->radio.rds_af_is_regional[i];
        }
        vm->af_view.cursor = 0U;
        vm->af_view.audition_khz = 0U;
        vm->view = UI_VIEW_AF_LIST;
        vm->force_redraw = true;
        return;
    }
    case UI_MENU_OPEN_EON_LIST:
        vm->view = UI_VIEW_EON_LIST;
        vm->eon_cursor = 0U;
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_ABOUT:
        vm->view = UI_VIEW_ABOUT;
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_NETWORK:
        vm->view = UI_VIEW_NETWORK;
        vm->force_redraw = true;
        return;
    case UI_MENU_OPEN_LOGBOOK:
        vm->view = UI_VIEW_LOGBOOK;
        vm->logbook_cursor = 0U;
        vm->force_redraw = true;
        return;
    case UI_MENU_THEME: {
        vm->cfg.theme_idx = (uint8_t)((vm->cfg.theme_idx + 1U) % UI_THEME_COUNT);
        ui_gfx_set_theme(vm->cfg.theme_idx);
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        char msg[36];
        snprintf(msg, sizeof(msg), "Theme: %s", ui_gfx_theme_name(vm->cfg.theme_idx));
        show_toast(vm, msg, now_ms);
        ui_audiocues_value(&vm->cues, true);
        break;
    }
    case UI_MENU_OPEN_THEME_EDITOR:
        vm->theme_ed.field = 0U;
        vm->theme_ed.channel = 0U;
        vm->theme_ed.editing_channel = false;
        if (vm->cfg.theme_idx >= UI_THEME_BUILTIN_COUNT && vm->cfg.theme_idx < UI_THEME_COUNT) {
            vm->theme_ed.slot = (uint8_t)(vm->cfg.theme_idx - UI_THEME_BUILTIN_COUNT);
        } else if (vm->theme_ed.slot >= UI_THEME_CUSTOM_SLOTS) {
            vm->theme_ed.slot = 0U;
        }
        vm->cfg.theme_idx = (uint8_t)(UI_THEME_BUILTIN_COUNT + vm->theme_ed.slot);
        ui_gfx_set_custom_slot(vm->theme_ed.slot, &vm->theme_ed.bank.slots[vm->theme_ed.slot]);
        ui_gfx_set_theme(vm->cfg.theme_idx);
        vm->view = UI_VIEW_THEME_EDITOR;
        vm->force_redraw = true;
        ui_audiocues_open(&vm->cues);
        return;
    case UI_MENU_AUDIO_CUES: {
        uint8_t next = (uint8_t)((vm->cfg.audio_cues_mode + 1U) % UI_AUDIOCUES_MODE_COUNT);
        vm->cfg.audio_cues_mode = next;
        ui_audiocues_set_mode(&vm->cues, next,
                              be ? be->set_tone : NULL, be ? be->ctx : NULL);
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        if (next == UI_AUDIOCUES_MORSE) {
            ui_audiocues_speak_freq_morse(&vm->cues, vm->radio.band, vm->radio.freq_khz);
        }
        char msg[36];
        snprintf(msg, sizeof(msg), "Audio Cues: %s", ui_audiocues_mode_name(next));
        show_toast(vm, msg, now_ms);
        break;
    }
    case UI_MENU_OPEN_GAMES:
        vm->view = UI_VIEW_GAMES_MENU;
        vm->force_redraw = true;
        ui_audiocues_open(&vm->cues);
        return;
    case UI_MENU_BATTERY_DISPLAY: {
        vm->cfg.battery_mode = (uint8_t)((vm->cfg.battery_mode + 1U) % UI_BAT_DISPLAY_COUNT);
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        char msg[36];
        snprintf(msg, sizeof(msg), "Battery: %s", ui_battery_mode_name(vm->cfg.battery_mode));
        show_toast(vm, msg, now_ms);
        break;
    }
    case UI_MENU_TIMEZONE: {
        int next_tz = (int)vm->cfg.tz_offset_min + UI_TZ_OFFSET_STEP_MIN;
        if (next_tz > UI_TZ_OFFSET_MAX_LIMIT) {
            next_tz = UI_TZ_OFFSET_MIN_LIMIT;
        }
        vm->cfg.tz_offset_min = (int16_t)next_tz;
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        char tz[16];
        char msg[36];
        ui_format_tz_offset(vm->cfg.tz_offset_min, tz, sizeof(tz));
        snprintf(msg, sizeof(msg), "Timezone: %s", tz);
        show_toast(vm, msg, now_ms);
        break;
    }
    case UI_MENU_EIBI_DOWNLOAD: {
        if (be != NULL && be->start_eibi_download != NULL) {
            if (be->start_eibi_download(be->ctx)) {
                vm->net.eibi_syncing = true;
                show_toast(vm, "EiBi download started...", now_ms);
            } else {
                show_toast(vm, "EiBi needs Wi-Fi & Storage", now_ms);
            }
        } else {
            show_toast(vm, "EiBi sync unavailable", now_ms);
        }
        break;
    }
    case UI_MENU_LOGBOOK_UDP: {
        bool next = !vm->net.logbook_udp;
        bool ok = (be == NULL || be->set_logbook_udp == NULL)
                      ? true : be->set_logbook_udp(be->ctx, next);
        if (ok) {
            vm->net.logbook_udp = next;
            show_toast(vm, next ? "Logbook UDP :7374 ON" : "Logbook UDP OFF", now_ms);
        }
        break;
    }
    case UI_MENU_FACTORY_RESET:
        open_confirm_modal(vm, UI_CONFIRM_FACTORY_RESET, 0U,
                           "FACTORY RESET?",
                           "Reset all tuner & display settings?");
        return;
    case UI_MENU_RDS_MODE: {
        uint8_t next = (uint8_t)((vm->radio.rds_mode + 1U) % 3U);
        bool ok = (be == NULL || be->set_rds_mode == NULL) ? true : be->set_rds_mode(be->ctx, next);
        if (ok) {
            vm->radio.rds_mode = next;
            char msg[32];
            snprintf(msg, sizeof(msg), "RDS Mode: %s", ui_rds_mode_short_name(next));
            show_toast(vm, msg, now_ms);
        }
        break;
    }
    case UI_MENU_LONG_PS_MODE: {
        uint8_t next = (uint8_t)((vm->radio.long_ps_mode + 1U) % 3U);
        bool ok = (be == NULL || be->set_long_ps_mode == NULL) ? true : be->set_long_ps_mode(be->ctx, next);
        if (ok) {
            vm->radio.long_ps_mode = next;
            vm->ps_scroll_offset = 0U;
            char msg[32];
            snprintf(msg, sizeof(msg), "Long PS: %s", ui_long_ps_mode_name(next));
            show_toast(vm, msg, now_ms);
        }
        break;
    }
    case UI_MENU_RAW_RT: {
        bool next = !vm->radio.raw_rt_enabled;
        bool ok = (be == NULL || be->set_raw_rt == NULL) ? true : be->set_raw_rt(be->ctx, next);
        if (ok) {
            vm->radio.raw_rt_enabled = next;
            show_toast(vm, next ? "Raw RT Codes: ON" : "Raw RT Codes: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_EON_TA_AUTO: {
        bool next = !vm->radio.eon_ta_enabled;
        bool ok = (be == NULL || be->set_eon_ta_enabled == NULL) ? true : be->set_eon_ta_enabled(be->ctx, next);
        if (ok) {
            vm->radio.eon_ta_enabled = next;
            show_toast(vm, next ? "EON TA Auto-Sw: ON" : "EON TA Auto-Sw: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_PI_SQUELCH: {
        bool next = !vm->radio.pi_squelch_enabled;
        const char *tgt = next ? vm->radio.pi_squelch_target : "";
        bool ok = (be == NULL || be->set_pi_squelch == NULL) ? true : be->set_pi_squelch(be->ctx, next, tgt);
        if (ok) {
            vm->radio.pi_squelch_enabled = next;
            if (!next) {
                vm->radio.pi_squelch_target[0] = '\0';
            }
            show_toast(vm, next ? "PI Squelch: ON" : "PI Squelch: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_POLAR_STEREO: {
        uint8_t next = (uint8_t)((vm->radio.polar_mode + 1U) % 3U);
        bool ok = (be == NULL || be->set_polar_mode == NULL) ? true : be->set_polar_mode(be->ctx, next);
        if (ok) {
            vm->radio.polar_mode = next;
            vm->radio.polar_active = (next != UI_POLAR_OFF);
            if (next == UI_POLAR_OFF) {
                vm->radio.polar_locked = false;
            }
            char msg[32];
            snprintf(msg, sizeof(msg), "Polar Stereo: %s", ui_polar_mode_name(next));
            show_toast(vm, msg, now_ms);
        } else {
            show_toast(vm, "Polar requires FM/OIRT WFM", now_ms);
        }
        break;
    }
    case UI_MENU_FMSI: {
        if (!vm->radio.fmsi_supported) {
            show_toast(vm, "FMSI not supported on chip", now_ms);
            break;
        }
        bool next = !vm->radio.fmsi_enabled;
        bool ok = (be == NULL || be->set_fmsi == NULL) ? true : be->set_fmsi(be->ctx, next);
        if (ok) {
            vm->radio.fmsi_enabled = next;
            show_toast(vm, next ? "FMSI Stereo: ON" : "FMSI Stereo: OFF", now_ms);
        } else {
            show_toast(vm, "FMSI toggle failed", now_ms);
        }
        break;
    }
    case UI_MENU_AM_NR: {
        bool next = !vm->radio.am_nr;
        bool ok = (be == NULL || be->set_am_nr == NULL) ? true : be->set_am_nr(be->ctx, next);
        if (ok) {
            vm->radio.am_nr = next;
            show_toast(vm, next ? "AM Dynamic NR: ON" : "AM Dynamic NR: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_AM_NB: {
        uint16_t next = cycle_am_thresh_step(vm->radio.am_nb);
        bool ok = (be == NULL || be->set_am_nb == NULL) ? true : be->set_am_nb(be->ctx, next);
        if (ok) {
            vm->radio.am_nb = next;
            char msg[28];
            if (next == 0U) {
                snprintf(msg, sizeof(msg), "AM Noise Blanker: OFF");
            } else {
                snprintf(msg, sizeof(msg), "AM Noise Blanker: %u%%", (unsigned)next);
            }
            show_toast(vm, msg, now_ms);
        }
        break;
    }
    case UI_MENU_AM_COCHANNEL: {
        uint16_t next = cycle_am_thresh_step(vm->radio.am_cochannel);
        bool ok = (be == NULL || be->set_am_cochannel == NULL) ? true : be->set_am_cochannel(be->ctx, next);
        if (ok) {
            vm->radio.am_cochannel = next;
            char msg[28];
            if (next == 0U) {
                snprintf(msg, sizeof(msg), "AM Co-Channel: OFF");
            } else {
                snprintf(msg, sizeof(msg), "AM Co-Channel: %u%%", (unsigned)next);
            }
            show_toast(vm, msg, now_ms);
        }
        break;
    }
    case UI_MENU_OPEN_SW_GRID:
        open_sw_grid(vm, UI_VIEW_MENU);
        return;
    case UI_MENU_DEMOD:
        cycle_demod_mode(vm, be, now_ms);
        break;
    case UI_MENU_NO_MUTE_TUNE: {
        bool next = !vm->radio.no_mute_tuning;
        bool ok = (be == NULL || be->set_no_mute_tuning == NULL) ? true : be->set_no_mute_tuning(be->ctx, next);
        if (ok) {
            vm->radio.no_mute_tuning = next;
            show_toast(vm, next ? "No-Mute Tuning: ON" : "No-Mute Tuning: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_SQUELCH_THRESH: {
        int16_t step = (vm->radio.squelch_db < 0) ? 1 : (vm->radio.squelch_db >= 75 ? -81 : 5);
        if (vm->radio.squelch_db < 0) {
            adjust_squelch(vm, be, 1, now_ms);
        } else if (vm->radio.squelch_db >= 75) {
            adjust_squelch(vm, be, -81, now_ms);
        } else {
            adjust_squelch(vm, be, step, now_ms);
        }
        break;
    }
    case UI_MENU_AUTO_SQUELCH: {
        bool next = !vm->radio.auto_squelch;
        bool ok = (be == NULL || be->set_auto_squelch == NULL) ? true : be->set_auto_squelch(be->ctx, next);
        if (ok) {
            vm->radio.auto_squelch = next;
            show_toast(vm, next ? "Auto Squelch: ON" : "Auto Squelch: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_FIXED_SQUELCH: {
        bool next = !vm->radio.fixed_squelch;
        bool ok = (be == NULL || be->set_fixed_squelch == NULL) ? true : be->set_fixed_squelch(be->ctx, next);
        if (ok) {
            vm->radio.fixed_squelch = next;
            show_toast(vm, next ? "Fixed Squelch: ON" : "Fixed Squelch: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_CW_NARROW: {
        bool next = !vm->radio.cw_narrow;
        bool ok = (be == NULL || be->set_cw_narrow == NULL) ? true : be->set_cw_narrow(be->ctx, next);
        if (ok) {
            vm->radio.cw_narrow = next;
            show_toast(vm, next ? "CW Narrow 200Hz: ON" : "CW Narrow 200Hz: OFF", now_ms);
        } else {
            show_toast(vm, "CW Narrow unavailable", now_ms);
        }
        break;
    }
    case UI_MENU_SAM_SIDE: {
        uint8_t next = (uint8_t)((vm->radio.sam_side + 1U) % 3U);
        bool ok = (be == NULL || be->set_sam_side == NULL) ? true : be->set_sam_side(be->ctx, next);
        if (ok) {
            vm->radio.sam_side = next;
            char msg[28];
            snprintf(msg, sizeof(msg), "SAM Sideband: %s", ui_sam_side_name(next));
            show_toast(vm, msg, now_ms);
        }
        break;
    }
    case UI_MENU_SSB_AGC: {
        bool next = !vm->radio.ssb_agc_fast;
        bool ok = (be == NULL || be->set_ssb_agc_fast == NULL) ? true : be->set_ssb_agc_fast(be->ctx, next);
        if (ok) {
            vm->radio.ssb_agc_fast = next;
            show_toast(vm, next ? "SSB/CW AGC: FAST" : "SSB/CW AGC: SLOW", now_ms);
        }
        break;
    }
    case UI_MENU_KEY_LOCK:
        toggle_key_lock(vm, be, now_ms);
        break;
    case UI_MENU_VOLUME: {
        int next = (int)vm->radio.volume_pct + 10;
        if (next > 100) next = 0;
        adjust_volume(vm, be, (int16_t)(next - (int)vm->radio.volume_pct), now_ms);
        break;
    }
    case UI_MENU_SEEK_UP:
    case UI_MENU_SEEK_DOWN: {
        bool up = (item == UI_MENU_SEEK_UP);
        vm->view = UI_VIEW_MAIN;
        bool started = false;
        if (be != NULL && be->start_or_abort_seek != NULL) {
            (void)be->start_or_abort_seek(be->ctx, up, !ui_band_is_fm_like(vm->radio.band), &started);
            show_toast(vm, started ? (up ? "Seek UP..." : "Seek DOWN...") : "Seek aborted", now_ms);
        }
        break;
    }
    case UI_MENU_DEEMPHASIS: {
        uint16_t next = (vm->radio.deemphasis_us == 50U) ? 75U : 50U;
        if (be != NULL && be->set_deemphasis != NULL && be->set_deemphasis(be->ctx, next)) {
            vm->radio.deemphasis_us = next;
        }
        break;
    }
    case UI_MENU_AGC: {
        uint8_t next = (uint8_t)((vm->radio.agc_index + 1U) % 4U);
        if (be != NULL && be->set_agc != NULL && be->set_agc(be->ctx, next)) {
            vm->radio.agc_index = next;
        }
        break;
    }
    case UI_MENU_IMS: {
        bool next = !vm->radio.ims_enabled;
        if (be != NULL && be->set_ims_eq != NULL && be->set_ims_eq(be->ctx, next, vm->radio.eq_enabled)) {
            vm->radio.ims_enabled = next;
        }
        break;
    }
    case UI_MENU_EQ: {
        bool next = !vm->radio.eq_enabled;
        if (be != NULL && be->set_ims_eq != NULL && be->set_ims_eq(be->ctx, vm->radio.ims_enabled, next)) {
            vm->radio.eq_enabled = next;
        }
        break;
    }
    case UI_MENU_STEREO_MODE: {
        bool next = !vm->radio.forced_mono;
        if (be != NULL && be->set_forced_mono != NULL && be->set_forced_mono(be->ctx, next)) {
            vm->radio.forced_mono = next;
        }
        break;
    }
    case UI_MENU_BACKLIGHT: {
        uint8_t next = (uint8_t)(vm->cfg.backlight_pct + 10U);
        if (next > UI_BACKLIGHT_MAX_PCT) next = UI_BACKLIGHT_MIN_PCT;
        vm->cfg.backlight_pct = next;
        if (be != NULL && be->display_set_backlight != NULL) {
            be->display_set_backlight(be->ctx, next);
        }
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        break;
    }
    case UI_MENU_SLEEP_TIMEOUT: {
        vm->cfg.sleep_timeout_idx = (uint8_t)((vm->cfg.sleep_timeout_idx + 1U) % UI_SLEEP_TIMEOUT_COUNT);
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        break;
    }
    case UI_MENU_ROTATION: {
        vm->cfg.rotation = (uint8_t)((vm->cfg.rotation + 1U) % UI_ROTATION_COUNT);
        if (be != NULL && be->display_set_rotation != NULL) {
            be->display_set_rotation(be->ctx, vm->cfg.rotation);
        }
        if (be != NULL && be->save_cfg != NULL) {
            (void)be->save_cfg(be->ctx, &vm->cfg);
        }
        break;
    }
    case UI_MENU_WIFI: {
        bool next = (vm->radio.wifi_mode == 0U);
        if (be != NULL && be->set_wifi_enabled != NULL && be->set_wifi_enabled(be->ctx, next)) {
            vm->radio.wifi_mode = next ? 1U : 0U;
            show_toast(vm, next ? "Wi-Fi: ON" : "Wi-Fi: OFF", now_ms);
        }
        break;
    }
    case UI_MENU_XDR_TCP: {
        bool next = !vm->radio.tcp_enabled;
        if (be != NULL && be->set_tcp_enabled != NULL) {
            bool ok = be->set_tcp_enabled(be->ctx, next);
            if (ok) {
                vm->radio.tcp_enabled = next;
                show_toast(vm, next ? "XDR TCP: ON" : "XDR TCP: OFF", now_ms);
            } else {
                show_toast(vm, "XDR TCP failed", now_ms);
            }
        }
        break;
    }
    case UI_MENU_RTC_INFO: {
        const char *chip = (vm->radio.rtc_chip[0] != '\0') ? vm->radio.rtc_chip : "None";
        char msg[36];
        if (vm->radio.time_valid) {
            snprintf(msg, sizeof(msg), "RTC: %s (%02u:%02u UTC)",
                     chip, (unsigned)vm->radio.time_hour, (unsigned)vm->radio.time_minute);
        } else {
            snprintf(msg, sizeof(msg), "RTC: %s (unsynced)", chip);
        }
        show_toast(vm, msg, now_ms);
        break;
    }
    case UI_MENU_EXIT:
    default:
        vm->view = UI_VIEW_MAIN;
        vm->menu_group = UI_MENU_GRP_ROOT;
        break;
    }
    vm->force_redraw = true;
}

static void handle_direct_digit(ui_vm_t *vm, uint8_t digit, uint32_t now_ms)
{
    if (vm->view != UI_VIEW_MAIN) {
        vm->view = UI_VIEW_MAIN;
    }
    vm->vol_adjust_mode = false;
    vm->squelch_adjust_mode = false;
    if (!vm->direct.active) {
        memset(&vm->direct, 0, sizeof(vm->direct));
        vm->direct.active = true;
    }
    if (vm->direct.len < UI_DIRECT_MAX_DIGITS) {
        vm->direct.digits[vm->direct.len++] = (char)('0' + digit);
        vm->direct.digits[vm->direct.len] = '\0';
        vm->direct.last_digit_ms = now_ms;
        update_direct_preview(vm);
    }
    vm->force_redraw = true;
}

static void handle_direct_confirm(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    if (!vm->direct.active || vm->direct.len == 0U) {
        clear_direct_entry(vm);
        return;
    }
    uint32_t target_khz = 0U;
    if (ui_direct_freq_parse(vm->radio.band, vm->direct.digits, &target_khz)) {
        maybe_reset_squelch_on_manual_tune(vm, be);
        (void)apply_tune_hz(vm, be, vm->radio.band, vm->radio.demod, target_khz * 1000U);
        char fbuf[16];
        char msg[32];
        ui_format_freq_str(vm->radio.band, target_khz, fbuf, sizeof(fbuf));
        snprintf(msg, sizeof(msg), "Tuned %s %s", fbuf,
                 ui_band_is_fm_like(vm->radio.band) ? "MHz" : "kHz");
        clear_direct_entry(vm);
        show_toast(vm, msg, now_ms);
    } else {
        clear_direct_entry(vm);
        show_toast(vm, "Out of band range", now_ms);
    }
}

void ui_presenter_handle_action(ui_vm_t *vm, const ui_radio_backend_t *be,
                                ui_action_t act, int16_t value, uint32_t now_ms)
{
    if (vm == NULL || act == UI_ACT_NONE) {
        return;
    }

    vm->last_activity_ms = now_ms;

    // First input while display is asleep ONLY wakes the screen (prevents accidental retune).
    if (vm->sleeping) {
        vm->sleeping = false;
        if (be != NULL && be->display_wake != NULL) {
            be->display_wake(be->ctx, vm->cfg.backlight_pct);
        }
        vm->force_redraw = true;
        return;
    }

    if (act == UI_ACT_WAKE) {
        vm->force_redraw = true;
        return;
    }

    // Key-lock toggle always works from any view (PE5PVB v3 convention: Hold MODE+BAND 1.5s)
    if (act == UI_ACT_KEY_LOCK_TOGGLE) {
        toggle_key_lock(vm, be, now_ms);
        return;
    }

    // While locked, swallow all other local input and flash the top-bar LOCK badge.
    if (vm->key_locked) {
        vm->lock_flash_until_ms = now_ms + UI_LOCK_FLASH_MS;
        show_toast(vm, "LOCKED: Hold BND+MOD 1.5s", now_ms);
        return;
    }

    // Active destructive-action confirmation modal intercepts all local inputs.
    if (vm->confirm.active) {
        switch (act) {
        case UI_ACT_NAV_DELTA:
        case UI_ACT_TUNE_DELTA:
            vm->confirm.confirm_yes = !vm->confirm.confirm_yes;
            vm->force_redraw = true;
            return;
        case UI_ACT_CONFIRM:
        case UI_ACT_DIRECT_FREQ_ENTER:
            if (vm->confirm.confirm_yes) {
                execute_confirm_modal(vm, be, now_ms);
            } else {
                vm->confirm.active = false;
                vm->confirm.kind = UI_CONFIRM_NONE;
                show_toast(vm, "Cancelled", now_ms);
            }
            return;
        case UI_ACT_BACK:
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_VIEW_NEXT:
            vm->confirm.active = false;
            vm->confirm.kind = UI_CONFIRM_NONE;
            show_toast(vm, "Cancelled", now_ms);
            return;
        default:
            return;
        }
    }

    // Global FM MPX spectrum shortcut (BW + BAND combo)
    if (act == UI_ACT_MPX_TOGGLE) {
        if (vm->view == UI_VIEW_DSP_RING_IQ) {
            dsp_ring_iq_exit(vm, be);
        }
        if (vm->view == UI_VIEW_GAME_PLAY) {
            ui_games_stop(&vm->games);
            if (be != NULL && be->set_mute != NULL) {
                (void)be->set_mute(be->ctx, vm->game_saved_muted);
            }
            vm->radio.muted = vm->game_saved_muted;
        }
        if (vm->bw_preview.active) {
            bw_preview_revert(vm, be, now_ms);
        }
        if (vm->view == UI_VIEW_MPX) {
            vm->view = UI_VIEW_MAIN;
        } else {
            clear_direct_entry(vm);
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = false;
            vm->view = UI_VIEW_MPX;
            vm->mpx_reset_pending = true;
        }
        vm->force_redraw = true;
        return;
    }

    // Global 40 kHz DSP Ring IQ spectrum/waterfall shortcut
    if (act == UI_ACT_DSP_RING_IQ_TOGGLE) {
        if (vm->view == UI_VIEW_GAME_PLAY) {
            ui_games_stop(&vm->games);
            if (be != NULL && be->set_mute != NULL) {
                (void)be->set_mute(be->ctx, vm->game_saved_muted);
            }
            vm->radio.muted = vm->game_saved_muted;
        }
        if (vm->bw_preview.active) {
            bw_preview_revert(vm, be, now_ms);
        }
        if (vm->view == UI_VIEW_DSP_RING_IQ) {
            dsp_ring_iq_exit(vm, be);
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
        } else {
            dxscan_stop(vm, false);
            if (vm->view == UI_VIEW_SPECTRUM && be != NULL && be->sweep_stop != NULL) {
                be->sweep_stop(be->ctx, false);
            }
            dsp_ring_iq_enter(vm);
        }
        return;
    }

    // Global mute & direct volume delta work from any view.
    if (act == UI_ACT_MUTE_TOGGLE) {
        bool next = !vm->radio.muted;
        if (be != NULL && be->set_mute != NULL && be->set_mute(be->ctx, next)) {
            vm->radio.muted = next;
            show_toast(vm, next ? "Audio: MUTED" : "Audio: ON", now_ms);
        }
        return;
    }
    if (act == UI_ACT_VOL_DELTA) {
        adjust_volume(vm, be, value, now_ms);
        return;
    }

    // Active BW live-preview selector intercepts navigation / confirm / cancel cleanly
    if (vm->view == UI_VIEW_MAIN && vm->bw_preview.active) {
        switch (act) {
        case UI_ACT_TUNE_DELTA:
        case UI_ACT_NAV_DELTA:
            bw_preview_step(vm, be, value > 0 ? 1 : -1, now_ms);
            return;
        case UI_ACT_BW_NEXT:
            bw_preview_step(vm, be, 1, now_ms);
            return;
        case UI_ACT_STEP_NEXT:
        case UI_ACT_CONFIRM:
        case UI_ACT_DIRECT_FREQ_ENTER:
            bw_preview_confirm(vm, now_ms);
            return;
        case UI_ACT_BACK:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_BAND_NEXT:
            bw_preview_revert(vm, be, now_ms);
            return;
        default:
            // Revert BW preview before entering another transient mode (VOL/SQL/Direct)
            // so two rotary-owning overlays never coexist.
            bw_preview_revert(vm, be, now_ms);
            break;
        }
    }

    // Direct numeric keypad entry actions
    uint8_t digit = 0;
    if (ui_action_is_digit(act, &digit)) {
        handle_direct_digit(vm, digit, now_ms);
        return;
    }
    if (act == UI_ACT_DIRECT_FREQ_BACKSPACE) {
        if (vm->direct.active && vm->direct.len > 0U) {
            vm->direct.len--;
            vm->direct.digits[vm->direct.len] = '\0';
            vm->direct.last_digit_ms = now_ms;
            if (vm->direct.len == 0U) {
                clear_direct_entry(vm);
            } else {
                update_direct_preview(vm);
                vm->force_redraw = true;
            }
        }
        return;
    }
    if (act == UI_ACT_DIRECT_FREQ_CLEAR) {
        clear_direct_entry(vm);
        return;
    }
    if (act == UI_ACT_DIRECT_FREQ_ENTER) {
        if (vm->direct.active) {
            handle_direct_confirm(vm, be, now_ms);
            return;
        }
        if (vm->view != UI_VIEW_MAIN) {
            act = UI_ACT_CONFIRM;
        } else {
            return;
        }
    }

    if (vm->view == UI_VIEW_MAIN) {
        if (vm->direct.active && act == UI_ACT_STEP_NEXT) {
            handle_direct_confirm(vm, be, now_ms);
            return;
        }
        switch (act) {
        case UI_ACT_TUNE_DELTA:
            if (vm->direct.active) {
                clear_direct_entry(vm);
            }
            if (vm->vol_adjust_mode) {
                vm->vol_mode_until_ms = now_ms + UI_VOL_MODE_TIMEOUT_MS;
                int16_t step_v = (value > 0) ? 5 : -5;
                adjust_volume(vm, be, step_v, now_ms);
            } else if (vm->squelch_adjust_mode) {
                vm->squelch_mode_until_ms = now_ms + UI_SQUELCH_MODE_TIMEOUT_MS;
                int16_t step_s = (value > 0) ? 2 : -2;
                adjust_squelch(vm, be, step_s, now_ms);
            } else {
                tune_by_steps(vm, be, value);
            }
            break;
        case UI_ACT_VOL_MODE_TOGGLE:
            vm->squelch_adjust_mode = false;
            vm->vol_adjust_mode = !vm->vol_adjust_mode;
            vm->vol_mode_until_ms = now_ms + UI_VOL_MODE_TIMEOUT_MS;
            show_toast(vm, vm->vol_adjust_mode ? "VOL MODE: Turn ENC" : "TUNE MODE", now_ms);
            break;
        case UI_ACT_SQUELCH_MODE_TOGGLE:
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = !vm->squelch_adjust_mode;
            vm->squelch_mode_until_ms = now_ms + UI_SQUELCH_MODE_TIMEOUT_MS;
            show_toast(vm, vm->squelch_adjust_mode ? "SQL MODE: Turn ENC" : "TUNE MODE", now_ms);
            break;
        case UI_ACT_DEMOD_NEXT:
            cycle_demod_mode(vm, be, now_ms);
            break;
        case UI_ACT_STEP_NEXT: {
            char msg[28];
            char sbuf[12];
            uint32_t next_step_hz = 0U;
            if (vm->radio.band == UI_BAND_AIR) {
                vm->air_step_idx = (uint8_t)((vm->air_step_idx + 1U) %
                                             (sizeof(s_air_steps_hz) / sizeof(s_air_steps_hz[0])));
                next_step_hz = s_air_steps_hz[vm->air_step_idx];
                vm->radio.step_hz = (next_step_hz == 8333U) ? 8333U : 0U;
                if (be != NULL && be->set_step_hz != NULL) {
                    (void)be->set_step_hz(be->ctx, vm->radio.step_hz);
                }
            } else if (ui_demod_is_ssb_family(vm->radio.demod)) {
                vm->ssb_step_idx = (uint8_t)((vm->ssb_step_idx + 1U) %
                                             (sizeof(s_ssb_steps_hz) / sizeof(s_ssb_steps_hz[0])));
                next_step_hz = s_ssb_steps_hz[vm->ssb_step_idx];
                vm->radio.step_hz = (next_step_hz <= 100U) ? next_step_hz : 0U;
                if (be != NULL && be->set_step_hz != NULL) {
                    (void)be->set_step_hz(be->ctx, vm->radio.step_hz);
                }
            } else if (ui_band_is_fm_like(vm->radio.band)) {
                vm->cfg.fm_step_idx = (uint8_t)((vm->cfg.fm_step_idx + 1U) % UI_FM_STEP_COUNT);
                next_step_hz = ui_storage_fm_step_khz(vm->cfg.fm_step_idx) * 1000U;
                vm->radio.step_hz = (next_step_hz == 1000U) ? 1000U : 0U;
                if (be != NULL && be->set_step_hz != NULL) {
                    (void)be->set_step_hz(be->ctx, vm->radio.step_hz);
                }
                if (be != NULL && be->save_cfg != NULL) {
                    (void)be->save_cfg(be->ctx, &vm->cfg);
                }
            } else {
                vm->cfg.am_step_idx = (uint8_t)((vm->cfg.am_step_idx + 1U) % UI_AM_STEP_COUNT);
                vm->radio.step_hz = 0U;
                next_step_hz = ui_storage_am_step_khz(vm->cfg.am_step_idx) * 1000U;
                if (be != NULL && be->save_cfg != NULL) {
                    (void)be->save_cfg(be->ctx, &vm->cfg);
                }
            }
            ui_format_step_short(next_step_hz, sbuf, sizeof(sbuf));
            snprintf(msg, sizeof(msg), "Step: %s%s", sbuf,
                     (next_step_hz == 8333U || next_step_hz == 12500U) ? " kHz" : "");
            show_toast(vm, msg, now_ms);
            break;
        }
        case UI_ACT_BAND_NEXT: {
            size_t n = sizeof(s_band_cycle) / sizeof(s_band_cycle[0]);
            size_t idx = 0;
            for (size_t i = 0; i < n; i++) {
                if (s_band_cycle[i] == vm->radio.band) {
                    idx = (i + 1U) % n;
                    break;
                }
            }
            uint8_t next_band = s_band_cycle[idx];
            bool ok = (be == NULL || be->switch_band == NULL) ? true : be->switch_band(be->ctx, next_band);
            if (ok) {
                maybe_reset_squelch_on_manual_tune(vm, be);
                vm->radio.band = next_band;
                if (!ui_demod_is_allowed(next_band, vm->radio.demod)) {
                    vm->radio.demod = ui_demod_default_for_band(next_band);
                    sync_decoder_for_demod(vm, be, vm->radio.demod);
                }
                vm->radio.step_hz = 0U;
                char msg[28];
                snprintf(msg, sizeof(msg), "Band: %s (%s)",
                         ui_band_short_name(next_band), ui_demod_short_name(vm->radio.demod));
                show_toast(vm, msg, now_ms);
            }
            break;
        }
        case UI_ACT_SEEK_UP:
        case UI_ACT_SEEK_DOWN: {
            bool up = (act == UI_ACT_SEEK_UP);
            bool started = false;
            if (be != NULL && be->start_or_abort_seek != NULL) {
                (void)be->start_or_abort_seek(be->ctx, up, !ui_band_is_fm_like(vm->radio.band), &started);
                show_toast(vm, started ? (up ? "Seek UP..." : "Seek DOWN...") : "Seek aborted", now_ms);
            }
            break;
        }
        case UI_ACT_BW_NEXT:
            bw_preview_open(vm, now_ms);
            break;
        case UI_ACT_STEREO_TOGGLE: {
            bool next = !vm->radio.forced_mono;
            if (be != NULL && be->set_forced_mono != NULL && be->set_forced_mono(be->ctx, next)) {
                vm->radio.forced_mono = next;
                show_toast(vm, next ? "Mode: MONO" : "Mode: STEREO", now_ms);
            }
            break;
        }
        case UI_ACT_VIEW_NEXT:
            clear_direct_entry(vm);
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = false;
            vm->view = UI_VIEW_PRESETS;
            vm->force_redraw = true;
            break;
        case UI_ACT_INFO_CYCLE:
            clear_direct_entry(vm);
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = false;
            vm->info_return_view = UI_VIEW_MAIN;
            vm->view = UI_VIEW_INFO_DETAIL;
            vm->force_redraw = true;
            break;
        case UI_ACT_MENU_TOGGLE:
            clear_direct_entry(vm);
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = false;
            vm->view = UI_VIEW_MENU;
            open_menu_group(vm, UI_MENU_GRP_ROOT);
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_PRESETS) {
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->preset_cursor + (int)value;
            while (next < 0) next += (int)UI_PRESET_SLOTS;
            vm->preset_cursor = (uint8_t)(next % (int)UI_PRESET_SLOTS);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM: {
            const ui_preset_t *slot = &vm->presets.slots[vm->preset_cursor];
            if (ui_storage_preset_is_valid(slot)) {
                if (be != NULL && be->switch_band != NULL) {
                    (void)be->switch_band(be->ctx, slot->band);
                }
                uint8_t target_demod = (slot->demod <= PRESETS_STORE_DEMOD_MAX &&
                                        ui_demod_is_allowed(slot->band, slot->demod))
                                       ? slot->demod
                                       : (ui_demod_is_allowed(slot->band, vm->radio.demod)
                                          ? vm->radio.demod
                                          : ui_demod_default_for_band(slot->band));
                (void)apply_tune_hz(vm, be, slot->band, target_demod, slot->freq_khz * 1000U);
                if (vm->radio.pi_squelch_enabled) {
                    const char *pi_tgt = slot->pi[0] != '\0' ? slot->pi : "";
                    if (be != NULL && be->set_pi_squelch != NULL) {
                        (void)be->set_pi_squelch(be->ctx, true, pi_tgt);
                    }
                    ui_storage_sanitize_pi(pi_tgt, vm->radio.pi_squelch_target);
                }
                vm->view = UI_VIEW_MAIN;
                show_toast(vm, "Preset recalled", now_ms);
            } else {
                show_toast(vm, "Empty slot (hold=save)", now_ms);
            }
            break;
        }
        case UI_ACT_PRESET_SEEK_PI: {
            const ui_preset_t *slot = &vm->presets.slots[vm->preset_cursor];
            if (!ui_storage_preset_is_valid(slot) || slot->pi[0] == '\0') {
                show_toast(vm, "Slot has no saved PI code", now_ms);
                break;
            }
            if (be != NULL && be->switch_band != NULL) {
                (void)be->switch_band(be->ctx, slot->band);
            }
            uint8_t target_demod = ui_demod_is_allowed(slot->band, vm->radio.demod)
                                   ? vm->radio.demod
                                   : ui_demod_default_for_band(slot->band);
            (void)apply_tune_hz(vm, be, slot->band, target_demod, slot->freq_khz * 1000U);
            bool ok = (be == NULL || be->set_pi_squelch == NULL)
                          ? true : be->set_pi_squelch(be->ctx, true, slot->pi);
            if (ok) {
                vm->radio.pi_squelch_enabled = true;
                ui_storage_sanitize_pi(slot->pi, vm->radio.pi_squelch_target);
                vm->view = UI_VIEW_MAIN;
                char msg[36];
                snprintf(msg, sizeof(msg), "PI-SQL [%s] Monitor", slot->pi);
                show_toast(vm, msg, now_ms);
            }
            break;
        }
        case UI_ACT_SAVE_PRESET: {
            const ui_preset_t *existing = &vm->presets.slots[vm->preset_cursor];
            if (ui_storage_preset_is_valid(existing)) {
                char detail[48];
                snprintf(detail, sizeof(detail), "Overwrite MEM #%02u (%s)?",
                         (unsigned)(vm->preset_cursor + 1U),
                         existing->label[0] ? existing->label : "Saved");
                open_confirm_modal(vm, UI_CONFIRM_OVERWRITE_PRESET, vm->preset_cursor,
                                   "OVERWRITE PRESET?", detail);
            } else {
                save_preset_slot_now(vm, be, vm->preset_cursor, now_ms);
            }
            break;
        }
        case UI_ACT_CLEAR_PRESET: {
            const ui_preset_t *existing = &vm->presets.slots[vm->preset_cursor];
            if (ui_storage_preset_is_valid(existing)) {
                char detail[48];
                snprintf(detail, sizeof(detail), "Clear MEM #%02u (%s)?",
                         (unsigned)(vm->preset_cursor + 1U),
                         existing->label[0] ? existing->label : "Saved");
                open_confirm_modal(vm, UI_CONFIRM_CLEAR_PRESET, vm->preset_cursor,
                                   "CLEAR PRESET?", detail);
            } else {
                show_toast(vm, "Slot already empty", now_ms);
            }
            break;
        }
        case UI_ACT_VIEW_NEXT:
            dxscan_stop(vm, true);
            vm->info_return_view = UI_VIEW_MAIN;
            vm->view = UI_VIEW_SPECTRUM;
            vm->spec_cursor_idx = 0;
            if (be != NULL && be->sweep_start != NULL) {
                (void)be->sweep_start(be->ctx, vm->radio.band);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_BACK:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_SPECTRUM) {
        if (vm->sweep.total_points > 0U && vm->spec_cursor_idx >= vm->sweep.total_points) {
            vm->spec_cursor_idx = (uint16_t)(vm->sweep.total_points - 1U);
        }
        switch (act) {
        case UI_ACT_NAV_DELTA:
            if (vm->dxscan.state != UI_DXSCAN_IDLE) {
                dxscan_stop(vm, false);
            }
            if (vm->sweep.total_points > 0U) {
                int next = (int)vm->spec_cursor_idx + (int)value * 2;
                if (next < 0) next = 0;
                if (next >= (int)vm->sweep.total_points) next = (int)vm->sweep.total_points - 1;
                vm->spec_cursor_idx = (uint16_t)next;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_SPEC_SCALE_TOGGLE:
            vm->spec_autoscale = !vm->spec_autoscale;
            show_toast(vm, vm->spec_autoscale ? "Scale: AUTO dBf" : "Scale: FIXED 0-80 dBf", now_ms);
            break;
        case UI_ACT_SPEC_DXSCAN_TOGGLE:
            if (vm->dxscan.state == UI_DXSCAN_IDLE) {
                dxscan_start(vm, be, now_ms);
            } else {
                // One-press advance to next strong peak while holding/waiting.
                (void)dxscan_advance(vm, be, (uint16_t)(vm->dxscan.cursor_idx + 1U), now_ms);
            }
            break;
        case UI_ACT_SW_GRID_OPEN:
            dxscan_stop(vm, false);
            if (be != NULL && be->sweep_stop != NULL) {
                be->sweep_stop(be->ctx, false);
            }
            open_sw_grid(vm, UI_VIEW_SPECTRUM);
            break;
        case UI_ACT_RESCAN:
            dxscan_stop(vm, true);
            if (vm->radio.band == UI_BAND_SW) {
                if (be != NULL && be->sweep_stop != NULL) {
                    be->sweep_stop(be->ctx, false);
                }
                open_sw_grid(vm, UI_VIEW_SPECTRUM);
                break;
            }
            vm->spec_cursor_idx = 0;
            if (be != NULL && be->sweep_start != NULL) {
                (void)be->sweep_start(be->ctx, vm->radio.band);
            }
            show_toast(vm, "Scanning band...", now_ms);
            break;
        case UI_ACT_CONFIRM:
            if (vm->dxscan.state != UI_DXSCAN_IDLE) {
                // Stop DX Scan and lock onto the currently dwelled station on Main screen.
                dxscan_stop(vm, false);
                vm->view = UI_VIEW_MAIN;
                show_toast(vm, "DX Scan: Stopped on station", now_ms);
                break;
            }
            if (vm->sweep.total_points > 0U) {
                uint16_t cur = vm->spec_cursor_idx;
                if (cur >= vm->sweep.total_points) {
                    cur = (uint16_t)(vm->sweep.total_points - 1U);
                }
                uint32_t target = vm->sweep.start_khz + (uint32_t)cur * vm->sweep.step_khz;
                if (be != NULL && be->sweep_stop != NULL) {
                    be->sweep_stop(be->ctx, true);
                }
                uint8_t target_demod = ui_demod_is_allowed(vm->sweep.band, vm->radio.demod)
                                       ? vm->radio.demod
                                       : ui_demod_default_for_band(vm->sweep.band);
                (void)apply_tune_hz(vm, be, vm->sweep.band, target_demod, target * 1000U);
                vm->view = UI_VIEW_MAIN;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_INFO_CYCLE:
        case UI_ACT_BACK:
            dxscan_stop(vm, false);
            if (be != NULL && be->sweep_stop != NULL) {
                be->sweep_stop(be->ctx, false);
            }
            if (vm->info_return_view == UI_VIEW_DSP_RING_IQ) {
                dsp_ring_iq_enter(vm);
            } else {
                vm->view = UI_VIEW_MAIN;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            dxscan_stop(vm, false);
            if (be != NULL && be->sweep_stop != NULL) {
                be->sweep_stop(be->ctx, false);
            }
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_SW_GRID) {
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->sw_grid_cursor + (int)value;
            while (next < 0) next += (int)UI_SW_BAND_COUNT;
            vm->sw_grid_cursor = (uint8_t)(next % (int)UI_SW_BAND_COUNT);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM:
        case UI_ACT_RESCAN: {
            const ui_sw_band_def_t *sb = ui_sw_band_get(vm->sw_grid_cursor);
            if (sb != NULL) {
                uint16_t last = vm->sw_band_last_khz[vm->sw_grid_cursor];
                uint32_t target_khz = (last >= sb->lo_khz && last <= sb->hi_khz)
                                          ? (uint32_t)last
                                          : (uint32_t)sb->default_khz;
                uint8_t target_demod = ui_demod_is_allowed(UI_BAND_SW, vm->radio.demod)
                                           ? vm->radio.demod
                                           : UI_DEMOD_AM;
                maybe_reset_squelch_on_manual_tune(vm, be);
                (void)apply_tune_hz(vm, be, UI_BAND_SW, target_demod, target_khz * 1000U);
                vm->sw_band_last_khz[vm->sw_grid_cursor] = (uint16_t)target_khz;
                if (act == UI_ACT_RESCAN) {
                    dxscan_stop(vm, true);
                    vm->info_return_view = UI_VIEW_MAIN;
                    vm->view = UI_VIEW_SPECTRUM;
                    vm->spec_cursor_idx = 0U;
                    if (be != NULL && be->sweep_start_range != NULL) {
                        (void)be->sweep_start_range(be->ctx, UI_BAND_SW,
                                                    sb->lo_khz, sb->hi_khz, 5U);
                    } else if (be != NULL && be->sweep_start != NULL) {
                        (void)be->sweep_start(be->ctx, UI_BAND_SW);
                    }
                    char msg[36];
                    snprintf(msg, sizeof(msg), "SW %s Sweep (%u-%u kHz)",
                             sb->label, (unsigned)sb->lo_khz, (unsigned)sb->hi_khz);
                    show_toast(vm, msg, now_ms);
                } else {
                    vm->view = UI_VIEW_MAIN;
                    char msg[36];
                    snprintf(msg, sizeof(msg), "SW %s: %u kHz", sb->label, (unsigned)target_khz);
                    show_toast(vm, msg, now_ms);
                }
            }
            break;
        }
        case UI_ACT_BACK:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = (vm->sw_grid_return_view == UI_VIEW_SW_GRID)
                           ? UI_VIEW_MAIN : vm->sw_grid_return_view;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_MPX) {
        switch (act) {
        case UI_ACT_RESCAN:
        case UI_ACT_CONFIRM:
            vm->mpx_reset_pending = true;
            show_toast(vm, "MPX 60s Avg Reset", now_ms);
            break;
        case UI_ACT_BACK:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_INFO_DETAIL) {
        switch (act) {
        case UI_ACT_INFO_CYCLE:
            dxscan_stop(vm, true);
            vm->view = UI_VIEW_SPECTRUM;
            vm->spec_cursor_idx = 0U;
            if (be != NULL && be->sweep_start != NULL) {
                (void)be->sweep_start(be->ctx, vm->radio.band);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_BACK:
        case UI_ACT_CONFIRM:
            if (vm->info_return_view == UI_VIEW_DSP_RING_IQ) {
                dsp_ring_iq_enter(vm);
            } else {
                vm->view = UI_VIEW_MAIN;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MENU;
            open_menu_group(vm, UI_MENU_GRP_ROOT);
            break;
        case UI_ACT_VIEW_NEXT:
            dxscan_stop(vm, true);
            vm->view = UI_VIEW_SPECTRUM;
            vm->spec_cursor_idx = 0U;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_DSP_RING_IQ) {
        switch (act) {
        case UI_ACT_KNOB_MODE_NEXT: {
            vm->dsp_ring_iq.knob_mode = (uint8_t)((vm->dsp_ring_iq.knob_mode + 1U) % UI_SCOPE_KNOB_COUNT);
            char msg[24];
            snprintf(msg, sizeof(msg), "Knob: %s", ui_dsp_ring_iq_knob_mode_name(vm->dsp_ring_iq.knob_mode));
            show_toast(vm, msg, now_ms);
            break;
        }
        case UI_ACT_NAV_DELTA:
        case UI_ACT_TUNE_DELTA: {
            uint8_t km = vm->dsp_ring_iq.knob_mode;
            if (km == UI_SCOPE_KNOB_ZOOM) {
                int next_z = (int)vm->dsp_ring_iq.zoom + ((value > 0) ? 1 : ((value < 0) ? -1 : 0));
                if (next_z < 0) next_z = 0;
                if (next_z > 3) next_z = 3;
                if ((uint8_t)next_z != vm->dsp_ring_iq.zoom) {
                    vm->dsp_ring_iq.zoom = (uint8_t)next_z;
                    vm->dsp_ring_iq.span_hz = (int32_t)ui_dsp_ring_iq_span_hz(vm->dsp_ring_iq.zoom);
                    ui_dsp_ring_iq_clear_wf(vm);
                    char msg[28];
                    snprintf(msg, sizeof(msg), "Span: %u kHz",
                             (unsigned)(vm->dsp_ring_iq.span_hz / 1000));
                    show_toast(vm, msg, now_ms);
                }
            } else if (km == UI_SCOPE_KNOB_BW) {
                dsp_ring_iq_step_bw(vm, be, value, now_ms);
            } else {
                uint32_t prev_hz = ui_radio_effective_freq_hz(&vm->radio);
                tune_by_steps(vm, be, value);
                uint32_t new_hz = ui_radio_effective_freq_hz(&vm->radio);
                if (new_hz != prev_hz) {
                    // Clear stale waterfall rows on retune so history never sits
                    // at the wrong RF alignment.
                    ui_dsp_ring_iq_clear_wf(vm);
                    vm->dsp_ring_iq.dial_hz = (int32_t)new_hz;
                    vm->dsp_ring_iq.reset_pending = true;
                }
            }
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_INFO_CYCLE:
            vm->info_return_view = UI_VIEW_DSP_RING_IQ;
            dsp_ring_iq_exit(vm, be);
            vm->view = UI_VIEW_INFO_DETAIL;
            vm->force_redraw = true;
            break;
        case UI_ACT_CONFIRM: {
            vm->dsp_ring_iq.zoom = (uint8_t)((vm->dsp_ring_iq.zoom + 1U) & 3U);
            vm->dsp_ring_iq.span_hz = (int32_t)ui_dsp_ring_iq_span_hz(vm->dsp_ring_iq.zoom);
            ui_dsp_ring_iq_clear_wf(vm);
            char msg[28];
            snprintf(msg, sizeof(msg), "Span: %u kHz",
                     (unsigned)(vm->dsp_ring_iq.span_hz / 1000));
            show_toast(vm, msg, now_ms);
            break;
        }
        case UI_ACT_SPEC_SCALE_TOGGLE: {
            vm->dsp_ring_iq.theme = (uint8_t)((vm->dsp_ring_iq.theme + 1U) % 3U);
            char msg[28];
            snprintf(msg, sizeof(msg), "WF Theme: %s",
                     ui_dsp_ring_iq_theme_name(vm->dsp_ring_iq.theme));
            show_toast(vm, msg, now_ms);
            break;
        }
        case UI_ACT_DEMOD_NEXT:
            cycle_demod_mode(vm, be, now_ms);
            if (ui_band_is_fm_like(vm->radio.band) || vm->radio.demod == UI_DEMOD_WFM) {
                vm->dsp_ring_iq.valid = false;
                vm->dsp_ring_iq.status = UI_DSP_RING_IQ_REQUIRES_NON_WFM;
                ui_dsp_ring_iq_clear_wf(vm);
            } else {
                vm->dsp_ring_iq.reset_pending = true;
                vm->dsp_ring_iq.status = UI_DSP_RING_IQ_PENDING;
                ui_dsp_ring_iq_clear_wf(vm);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_RESCAN:
            vm->dsp_ring_iq.valid = false;
            vm->dsp_ring_iq.error_code = 0;
            vm->dsp_ring_iq.reset_pending = true;
            vm->dsp_ring_iq.status = (ui_band_is_fm_like(vm->radio.band) || vm->radio.demod == UI_DEMOD_WFM)
                                 ? UI_DSP_RING_IQ_REQUIRES_NON_WFM : UI_DSP_RING_IQ_PENDING;
            ui_dsp_ring_iq_clear_wf(vm);
            show_toast(vm, "DSP Ring IQ Reset", now_ms);
            break;
        case UI_ACT_BACK:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            dsp_ring_iq_exit(vm, be);
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_RDS_STATS) {
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->rds_stats_cursor + (int)value;
            while (next < 0) next += (int)UI_RDS_GROUP_SLOTS;
            vm->rds_stats_cursor = (uint8_t)(next % (int)UI_RDS_GROUP_SLOTS);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM:
            vm->rds_raw_popup = !vm->rds_raw_popup;
            vm->force_redraw = true;
            break;
        case UI_ACT_BACK:
            if (vm->rds_raw_popup) {
                vm->rds_raw_popup = false;
                vm->force_redraw = true;
            } else {
                vm->view = UI_VIEW_MENU;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->rds_raw_popup = false;
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_AF_LIST) {
        switch (act) {
        case UI_ACT_NAV_DELTA:
            if (vm->af_view.count > 0U) {
                int next = (int)vm->af_view.cursor + (int)value;
                while (next < 0) next += (int)vm->af_view.count;
                vm->af_view.cursor = (uint8_t)(next % (int)vm->af_view.count);
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_CONFIRM:
            if (vm->af_view.count > 0U && vm->af_view.cursor < vm->af_view.count) {
                uint32_t target_khz = vm->af_view.freqs_khz[vm->af_view.cursor];
                uint8_t band = (target_khz >= 65000U && target_khz <= 74000U)
                               ? UI_BAND_OIRT : UI_BAND_FM;
                if (target_khz < 46000U) {
                    band = (target_khz <= 513U) ? UI_BAND_LW : UI_BAND_MW;
                }
                uint8_t demod = ui_demod_default_for_band(band);
                (void)apply_tune_hz(vm, be, band, demod, target_khz * 1000U);
                vm->af_view.audition_khz = target_khz;
                char fbuf[16];
                char msg[36];
                ui_format_freq_str(band, target_khz, fbuf, sizeof(fbuf));
                snprintf(msg, sizeof(msg), "AF Audition: %s %s",
                         fbuf, ui_band_is_fm_like(band) ? "MHz" : "kHz");
                show_toast(vm, msg, now_ms);
            }
            break;
        case UI_ACT_RESCAN:
            if (vm->af_view.origin_freq_khz > 0U) {
                uint8_t oband = vm->af_view.origin_band;
                uint8_t odemod = ui_demod_default_for_band(oband);
                (void)apply_tune_hz(vm, be, oband, odemod, vm->af_view.origin_freq_khz * 1000U);
                vm->af_view.audition_khz = 0U;
                char fbuf[16];
                char msg[36];
                ui_format_freq_str(oband, vm->af_view.origin_freq_khz, fbuf, sizeof(fbuf));
                snprintf(msg, sizeof(msg), "Returned: %s MHz", fbuf);
                show_toast(vm, msg, now_ms);
            }
            break;
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_EON_LIST) {
        switch (act) {
        case UI_ACT_NAV_DELTA:
            if (vm->radio.rds_eon_count > 0U) {
                int next = (int)vm->eon_cursor + (int)value;
                while (next < 0) next += (int)vm->radio.rds_eon_count;
                vm->eon_cursor = (uint8_t)(next % (int)vm->radio.rds_eon_count);
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_CONFIRM:
            if (vm->radio.rds_eon_count > 0U && vm->eon_cursor < vm->radio.rds_eon_count) {
                const ui_rds_eon_item_t *e = &vm->radio.rds_eon[vm->eon_cursor];
                if (e->mapped_freq_khz > 0U) {
                    uint8_t band = (e->mapped_freq_khz >= 65000U && e->mapped_freq_khz <= 74000U)
                                   ? UI_BAND_OIRT : UI_BAND_FM;
                    (void)apply_tune_hz(vm, be, band, UI_DEMOD_WFM, e->mapped_freq_khz * 1000U);
                    vm->view = UI_VIEW_MAIN;
                    char fbuf[16];
                    char msg[36];
                    ui_format_freq_str(band, e->mapped_freq_khz, fbuf, sizeof(fbuf));
                    snprintf(msg, sizeof(msg), "EON Tune: %s %s", e->pi_hex, fbuf);
                    show_toast(vm, msg, now_ms);
                } else {
                    show_toast(vm, "No mapped freq for EON", now_ms);
                }
            }
            break;
        case UI_ACT_RESCAN:
            if (vm->radio.eon_ta_switched) {
                if (be != NULL && be->eon_ta_return_now != NULL) {
                    (void)be->eon_ta_return_now(be->ctx);
                }
                vm->radio.eon_ta_switched = false;
                vm->radio.eon_ta_rem_sec = 0U;
                show_toast(vm, "EON TA: Returned to origin", now_ms);
            }
            break;
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_ABOUT) {
        switch (act) {
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            break;
        case UI_ACT_CONFIRM:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_LOGBOOK) {
        switch (act) {
        case UI_ACT_NAV_DELTA:
            if (vm->logbook.row_count > 0U) {
                int next = (int)vm->logbook_cursor + (int)value;
                while (next < 0) next += (int)vm->logbook.row_count;
                vm->logbook_cursor = (uint8_t)(next % (int)vm->logbook.row_count);
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_RESCAN:
        case UI_ACT_CONFIRM:
            if (be != NULL && be->log_current != NULL && be->log_current(be->ctx, NULL)) {
                show_toast(vm, "Station logged to CSV", now_ms);
            } else {
                show_toast(vm, "Log failed / quota full", now_ms);
            }
            break;
        case UI_ACT_CLEAR_PRESET:
            if (vm->logbook.record_count > 0U) {
                open_confirm_modal(vm, UI_CONFIRM_CLEAR_LOGBOOK, 0U,
                                   "CLEAR LOGBOOK?",
                                   "Delete all saved CSV DX records?");
            } else {
                show_toast(vm, "Logbook is empty", now_ms);
            }
            break;
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_NETWORK) {
        switch (act) {
        case UI_ACT_CONFIRM:
            if (be != NULL && be->start_eibi_download != NULL &&
                be->start_eibi_download(be->ctx)) {
                vm->net.eibi_syncing = true;
                show_toast(vm, "EiBi download started...", now_ms);
            } else {
                show_toast(vm, "EiBi sync needs Wi-Fi", now_ms);
            }
            break;
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            break;
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_THEME_EDITOR) {
        static const uint8_t s_row_count = 8U; // 0=Slot, 1..5=Colors, 6=Save, 7=Reset
        if (vm->theme_ed.slot >= UI_THEME_CUSTOM_SLOTS) {
            vm->theme_ed.slot = 0U;
        }
        ui_custom_theme_t *ct = &vm->theme_ed.bank.slots[vm->theme_ed.slot];
        switch (act) {
        case UI_ACT_NAV_DELTA:
            if (vm->theme_ed.editing_channel && vm->theme_ed.field >= 1U && vm->theme_ed.field <= 5U) {
                uint16_t *cols[5] = { &ct->bg, &ct->card, &ct->accent, &ct->text, &ct->border };
                uint16_t *target = cols[vm->theme_ed.field - 1U];
                uint8_t r = 0, g = 0, b = 0;
                ui_gfx_rgb565_to_rgb8(*target, &r, &g, &b);
                int delta = (int)value * 16;
                if (vm->theme_ed.channel == 0U) {
                    int nr = (int)r + delta;
                    r = (uint8_t)(nr < 0 ? 0 : (nr > 255 ? 255 : nr));
                } else if (vm->theme_ed.channel == 1U) {
                    int ng = (int)g + delta;
                    g = (uint8_t)(ng < 0 ? 0 : (ng > 255 ? 255 : ng));
                } else {
                    int nb = (int)b + delta;
                    b = (uint8_t)(nb < 0 ? 0 : (nb > 255 ? 255 : nb));
                }
                *target = ui_gfx_rgb565_from_rgb8(r, g, b);
                ui_gfx_set_custom_slot(vm->theme_ed.slot, ct);
                ui_gfx_set_theme((uint8_t)(UI_THEME_BUILTIN_COUNT + vm->theme_ed.slot));
                ui_audiocues_value(&vm->cues, value >= 0);
            } else {
                int next = (int)vm->theme_ed.field + (int)value;
                while (next < 0) next += (int)s_row_count;
                vm->theme_ed.field = (uint8_t)(next % (int)s_row_count);
                ui_audiocues_position(&vm->cues, vm->theme_ed.field, s_row_count);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_CONFIRM:
            if (vm->theme_ed.field == 0U) {
                vm->theme_ed.slot = (uint8_t)((vm->theme_ed.slot + 1U) % UI_THEME_CUSTOM_SLOTS);
                vm->cfg.theme_idx = (uint8_t)(UI_THEME_BUILTIN_COUNT + vm->theme_ed.slot);
                ui_gfx_set_custom_slot(vm->theme_ed.slot, &vm->theme_ed.bank.slots[vm->theme_ed.slot]);
                ui_gfx_set_theme(vm->cfg.theme_idx);
                ui_audiocues_position(&vm->cues, vm->theme_ed.slot, UI_THEME_CUSTOM_SLOTS);
            } else if (vm->theme_ed.field >= 1U && vm->theme_ed.field <= 5U) {
                if (!vm->theme_ed.editing_channel) {
                    vm->theme_ed.editing_channel = true;
                    vm->theme_ed.channel = 0U;
                    ui_audiocues_open(&vm->cues);
                } else if (vm->theme_ed.channel < 2U) {
                    vm->theme_ed.channel++;
                    ui_audiocues_position(&vm->cues, vm->theme_ed.channel, 3U);
                } else {
                    vm->theme_ed.editing_channel = false;
                    vm->theme_ed.channel = 0U;
                    ui_audiocues_confirm(&vm->cues);
                }
            } else if (vm->theme_ed.field == 6U) {
                // Save custom theme slot + make it active
                vm->cfg.theme_idx = (uint8_t)(UI_THEME_BUILTIN_COUNT + vm->theme_ed.slot);
                if (be != NULL && be->save_custom_themes != NULL) {
                    (void)be->save_custom_themes(be->ctx, &vm->theme_ed.bank);
                }
                if (be != NULL && be->save_cfg != NULL) {
                    (void)be->save_cfg(be->ctx, &vm->cfg);
                }
                ui_gfx_set_custom_slot(vm->theme_ed.slot, ct);
                ui_gfx_set_theme(vm->cfg.theme_idx);
                show_toast(vm, "Custom theme saved", now_ms);
                ui_audiocues_confirm(&vm->cues);
            } else if (vm->theme_ed.field == 7U) {
                ui_gfx_default_custom_theme(vm->theme_ed.slot, ct);
                ui_gfx_set_custom_slot(vm->theme_ed.slot, ct);
                show_toast(vm, "Slot reset to default", now_ms);
                ui_audiocues_on_off(&vm->cues, false);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_BACK:
            if (vm->theme_ed.editing_channel) {
                vm->theme_ed.editing_channel = false;
                ui_audiocues_back(&vm->cues);
            } else {
                vm->view = UI_VIEW_MENU;
                ui_audiocues_back(&vm->cues);
            }
            vm->force_redraw = true;
            break;
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_VIEW_NEXT:
            vm->theme_ed.editing_channel = false;
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            ui_audiocues_back(&vm->cues);
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_GAMES_MENU) {
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->games_cursor + (int)value;
            while (next < 0) next += (int)UI_GAME_COUNT;
            vm->games_cursor = (uint8_t)(next % (int)UI_GAME_COUNT);
            ui_audiocues_position(&vm->cues, vm->games_cursor, UI_GAME_COUNT);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM:
            vm->game_saved_muted = vm->radio.muted;
            if (be != NULL && be->set_mute != NULL && !vm->radio.muted) {
                (void)be->set_mute(be->ctx, true);
                vm->radio.muted = true;
            }
            ui_games_start(&vm->games, vm->games_cursor, now_ms);
            vm->view = UI_VIEW_GAME_PLAY;
            vm->force_redraw = true;
            ui_audiocues_open(&vm->cues);
            break;
        case UI_ACT_BACK:
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
            ui_audiocues_back(&vm->cues);
            break;
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_VIEW_NEXT:
            vm->view = UI_VIEW_MAIN;
            vm->force_redraw = true;
            ui_audiocues_back(&vm->cues);
            break;
        default:
            break;
        }
        return;
    }

    if (vm->view == UI_VIEW_GAME_PLAY) {
        ui_game_btn_t gbtn = UI_GAME_BTN_NONE;
        if (act == UI_ACT_NAV_DELTA || act == UI_ACT_TUNE_DELTA) {
            gbtn = (value < 0) ? UI_GAME_BTN_LEFT : UI_GAME_BTN_RIGHT;
        } else if (act == UI_ACT_BAND_NEXT || act == UI_ACT_DIGIT_2) {
            gbtn = UI_GAME_BTN_UP;
        } else if (act == UI_ACT_BW_NEXT || act == UI_ACT_DIGIT_8) {
            gbtn = UI_GAME_BTN_DOWN;
        } else if (act == UI_ACT_DIGIT_4) {
            gbtn = UI_GAME_BTN_LEFT;
        } else if (act == UI_ACT_DIGIT_6) {
            gbtn = UI_GAME_BTN_RIGHT;
        } else if (act == UI_ACT_CONFIRM || act == UI_ACT_DIGIT_5) {
            gbtn = UI_GAME_BTN_FIRE;
        } else if (act == UI_ACT_MENU_TOGGLE) {
            gbtn = UI_GAME_BTN_PAUSE;
        } else if (act == UI_ACT_BACK || act == UI_ACT_VIEW_NEXT) {
            gbtn = UI_GAME_BTN_EXIT;
        }
        if (gbtn != UI_GAME_BTN_NONE) {
            bool stay = ui_games_input(&vm->games, gbtn, now_ms);
            if (!stay) {
                // Restore radio mute state on clean game exit.
                if (be != NULL && be->set_mute != NULL) {
                    (void)be->set_mute(be->ctx, vm->game_saved_muted);
                }
                vm->radio.muted = vm->game_saved_muted;
                vm->view = UI_VIEW_GAMES_MENU;
                ui_audiocues_back(&vm->cues);
            }
            vm->force_redraw = true;
        }
        return;
    }

    if (vm->view == UI_VIEW_MENU) {
        uint8_t count = ui_menu_group_item_count(vm->menu_group);
        if (count == 0U) {
            vm->view = UI_VIEW_MAIN;
            return;
        }
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->menu_cursor + (int)value;
            while (next < 0) next += (int)count;
            vm->menu_cursor = (uint8_t)(next % (int)count);
            vm->menu_group_cursor[vm->menu_group] = vm->menu_cursor;
            ui_audiocues_position(&vm->cues, vm->menu_cursor, count);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM:
            handle_menu_confirm(vm, be, now_ms);
            break;
        case UI_ACT_BACK:
            if (vm->menu_group != UI_MENU_GRP_ROOT) {
                open_menu_group(vm, UI_MENU_GRP_ROOT);
            } else {
                vm->view = UI_VIEW_MAIN;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_VIEW_NEXT:
            vm->view = UI_VIEW_MAIN;
            vm->menu_group = UI_MENU_GRP_ROOT;
            vm->force_redraw = true;
            break;
        default:
            break;
        }
    }
}

void ui_presenter_tick(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    if (vm == NULL) {
        return;
    }

    ui_presenter_update_peak(vm, now_ms);
    dxscan_tick(vm, be, now_ms);
    ui_audiocues_tick(&vm->cues, now_ms,
                      be ? be->set_tone : NULL, be ? be->ctx : NULL);
    if (vm->view == UI_VIEW_GAME_PLAY) {
        ui_games_tick(&vm->games, now_ms);
        vm->force_redraw = true;
    }

    if (vm->bw_preview.active && ui_time_reached(now_ms, vm->bw_preview.expires_ms)) {
        bw_preview_revert(vm, be, now_ms);
    }

    if (vm->vol_adjust_mode && ui_time_reached(now_ms, vm->vol_mode_until_ms)) {
        vm->vol_adjust_mode = false;
        vm->force_redraw = true;
    }

    if (vm->squelch_adjust_mode && ui_time_reached(now_ms, vm->squelch_mode_until_ms)) {
        vm->squelch_adjust_mode = false;
        vm->force_redraw = true;
    }

    if (vm->toast[0] != '\0' && ui_time_reached(now_ms, vm->toast_until_ms)) {
        vm->toast[0] = '\0';
        vm->force_redraw = true;
    }

    if (vm->direct.active && (now_ms - vm->direct.last_digit_ms) >= UI_DIRECT_TIMEOUT_MS) {
        clear_direct_entry(vm);
    }

    if ((now_ms - vm->rt_scroll_tick) >= 350U) {
        vm->rt_scroll_offset++;
        vm->ps_scroll_offset++;
        vm->rt_scroll_tick = now_ms;
    }

    // Auto-sleep timeout check
    uint32_t timeout_sec = ui_storage_sleep_timeout_sec(vm->cfg.sleep_timeout_idx);
    if (timeout_sec > 0U && !vm->sleeping) {
        uint32_t elapsed_ms = now_ms - vm->last_activity_ms;
        if (elapsed_ms >= timeout_sec * 1000U) {
            if (vm->bw_preview.active) {
                bw_preview_revert(vm, be, now_ms);
            }
            if (vm->view == UI_VIEW_DSP_RING_IQ) {
                dsp_ring_iq_exit(vm, be);
                vm->dsp_ring_iq.reset_pending = true;
            }
            ui_audiocues_stop_all(&vm->cues,
                                  be ? be->set_tone : NULL, be ? be->ctx : NULL);
            vm->sleeping = true;
            vm->vol_adjust_mode = false;
            vm->squelch_adjust_mode = false;
            clear_direct_entry(vm);
            if (be != NULL && be->display_sleep != NULL) {
                be->display_sleep(be->ctx);
            }
        }
    }
}
