// Host unit tests for Batch 3 P1 RDS protocol stack extensions:
// - Group 15A Long PS (32-byte UTF-8, 0x0D terminator, Standard vs Fast mode)
// - Raw RT control-code preservation (<0D>, <0A>, <0B>)
// - AF Method A & Method B (regional flag, LF/MF 250 escape, 50-entry cap)
// - Group 14A/14B EON linked networks + TA auto-switch & 10 s wrap-safe return
// - Group 0A-15B counters, A/B/C/D block error histograms, and last raw frame cache
#include "rds_decoder.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
} while (0)

static tef_rds_raw_t make_rds(uint16_t a, uint16_t b, uint16_t c, uint16_t d, uint16_t err)
{
    tef_rds_raw_t r;
    r.status = (uint16_t)((1U << 15) | (1U << 9)); // data available + synced
    r.block_a = a;
    r.block_b = b;
    r.block_c = c;
    r.block_d = d;
    r.dec_error = err;
    return r;
}

static int test_long_ps_group_15a(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);

    // Group 15A: type=15, version=0 (A) => (15 << 12) | seg(0..7)
    // Message: "Radio Bavaria FM 103.9\r" (23 bytes -> 6 segments of 4 bytes)
    const char *msg = "Radio Bavaria FM 103.9\r";
    uint8_t padded[32];
    memset(padded, 0, sizeof(padded));
    memcpy(padded, msg, strlen(msg));

    // Standard mode requires 2 matching cycles before committing long_ps.
    for (int pass = 0; pass < 2; pass++) {
        for (uint8_t seg = 0; seg < 6; seg++) {
            uint16_t b = (uint16_t)((15U << 12) | seg);
            uint16_t c = (uint16_t)(((uint16_t)padded[seg * 4] << 8) | padded[seg * 4 + 1]);
            uint16_t d = (uint16_t)(((uint16_t)padded[seg * 4 + 2] << 8) | padded[seg * 4 + 3]);
            tef_rds_raw_t r = make_rds(0xD311U, b, c, d, 0U);
            tuner_rds_decoder_process(&dec, &r);
        }
        tuner_rds_state_t st;
        tuner_rds_decoder_snapshot(&dec, &st);
        if (pass == 0) {
            CHECK(!st.has_long_ps);
        } else {
            CHECK(st.has_long_ps);
            CHECK(strcmp(st.long_ps, "Radio Bavaria FM 103.9") == 0);
        }
    }

    // Fast mode commits on first complete cycle (and supports full 32-byte UTF-8).
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_FAST);
    const char *utf8_msg = "M\xC3\xBCnchen Klassik FM\r";
    memset(padded, 0, sizeof(padded));
    memcpy(padded, utf8_msg, strlen(utf8_msg));
    for (uint8_t seg = 0; seg < 5; seg++) {
        uint16_t b = (uint16_t)((15U << 12) | seg);
        uint16_t c = (uint16_t)(((uint16_t)padded[seg * 4] << 8) | padded[seg * 4 + 1]);
        uint16_t d = (uint16_t)(((uint16_t)padded[seg * 4 + 2] << 8) | padded[seg * 4 + 3]);
        tef_rds_raw_t r = make_rds(0xD312U, b, c, d, 0U);
        tuner_rds_decoder_process(&dec, &r);
    }
    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_long_ps);
    CHECK(strcmp(st.long_ps, "M\xC3\xBCnchen Klassik FM") == 0);

    s_tests_passed++;
    return 0;
}

static int test_raw_rt_control_codes(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);

    // Group 2A with 0x0B (headline break) and 0x0D (end of RT)
    // "News\x0BLive\x0D" -> seg 0: "News", seg 1: "\x0BLiv", seg 2: "e\x0D  "
    tef_rds_raw_t g0 = make_rds(0xC001U, (uint16_t)((2U << 12) | 0U), 0x4E65U, 0x7773U, 0U);
    tef_rds_raw_t g1 = make_rds(0xC001U, (uint16_t)((2U << 12) | 1U), 0x0B4CU, 0x6976U, 0U);
    tef_rds_raw_t g2 = make_rds(0xC001U, (uint16_t)((2U << 12) | 2U), 0x650DU, 0x2020U, 0U);
    tuner_rds_decoder_process(&dec, &g0);
    tuner_rds_decoder_process(&dec, &g1);
    tuner_rds_decoder_process(&dec, &g2);

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_rt);
    CHECK(strcmp(st.rt, "News Live") == 0);
    CHECK(strstr(st.rt_raw, "<0B>") != NULL);
    CHECK(strstr(st.rt_raw, "<0D>") != NULL);
    CHECK(strstr(st.rt_raw, "News<0B>Live<0D>") != NULL);

    s_tests_passed++;
    return 0;
}

static int test_af_method_a_and_b_and_cap50(void)
{
    // 1) Method A with FM frequencies + LF/MF (250 escape)
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_tuned_freq(&dec, 98500U); // code 110

    // Header 224+3=227, AF 88.7 (12), AF 103.9 (164), LF/MF escape 250 + MW 999 kHz (code 69 -> 531 + (69-16)*9 = 1008)
    tef_rds_raw_t a0 = make_rds(0xC001U, 0x0000U, (uint16_t)((227U << 8) | 12U), 0x434EU, 0U);
    tef_rds_raw_t a1 = make_rds(0xC001U, 0x0001U, (uint16_t)((164U << 8) | 250U), 0x5231U, 0U);
    tef_rds_raw_t a2 = make_rds(0xC001U, 0x0002U, (uint16_t)((69U << 8) | 205U), 0x2020U, 0U);
    tuner_rds_decoder_process(&dec, &a0);
    tuner_rds_decoder_process(&dec, &a1);
    tuner_rds_decoder_process(&dec, &a2);

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(!st.af_method_b);
    CHECK(st.af_count == 3U);
    CHECK(st.af_list_khz[0] == 1008U);
    CHECK(st.af_list_khz[1] == 88700U);
    CHECK(st.af_list_khz[2] == 103900U);

    // 2) Method B: pairs containing tuned freq (98.5 MHz = code 110)
    //    Ascending pair (94.1=66, 98.5=110) -> same program (regional=false)
    //    Descending pair (98.5=110, 91.8=43) -> regional variant (regional=true)
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_tuned_freq(&dec, 98500U);
    tef_rds_raw_t b0 = make_rds(0xD3A1U, 0x0000U, (uint16_t)((228U << 8) | 110U), 0x5744U, 0U);
    tef_rds_raw_t b1 = make_rds(0xD3A1U, 0x0001U, (uint16_t)((66U << 8) | 110U), 0x5220U, 0U);  // 94.1 same
    tef_rds_raw_t b2 = make_rds(0xD3A1U, 0x0002U, (uint16_t)((110U << 8) | 43U), 0x3220U, 0U);  // 91.8 regional
    tef_rds_raw_t b3 = make_rds(0xD3A1U, 0x0003U, (uint16_t)((110U << 8) | 117U), 0x2020U, 0U); // 99.2 same (asc)
    tuner_rds_decoder_process(&dec, &b0);
    tuner_rds_decoder_process(&dec, &b1);
    tuner_rds_decoder_process(&dec, &b2);
    tuner_rds_decoder_process(&dec, &b3);

    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.af_method_b);
    CHECK(st.af_count == 3U);
    CHECK(st.af_list_khz[0] == 91800U && st.af_is_regional[0] == true);
    CHECK(st.af_list_khz[1] == 94100U && st.af_is_regional[1] == false);
    CHECK(st.af_list_khz[2] == 99200U && st.af_is_regional[2] == false);

    // 3) Stress capacity cap at TUNER_RDS_AF_MAX (50)
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_tuned_freq(&dec, 87500U);
    for (uint8_t c1 = 1; c1 <= 120; c1 = (uint8_t)(c1 + 2)) {
        tef_rds_raw_t f = make_rds(0x1234U, 0x0000U, (uint16_t)((c1 << 8) | (c1 + 1U)), 0x4142U, 0U);
        tuner_rds_decoder_process(&dec, &f);
    }
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.af_count == TUNER_RDS_AF_MAX);
    // Verify strictly ascending unique order
    for (uint8_t i = 1; i < st.af_count; i++) {
        CHECK(st.af_list_khz[i] > st.af_list_khz[i - 1U]);
    }

    s_tests_passed++;
    return 0;
}

static int test_eon_group_14ab_and_ta_10s_wrap_return(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_tuned_freq(&dec, 98500U);

    // Group 14A: PS for ON PI=0xD302 ("WDR 4   "), mapped freq 94.6 MHz (code 71), PTY=1
    // Variant 0..3: PS chars
    const char *ps = "WDR 4   ";
    for (uint8_t v = 0; v < 4; v++) {
        uint16_t b = (uint16_t)((14U << 12) | (1U << 4) | v); // TP_ON=1, variant=v
        uint16_t c = (uint16_t)(((uint16_t)ps[v * 2] << 8) | (uint8_t)ps[v * 2 + 1]);
        tef_rds_raw_t r = make_rds(0xD3A1U, b, c, 0xD302U, 0U);
        tuner_rds_decoder_process(&dec, &r);
    }
    // Variant 5: mapped FM freq (TN=98.5 -> code 110, ON=94.6 -> code 71)
    tef_rds_raw_t r_map = make_rds(0xD3A1U, (uint16_t)((14U << 12) | (1U << 4) | 5U),
                                   (uint16_t)((110U << 8) | 71U), 0xD302U, 0U);
    tuner_rds_decoder_process(&dec, &r_map);
    // Variant 13: PTY=1 (News), TA_ON=0
    tef_rds_raw_t r_pty = make_rds(0xD3A1U, (uint16_t)((14U << 12) | (1U << 4) | 13U),
                                   (uint16_t)(1U << 11), 0xD302U, 0U);
    tuner_rds_decoder_process(&dec, &r_pty);

    tuner_rds_state_t st;
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.eon_count == 1U);
    CHECK(st.eon[0].pi == 0xD302U);
    CHECK(strcmp(st.eon[0].pi_hex, "D302") == 0);
    CHECK(strcmp(st.eon[0].ps, "WDR 4") == 0);
    CHECK(st.eon[0].mapped_freq_khz == 94600U);
    CHECK(st.eon[0].has_pty && st.eon[0].pty == 1U);
    CHECK(st.eon[0].tp && !st.eon[0].ta);
    CHECK(!st.eon_ta_active);

    // Group 14B: TA_ON=1 (bit 3) + TP_ON=1 (bit 4) for PI=0xD302 triggers EON TA switch!
    tef_rds_raw_t r_14b = make_rds(0xD3A1U, (uint16_t)((14U << 12) | (1U << 11) | (1U << 4) | (1U << 3)),
                                   0x0000U, 0xD302U, 0U);
    tuner_rds_decoder_process(&dec, &r_14b);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.eon[0].ta);
    CHECK(st.eon_ta_active);
    CHECK(st.eon_ta_freq_khz == 94600U);
    CHECK(st.eon_ta_pi == 0xD302U);

    // Verify 32-bit tick wrap-safe EON TA tracker state machine (near UINT32_MAX!)
    tuner_eon_ta_tracker_t tr;
    tuner_eon_ta_init(&tr);
    tuner_eon_ta_set_enabled(&tr, true);

    uint32_t t0 = 0xFFFFF000U; // 4096 ms before wrap
    uint32_t out_khz = 0U;
    tuner_eon_ta_action_t act = tuner_eon_ta_step(&tr, &st, 0U, 98500U, t0, &out_khz);
    CHECK(act == TUNER_EON_TA_ACT_TUNE_TO_TA);
    CHECK(out_khz == 94600U);
    CHECK(tr.state == TUNER_EON_TA_SWITCHED);
    CHECK(tr.origin_freq_khz == 98500U);

    // On the switched TA frequency, TA is still active at t0 + 3000 ms (refreshes timer)
    tuner_rds_state_t ta_st;
    memset(&ta_st, 0, sizeof(ta_st));
    ta_st.has_ta = true;
    ta_st.ta = true;
    act = tuner_eon_ta_step(&tr, &ta_st, 0U, 94600U, t0 + 3000U, &out_khz);
    CHECK(act == TUNER_EON_TA_ACT_NONE);
    CHECK(tuner_eon_ta_remaining_sec(&tr, t0 + 3000U) == 10U);

    // TA drops! Clock wraps across 0xFFFFFFFF -> 0x0000...
    ta_st.ta = false;
    uint32_t t_drop = t0 + 3000U; // last_ta_seen_ms
    // 6 s after drop: still holding, 4 s remaining
    act = tuner_eon_ta_step(&tr, &ta_st, 0U, 94600U, t_drop + 6000U, &out_khz);
    CHECK(act == TUNER_EON_TA_ACT_NONE);
    CHECK(tuner_eon_ta_remaining_sec(&tr, t_drop + 6000U) == 4U);

    // Exactly 10 s after drop: must return to origin 98500 kHz
    act = tuner_eon_ta_step(&tr, &ta_st, 0U, 94600U, t_drop + TUNER_EON_TA_RETURN_TIMEOUT_MS, &out_khz);
    CHECK(act == TUNER_EON_TA_ACT_RETURN_ORIGIN);
    CHECK(out_khz == 98500U);
    CHECK(tr.state == TUNER_EON_TA_IDLE);

    s_tests_passed++;
    return 0;
}

static int test_rds_stats_and_raw_cache(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_decoder_reset(&dec);

    // Block error levels: A=0, B=1, C=2, D=3 => (0<<14)|(1<<12)|(2<<10)|(3<<8) = 0x1B00
    // Feed one 0A group (clean) and one 2A group (with block errors)
    tef_rds_raw_t g0a = make_rds(0xC001U, 0x0000U, 0xE10CU, 0x4142U, 0x0000U);
    tef_rds_raw_t g2a = make_rds(0xC001U, 0x2084U, 0x4865U, 0x6C6FU, 0x1B00U);
    tuner_rds_decoder_process(&dec, &g0a);
    tuner_rds_decoder_process(&dec, &g2a);

    tuner_rds_stats_t stats;
    tuner_rds_decoder_get_stats(&dec, &stats);
    CHECK(stats.total_groups == 2U);
    CHECK(stats.group_counts[0] == 1U); // 0A
    CHECK(stats.group_counts[4] == 1U); // 2A
    CHECK(stats.block_total[0] == 2U && stats.block_err_bins[0][0] == 2U);
    CHECK(stats.block_err_bins[1][0] == 1U && stats.block_err_bins[1][1] == 1U);
    CHECK(stats.block_err_bins[2][0] == 1U && stats.block_err_bins[2][2] == 1U);
    CHECK(stats.block_err_bins[3][0] == 1U && stats.block_err_bins[3][3] == 1U);

    CHECK(stats.last_frame[0].valid && stats.last_frame[0].block_d == 0x4142U);
    CHECK(stats.last_frame[4].valid && stats.last_frame[4].block_c == 0x4865U);
    CHECK(stats.last_frame[4].block_d == 0x6C6FU && stats.last_frame[4].dec_error == 0x1B00U);
    CHECK(!stats.last_frame[30].valid);
    CHECK(strcmp(tuner_rds_group_name(0U), "0A") == 0);
    CHECK(strcmp(tuner_rds_group_name(30U), "15A") == 0);

    s_tests_passed++;
    return 0;
}

static bool is_valid_utf8(const char *s)
{
    const uint8_t *p = (const uint8_t *)s;
    while (*p != 0U) {
        if (*p < 0x80U) {
            p++;
        } else if (*p >= 0xC2U && *p <= 0xDFU) {
            if ((p[1] & 0xC0U) != 0x80U) return false;
            p += 2;
        } else if (*p >= 0xE0U && *p <= 0xEFU) {
            if ((p[1] & 0xC0U) != 0x80U || (p[2] & 0xC0U) != 0x80U) return false;
            if ((*p == 0xE0U && p[1] < 0xA0U) || (*p == 0xEDU && p[1] >= 0xA0U)) return false;
            p += 3;
        } else if (*p >= 0xF0U && *p <= 0xF4U) {
            if ((p[1] & 0xC0U) != 0x80U || (p[2] & 0xC0U) != 0x80U || (p[3] & 0xC0U) != 0x80U) return false;
            if ((*p == 0xF0U && p[1] < 0x90U) || (*p == 0xF4U && p[1] >= 0x90U)) return false;
            p += 4;
        } else {
            return false;
        }
    }
    return true;
}

static void feed_15a_seg(tuner_rds_decoder_t *dec, uint16_t pi, uint8_t seg, const uint8_t buf[32])
{
    uint16_t b = (uint16_t)((15U << 12) | (seg & 0x07U));
    uint16_t c = (uint16_t)(((uint16_t)buf[seg * 4U] << 8) | buf[seg * 4U + 1U]);
    uint16_t d = (uint16_t)(((uint16_t)buf[seg * 4U + 2U] << 8) | buf[seg * 4U + 3U]);
    tef_rds_raw_t r = make_rds(pi, b, c, d, 0U);
    tuner_rds_decoder_process(dec, &r);
}

static int test_long_ps_utf8_truncation_and_out_of_order(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_state_t st;

    // 1) 3-byte UTF-8 character split across 32-byte boundary (bytes 30..31 = 0xE4 0xB8, missing 0xAD)
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_FAST);
    uint8_t buf[32];
    memset(buf, 'A', sizeof(buf));
    buf[30] = 0xE4U; // Lead byte of 3-byte UTF-8 '中' (E4 B8 AD)
    buf[31] = 0xB8U; // Missing 3rd byte -> truncated at 32-byte limit
    for (uint8_t s = 0U; s < 8U; s++) {
        feed_15a_seg(&dec, 0xD321U, s, buf);
    }
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_long_ps);
    CHECK(is_valid_utf8(st.long_ps));
    CHECK(strlen(st.long_ps) == 30U); // Truncated 2-byte prefix stripped cleanly

    // 2) 2-byte UTF-8 character split at byte 31 (0xC3 alone)
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_FAST);
    memset(buf, 'B', sizeof(buf));
    buf[31] = 0xC3U; // Truncated 2-byte sequence
    for (uint8_t s = 0U; s < 8U; s++) {
        feed_15a_seg(&dec, 0xD322U, s, buf);
    }
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_long_ps);
    CHECK(is_valid_utf8(st.long_ps));
    CHECK(strlen(st.long_ps) == 31U);

    // 3) 4-byte UTF-8 character split at bytes 29..31 (F0 9F 93, missing 4th byte)
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_FAST);
    memset(buf, 'C', sizeof(buf));
    buf[29] = 0xF0U;
    buf[30] = 0x9FU;
    buf[31] = 0x93U;
    for (uint8_t s = 0U; s < 8U; s++) {
        feed_15a_seg(&dec, 0xD323U, s, buf);
    }
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_long_ps);
    CHECK(is_valid_utf8(st.long_ps));
    CHECK(strlen(st.long_ps) == 29U);

    // 4) Out-of-order 15A segments with 0x0D in seg=3:
    //    Must NOT commit when seg 3, 0, 2 arrive while seg 1 is still missing!
    tuner_rds_decoder_reset(&dec);
    tuner_rds_decoder_set_mode(&dec, TUNER_RDS_MODE_FAST);
    memset(buf, 0, sizeof(buf));
    memcpy(buf, "Klassik Radio!\r", 15U); // seg 0..3 (CR at byte 14 in seg 3)
    feed_15a_seg(&dec, 0xD324U, 3U, buf);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(!st.has_long_ps);

    feed_15a_seg(&dec, 0xD324U, 0U, buf);
    feed_15a_seg(&dec, 0xD324U, 2U, buf);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(!st.has_long_ps); // seg 1 still missing!

    // Now seg 1 arrives -> all segments 0..3 received -> commits complete string
    feed_15a_seg(&dec, 0xD324U, 1U, buf);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_long_ps);
    CHECK(strcmp(st.long_ps, "Klassik Radio!") == 0);

    s_tests_passed++;
    return 0;
}

static int test_eon_ta_cancel_on_band_switch_and_seek_contract(void)
{
    // 1) State machine: once canceled (e.g. band switch or seek), tracker stays IDLE
    //    and never snaps back to the old origin frequency even after 10s+ across wrap.
    tuner_eon_ta_tracker_t tr;
    tuner_eon_ta_init(&tr);
    tuner_eon_ta_set_enabled(&tr, true);

    tuner_rds_state_t st;
    memset(&st, 0, sizeof(st));
    st.eon_ta_active = true;
    st.eon_ta_freq_khz = 94600U;
    st.eon_ta_pi = 0xD302U;

    uint32_t out_khz = 0U;
    uint32_t t0 = 0xFFFFF800U;
    CHECK(tuner_eon_ta_step(&tr, &st, 0U, 98500U, t0, &out_khz) == TUNER_EON_TA_ACT_TUNE_TO_TA);
    CHECK(tr.state == TUNER_EON_TA_SWITCHED && out_khz == 94600U);

    // User switches band or starts seek -> cancels active EON TA return state
    tuner_eon_ta_cancel(&tr);
    CHECK(tr.state == TUNER_EON_TA_IDLE);
    CHECK(tr.origin_freq_khz == 0U && tr.target_freq_khz == 0U);
    CHECK(tuner_eon_ta_remaining_sec(&tr, t0 + 1000U) == 0U);

    // 15 seconds later across 32-bit wrap with no TA active: must NOT return to 98500 kHz
    tuner_rds_state_t empty_st;
    memset(&empty_st, 0, sizeof(empty_st));
    out_khz = 0U;
    CHECK(tuner_eon_ta_step(&tr, &empty_st, 3U, 9550U, t0 + 15000U, &out_khz) == TUNER_EON_TA_ACT_NONE);
    CHECK(out_khz == 0U && tr.state == TUNER_EON_TA_IDLE);

    // 2) Static source contract check on tuner_controller.c:
    //    - No lockless cross-task s_eon_ta_internal_tune global
    //    - Explicit bool cancel_eon_ta parameter on tune_ext_hz_internal
    //    - switch_to_band_internal, tuner_controller_start_seek, do_seek_fm, do_seek_am all cancel EON TA
    FILE *fp = fopen("components/tuner_frontend/tuner_controller.c", "rb");
    CHECK(fp != NULL);
    CHECK(fseek(fp, 0, SEEK_END) == 0);
    long fsz = ftell(fp);
    CHECK(fsz > 0 && fsz < 1024 * 1024);
    rewind(fp);
    char *src = (char *)malloc((size_t)fsz + 1U);
    CHECK(src != NULL);
    CHECK(fread(src, 1U, (size_t)fsz, fp) == (size_t)fsz);
    src[fsz] = '\0';
    fclose(fp);

    CHECK(strstr(src, "s_eon_ta_internal_tune") == NULL);
    CHECK(strstr(src, "bool cancel_eon_ta") != NULL);

    const char *p_band = strstr(src, "switch_to_band_internal(");
    const char *p_seek_fm = strstr(src, "static void do_seek_fm(");
    const char *p_seek_am = strstr(src, "static void do_seek_am(");
    const char *p_start_seek = strstr(src, "esp_err_t tuner_controller_start_seek(");
    CHECK(p_band != NULL && p_seek_fm != NULL && p_seek_am != NULL && p_start_seek != NULL);

    // Each function must invoke cancel_eon_ta_safe or tuner_eon_ta_cancel inside its own body.
    const char *p_band_end = strstr(p_band, "\n}\n");
    const char *p_sfm_end = strstr(p_seek_fm, "\n}\n");
    const char *p_sam_end = strstr(p_seek_am, "\n}\n");
    const char *p_sstart_end = strstr(p_start_seek, "\n}\n");
    CHECK(p_band_end != NULL && p_sfm_end != NULL && p_sam_end != NULL && p_sstart_end != NULL);

    const char *c1 = strstr(p_band, "cancel_eon_ta_safe()");
    const char *c2 = strstr(p_seek_fm, "cancel_eon_ta_safe()");
    const char *c3 = strstr(p_seek_am, "cancel_eon_ta_safe()");
    const char *c4 = strstr(p_start_seek, "tuner_eon_ta_cancel(&s_eon_ta)");
    CHECK(c1 != NULL && c1 < p_band_end);
    CHECK(c2 != NULL && c2 < p_sfm_end);
    CHECK(c3 != NULL && c3 < p_sam_end);
    CHECK(c4 != NULL && c4 < p_sstart_end);

    free(src);
    s_tests_passed++;
    return 0;
}

static int test_rds_di_oda_rtplus_tmc(void)
{
    tuner_rds_decoder_t dec;
    tuner_rds_state_t st;
    tuner_rds_decoder_reset(&dec);

    // 1) Group 0A Decoder Identification (DI) flags across offsets 0..3:
    //    offset 0: Dynamic PTY = 1 (bit 2 = 1)
    //    offset 1: Compressed  = 0 (bit 2 = 0)
    //    offset 2: Artificial  = 1 (bit 2 = 1)
    //    offset 3: Stereo      = 1 (bit 2 = 1)
    tef_rds_raw_t di0 = make_rds(0xD310U, (uint16_t)(0x0000U | (1U << 2) | 0U), 0xE10CU, 0x4142U, 0U);
    tef_rds_raw_t di1 = make_rds(0xD310U, (uint16_t)(0x0000U | (0U << 2) | 1U), 0xE10CU, 0x4344U, 0U);
    tef_rds_raw_t di2 = make_rds(0xD310U, (uint16_t)(0x0000U | (1U << 2) | 2U), 0xE10CU, 0x4546U, 0U);
    tef_rds_raw_t di3 = make_rds(0xD310U, (uint16_t)(0x0000U | (1U << 2) | 3U), 0xE10CU, 0x4748U, 0U);
    tuner_rds_decoder_process(&dec, &di0);
    tuner_rds_decoder_process(&dec, &di1);
    tuner_rds_decoder_process(&dec, &di2);
    tuner_rds_decoder_process(&dec, &di3);

    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.di_seen_mask == 0x0FU);
    CHECK((st.di_flags & TUNER_RDS_DI_STEREO) != 0U);
    CHECK((st.di_flags & TUNER_RDS_DI_ARTIFICIAL_HEAD) != 0U);
    CHECK((st.di_flags & TUNER_RDS_DI_COMPRESSED) == 0U);
    CHECK((st.di_flags & TUNER_RDS_DI_DYNAMIC_PTY) != 0U);

    // 2) Group 3A ODA announcements:
    //    - AID 0x4BD7 (RT+) on Group 11A (agt = 22)
    //    - AID 0xCD46 (TMC ALERT-C) on Group 8A (agt = 16)
    //    - AID 0x0093 (DAB Cross-Ref) on Group 12A (agt = 24)
    tef_rds_raw_t oda_rtp = make_rds(0xD310U, (uint16_t)((3U << 12) | 22U), 0x0000U, 0x4BD7U, 0U);
    tef_rds_raw_t oda_tmc = make_rds(0xD310U, (uint16_t)((3U << 12) | 16U), 0x0001U, 0xCD46U, 0U);
    tef_rds_raw_t oda_dab = make_rds(0xD310U, (uint16_t)((3U << 12) | 24U), 0x0000U, 0x0093U, 0U);
    // Duplicate RT+ announcement must not create duplicate entry
    tef_rds_raw_t oda_dup = make_rds(0xD310U, (uint16_t)((3U << 12) | 22U), 0x1000U, 0x4BD7U, 0U);
    tuner_rds_decoder_process(&dec, &oda_rtp);
    tuner_rds_decoder_process(&dec, &oda_tmc);
    tuner_rds_decoder_process(&dec, &oda_dab);
    tuner_rds_decoder_process(&dec, &oda_dup);

    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.oda_count == 3U);
    CHECK(st.oda[0].aid == 0x4BD7U && st.oda[0].group_idx == 22U);
    CHECK(st.oda[1].aid == 0xCD46U && st.oda[1].group_idx == 16U);
    CHECK(st.oda[2].aid == 0x0093U && st.oda[2].group_idx == 24U);
    CHECK(strcmp(tuner_rds_oda_name(0x4BD7U), "RT+") == 0);
    CHECK(strcmp(tuner_rds_oda_name(0xCD46U), "TMC (ALERT-C)") == 0);
    CHECK(strcmp(tuner_rds_oda_name(0xFF7FU), "RFT Logo") == 0);
    CHECK(strcmp(tuner_rds_oda_name(0x9999U), "ODA") == 0);
    CHECK(st.has_rtplus && st.rtplus_group == 22U);
    CHECK(st.has_tmc);

    // 3) RT+ Group 11A arriving BEFORE RadioText 2A:
    //    RT will be "Artist: Queen - Bohemian\r"
    //    tag1 = 4 (Artist), start1 = 8, len1 = 4 ("Queen" -> 5 chars = len1+1)
    //    tag2 = 1 (Title),  start2 = 16, len2 = 7 ("Bohemian" -> 8 chars = len2+1)
    uint8_t tag1 = 4U, start1 = 8U, len1 = 4U;
    uint8_t tag2 = 1U, start2 = 16U, len2 = 7U;
    uint16_t b11 = (uint16_t)((11U << 12) | (1U << 4) | (1U << 3) | ((tag1 >> 3) & 0x07U));
    uint16_t c11 = (uint16_t)(((tag1 & 0x07U) << 13) | ((start1 & 0x3FU) << 7) |
                              ((len1 & 0x3FU) << 1) | ((tag2 >> 5) & 0x01U));
    uint16_t d11 = (uint16_t)(((tag2 & 0x1FU) << 11) | ((start2 & 0x3FU) << 5) |
                              (len2 & 0x1FU));
    tef_rds_raw_t rtp_11a = make_rds(0xD310U, b11, c11, d11, 0U);
    tuner_rds_decoder_process(&dec, &rtp_11a);

    // Now feed Group 2A RadioText: "Artist: Queen - Bohemian\r" (25 bytes -> 7 segments)
    const char *rt_msg = "Artist: Queen - Bohemian\r   ";
    for (uint8_t seg = 0; seg < 7; seg++) {
        uint16_t b = (uint16_t)((2U << 12) | seg); // A/B = 0
        uint16_t c = (uint16_t)(((uint16_t)(uint8_t)rt_msg[seg * 4] << 8) | (uint8_t)rt_msg[seg * 4 + 1]);
        uint16_t d = (uint16_t)(((uint16_t)(uint8_t)rt_msg[seg * 4 + 2] << 8) | (uint8_t)rt_msg[seg * 4 + 3]);
        tef_rds_raw_t r2a = make_rds(0xD310U, b, c, d, 0U);
        tuner_rds_decoder_process(&dec, &r2a);
    }

    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_rt && strcmp(st.rt, "Artist: Queen - Bohemian") == 0);
    CHECK(st.rtplus_running && st.rtplus_toggle);
    CHECK(st.rtplus_tag1 == 4U && strcmp(tuner_rds_rtplus_class_name(st.rtplus_tag1), "Artist") == 0);
    CHECK(strcmp(st.rtplus_text1, "Queen") == 0);
    CHECK(st.rtplus_tag2 == 1U && strcmp(tuner_rds_rtplus_class_name(st.rtplus_tag2), "Title") == 0);
    CHECK(strcmp(st.rtplus_text2, "Bohemian") == 0);

    // A/B flag flip on Group 2A must clear stale RT+ texts to prevent cross-song leakage.
    tef_rds_raw_t rt_flip = make_rds(0xD310U, (uint16_t)((2U << 12) | (1U << 4) | 0U), 0x4E65U, 0x7720U, 0U);
    tuner_rds_decoder_process(&dec, &rt_flip);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(!st.has_rt);
    CHECK(st.rtplus_text1[0] == '\0' && st.rtplus_text2[0] == '\0');

    // Out-of-bounds RT+ start/length must never crash or read past rt_buffer.
    uint16_t b_oob = (uint16_t)((11U << 12) | (1U << 3) | ((1U >> 3) & 0x07U));
    uint16_t c_oob = (uint16_t)(((1U & 0x07U) << 13) | (63U << 7) | (63U << 1));
    uint16_t d_oob = (uint16_t)((4U << 11) | (63U << 5) | 31U);
    tef_rds_raw_t rtp_oob = make_rds(0xD310U, b_oob, c_oob, d_oob, 0U);
    tuner_rds_decoder_process(&dec, &rtp_oob);

    // 4) Group 8A TMC: single-group ALERT-C user message (T=0, F=1)
    //    direction=1, extent=3, event=101 (0x065), location=12345 (0x3039)
    uint16_t b8 = (uint16_t)((8U << 12) | (1U << 3) | 2U); // T=0, F=1, dp=2
    uint16_t c8 = (uint16_t)((1U << 14) | (3U << 11) | 101U);
    uint16_t d8 = 12345U;
    tef_rds_raw_t tmc1 = make_rds(0xD310U, b8, c8, d8, 0U);
    // Tuning info 8A (T=1) increments count without overwriting last user message
    tef_rds_raw_t tmc2 = make_rds(0xD310U, (uint16_t)((8U << 12) | (1U << 4)), 0x1234U, 0x5678U, 0U);
    tuner_rds_decoder_process(&dec, &tmc1);
    tuner_rds_decoder_process(&dec, &tmc2);

    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_tmc);
    CHECK(st.tmc_group_count == 2U);
    CHECK(st.tmc_has_msg);
    CHECK(st.tmc_last_event == 101U);
    CHECK(st.tmc_last_location == 12345U);
    CHECK(st.tmc_last_extent == 3U);
    CHECK(st.tmc_last_direction == true);

    // 5) Non-TMC ODA claiming Group 8A must prevent false TMC detection.
    tuner_rds_decoder_reset(&dec);
    tef_rds_raw_t oda_other = make_rds(0xD311U, (uint16_t)((3U << 12) | 16U), 0x0000U, 0x4BD7U, 0U);
    tef_rds_raw_t grp8_non_tmc = make_rds(0xD311U, b8, c8, d8, 0U);
    tuner_rds_decoder_process(&dec, &oda_other);
    tuner_rds_decoder_process(&dec, &grp8_non_tmc);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(!st.has_tmc && st.tmc_group_count == 0U);

    // 6) Group 1A variant 1 sets has_tmc flag and Block D decodes PIN (day=15, hour=21, min=30).
    tuner_rds_decoder_reset(&dec);
    uint16_t pin_d = (uint16_t)((15U << 11) | (21U << 6) | 30U);
    tef_rds_raw_t g1a_tmc = make_rds(0xD312U, (uint16_t)(1U << 12), (uint16_t)(1U << 12), pin_d, 0U);
    tuner_rds_decoder_process(&dec, &g1a_tmc);
    tuner_rds_decoder_snapshot(&dec, &st);
    CHECK(st.has_tmc);
    CHECK(st.has_pin && st.pin_day == 15U && st.pin_hour == 21U && st.pin_min == 30U);

    s_tests_passed++;
    return 0;
}

int main(void)
{
    if (test_long_ps_group_15a() != 0) return 1;
    if (test_raw_rt_control_codes() != 0) return 1;
    if (test_af_method_a_and_b_and_cap50() != 0) return 1;
    if (test_eon_group_14ab_and_ta_10s_wrap_return() != 0) return 1;
    if (test_rds_stats_and_raw_cache() != 0) return 1;
    if (test_long_ps_utf8_truncation_and_out_of_order() != 0) return 1;
    if (test_eon_ta_cancel_on_band_switch_and_seek_contract() != 0) return 1;
    if (test_rds_di_oda_rtplus_tmc() != 0) return 1;

    printf("Batch 3 RDS protocol stack tests: %d passed, 0 failed\n", s_tests_passed);
    return 0;
}
