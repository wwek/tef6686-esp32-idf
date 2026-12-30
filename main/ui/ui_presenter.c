#include "ui_presenter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint16_t s_fm_bw_steps[] = { 0, 311, 254, 200, 151, 114, 84, 56 };
static const uint16_t s_am_bw_steps[] = { 8, 6, 4, 3 };
static const uint8_t s_band_cycle[] = { 0, 1, 2, 3 }; // FM, LW, MW, SW

bool ui_band_is_fm_like(uint8_t band)
{
    return band == 0U || band == 4U || band == 5U;
}

const char *ui_band_short_name(uint8_t band)
{
    switch (band) {
    case 0: return "FM";
    case 1: return "LW";
    case 2: return "MW";
    case 3: return "SW";
    case 4: return "OIRT";
    case 5: return "AIR";
    default: return "FM";
    }
}

void ui_band_limits_khz(uint8_t band, uint32_t *min_khz, uint32_t *max_khz)
{
    switch (band) {
    case 0: *min_khz = 65000U;  *max_khz = 108000U; break;
    case 4: *min_khz = 65000U;  *max_khz = 74000U;  break;
    case 5: *min_khz = 108000U; *max_khz = 137000U; break;
    case 1: *min_khz = 144U;    *max_khz = 513U;    break;
    case 2: *min_khz = 520U;    *max_khz = 1720U;   break;
    case 3:
    default:
        *min_khz = 1700U;
        *max_khz = 27000U;
        break;
    }
}

void ui_format_freq_str(uint8_t band, uint32_t freq_khz, char *buf, size_t len)
{
    if (ui_band_is_fm_like(band)) {
        uint32_t mhz = freq_khz / 1000U;
        uint32_t rem = (freq_khz % 1000U) / 10U;
        snprintf(buf, len, "%u.%02u", (unsigned)mhz, (unsigned)rem);
    } else {
        snprintf(buf, len, "%u", (unsigned)freq_khz);
    }
}

int8_t ui_freq_step_digit_index(uint8_t band, const char *freq_str, uint32_t step_khz)
{
    if (freq_str == NULL || freq_str[0] == '\0') {
        return -1;
    }
    size_t len = strlen(freq_str);
    if (len > 15U) {
        return -1;
    }

    if (ui_band_is_fm_like(band)) {
        const char *dot_ptr = strchr(freq_str, '.');
        if (dot_ptr == NULL) {
            return (int8_t)(len - 1U);
        }
        size_t dot = (size_t)(dot_ptr - freq_str);
        if (step_khz <= 10U) {
            return (int8_t)(len - 1U);
        }
        if (step_khz < 1000U) {
            return (dot + 1U < len) ? (int8_t)(dot + 1U) : (int8_t)(len - 1U);
        }
        return (dot > 0U) ? (int8_t)(dot - 1U) : 0;
    }

    // AM / LW / MW / SW integer kHz string
    if (step_khz < 10U) {
        return (int8_t)(len - 1U);
    }
    if (step_khz < 100U) {
        return (len >= 2U) ? (int8_t)(len - 2U) : 0;
    }
    return (len >= 3U) ? (int8_t)(len - 3U) : 0;
}

const char *ui_am_sw_meter_band_name(uint8_t band, uint32_t freq_khz)
{
    if (ui_band_is_fm_like(band)) {
        return NULL;
    }
    if (band == 1U) {
        if (freq_khz >= 148U && freq_khz <= 283U) {
            return "LW Broadcast (148-283 kHz)";
        }
        return "LW Band (144-513 kHz)";
    }
    if (band == 2U) {
        return "MW Broadcast (520-1720 kHz)";
    }

    // Shortwave ITU broadcast & amateur allocations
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
    return "SW Utility / General";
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
    case 0xA0U:
        return "US";
    case 0xA1U:
        return "CA";
    case 0xA2U:
        return "MX";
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

// Parse direct numeric keypad entry into kHz within the active band bounds.
// FM/OIRT/AIR conventions:
//   "98"    -> 98.00 MHz (98000 kHz)
//   "985"   -> 98.50 MHz (98500 kHz)
//   "1039"  -> 103.90 MHz (103900 kHz)
//   "9850"  -> 98.50 MHz (98500 kHz)
//   "10110" -> 101.10 MHz (101100 kHz)
//   "101100"-> 101.10 MHz (101100 kHz)
// AM (LW/MW/SW): direct kHz value (e.g. "1008" -> 1008 kHz).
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
        // Try scaling factors (x1000 MHz, x100 0.1MHz, x10 0.01MHz, x1 kHz)
        // preferring the most natural radio keypad interpretation first.
        uint32_t candidates[4];
        size_t count = 0;
        if (len <= 2U) {
            candidates[count++] = val * 1000U;
        } else if (len == 3U) {
            candidates[count++] = val * 100U;  // e.g. 985 -> 98.5 MHz
            candidates[count++] = val * 1000U; // e.g. 101 -> 101.0 MHz
        } else if (len == 4U) {
            candidates[count++] = val * 100U;  // e.g. 1039 -> 103.9 MHz
            candidates[count++] = val * 10U;   // e.g. 9850 -> 98.50 MHz
        } else if (len == 5U) {
            candidates[count++] = val * 10U;   // e.g. 10110 -> 101.10 MHz
            candidates[count++] = val;         // e.g. 98500 -> 98.50 MHz
        } else {
            candidates[count++] = val;         // e.g. 101100 -> 101.10 MHz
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
    vm->last_activity_ms = now_ms;
    vm->force_redraw = true;
}

ui_input_context_t ui_presenter_input_context(const ui_vm_t *vm)
{
    if (vm == NULL) {
        return UI_INPUT_CTX_MAIN;
    }
    switch (vm->view) {
    case UI_VIEW_PRESETS:  return UI_INPUT_CTX_PRESETS;
    case UI_VIEW_SPECTRUM: return UI_INPUT_CTX_SPECTRUM;
    case UI_VIEW_MENU:     return UI_INPUT_CTX_MENU;
    case UI_VIEW_MAIN:
    default:               return UI_INPUT_CTX_MAIN;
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
    uint32_t min_khz = 0;
    uint32_t max_khz = 0;
    ui_band_limits_khz(band, &min_khz, &max_khz);

    uint32_t step = ui_band_is_fm_like(band)
                    ? ui_storage_fm_step_khz(vm->cfg.fm_step_idx)
                    : ui_storage_am_step_khz(vm->cfg.am_step_idx);

    int64_t next = (int64_t)vm->radio.freq_khz + (int64_t)steps * (int64_t)step;
    if (next < (int64_t)min_khz) {
        next = (int64_t)max_khz;
    } else if (next > (int64_t)max_khz) {
        next = (int64_t)min_khz;
    }

    if (be != NULL && be->tune_freq != NULL && be->tune_freq(be->ctx, band, (uint32_t)next)) {
        vm->radio.freq_khz = (uint32_t)next;
    }
    vm->force_redraw = true;
}

static void handle_menu_confirm(ui_vm_t *vm, const ui_radio_backend_t *be, uint32_t now_ms)
{
    switch ((ui_menu_item_t)vm->menu_cursor) {
    case UI_MENU_VOLUME: {
        int next = (int)vm->radio.volume_pct + 10;
        if (next > 100) next = 0;
        adjust_volume(vm, be, (int16_t)(next - (int)vm->radio.volume_pct), now_ms);
        break;
    }
    case UI_MENU_SEEK_UP:
    case UI_MENU_SEEK_DOWN: {
        bool up = (vm->menu_cursor == UI_MENU_SEEK_UP);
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
        if (be != NULL && be->tune_freq != NULL && be->tune_freq(be->ctx, vm->radio.band, target_khz)) {
            vm->radio.freq_khz = target_khz;
        }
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
        // When not typing digits, Enter acts as Confirm in non-main views.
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
            } else {
                tune_by_steps(vm, be, value);
            }
            break;
        case UI_ACT_VOL_MODE_TOGGLE:
            vm->vol_adjust_mode = !vm->vol_adjust_mode;
            vm->vol_mode_until_ms = now_ms + UI_VOL_MODE_TIMEOUT_MS;
            show_toast(vm, vm->vol_adjust_mode ? "VOL MODE: Turn ENC" : "TUNE MODE", now_ms);
            break;
        case UI_ACT_STEP_NEXT: {
            char msg[24];
            if (ui_band_is_fm_like(vm->radio.band)) {
                vm->cfg.fm_step_idx = (uint8_t)((vm->cfg.fm_step_idx + 1U) % 4U);
                snprintf(msg, sizeof(msg), "Step: %u kHz",
                         (unsigned)ui_storage_fm_step_khz(vm->cfg.fm_step_idx));
            } else {
                vm->cfg.am_step_idx = (uint8_t)((vm->cfg.am_step_idx + 1U) % 4U);
                snprintf(msg, sizeof(msg), "Step: %u kHz",
                         (unsigned)ui_storage_am_step_khz(vm->cfg.am_step_idx));
            }
            if (be != NULL && be->save_cfg != NULL) {
                (void)be->save_cfg(be->ctx, &vm->cfg);
            }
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
            if (be != NULL && be->switch_band != NULL && be->switch_band(be->ctx, s_band_cycle[idx])) {
                vm->radio.band = s_band_cycle[idx];
                char msg[24];
                snprintf(msg, sizeof(msg), "Band: %s", ui_band_short_name(s_band_cycle[idx]));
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
            if (ui_band_is_fm_like(vm->radio.band)) {
                size_t n = sizeof(s_fm_bw_steps) / sizeof(s_fm_bw_steps[0]);
                size_t idx = 0;
                for (size_t i = 0; i < n; i++) {
                    if (s_fm_bw_steps[i] == vm->radio.fm_bw_khz) {
                        idx = (i + 1U) % n;
                        break;
                    }
                }
                uint16_t bw = s_fm_bw_steps[idx];
                if (be != NULL && be->set_bandwidth != NULL && be->set_bandwidth(be->ctx, vm->radio.band, bw)) {
                    vm->radio.fm_bw_khz = bw;
                    char msg[24];
                    if (bw == 0U) snprintf(msg, sizeof(msg), "FM BW: AUTO");
                    else snprintf(msg, sizeof(msg), "FM BW: %u kHz", (unsigned)bw);
                    show_toast(vm, msg, now_ms);
                }
            } else {
                size_t n = sizeof(s_am_bw_steps) / sizeof(s_am_bw_steps[0]);
                size_t idx = 0;
                for (size_t i = 0; i < n; i++) {
                    if (s_am_bw_steps[i] == vm->radio.am_bw_khz) {
                        idx = (i + 1U) % n;
                        break;
                    }
                }
                uint16_t bw = s_am_bw_steps[idx];
                if (be != NULL && be->set_bandwidth != NULL && be->set_bandwidth(be->ctx, vm->radio.band, bw)) {
                    vm->radio.am_bw_khz = bw;
                    char msg[24];
                    snprintf(msg, sizeof(msg), "AM BW: %u kHz", (unsigned)bw);
                    show_toast(vm, msg, now_ms);
                }
            }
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
            vm->view = UI_VIEW_PRESETS;
            vm->force_redraw = true;
            break;
        case UI_ACT_MENU_TOGGLE:
            clear_direct_entry(vm);
            vm->vol_adjust_mode = false;
            vm->view = UI_VIEW_MENU;
            vm->force_redraw = true;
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
                if (be != NULL && be->tune_freq != NULL) {
                    (void)be->tune_freq(be->ctx, slot->band, slot->freq_khz);
                }
                vm->radio.band = slot->band;
                vm->radio.freq_khz = slot->freq_khz;
                vm->view = UI_VIEW_MAIN;
                show_toast(vm, "Preset recalled", now_ms);
            } else {
                show_toast(vm, "Empty slot (hold=save)", now_ms);
            }
            break;
        }
        case UI_ACT_SAVE_PRESET: {
            const char *lbl = vm->radio.rds_has_ps ? vm->radio.rds_ps : ui_band_short_name(vm->radio.band);
            if (be != NULL && be->save_preset != NULL &&
                be->save_preset(be->ctx, vm->preset_cursor, vm->radio.band, vm->radio.freq_khz, lbl)) {
                ui_preset_t *dst = &vm->presets.slots[vm->preset_cursor];
                dst->band = vm->radio.band;
                dst->freq_khz = vm->radio.freq_khz;
                strncpy(dst->label, lbl, UI_PRESET_LABEL_MAX - 1U);
                dst->label[UI_PRESET_LABEL_MAX - 1U] = '\0';
                show_toast(vm, "Preset saved!", now_ms);
            }
            break;
        }
        case UI_ACT_CLEAR_PRESET:
            if (be != NULL && be->clear_preset != NULL && be->clear_preset(be->ctx, vm->preset_cursor)) {
                memset(&vm->presets.slots[vm->preset_cursor], 0, sizeof(vm->presets.slots[vm->preset_cursor]));
                show_toast(vm, "Preset cleared", now_ms);
            }
            break;
        case UI_ACT_VIEW_NEXT:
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
            if (vm->sweep.total_points > 0U) {
                int next = (int)vm->spec_cursor_idx + (int)value * 2;
                if (next < 0) next = 0;
                if (next >= (int)vm->sweep.total_points) next = (int)vm->sweep.total_points - 1;
                vm->spec_cursor_idx = (uint16_t)next;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_RESCAN:
            vm->spec_cursor_idx = 0;
            if (be != NULL && be->sweep_start != NULL) {
                (void)be->sweep_start(be->ctx, vm->radio.band);
            }
            show_toast(vm, "Scanning band...", now_ms);
            break;
        case UI_ACT_CONFIRM:
            if (vm->sweep.total_points > 0U) {
                uint16_t cur = vm->spec_cursor_idx;
                if (cur >= vm->sweep.total_points) {
                    cur = (uint16_t)(vm->sweep.total_points - 1U);
                }
                uint32_t target = vm->sweep.start_khz + (uint32_t)cur * vm->sweep.step_khz;
                if (be != NULL && be->sweep_stop != NULL) {
                    be->sweep_stop(be->ctx, true);
                }
                if (be != NULL && be->tune_freq != NULL) {
                    (void)be->tune_freq(be->ctx, vm->sweep.band, target);
                }
                vm->radio.band = vm->sweep.band;
                vm->radio.freq_khz = target;
                vm->view = UI_VIEW_MAIN;
                vm->force_redraw = true;
            }
            break;
        case UI_ACT_BACK:
        case UI_ACT_VIEW_NEXT:
        case UI_ACT_MENU_TOGGLE:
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

    if (vm->view == UI_VIEW_MENU) {
        switch (act) {
        case UI_ACT_NAV_DELTA: {
            int next = (int)vm->menu_cursor + (int)value;
            while (next < 0) next += (int)UI_MENU_COUNT;
            vm->menu_cursor = (uint8_t)(next % (int)UI_MENU_COUNT);
            vm->force_redraw = true;
            break;
        }
        case UI_ACT_CONFIRM:
            handle_menu_confirm(vm, be, now_ms);
            break;
        case UI_ACT_BACK:
        case UI_ACT_MENU_TOGGLE:
        case UI_ACT_VIEW_NEXT:
            vm->view = UI_VIEW_MAIN;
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

    if (vm->vol_adjust_mode && ui_time_reached(now_ms, vm->vol_mode_until_ms)) {
        vm->vol_adjust_mode = false;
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
        vm->rt_scroll_tick = now_ms;
    }

    // Auto-sleep timeout check
    uint32_t timeout_sec = ui_storage_sleep_timeout_sec(vm->cfg.sleep_timeout_idx);
    if (timeout_sec > 0U && !vm->sleeping) {
        uint32_t elapsed_ms = now_ms - vm->last_activity_ms;
        if (elapsed_ms >= timeout_sec * 1000U) {
            vm->sleeping = true;
            vm->vol_adjust_mode = false;
            clear_direct_entry(vm);
            if (be != NULL && be->display_sleep != NULL) {
                be->display_sleep(be->ctx);
            }
        }
    }
}
