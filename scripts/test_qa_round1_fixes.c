// Host regression test suite for Round-1 Live QA P0 + P1 fixes.
// Exercises the exact pure-C firmware modules compiled into the target image:
//   - main/xdr_proto_util.c (P0-1 line framer, P1-1 TCP status reason, P1-8 auth backoff)
//   - components/tuner_frontend/tuner_rules.c (P1-2 demod state machine, P1-3 FM auto-BW plan, P1-4 bounds)
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xdr_proto_util.h"
#include "tuner_rules.h"

static int s_pass = 0;
static int s_fail = 0;

#define CHECK(expr)                                                            \
    do {                                                                       \
        if (expr) {                                                            \
            s_pass++;                                                          \
        } else {                                                               \
            s_fail++;                                                          \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);    \
        }                                                                      \
    } while (0)

// P0-1: XDR-TCP >=255B overlong line must never stall recv; must drop until LF
// and continue framing subsequent valid commands, and disconnect on newline-less flood.
static void test_p0_1_xdr_line_framer(void)
{
    xdr_line_framer_t f;
    xdr_line_framer_reset(&f);

    char out[XDR_LINE_FRAMER_CAP];
    memset(out, 0, sizeof(out));

    // Normal command with CRLF: emits READY on CR and collapses trailing LF.
    const char *cmd1 = "T97500\r\n";
    xdr_line_result_t res = XDR_LINE_NONE;
    int ready_count = 0;
    for (size_t i = 0; cmd1[i] != '\0'; i++) {
        res = xdr_line_framer_push(&f, cmd1[i], out, sizeof(out));
        if (res == XDR_LINE_READY) {
            ready_count++;
        }
    }
    CHECK(ready_count == 1);
    CHECK(res == XDR_LINE_NONE);
    CHECK(strcmp(out, "T97500") == 0);

    // Exact maximum valid line: 255 bytes + '\n'
    memset(out, 0, sizeof(out));
    for (size_t i = 0; i < XDR_LINE_FRAMER_CAP - 1U; i++) {
        res = xdr_line_framer_push(&f, 'A', out, sizeof(out));
        CHECK(res == XDR_LINE_NONE);
    }
    res = xdr_line_framer_push(&f, '\n', out, sizeof(out));
    CHECK(res == XDR_LINE_READY);
    CHECK(strlen(out) == XDR_LINE_FRAMER_CAP - 1U);

    // Overlong line: 300 bytes + '\n' must drop cleanly and report OVERFLOW_DROPPED
    memset(out, 0x5A, sizeof(out));
    for (size_t i = 0; i < 300U; i++) {
        res = xdr_line_framer_push(&f, 'B', out, sizeof(out));
        CHECK(res == XDR_LINE_NONE);
    }
    res = xdr_line_framer_push(&f, '\n', out, sizeof(out));
    CHECK(res == XDR_LINE_OVERFLOW_DROPPED);

    // Subsequent normal command must succeed immediately (proves no deadlock/stall)
    const char *cmd2 = "@CAP\n";
    memset(out, 0, sizeof(out));
    for (size_t i = 0; cmd2[i] != '\0'; i++) {
        res = xdr_line_framer_push(&f, cmd2[i], out, sizeof(out));
    }
    CHECK(res == XDR_LINE_READY);
    CHECK(strcmp(out, "@CAP") == 0);

    // Newline-less flood (>4096 bytes after overflow) must trigger safe disconnect
    xdr_line_result_t flood_res = XDR_LINE_NONE;
    for (size_t i = 0; i < XDR_LINE_FRAMER_CAP + XDR_LINE_MAX_DISCARD_BYTES + 16U; i++) {
        flood_res = xdr_line_framer_push(&f, 'X', out, sizeof(out));
        if (flood_res == XDR_LINE_FLOOD_DISCONNECT) {
            break;
        }
    }
    CHECK(flood_res == XDR_LINE_FLOOD_DISCONNECT);
}

// P1-1: Truthful XDR-TCP status reason mapping
static void test_p1_1_tcp_status_reason(void)
{
    CHECK(strcmp(xdr_tcp_status_reason(true, true, true, true), "listening") == 0);
    CHECK(strcmp(xdr_tcp_status_reason(false, false, true, false), "disabled") == 0);
    CHECK(strcmp(xdr_tcp_status_reason(true, false, true, false), "password_not_set") == 0);
    CHECK(strcmp(xdr_tcp_status_reason(true, true, false, false), "wifi_not_ready") == 0);
    CHECK(strcmp(xdr_tcp_status_reason(true, true, true, false), "reboot_required") == 0);
}

// P1-8: Per-IP non-blocking auth backoff with 32-bit tick wrap safety
static void test_p1_8_auth_backoff(void)
{
    xdr_auth_backoff_t b;
    xdr_auth_backoff_reset(&b);

    const uint32_t ip_bad = 0x0A080801U;
    const uint32_t ip_good = 0x0A080802U;

    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_bad, 1000U));
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_good, 1000U));

    // 1st failure -> 2000 ms backoff for ip_bad ONLY; ip_good stays unblocked
    uint32_t d1 = xdr_auth_backoff_record_failure(&b, ip_bad, 1000U);
    CHECK(d1 == 2000U);
    CHECK(xdr_auth_backoff_is_blocked(&b, ip_bad, 1000U));
    CHECK(xdr_auth_backoff_is_blocked(&b, ip_bad, 2999U));
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_bad, 3000U));
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_good, 1000U));

    // 2nd and 3rd failures escalate up to 8000 ms cap
    CHECK(xdr_auth_backoff_record_failure(&b, ip_bad, 3000U) == 4000U);
    CHECK(xdr_auth_backoff_record_failure(&b, ip_bad, 7000U) == 8000U);
    CHECK(xdr_auth_backoff_record_failure(&b, ip_bad, 15000U) == 8000U);

    // Success clears backoff
    xdr_auth_backoff_record_success(&b, ip_bad);
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_bad, 15001U));

    // 32-bit wraparound safety across UINT32_MAX -> 0
    uint32_t near_wrap = 0xFFFFF800U; // 2048 ms before wrap
    CHECK(xdr_auth_backoff_record_failure(&b, ip_bad, near_wrap) == 2000U);
    CHECK(xdr_auth_backoff_is_blocked(&b, ip_bad, near_wrap + 1000U));
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_bad, near_wrap + 2000U));

    uint32_t across_wrap = 0xFFFFFC00U; // 1024 ms before wrap -> deadline wraps to 976
    xdr_auth_backoff_record_success(&b, ip_bad);
    CHECK(xdr_auth_backoff_record_failure(&b, ip_bad, across_wrap) == 2000U);
    CHECK(xdr_auth_backoff_is_blocked(&b, ip_bad, 0xFFFFFFFFU));
    CHECK(xdr_auth_backoff_is_blocked(&b, ip_bad, 500U));
    CHECK(!xdr_auth_backoff_is_blocked(&b, ip_bad, 1000U));

    // Table eviction with >8 distinct peers never crashes or corrupts memory
    for (uint32_t i = 0; i < 20U; i++) {
        CHECK(xdr_auth_backoff_record_failure(&b, 0xC0A80100U + i, 50000U + i * 10U) == 2000U);
    }
    CHECK(xdr_auth_backoff_is_blocked(&b, 0xC0A80100U + 19U, 50500U));
}

// P1-2: FM -> NFM must reject (never hijack to AIR), AIR -> WFM must return to FM
static void test_p1_2_demod_state_machine(void)
{
    uint32_t saved[TUNER_RULE_BAND_COUNT] = {
        97500000U,   // FM
        243000U,     // LW
        999000U,     // MW
        7050000U,    // SW
        73950000U,   // OIRT
        120000000U,  // AIR
    };
    uint32_t target_hz = 0;

    // FM 97.5 MHz -> NFM must be rejected
    CHECK(!tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_FM, 97500000U,
                                           TUNER_RULE_DEMOD_NFM, saved, &target_hz));
    // OIRT 73.95 MHz -> NFM must be rejected
    CHECK(!tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_OIRT, 73950000U,
                                           TUNER_RULE_DEMOD_NFM, saved, &target_hz));
    // FM -> USB/LSB/CW/SAM must be rejected
    CHECK(!tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_FM, 97500000U,
                                           TUNER_RULE_DEMOD_USB, saved, &target_hz));
    CHECK(!tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_FM, 97500000U,
                                           TUNER_RULE_DEMOD_SAM, saved, &target_hz));

    // AIR 118 MHz -> NFM stays on AIR 118 MHz
    CHECK(tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_AIR, 118000000U,
                                          TUNER_RULE_DEMOD_NFM, saved, &target_hz));
    CHECK(target_hz == 118000000U);
    CHECK(tuner_rule_infer_band(target_hz, TUNER_RULE_DEMOD_NFM) == TUNER_RULE_BAND_AIR);

    // AIR 118 MHz -> WFM MUST restore remembered FM 97.5 MHz and band FM (never AIR + WFM)
    CHECK(tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_AIR, 118000000U,
                                          TUNER_RULE_DEMOD_WFM, saved, &target_hz));
    CHECK(target_hz == 97500000U);
    CHECK(tuner_rule_infer_band(target_hz, TUNER_RULE_DEMOD_WFM) == TUNER_RULE_BAND_FM);

    // AIR 120 MHz -> USB must be rejected
    CHECK(!tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_AIR, 120000000U,
                                           TUNER_RULE_DEMOD_USB, saved, &target_hz));

    // MW 999 kHz -> USB/SAM/NFM all stay on MW 999 kHz
    CHECK(tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_MW, 999000U,
                                          TUNER_RULE_DEMOD_USB, saved, &target_hz));
    CHECK(target_hz == 999000U);
    CHECK(tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_MW, 999000U,
                                          TUNER_RULE_DEMOD_SAM, saved, &target_hz));
    CHECK(target_hz == 999000U);
    CHECK(tuner_rule_resolve_demod_switch(TUNER_RULE_BAND_MW, 999000U,
                                          TUNER_RULE_DEMOD_NFM, saved, &target_hz));
    CHECK(target_hz == 999000U);

    // WFM is allowed across full unlocked FM/VHF/UHF range (46..327.1 MHz)
    CHECK(tuner_rule_ext_freq_in_range(118000000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_infer_band(118000000U, TUNER_RULE_DEMOD_WFM) == TUNER_RULE_BAND_FM);
}

// P1-3: FM auto-BW restore plan after custom BW exit / AM sweep
static void test_p1_3_fm_auto_bw_restore(void)
{
    // Exiting custom BW (0) with auto legacy BW (0) -> AUTO with wide-prime flag
    tuner_fm_bw_plan_t p = tuner_rule_plan_fm_bw_restore(0U, 0U);
    CHECK(p.action == TUNER_FM_BW_ACTION_AUTO);
    CHECK(p.bw_khz == 0U);
    CHECK(p.prime_wide_before_auto == true);

    // Active custom narrow filter 48 kHz -> CUSTOM 48
    p = tuner_rule_plan_fm_bw_restore(48U, 0U);
    CHECK(p.action == TUNER_FM_BW_ACTION_CUSTOM);
    CHECK(p.bw_khz == 48U);

    // Valid fixed legacy BW 168 kHz with custom=0 -> FIXED 168
    p = tuner_rule_plan_fm_bw_restore(0U, 168U);
    CHECK(p.action == TUNER_FM_BW_ACTION_FIXED);
    CHECK(p.bw_khz == 168U);

    // Corrupt/invalid legacy BW (e.g. stale 10 or 999 from old NVS) -> falls back to AUTO
    p = tuner_rule_plan_fm_bw_restore(0U, 999U);
    CHECK(p.action == TUNER_FM_BW_ACTION_AUTO);
    CHECK(p.prime_wide_before_auto == true);

    p = tuner_rule_plan_fm_bw_restore(0U, 10U);
    CHECK(p.action == TUNER_FM_BW_ACTION_AUTO);
    CHECK(p.prime_wide_before_auto == true);
}

// P1-4: Unlocked full-range frequency & strict bandwidth boundary validation
static void test_p1_4_strict_bounds(void)
{
    // Out-of-range frequencies outside unlocked spec bounds
    CHECK(!tuner_rule_ext_freq_in_range(0U, TUNER_RULE_DEMOD_WFM));
    CHECK(!tuner_rule_ext_freq_in_range(45999000U, TUNER_RULE_DEMOD_WFM));
    CHECK(!tuner_rule_ext_freq_in_range(327101000U, TUNER_RULE_DEMOD_WFM));
    CHECK(!tuner_rule_ext_freq_in_range(327101000U, TUNER_RULE_DEMOD_AM));
    CHECK(!tuner_rule_ext_freq_in_range(327101000U, TUNER_RULE_DEMOD_NFM));
    CHECK(!tuner_rule_ext_freq_in_range(4999U, TUNER_RULE_DEMOD_AM));
    CHECK(!tuner_rule_ext_freq_in_range(32767000U, TUNER_RULE_DEMOD_USB));
    CHECK(!tuner_rule_ext_freq_in_range(40000000U, TUNER_RULE_DEMOD_AM));

    // Valid frequencies across full unlocked bands (including rated 64 MHz FM floor)
    CHECK(tuner_rule_ext_freq_in_range(46000000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_ext_freq_in_range(64000000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_ext_freq_in_range(97500000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_ext_freq_in_range(108000000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_ext_freq_in_range(327100000U, TUNER_RULE_DEMOD_WFM));
    CHECK(tuner_rule_ext_freq_in_range(108000000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(118000000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(137000000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(327100000U, TUNER_RULE_DEMOD_NFM));
    CHECK(tuner_rule_ext_freq_in_range(5000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(144000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(999000U, TUNER_RULE_DEMOD_AM));
    CHECK(tuner_rule_ext_freq_in_range(32766000U, TUNER_RULE_DEMOD_USB));

    // /api/tuner-settings band kHz bounds
    CHECK(!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 45999U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 46000U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 64000U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 97500U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 108000U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 327100U));
    CHECK(!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_FM, 327101U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_LW, 5U));
    CHECK(!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_LW, 4U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_LW, 519U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_MW, 520U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_MW, 999U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_MW, 1710U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_SW, 1711U));
    CHECK(tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_SW, 32766U));
    CHECK(!tuner_rule_band_freq_khz_valid(TUNER_RULE_BAND_SW, 32767U));

    // Strict FM / AM bandwidth allowlists
    CHECK(tuner_rule_fm_bw_khz_valid(0U));
    CHECK(tuner_rule_fm_bw_khz_valid(56U));
    CHECK(tuner_rule_fm_bw_khz_valid(168U));
    CHECK(tuner_rule_fm_bw_khz_valid(236U));
    CHECK(tuner_rule_fm_bw_khz_valid(311U));
    CHECK(!tuner_rule_fm_bw_khz_valid(10U));
    CHECK(!tuner_rule_fm_bw_khz_valid(100U));
    CHECK(!tuner_rule_fm_bw_khz_valid(999U));

    CHECK(tuner_rule_am_bw_khz_valid(3U));
    CHECK(tuner_rule_am_bw_khz_valid(4U));
    CHECK(tuner_rule_am_bw_khz_valid(6U));
    CHECK(tuner_rule_am_bw_khz_valid(8U));
    CHECK(!tuner_rule_am_bw_khz_valid(0U));
    CHECK(!tuner_rule_am_bw_khz_valid(5U));
    CHECK(!tuner_rule_am_bw_khz_valid(999U));
}

// P2-E: Polar stereo eligibility (V102 OIRT <= 74 MHz vs V205 full WFM FM/OIRT)
static void test_p2_e_polar_allowed(void)
{
    // V102: allowed on WFM OIRT/FM at <= 74 MHz, disallowed above 74 MHz
    CHECK(tuner_rule_polar_allowed(true, true, 74000U,
                                   TUNER_RULE_BAND_OIRT, TUNER_RULE_DEMOD_WFM, 70000000U));
    CHECK(tuner_rule_polar_allowed(true, true, 74000U,
                                   TUNER_RULE_BAND_OIRT, TUNER_RULE_DEMOD_WFM, 74000000U));
    CHECK(!tuner_rule_polar_allowed(true, true, 74000U,
                                    TUNER_RULE_BAND_FM, TUNER_RULE_DEMOD_WFM, 74001000U));
    CHECK(!tuner_rule_polar_allowed(true, true, 74000U,
                                    TUNER_RULE_BAND_FM, TUNER_RULE_DEMOD_WFM, 97500000U));
    // V205: allowed across WFM FM/OIRT
    CHECK(tuner_rule_polar_allowed(true, false, 108000U,
                                   TUNER_RULE_BAND_FM, TUNER_RULE_DEMOD_WFM, 97500000U));
    // Disallowed when unsupported, non-WFM, or non-FM/OIRT band
    CHECK(!tuner_rule_polar_allowed(false, false, 108000U,
                                    TUNER_RULE_BAND_FM, TUNER_RULE_DEMOD_WFM, 70000000U));
    CHECK(!tuner_rule_polar_allowed(true, false, 108000U,
                                    TUNER_RULE_BAND_FM, TUNER_RULE_DEMOD_AM, 70000000U));
    CHECK(!tuner_rule_polar_allowed(true, false, 108000U,
                                    TUNER_RULE_BAND_AIR, TUNER_RULE_DEMOD_WFM, 118000000U));
    CHECK(!tuner_rule_polar_allowed(true, false, 108000U,
                                    TUNER_RULE_BAND_MW, TUNER_RULE_DEMOD_WFM, 999000U));
}

// FMDX P1: H 自动静噪三因子判据与 32-bit 毫秒截止时间回绕安全
static void test_fmdx_autosquelch_and_deadline(void)
{
    CHECK(tuner_rule_autosquelch_open(true, 299U, 229U, -99));
    CHECK(tuner_rule_autosquelch_open(true, 0U, 0U, 0));
    CHECK(!tuner_rule_autosquelch_open(true, 300U, 100U, 0));
    CHECK(!tuner_rule_autosquelch_open(true, 100U, 230U, 0));
    CHECK(!tuner_rule_autosquelch_open(true, 100U, 100U, -100));
    CHECK(!tuner_rule_autosquelch_open(true, 100U, 100U, 100));

    CHECK(tuner_rule_autosquelch_open(false, 299U, 999U, -1));
    CHECK(!tuner_rule_autosquelch_open(false, 300U, 0U, 0));
    CHECK(!tuner_rule_autosquelch_open(false, 100U, 0U, -2));
    CHECK(!tuner_rule_autosquelch_open(false, 100U, 0U, 2));

    CHECK(tuner_rule_deadline_reached(1250U, 1250U));
    CHECK(tuner_rule_deadline_reached(1251U, 1250U));
    CHECK(!tuner_rule_deadline_reached(1249U, 1250U));
    CHECK(tuner_rule_deadline_reached(0U, 0xFFFFFF00U));
    CHECK(!tuner_rule_deadline_reached(0xFFFFFEFFU, 0U));
}

int main(void)
{
    test_p0_1_xdr_line_framer();
    test_p1_1_tcp_status_reason();
    test_p1_8_auth_backoff();
    test_p1_2_demod_state_machine();
    test_p1_3_fm_auto_bw_restore();
    test_p1_4_strict_bounds();
    test_p2_e_polar_allowed();
    test_fmdx_autosquelch_and_deadline();

    printf("test_qa_round1_fixes: %d passed, %d failed\n", s_pass, s_fail);
    return s_fail == 0 ? 0 : 1;
}
