// Pure-C XDR Extended Protocol v1 helpers: RBAC permission table, strict
// integer parser, multi-line @CAP (proto=1) formatter, constant-time SHA-1 hex
// comparator, and RTP destination IPv4 guard. Host-compilable with zero ESP-IDF
// dependencies so host tests exercise the exact firmware logic.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Centralized RBAC permission bits for xdr_client_t.perms.
#define XDR_PERM_READ           (1U << 0)  // @CAP, @INFO, X, x, status push
#define XDR_PERM_TUNER_WRITE    (1U << 1)  // Standard XDR & @ tuner controls
#define XDR_PERM_LOCAL_ADMIN    (1U << 2)  // @SYS, @DIAG (physical USB CDC only)

#define XDR_PERM_USB_ALL        (XDR_PERM_READ | XDR_PERM_TUNER_WRITE | XDR_PERM_LOCAL_ADMIN)
#define XDR_PERM_REMOTE_OWNER   (XDR_PERM_READ | XDR_PERM_TUNER_WRITE)
#define XDR_PERM_GUEST          (XDR_PERM_READ)

#define XDR_CAP_PROTO_VERSION   1U
#define XDR_CAP_LINE_COUNT      5U
#define XDR_CAP_LINE_MAX        220U

// Single-source-of-truth capability model shared by @CAP and Web /api/state.
typedef struct {
    const char *fw_version;
    const char *board_id;
    const char *chip_model;
    uint16_t patch_version;
    const char *rtc_chip;

    // RX capabilities
    bool has_oirt;
    bool has_air;
    bool has_ssb;
    bool has_sam;
    bool has_nfm;
    bool has_rds2;
    bool has_polar;
    bool has_fmsi;
    bool fmsi_unlocked;
    bool has_mpx_spectrum;
    bool has_band_sweep;
    bool has_decoder;
    bool has_dsp_ring_iq; // Independent @IQ (DSP RAM ring) capability bit.
    uint8_t am_filter_count;
    uint8_t fm_filter_custom_count;

    // Baseband / signal output capabilities
    bool has_i2s;
    uint32_t sample_rate_hz;
    bool iq_mem;
    bool iq_lowif12;
    bool iq_stereo_offset;
    bool iq_zero_if;
    bool iq_draft_q;
    const char *sig_bw; // Optional pipe-separated kHz list (e.g. "12|17"). NULL derives from IQ flags.

    // Network companion audio capabilities
    uint16_t http_port;
    const char *audio_ws;
    uint16_t rtsp_port;
    bool rtp_push;
    uint16_t rtp_port;
    const char *rtp_fmt;
} xdr_cap_snapshot_t;

// Strict full-string base-10 integer parser. Rejects empty strings, spaces,
// trailing characters, non-digits (e.g. "?", "I", "foo"), and out-of-range values.
bool xdr_parse_strict_i32(const char *s, bool allow_neg,
                          int32_t min_val, int32_t max_val, int32_t *out);

// RBAC permission lookup for @-prefixed and single-letter standard commands.
// Returns 0 for unknown @ commands so caller emits @ERR,unknown.
uint8_t xdr_ext_required_perm(const char *cmd, bool has_arg);
uint8_t xdr_std_required_perm(char cmd);

// Format the 5-line @CAP proto=1 response. Every line is NUL-terminated, ends
// with '\n', and is strictly shorter than XDR_CAP_LINE_MAX (220 bytes).
bool xdr_cap_format_lines(const xdr_cap_snapshot_t *cap,
                          char out_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX]);

// Map DISC profile name ("nfm12".."fm48") to effective baseband bandwidth in Hz.
uint32_t xdr_disc_profile_bw_hz(const char *profile_name);

// 格式化 @INFO 动态运行态快照行（末尾增量携带 snr=<int>，保持 key=value 向后兼容）。
// 成功返回写入字节数（含 '\n'，不含 NUL），参数非法或缓冲不足返回 0。
size_t xdr_info_format_line(const char *band, const char *mode,
                            uint32_t freq_hz, uint32_t bw_hz,
                            const char *sig, const char *fmt,
                            bool draft, int snr,
                            char *out, size_t out_size);

// 格式化 @SIG,iq,<submode> 回显行：当 is_mem 为 true 时携带 tap=i2s_mem，
// 与 @IQ,meta 的 tap=dsp_ring 成对对应，并与 STM32 端格式保持一致；
// 其他子模式（zero_if/offset6/offset8/offset12）维持原格式不变。
// 成功返回写入字节数（含 '\n'，不含 NUL），参数非法或缓冲不足返回 0。
size_t xdr_sig_format_iq_echo(const char *sub_name, bool is_mem,
                              uint32_t fs_hz, int32_t center_hz,
                              uint32_t bw_hz, bool draft,
                              char *out, size_t out_size);

// ---- @TIME long-wave time signal helpers -------------------------------

typedef struct {
    const char *station;   // off|bpc|dcf77|wwvb|msf|jjy40|jjy60
    uint32_t freq_hz;
    const char *state;     // idle|searching|syncing|receiving|locked
    uint16_t sec;
    uint16_t frame_len;
    bool locked;
    uint32_t frames;
    uint32_t err;
    const char *utc;       // ISO-8601 UTC text
    const char *local;     // ISO-8601 local text
} xdr_time_status_t;

// Parse @TIME action atom: off|bpc|dcf77|wwvb|msf|jjy40|jjy60|status|sync.
// Canonical lowercase token is written to out; unknown/invalid returns false.
bool xdr_time_parse_action(const char *text, char *out, size_t out_size);

// Format @TIME status echo line (key=value style, trailing '\n').
// Returns bytes written excluding NUL, or 0 on invalid args / short buffer.
size_t xdr_time_format_status(const xdr_time_status_t *st,
                              char *out, size_t out_size);

// ---- @IQ direct DSP RAM (tap=dsp_ring, mode=snapshot|stream) helpers ---

#define XDR_IQ_MAX_PAIRS          128U
#define XDR_IQ_PAIRS_PER_LINE     16U
#define XDR_IQ_LINE_MAX           256U
#define XDR_IQ_STREAM_DEFAULT_BLOCKS 8U
#define XDR_IQ_STREAM_MAX_BLOCKS     64U
// Worst-case contiguous @IQ block text (meta + data lines + END) including
// room for the trailing NUL terminator.
#define XDR_IQ_BLOCK_TX_MAX \
    (XDR_IQ_LINE_MAX * (2U + (XDR_IQ_MAX_PAIRS / XDR_IQ_PAIRS_PER_LINE)))

// Parse the optional @IQ,read[,<pairs>] argument. NULL selects the default
// 128 pairs; otherwise the string must be strict base-10 digits in 1..128.
bool xdr_iq_parse_pairs(const char *text, uint8_t *out_pairs);

// Parse the optional @IQ,stream[,<blocks>] argument. NULL selects the default
// 8 blocks; otherwise the string must be strict base-10 digits in 1..64.
bool xdr_iq_parse_stream_blocks(const char *text, uint32_t *out_blocks);

// Format the @IQ,meta and @IQ,END header/trailer lines. The meta line has a
// fixed field order (tap=dsp_ring, mode=snapshot included). Returns the number
// of bytes written including '\n' (excluding NUL), or 0 on error/short buffer.
size_t xdr_iq_format_meta_line(uint32_t seq, uint32_t pairs, uint32_t fs_hz,
                               int32_t center_hz, bool inverted,
                               char *out, size_t out_size);

// Format the @IQ,stream meta line (tap=dsp_ring, mode=stream, 0-based block,
// requested block count, and block-start offset in ms from stream start).
size_t xdr_iq_format_stream_meta_line(uint32_t seq, uint32_t block_idx,
                                      uint32_t blocks, uint32_t t_ms,
                                      uint32_t pairs, uint32_t fs_hz,
                                      int32_t center_hz, bool inverted,
                                      char *out, size_t out_size);

// Format the fixed @IQ,stream,end summary line. avg_block_ms is emitted with
// one decimal place over attempted blocks (ok + failed).
size_t xdr_iq_format_stream_end_line(uint32_t ok, uint32_t failed,
                                     uint32_t elapsed_ms, uint32_t blocks,
                                     char *out, size_t out_size);
size_t xdr_iq_format_end_line(uint32_t seq, char *out, size_t out_size);

// Format one @IQ,data,<seq>,<chunk>,<hex> line with little-endian int16 I/Q
// samples (I then Q interleaved). Returns bytes written including '\n', or 0.
size_t xdr_iq_format_data_line(uint32_t seq, uint32_t chunk_idx,
                               const int16_t *iq, uint32_t first_pair,
                               uint32_t pairs, char *out, size_t out_size);

// Format an entire @IQ,stream block (meta + data lines + END) into one
// contiguous NUL-terminated buffer, producing exactly the same bytes as
// concatenating the individual line formatters. Returns bytes written
// including the final '\n' (excluding NUL), or 0 on error/short buffer.
size_t xdr_iq_format_stream_block(uint32_t seq, uint32_t block_idx,
                                  uint32_t blocks, uint32_t t_ms,
                                  const int16_t *iq, uint32_t pairs,
                                  uint32_t fs_hz, int32_t center_hz,
                                  bool inverted, char *out, size_t out_size);

// Constant-time ASCII case-insensitive comparison for 40-char SHA-1 hex digests.
bool xdr_ct_hex_equal_40(const char *a, const char *b);

// Reject unspecified (0.0.0.0), broadcast (255.255.255.255 / x.x.x.255),
// multicast (224.0.0.0/4), and reserved (240.0.0.0/4) IPv4 destinations.
bool xdr_ipv4_dest_is_allowed(uint32_t ipv4_host_order);

// ---- XDR-TCP RX line framer (overflow-safe, never stalls recv) --------

#define XDR_LINE_FRAMER_CAP           256U
#define XDR_LINE_MAX_DISCARD_BYTES    4096U

typedef enum {
    XDR_LINE_NONE = 0,
    XDR_LINE_EMPTY,            // Blank CR/LF-terminated line (Layer A async cancel)
    XDR_LINE_READY,            // Valid trimmed line emitted into out_line
    XDR_LINE_OVERFLOW_DROPPED, // Overlong line ended at CR/LF and was discarded
    XDR_LINE_FLOOD_DISCONNECT, // Overlong stream exceeded max discard budget
} xdr_line_result_t;

typedef struct {
    char buf[XDR_LINE_FRAMER_CAP];
    size_t len;
    bool dropping_until_nl;
    bool last_was_cr;
    bool keep_dropping_on_flood;
    size_t discarded_bytes;
} xdr_line_framer_t;

void xdr_line_framer_reset(xdr_line_framer_t *f);
xdr_line_result_t xdr_line_framer_push(xdr_line_framer_t *f, char byte,
                                       char *out_line, size_t out_cap);

// ---- XDR-TCP per-peer non-blocking auth-failure backoff ---------------

#define XDR_AUTH_BACKOFF_SLOTS        8U
#define XDR_AUTH_BACKOFF_BASE_MS      2000U
#define XDR_AUTH_BACKOFF_MAX_MS       8000U

typedef struct {
    bool in_use;
    uint32_t peer_ipv4;
    uint8_t fail_count;
    uint32_t blocked_until_ms;
    uint32_t last_seen_ms;
} xdr_auth_backoff_slot_t;

typedef struct {
    xdr_auth_backoff_slot_t slots[XDR_AUTH_BACKOFF_SLOTS];
} xdr_auth_backoff_t;

void xdr_auth_backoff_reset(xdr_auth_backoff_t *b);
bool xdr_auth_backoff_is_blocked(const xdr_auth_backoff_t *b,
                                 uint32_t peer_ipv4, uint32_t now_ms);
uint32_t xdr_auth_backoff_record_failure(xdr_auth_backoff_t *b,
                                         uint32_t peer_ipv4, uint32_t now_ms);
void xdr_auth_backoff_record_success(xdr_auth_backoff_t *b, uint32_t peer_ipv4);

// Truthful status reason string for XDR-TCP runtime state.
const char *xdr_tcp_status_reason(bool tcp_enabled, bool password_set,
                                  bool wifi_ready, bool listening);

// ---- FMDX 协议兼容辅助（纯 C，供固件与主机回归共用）-----------------

// V 衰减对齐：按上游 ((v+3)/6)*6 对齐到 6 dB 档位，上限 36 dB（与 FM-DX-Tuner / STM32 一致）。
uint8_t xdr_align_attenuation_db(int32_t requested);

// RDS Block A 错误等级（dec_error 高 2 bit）为 3 表示不可纠正错误。
bool xdr_rds_block_a_valid(uint16_t dec_error);
uint8_t xdr_rds_pack_error_bits(uint16_t dec_error);
bool xdr_rds_group_changed(uint16_t block_b, uint16_t block_c, uint16_t block_d,
                           uint8_t packed_error,
                           uint16_t last_b, uint16_t last_c, uint16_t last_d,
                           uint8_t last_error);

// 格式化 P<PI> 与 R<BBBB><CCCC><DDDD><EE> 推送行。
size_t xdr_rds_format_pi_line(uint16_t block_a, char *out, size_t out_size);
size_t xdr_rds_format_group_line(uint16_t block_b, uint16_t block_c,
                                 uint16_t block_d, uint8_t packed_error,
                                 char *out, size_t out_size);

// B1 强制单声道仍区分立体声导频：B0= s/m，B1= S/M，B2 MPX= M。
char xdr_stereo_flag_char(bool is_am, bool forced_mono, bool mpx, bool pilot);
