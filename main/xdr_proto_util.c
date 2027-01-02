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
        strcasecmp(cmd, "@IQ") == 0 ||
        strcasecmp(cmd, "@TIME") == 0 ||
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
    if (cap->has_rds2)         (void)append_pipe_item(feat, sizeof(feat), &fpos, "rds2");
    if (cap->has_dsp_ring_iq)  (void)append_pipe_item(feat, sizeof(feat), &fpos, "dsp_ring_iq");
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
    if (cap->iq_mem) {
        (void)append_pipe_item(iq_modes, sizeof(iq_modes), &qpos, "mem");
    }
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

    // Line 3: Network companion audio endpoints (唯一网络音频流入口为 /ws/audio，RTP 走推送)
    const char *audio_ws = (cap->has_i2s && cap->audio_ws) ? cap->audio_ws : "";
    uint16_t http_port = cap->http_port;
    uint16_t rtsp_port = cap->has_i2s ? cap->rtsp_port : 0U;
    int rtp_push = (cap->has_i2s && cap->rtp_push) ? 1 : 0;
    uint16_t rtp_port = cap->rtp_port ? cap->rtp_port : 5004U;
    const char *rtp_fmt = (cap->rtp_fmt && cap->rtp_fmt[0]) ? cap->rtp_fmt : "l16_48k_2ch";

    int n3 = snprintf(out_lines[3], XDR_CAP_LINE_MAX,
                      "@CAP,net,http_port=%u,audio_ws=%s,"
                      "rtsp_port=%u,rtp_push=%d,rtp_port=%u,rtp_fmt=%s\n",
                      (unsigned)http_port,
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

bool xdr_iq_parse_pairs(const char *text, uint8_t *out_pairs)
{
    if (out_pairs == NULL) {
        return false;
    }
    if (text == NULL) {
        *out_pairs = (uint8_t)XDR_IQ_MAX_PAIRS;
        return true;
    }
    int32_t value = 0;
    if (!xdr_parse_strict_i32(text, false, 1, (int32_t)XDR_IQ_MAX_PAIRS, &value)) {
        return false;
    }
    *out_pairs = (uint8_t)value;
    return true;
}

bool xdr_iq_parse_stream_blocks(const char *text, uint32_t *out_blocks)
{
    if (out_blocks == NULL) {
        return false;
    }
    if (text == NULL) {
        *out_blocks = XDR_IQ_STREAM_DEFAULT_BLOCKS;
        return true;
    }
    int32_t value = 0;
    if (!xdr_parse_strict_i32(text, false, 1,
                              (int32_t)XDR_IQ_STREAM_MAX_BLOCKS, &value)) {
        return false;
    }
    *out_blocks = (uint32_t)value;
    return true;
}

size_t xdr_iq_format_meta_line(uint32_t seq, uint32_t pairs, uint32_t fs_hz,
                               int32_t center_hz, bool inverted,
                               char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U ||
        pairs == 0U || pairs > XDR_IQ_MAX_PAIRS) {
        return 0U;
    }
    int len = snprintf(out, out_size,
                       "@IQ,meta,seq=%" PRIu32 ",tap=dsp_ring,mode=snapshot"
                       ",pairs=%" PRIu32 ",fs=%" PRIu32
                       ",center=%" PRId32 ",inverted=%u\n",
                       seq, pairs, fs_hz, center_hz, inverted ? 1U : 0U);
    if (len <= 0 || (size_t)len >= out_size || (size_t)len >= XDR_IQ_LINE_MAX) {
        return 0U;
    }
    return (size_t)len;
}

size_t xdr_iq_format_stream_meta_line(uint32_t seq, uint32_t block_idx,
                                      uint32_t blocks, uint32_t t_ms,
                                      uint32_t pairs, uint32_t fs_hz,
                                      int32_t center_hz, bool inverted,
                                      char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U ||
        blocks == 0U || blocks > XDR_IQ_STREAM_MAX_BLOCKS ||
        block_idx >= blocks ||
        pairs == 0U || pairs > XDR_IQ_MAX_PAIRS) {
        return 0U;
    }
    int len = snprintf(out, out_size,
                       "@IQ,meta,seq=%" PRIu32 ",tap=dsp_ring,mode=stream"
                       ",block=%" PRIu32 ",blocks=%" PRIu32 ",t_ms=%" PRIu32
                       ",pairs=%" PRIu32 ",fs=%" PRIu32
                       ",center=%" PRId32 ",inverted=%u\n",
                       seq, block_idx, blocks, t_ms, pairs, fs_hz,
                       center_hz, inverted ? 1U : 0U);
    if (len <= 0 || (size_t)len >= out_size || (size_t)len >= XDR_IQ_LINE_MAX) {
        return 0U;
    }
    return (size_t)len;
}

size_t xdr_iq_format_stream_end_line(uint32_t ok, uint32_t failed,
                                     uint32_t elapsed_ms, uint32_t blocks,
                                     char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U ||
        blocks == 0U || blocks > XDR_IQ_STREAM_MAX_BLOCKS ||
        (uint64_t)ok + (uint64_t)failed > (uint64_t)XDR_IQ_STREAM_MAX_BLOCKS) {
        return 0U;
    }
    uint32_t attempted = ok + failed;
    uint64_t avg_tenths = 0U;
    if (attempted > 0U) {
        avg_tenths = ((uint64_t)elapsed_ms * 10U + (uint64_t)(attempted / 2U)) /
                     (uint64_t)attempted;
    }
    int len = snprintf(out, out_size,
                       "@IQ,stream,end,ok=%" PRIu32 ",failed=%" PRIu32
                       ",elapsed_ms=%" PRIu32 ",avg_block_ms=%" PRIu64 ".%u"
                       ",blocks=%" PRIu32 "\n",
                       ok, failed, elapsed_ms,
                       avg_tenths / 10U, (unsigned)(avg_tenths % 10U), blocks);
    if (len <= 0 || (size_t)len >= out_size || (size_t)len >= XDR_IQ_LINE_MAX) {
        return 0U;
    }
    return (size_t)len;
}

size_t xdr_iq_format_end_line(uint32_t seq, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U) {
        return 0U;
    }
    int len = snprintf(out, out_size, "@IQ,END,%" PRIu32 "\n", seq);
    if (len <= 0 || (size_t)len >= out_size || (size_t)len >= XDR_IQ_LINE_MAX) {
        return 0U;
    }
    return (size_t)len;
}

size_t xdr_iq_format_data_line(uint32_t seq, uint32_t chunk_idx,
                               const int16_t *iq, uint32_t first_pair,
                               uint32_t pairs, char *out, size_t out_size)
{
    static const char hex[] = "0123456789abcdef";
    if (out == NULL || out_size == 0U || iq == NULL ||
        pairs == 0U || pairs > XDR_IQ_PAIRS_PER_LINE ||
        first_pair + pairs > XDR_IQ_MAX_PAIRS) {
        return 0U;
    }
    int len = snprintf(out, out_size, "@IQ,data,%" PRIu32 ",%" PRIu32 ",",
                       seq, chunk_idx);
    if (len <= 0 || (size_t)len >= out_size) {
        return 0U;
    }
    size_t pos = (size_t)len;
    const size_t needed = pos + (size_t)pairs * 2U * 4U + 2U; // hex + '\n' + NUL
    if (needed > out_size || needed > XDR_IQ_LINE_MAX) {
        return 0U;
    }
    for (uint32_t i = 0; i < pairs * 2U; i++) {
        uint16_t v = (uint16_t)iq[first_pair * 2U + i];
        // Little-endian byte order: low byte then high byte, two hex digits each.
        out[pos++] = hex[(v >> 4) & 0x0FU];
        out[pos++] = hex[v & 0x0FU];
        out[pos++] = hex[(v >> 12) & 0x0FU];
        out[pos++] = hex[(v >> 8) & 0x0FU];
    }
    out[pos++] = '\n';
    out[pos] = '\0';
    return pos;
}

size_t xdr_iq_format_stream_block(uint32_t seq, uint32_t block_idx,
                                  uint32_t blocks, uint32_t t_ms,
                                  const int16_t *iq, uint32_t pairs,
                                  uint32_t fs_hz, int32_t center_hz,
                                  bool inverted, char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U || iq == NULL ||
        pairs == 0U || pairs > XDR_IQ_MAX_PAIRS) {
        return 0U;
    }
    size_t pos = xdr_iq_format_stream_meta_line(
        seq, block_idx, blocks, t_ms, pairs, fs_hz, center_hz, inverted,
        out, out_size);
    if (pos == 0U) {
        return 0U;
    }
    uint32_t chunk_idx = 0U;
    for (uint32_t first = 0U; first < pairs; first += XDR_IQ_PAIRS_PER_LINE) {
        uint32_t chunk_pairs = pairs - first;
        if (chunk_pairs > XDR_IQ_PAIRS_PER_LINE) {
            chunk_pairs = XDR_IQ_PAIRS_PER_LINE;
        }
        if (pos >= out_size) {
            return 0U;
        }
        size_t n = xdr_iq_format_data_line(seq, chunk_idx, iq, first,
                                           chunk_pairs, out + pos,
                                           out_size - pos);
        if (n == 0U) {
            return 0U;
        }
        pos += n;
        chunk_idx++;
    }
    if (pos >= out_size) {
        return 0U;
    }
    size_t n = xdr_iq_format_end_line(seq, out + pos, out_size - pos);
    if (n == 0U) {
        return 0U;
    }
    return pos + n;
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

size_t xdr_info_format_line(const char *band, const char *mode,
                            uint32_t freq_hz, uint32_t bw_hz,
                            const char *sig, const char *fmt,
                            bool draft, int snr,
                            char *out, size_t out_size)
{
    if (band == NULL || band[0] == '\0' ||
        mode == NULL || mode[0] == '\0' ||
        sig == NULL || sig[0] == '\0' ||
        fmt == NULL || fmt[0] == '\0' ||
        out == NULL || out_size == 0U) {
        return 0U;
    }
    // snr= 追加在末尾，旧客户端按未知 key 忽略，新客户端可直接从 XDR 取 SNR。
    int len = snprintf(out, out_size,
                       "@INFO,band=%s,mode=%s,freq=%" PRIu32 ",bw=%" PRIu32
                       ",sig=%s,fmt=%s,draft=%d,snr=%d\n",
                       band, mode, freq_hz, bw_hz, sig, fmt, draft ? 1 : 0, snr);
    if (len <= 0 || (size_t)len >= out_size) {
        if (out_size > 0U) {
            out[0] = '\0';
        }
        return 0U;
    }
    return (size_t)len;
}

size_t xdr_sig_format_iq_echo(const char *sub_name, bool is_mem,
                              uint32_t fs_hz, int32_t center_hz,
                              uint32_t bw_hz, bool draft,
                              char *out, size_t out_size)
{
    if (out == NULL || out_size == 0U || sub_name == NULL || sub_name[0] == '\0') {
        return 0U;
    }
    int len;
    if (is_mem) {
        // 音频路内存 IQ（@SIG,iq,mem）显式携带 tap=i2s_mem，与 @IQ,meta 的 tap=dsp_ring 对齐
        len = snprintf(out, out_size,
                       "@SIG,iq,%s,tap=i2s_mem,fmt=complex_iq,fs=%" PRIu32
                       ",center=%" PRId32 ",bw=%" PRIu32 ",draft=%u\n",
                       sub_name, fs_hz, center_hz, bw_hz, draft ? 1U : 0U);
    } else {
        len = snprintf(out, out_size,
                       "@SIG,iq,%s,fmt=complex_iq,fs=%" PRIu32
                       ",center=%" PRId32 ",bw=%" PRIu32 ",draft=%u\n",
                       sub_name, fs_hz, center_hz, bw_hz, draft ? 1U : 0U);
    }
    if (len <= 0 || (size_t)len >= out_size) {
        return 0U;
    }
    return (size_t)len;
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

bool xdr_time_parse_action(const char *text, char *out, size_t out_size)
{
    if (text == NULL || out == NULL || out_size == 0U) {
        return false;
    }
    static const char *const k_actions[] = {
        "off", "bpc", "dcf77", "wwvb", "msf", "jjy40", "jjy60", "status", "sync",
    };
    for (size_t i = 0; i < sizeof(k_actions) / sizeof(k_actions[0]); i++) {
        if (strcasecmp(text, k_actions[i]) == 0) {
            size_t len = strlen(k_actions[i]);
            if (len + 1U > out_size) {
                return false;
            }
            memcpy(out, k_actions[i], len + 1U);
            return true;
        }
    }
    return false;
}

size_t xdr_time_format_status(const xdr_time_status_t *st,
                              char *out, size_t out_size)
{
    if (st == NULL || out == NULL || out_size == 0U || st->station == NULL ||
        st->state == NULL) {
        return 0U;
    }
    const char *utc = st->utc ? st->utc : "";
    const char *local = st->local ? st->local : "";
    int n = snprintf(out, out_size,
                     "@TIME,station=%s,freq=%" PRIu32 ",state=%s,sec=%u/%u,"
                     "locked=%d,frames=%" PRIu32 ",err=%" PRIu32 ",utc=%s,local=%s\n",
                     st->station, st->freq_hz, st->state,
                     (unsigned)st->sec, (unsigned)st->frame_len,
                     st->locked ? 1 : 0,
                     st->frames, st->err, utc, local);
    if (n <= 0 || (size_t)n >= out_size) {
        if (out_size > 0U) {
            out[0] = '\0';
        }
        return 0U;
    }
    return (size_t)n;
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

uint8_t xdr_align_attenuation_db(int32_t requested)
{
    if (requested <= 0) {
        return 0U;
    }
    int32_t aligned = ((requested + 3) / 6) * 6;
    if (aligned > 36) {
        aligned = 36;
    }
    return (uint8_t)aligned;
}

bool xdr_rds_block_a_valid(uint16_t dec_error)
{
    return ((dec_error >> 14) & 0x03U) < 3U;
}

uint8_t xdr_rds_pack_error_bits(uint16_t dec_error)
{
    const uint16_t err = (uint16_t)(dec_error >> 8);
    uint8_t packed = 0U;
    packed |= (uint8_t)(((err & 0x30U) >> 4));      // Block B 错误位 -> bits0..1
    packed |= (uint8_t)(err & 0x0CU);               // Block C 错误位 -> bits2..3
    packed |= (uint8_t)(((err & 0x03U) << 4));      // Block D 错误位 -> bits4..5
    return packed;
}

bool xdr_rds_group_changed(uint16_t block_b, uint16_t block_c, uint16_t block_d,
                           uint8_t packed_error,
                           uint16_t last_b, uint16_t last_c, uint16_t last_d,
                           uint8_t last_error)
{
    return block_b != last_b || block_c != last_c || block_d != last_d ||
           packed_error != last_error;
}

size_t xdr_rds_format_pi_line(uint16_t block_a, char *out, size_t out_size)
{
    if (out == NULL || out_size < 6U) {
        return 0U;
    }
    int n = snprintf(out, out_size, "P%04X\n", (unsigned)block_a);
    if (n <= 0 || (size_t)n >= out_size) {
        return 0U;
    }
    return (size_t)n;
}

size_t xdr_rds_format_group_line(uint16_t block_b, uint16_t block_c,
                                 uint16_t block_d, uint8_t packed_error,
                                 char *out, size_t out_size)
{
    if (out == NULL || out_size < 16U) {
        return 0U;
    }
    int n = snprintf(out, out_size, "R%04X%04X%04X%02X\n",
                     (unsigned)block_b, (unsigned)block_c, (unsigned)block_d,
                     (unsigned)packed_error);
    if (n <= 0 || (size_t)n >= out_size) {
        return 0U;
    }
    return (size_t)n;
}

char xdr_stereo_flag_char(bool is_am, bool forced_mono, bool mpx, bool pilot)
{
    if (is_am) {
        return 'm';
    }
    if (forced_mono) {
        return pilot ? 'S' : 'M';
    }
    if (mpx) {
        return 'M';
    }
    return pilot ? 's' : 'm';
}
