#include "xdr_proto_util.h"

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
    if (strcasecmp(cmd, "@FMSI") == 0) {
        return has_arg ? XDR_PERM_TUNER_WRITE : XDR_PERM_READ;
    }
    if (strcasecmp(cmd, "@SYS") == 0 || strcasecmp(cmd, "@DBG") == 0) {
        return XDR_PERM_LOCAL_ADMIN;
    }
    if (strcasecmp(cmd, "@SIG") == 0 ||
        strcasecmp(cmd, "@IQ") == 0 ||
        strcasecmp(cmd, "@DISC") == 0 ||
        strcasecmp(cmd, "@MODE") == 0 ||
        strcasecmp(cmd, "@BAND") == 0 ||
        strcasecmp(cmd, "@TUNE") == 0 ||
        strcasecmp(cmd, "@FILTER") == 0 ||
        strcasecmp(cmd, "@BW") == 0 ||
        strcasecmp(cmd, "@STEP") == 0 ||
        strcasecmp(cmd, "@MUTE_TUNE") == 0 ||
        strcasecmp(cmd, "@SSB_AGC") == 0 ||
        strcasecmp(cmd, "@SAM_SIDE") == 0 ||
        strcasecmp(cmd, "@POLAR") == 0 ||
        strcasecmp(cmd, "@DECODER") == 0) {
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
    int n0 = snprintf(out_lines[0], XDR_CAP_LINE_MAX,
                      "@CAP,proto=%u,fw=%s,board=%s,chip=%s,patch=%u,rtc=%s\n",
                      (unsigned)XDR_CAP_PROTO_VERSION,
                      fw,
                      board,
                      chip,
                      (unsigned)cap->patch_version,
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
                               cap->fmsi_unlocked ? "fmsi" : "fmsi_locked");
    }
    if (cap->has_mpx_spectrum) (void)append_pipe_item(feat, sizeof(feat), &fpos, "mpx");
    if (cap->has_band_sweep)   (void)append_pipe_item(feat, sizeof(feat), &fpos, "sweep");
    if (cap->has_polar)        (void)append_pipe_item(feat, sizeof(feat), &fpos, "polar");
    if (cap->has_decoder)      (void)append_pipe_item(feat, sizeof(feat), &fpos, "dec");
    if (fpos == 0U) {
        (void)append_pipe_item(feat, sizeof(feat), &fpos, "none");
    }

    int n1 = snprintf(out_lines[1], XDR_CAP_LINE_MAX,
                      "@CAP,rx,bands=%s,demod=%s,feat=%s,am_flt=%u,fm_flt=%u\n",
                      bands,
                      demod,
                      feat,
                      (unsigned)cap->am_filter_count,
                      (unsigned)cap->fm_filter_custom_count);
    if (!format_checked_line(out_lines[1], n1)) {
        return false;
    }

    // Line 2: Baseband & I2S signal capabilities
    char paths[32] = {0};
    size_t ppos = 0;
    (void)append_pipe_item(paths, sizeof(paths), &ppos, "af");
    (void)append_pipe_item(paths, sizeof(paths), &ppos, "disc");
    if (cap->iq_lowif12) {
        (void)append_pipe_item(paths, sizeof(paths), &ppos, "if12");
    }

    char iq_draft[32] = {0};
    size_t qpos = 0;
    if (cap->iq_stereo_offset) (void)append_pipe_item(iq_draft, sizeof(iq_draft), &qpos, "stereo_offset");
    if (cap->iq_zero_if)       (void)append_pipe_item(iq_draft, sizeof(iq_draft), &qpos, "zero_if");
    if (qpos == 0U)            (void)append_pipe_item(iq_draft, sizeof(iq_draft), &qpos, "none");

    const char *iq_off = cap->iq_stereo_offset ? "6000|8000|12000" :
                         cap->iq_lowif12 ? "12000" : "0";
    const char *iq_bw = (cap->iq_lowif12 || cap->iq_stereo_offset || cap->iq_zero_if)
                        ? "12|17" : "0";
    uint32_t fs = cap->sample_rate_hz ? cap->sample_rate_hz : 48000U;

    int n2 = snprintf(out_lines[2], XDR_CAP_LINE_MAX,
                      "@CAP,sig,i2s=%d,fs=%" PRIu32 ",paths=%s,"
                      "disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,"
                      "iq_draft=%s,iq_off=%s,iq_bw=%s\n",
                      cap->has_i2s ? 1 : 0,
                      fs,
                      paths,
                      iq_draft,
                      iq_off,
                      iq_bw);
    if (!format_checked_line(out_lines[2], n2)) {
        return false;
    }

    // Line 3: Network companion audio endpoints
    const char *audio_http = (cap->has_i2s && cap->audio_http) ? cap->audio_http : "";
    const char *audio_ws = (cap->has_i2s && cap->audio_ws) ? cap->audio_ws : "";
    uint16_t http_port = cap->http_port ? cap->http_port : 80U;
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
    uint8_t diff = 0U;
    bool a_ended = false;
    bool b_ended = false;
    for (size_t i = 0; i < 40U; i++) {
        uint8_t ca = a_ended ? 0U : (uint8_t)a[i];
        uint8_t cb = b_ended ? 0U : (uint8_t)b[i];
        if (ca == 0U) {
            a_ended = true;
            diff |= 1U;
        }
        if (cb == 0U) {
            b_ended = true;
            diff |= 1U;
        }
        diff |= (uint8_t)(ct_ascii_tolower(ca) ^ ct_ascii_tolower(cb));
    }
    if (!a_ended && a[40] != '\0') {
        diff |= 1U;
    }
    if (!b_ended && b[40] != '\0') {
        diff |= 1U;
    }
    return diff == 0U;
}

bool xdr_ipv4_dest_is_allowed(uint32_t ipv4_host_order)
{
    // Reject 0.0.0.0 (unspecified) and 255.255.255.255 (limited broadcast).
    if (ipv4_host_order == 0x00000000U || ipv4_host_order == 0xFFFFFFFFU) {
        return false;
    }
    // Reject multicast (224.0.0.0/4) and reserved/future (240.0.0.0/4).
    if ((ipv4_host_order & 0xF0000000U) == 0xE0000000U ||
        (ipv4_host_order & 0xF0000000U) == 0xF0000000U) {
        return false;
    }
    // Reject /24 directed broadcast addresses (x.x.x.255).
    if ((ipv4_host_order & 0x000000FFU) == 0x000000FFU) {
        return false;
    }
    return true;
}
