#include "xdr_proto_util.h"
#include "net_audio_guard.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

bool xdr_parse_strict_i32(const char *s, bool allow_neg,
                          int32_t min_val, int32_t max_val, int32_t *out)
{
    if (s == NULL || s[0] == '\0' || out == NULL) {
        return false;
    }

    size_t i = 0;
    bool neg = false;
    if (s[0] == '-') {
        if (!allow_neg || s[1] == '\0') {
            return false;
        }
        neg = true;
        i = 1;
    }

    int64_t acc = 0;
    for (; s[i] != '\0'; i++) {
        char ch = s[i];
        if (ch < '0' || ch > '9') {
            return false;
        }
        acc = acc * 10LL + (int64_t)(ch - '0');
        if (acc > 2147483648LL) {
            return false;
        }
    }

    int64_t val = neg ? -acc : acc;
    if (val < (int64_t)min_val || val > (int64_t)max_val) {
        return false;
    }
    *out = (int32_t)val;
    return true;
}

uint8_t xdr_ext_required_perm(const char *cmd, bool has_arg)
{
    if (cmd == NULL || cmd[0] != '@') {
        return 0U;
    }
    if (strcasecmp(cmd, "@CAP") == 0 || strcasecmp(cmd, "@INFO") == 0) {
        return XDR_PERM_READ;
    }
    if (strcasecmp(cmd, "@OPT") == 0) {
        return has_arg ? XDR_PERM_TUNER_WRITE : XDR_PERM_READ;
    }
    if (strcasecmp(cmd, "@SYS") == 0 || strcasecmp(cmd, "@DIAG") == 0) {
        return XDR_PERM_LOCAL_ADMIN;
    }
    if (strcasecmp(cmd, "@SIG") == 0 ||
        strcasecmp(cmd, "@MODE") == 0 ||
        strcasecmp(cmd, "@BAND") == 0 ||
        strcasecmp(cmd, "@TUNE") == 0 ||
        strcasecmp(cmd, "@BW") == 0) {
        return XDR_PERM_TUNER_WRITE;
    }
    return 0U;
}

uint8_t xdr_std_required_perm(char cmd)
{
    if (cmd == 'x' || cmd == 'X') {
        return XDR_PERM_READ;
    }
    return XDR_PERM_TUNER_WRITE;
}

static bool append_pipe_item(char *dst, size_t dst_size, size_t *pos, const char *item)
{
    if (item == NULL || item[0] == '\0') {
        return true;
    }
    size_t item_len = strlen(item);
    size_t need = (*pos > 0U ? 1U : 0U) + item_len + 1U;
    if (*pos + need > dst_size) {
        return false;
    }
    if (*pos > 0U) {
        dst[(*pos)++] = '|';
    }
    memcpy(dst + *pos, item, item_len);
    *pos += item_len;
    dst[*pos] = '\0';
    return true;
}

static bool format_checked_line(char dst[XDR_CAP_LINE_MAX], int len)
{
    if (len <= 0 || len >= (int)XDR_CAP_LINE_MAX) {
        return false;
    }
    return dst[len - 1] == '\n';
}

bool xdr_cap_format_lines(const xdr_cap_snapshot_t *cap,
                          char out_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX])
{
    if (cap == NULL || out_lines == NULL) {
        return false;
    }

    const char *fw = (cap->fw_version && cap->fw_version[0]) ? cap->fw_version : "0.0.0";
    const char *board = (cap->board_id && cap->board_id[0]) ? cap->board_id : "unknown";
    const char *chip = (cap->chip_model && cap->chip_model[0]) ? cap->chip_model : "TEF6686";
    const char *rtc = (cap->rtc_chip && cap->rtc_chip[0] && strcasecmp(cap->rtc_chip, "None") != 0)
                      ? cap->rtc_chip
                      : "none";

    // Line 0: protocol header + hardware identity
    char patch_buf[12];
    if (cap->patch_version == 0U) {
        snprintf(patch_buf, sizeof(patch_buf), "auto");
    } else {
        snprintf(patch_buf, sizeof(patch_buf), "%u", (unsigned)cap->patch_version);
    }
    int n0 = snprintf(out_lines[0], XDR_CAP_LINE_MAX,
                      "@CAP,proto=%u,fw=%s,board=%s,chip=%s,patch=%s,rtc=%s\n",
                      (unsigned)XDR_CAP_PROTO_VERSION,
                      fw,
                      board,
                      chip,
                      patch_buf,
                      rtc);
    if (!format_checked_line(out_lines[0], n0)) {
        return false;
    }

    // Line 1: RX bands, demod modes, features, filter counts
    char bands[48] = {0};
    size_t bpos = 0;
    (void)append_pipe_item(bands, sizeof(bands), &bpos, "fm");
    (void)append_pipe_item(bands, sizeof(bands), &bpos, "lw");
    (void)append_pipe_item(bands, sizeof(bands), &bpos, "mw");
    (void)append_pipe_item(bands, sizeof(bands), &bpos, "sw");
    if (cap->has_oirt) (void)append_pipe_item(bands, sizeof(bands), &bpos, "oirt");
    if (cap->has_air)  (void)append_pipe_item(bands, sizeof(bands), &bpos, "air");

    char demod[64] = {0};
    size_t dpos = 0;
    (void)append_pipe_item(demod, sizeof(demod), &dpos, "wfm");
    if (cap->has_nfm) (void)append_pipe_item(demod, sizeof(demod), &dpos, "nfm");
    (void)append_pipe_item(demod, sizeof(demod), &dpos, "am");
    if (cap->has_sam) (void)append_pipe_item(demod, sizeof(demod), &dpos, "sam");
    if (cap->has_ssb) {
        (void)append_pipe_item(demod, sizeof(demod), &dpos, "usb");
        (void)append_pipe_item(demod, sizeof(demod), &dpos, "lsb");
        (void)append_pipe_item(demod, sizeof(demod), &dpos, "cw");
        (void)append_pipe_item(demod, sizeof(demod), &dpos, "rtty");
        (void)append_pipe_item(demod, sizeof(demod), &dpos, "psk");
    }

    char feat[64] = {0};
    size_t fpos = 0;
    if (cap->has_fmsi) {
        (void)append_pipe_item(feat, sizeof(feat), &fpos,
                               cap->fmsi_unlocked ? "fmsi_unlocked" : "fmsi_locked");
    }
    if (cap->has_mpx_spectrum) (void)append_pipe_item(feat, sizeof(feat), &fpos, "mpx");
    if (cap->has_band_sweep)   (void)append_pipe_item(feat, sizeof(feat), &fpos, "sweep");
    if (cap->has_polar)        (void)append_pipe_item(feat, sizeof(feat), &fpos, "polar");
    if (cap->has_decoder)      (void)append_pipe_item(feat, sizeof(feat), &fpos, "dec");
    if (cap->has_ssb)          (void)append_pipe_item(feat, sizeof(feat), &fpos, "cw_narrow");
    if (fpos == 0U) {
        (void)append_pipe_item(feat, sizeof(feat), &fpos, "none");
    }

    int n1 = snprintf(out_lines[1], XDR_CAP_LINE_MAX,
                      "@CAP,rx,bands=%s,demod=%s,am_flt=%u,fm_flt=%u,feat=%s\n",
                      bands,
                      demod,
                      (unsigned)cap->am_filter_count,
                      (unsigned)cap->fm_filter_custom_count,
                      feat);
    if (!format_checked_line(out_lines[1], n1)) {
        return false;
    }

    // Line 2: Baseband & I2S signal capabilities
    char paths[32] = {0};
    size_t ppos = 0;
    (void)append_pipe_item(paths, sizeof(paths), &ppos, "af");
    (void)append_pipe_item(paths, sizeof(paths), &ppos, "disc");
    if (cap->iq_lowif12) {
        (void)append_pipe_item(paths, sizeof(paths), &ppos, "if");
    }
    if (cap->iq_zero_if || cap->iq_stereo_offset) {
        (void)append_pipe_item(paths, sizeof(paths), &ppos, "iq");
    }

    char iq_modes[48] = {0};
    size_t qpos = 0;
    if (cap->iq_zero_if) {
        (void)append_pipe_item(iq_modes, sizeof(iq_modes), &qpos, "zero_if");
    }
    if (cap->iq_stereo_offset) {
        (void)append_pipe_item(iq_modes, sizeof(iq_modes), &qpos, "offset6");
        (void)append_pipe_item(iq_modes, sizeof(iq_modes), &qpos, "offset8");
        (void)append_pipe_item(iq_modes, sizeof(iq_modes), &qpos, "offset12");
    }

    const char *sig_bw = (cap->sig_bw && cap->sig_bw[0])
                         ? cap->sig_bw
                         : ((cap->iq_lowif12 || cap->iq_stereo_offset || cap->iq_zero_if)
                            ? "12|17" : "0");
    uint32_t fs = cap->sample_rate_hz ? cap->sample_rate_hz : 48000U;

    int n2 = snprintf(out_lines[2], XDR_CAP_LINE_MAX,
                      "@CAP,sig,i2s=%d,fs=%" PRIu32 ",paths=%s,"
                      "disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,"
                      "iq_modes=%s,sig_bw=%s,iq_draft=%d\n",
                      cap->has_i2s ? 1 : 0,
                      fs,
                      paths,
                      iq_modes,
                      sig_bw,
                      cap->iq_draft_q ? 1 : 0);
    if (!format_checked_line(out_lines[2], n2)) {
        return false;
    }

    // Line 3: Network companion audio endpoints
    const char *audio_http = (cap->has_i2s && cap->audio_http) ? cap->audio_http : "";
    const char *audio_ws = (cap->has_i2s && cap->audio_ws) ? cap->audio_ws : "";
    uint16_t http_port = cap->http_port;
    uint16_t rtsp_port = cap->has_i2s ? cap->rtsp_port : 0U;
    int rtp_push = (cap->has_i2s && cap->rtp_push) ? 1 : 0;
    uint16_t rtp_port = cap->rtp_port ? cap->rtp_port : 5004U;
    const char *rtp_fmt = (cap->rtp_fmt && cap->rtp_fmt[0]) ? cap->rtp_fmt : "l16_48k_2ch";

    int n3 = snprintf(out_lines[3], XDR_CAP_LINE_MAX,
                      "@CAP,net,http_port=%u,audio_http=%s,audio_ws=%s,"
                      "rtsp_port=%u,rtp_push=%d,rtp_port=%u,rtp_fmt=%s\n",
                      (unsigned)http_port,
                      audio_http,
                      audio_ws,
                      (unsigned)rtsp_port,
                      rtp_push,
                      (unsigned)rtp_port,
                      rtp_fmt);
    if (!format_checked_line(out_lines[3], n3)) {
        return false;
    }

    // Line 4: Explicit terminator for multi-line incremental merge
    int n4 = snprintf(out_lines[4], XDR_CAP_LINE_MAX, "@CAP,END\n");
    if (!format_checked_line(out_lines[4], n4)) {
        return false;
    }

    return true;
}

uint32_t xdr_disc_profile_bw_hz(const char *profile_name)
{
    if (profile_name == NULL) {
        return 0U;
    }
    if (strcasecmp(profile_name, "nfm12") == 0) return 12000U;
    if (strcasecmp(profile_name, "nfm17") == 0) return 17000U;
    if (strcasecmp(profile_name, "fm28") == 0)  return 28000U;
    if (strcasecmp(profile_name, "fm32") == 0)  return 32000U;
    if (strcasecmp(profile_name, "fm36") == 0)  return 36000U;
    if (strcasecmp(profile_name, "fm42") == 0)  return 42000U;
    if (strcasecmp(profile_name, "fm48") == 0)  return 48000U;
    return 0U;
}

static inline uint8_t ct_ascii_tolower(uint8_t c)
{
    uint8_t is_upper = (uint8_t)((c >= (uint8_t)'A') & (c <= (uint8_t)'Z'));
    return (uint8_t)(c | (uint8_t)(is_upper << 5));
}

bool xdr_ct_hex_equal_40(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    // Volatile accumulator + branchless active mask prevents -O2/-Os from
    // folding this into an early-exit comparison.
    volatile uint8_t diff = 0U;
    uint8_t a_active = 0xFFU;
    uint8_t b_active = 0xFFU;
    for (size_t i = 0; i < 40U; i++) {
        uint8_t ca = a_active ? (uint8_t)a[i] : 0U;
        uint8_t cb = b_active ? (uint8_t)b[i] : 0U;
        uint8_t a_zero = (uint8_t)(ca == 0U);
        uint8_t b_zero = (uint8_t)(cb == 0U);
        a_active &= (uint8_t)(a_zero - 1U);
        b_active &= (uint8_t)(b_zero - 1U);
        diff = (uint8_t)(diff | a_zero | b_zero |
                         (uint8_t)(ct_ascii_tolower(ca) ^ ct_ascii_tolower(cb)));
    }
    uint8_t a_tail = a_active ? (uint8_t)(a[40] != '\0') : 1U;
    uint8_t b_tail = b_active ? (uint8_t)(b[40] != '\0') : 1U;
    diff = (uint8_t)(diff | a_tail | b_tail);
    return diff == 0U;
}

bool xdr_ipv4_dest_is_allowed(uint32_t ipv4_host_order)
{
    return net_audio_ipv4_dest_is_allowed(ipv4_host_order);
}

void xdr_line_framer_reset(xdr_line_framer_t *f)
{
    if (f == NULL) {
        return;
    }
    bool keep_drop = f->keep_dropping_on_flood;
    memset(f, 0, sizeof(*f));
    f->keep_dropping_on_flood = keep_drop;
}

xdr_line_result_t xdr_line_framer_push(xdr_line_framer_t *f, char byte,
                                       char *out_line, size_t out_cap)
{
    if (f == NULL) {
        return XDR_LINE_NONE;
    }

    // Collapse CRLF into a single terminator so blank-line cancel fires once.
    if (byte == '\n' && f->last_was_cr) {
        f->last_was_cr = false;
        return XDR_LINE_NONE;
    }

    if (f->dropping_until_nl) {
        if (byte == '\r' || byte == '\n') {
            f->last_was_cr = (byte == '\r');
            f->dropping_until_nl = false;
            f->len = 0U;
            f->discarded_bytes = 0U;
            return XDR_LINE_OVERFLOW_DROPPED;
        }
        f->last_was_cr = false;
        f->discarded_bytes++;
        if (f->discarded_bytes >= XDR_LINE_MAX_DISCARD_BYTES) {
            if (f->keep_dropping_on_flood) {
                // Non-disconnect transports (USB/BLE) must keep draining until
                // the real EOL so overlong tails can never execute as commands.
                f->discarded_bytes = 0U;
                return XDR_LINE_NONE;
            }
            f->dropping_until_nl = false;
            f->len = 0U;
            f->discarded_bytes = 0U;
            return XDR_LINE_FLOOD_DISCONNECT;
        }
        return XDR_LINE_NONE;
    }

    if (byte == '\r' || byte == '\n') {
        f->last_was_cr = (byte == '\r');
        size_t end = f->len;
        while (end > 0U && (f->buf[end - 1U] == '\r' || f->buf[end - 1U] == '\n')) {
            end--;
        }
        f->len = 0U;
        if (end == 0U) {
            if (out_line != NULL && out_cap > 0U) {
                out_line[0] = '\0';
            }
            return XDR_LINE_EMPTY;
        }
        if (out_line != NULL && out_cap > 0U) {
            size_t copy_len = end < (out_cap - 1U) ? end : (out_cap - 1U);
            memcpy(out_line, f->buf, copy_len);
            out_line[copy_len] = '\0';
        }
        return XDR_LINE_READY;
    }

    f->last_was_cr = false;

    // Reserve 1 byte for NUL terminator; overflow transitions to drop-until-EOL
    // rather than stalling recv() or executing a silently truncated command.
    if (f->len >= (XDR_LINE_FRAMER_CAP - 1U)) {
        f->dropping_until_nl = true;
        f->len = 0U;
        f->discarded_bytes = 1U;
        return XDR_LINE_NONE;
    }

    f->buf[f->len++] = byte;
    return XDR_LINE_NONE;
}

void xdr_auth_backoff_reset(xdr_auth_backoff_t *b)
{
    if (b == NULL) {
        return;
    }
    memset(b, 0, sizeof(*b));
}

bool xdr_auth_backoff_is_blocked(const xdr_auth_backoff_t *b,
                                 uint32_t peer_ipv4, uint32_t now_ms)
{
    if (b == NULL) {
        return false;
    }
    for (size_t i = 0U; i < XDR_AUTH_BACKOFF_SLOTS; i++) {
        const xdr_auth_backoff_slot_t *s = &b->slots[i];
        if (!s->in_use || s->peer_ipv4 != peer_ipv4) {
            continue;
        }
        return (int32_t)(now_ms - s->blocked_until_ms) < 0;
    }
    return false;
}

uint32_t xdr_auth_backoff_record_failure(xdr_auth_backoff_t *b,
                                         uint32_t peer_ipv4, uint32_t now_ms)
{
    if (b == NULL) {
        return 0U;
    }

    size_t target = XDR_AUTH_BACKOFF_SLOTS;
    size_t free_idx = XDR_AUTH_BACKOFF_SLOTS;
    size_t expired_idx = XDR_AUTH_BACKOFF_SLOTS;
    size_t oldest_idx = 0U;

    for (size_t i = 0U; i < XDR_AUTH_BACKOFF_SLOTS; i++) {
        const xdr_auth_backoff_slot_t *s = &b->slots[i];
        if (s->in_use && s->peer_ipv4 == peer_ipv4) {
            target = i;
            break;
        }
        if (!s->in_use && free_idx == XDR_AUTH_BACKOFF_SLOTS) {
            free_idx = i;
        } else if (s->in_use) {
            if (expired_idx == XDR_AUTH_BACKOFF_SLOTS &&
                (int32_t)(now_ms - s->blocked_until_ms) >= 0) {
                expired_idx = i;
            }
            if ((int32_t)(s->last_seen_ms - b->slots[oldest_idx].last_seen_ms) < 0) {
                oldest_idx = i;
            }
        }
    }

    if (target == XDR_AUTH_BACKOFF_SLOTS) {
        if (free_idx < XDR_AUTH_BACKOFF_SLOTS) {
            target = free_idx;
        } else if (expired_idx < XDR_AUTH_BACKOFF_SLOTS) {
            target = expired_idx;
        } else {
            target = oldest_idx;
        }
        memset(&b->slots[target], 0, sizeof(b->slots[target]));
        b->slots[target].in_use = true;
        b->slots[target].peer_ipv4 = peer_ipv4;
    }

    xdr_auth_backoff_slot_t *slot = &b->slots[target];
    if (slot->fail_count < 255U) {
        slot->fail_count++;
    }
    uint32_t delay_ms = XDR_AUTH_BACKOFF_BASE_MS;
    if (slot->fail_count == 2U) {
        delay_ms = XDR_AUTH_BACKOFF_BASE_MS * 2U;
    } else if (slot->fail_count >= 3U) {
        delay_ms = XDR_AUTH_BACKOFF_MAX_MS;
    }
    slot->last_seen_ms = now_ms;
    slot->blocked_until_ms = now_ms + delay_ms;
    return delay_ms;
}

void xdr_auth_backoff_record_success(xdr_auth_backoff_t *b, uint32_t peer_ipv4)
{
    if (b == NULL) {
        return;
    }
    for (size_t i = 0U; i < XDR_AUTH_BACKOFF_SLOTS; i++) {
        if (b->slots[i].in_use && b->slots[i].peer_ipv4 == peer_ipv4) {
            memset(&b->slots[i], 0, sizeof(b->slots[i]));
            return;
        }
    }
}

const char *xdr_tcp_status_reason(bool tcp_enabled, bool password_set,
                                  bool wifi_ready, bool listening)
{
    if (listening) {
        return "listening";
    }
    if (!tcp_enabled) {
        return "disabled";
    }
    if (!password_set) {
        return "password_not_set";
    }
    if (!wifi_ready) {
        return "wifi_not_ready";
    }
    return "reboot_required";
}
