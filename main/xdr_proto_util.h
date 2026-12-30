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
#define XDR_PERM_LOCAL_ADMIN    (1U << 2)  // @SYS, @DBG (physical USB CDC only)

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
    bool has_polar;
    bool has_fmsi;
    bool fmsi_unlocked;
    bool has_mpx_spectrum;
    bool has_band_sweep;
    bool has_decoder;
    uint8_t am_filter_count;
    uint8_t fm_filter_custom_count;

    // Baseband / signal output capabilities
    bool has_i2s;
    uint32_t sample_rate_hz;
    bool iq_lowif12;
    bool iq_stereo_offset;
    bool iq_zero_if;
    bool iq_draft_q;

    // Network companion audio capabilities
    uint16_t http_port;
    const char *audio_http;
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

// Constant-time ASCII case-insensitive comparison for 40-char SHA-1 hex digests.
bool xdr_ct_hex_equal_40(const char *a, const char *b);

// Reject unspecified (0.0.0.0), broadcast (255.255.255.255 / x.x.x.255),
// multicast (224.0.0.0/4), and reserved (240.0.0.0/4) IPv4 destinations.
bool xdr_ipv4_dest_is_allowed(uint32_t ipv4_host_order);
