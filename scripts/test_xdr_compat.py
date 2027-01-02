#!/usr/bin/env python3
"""Host-side XDR/FMDX protocol compatibility regression checks.

This script freezes the Phase 0/1 USB CDC control-plane contract and verifies
that new protocol extensions (for example `@CAP`, `@OPT`, and `@SIG`) cannot
silently break the legacy XDR-GTK frames or legacy client parsers.

It is read-only and self-contained: it inspects main/xdr_core.c, main/xdr_usb.c,
main/web_server.c, components/tuner_frontend/ima_adpcm.c, main/html/index.html,
and components/tef6686/tef6686.c, and exercises a built-in legacy XDR-GTK
reference parser against legacy frames and a mixed stream containing synthetic
`@...` extension frames.

Usage:
    python3 scripts/test_xdr_compat.py
    python3 scripts/test_xdr_compat.py --check   # CI gate, non-zero on failure
"""

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

# Legacy session command set (Phase 0/1 golden contract). S covers S* scanner
# commands, V covers RF alignment (V<0..100>; legacy V?/VQ retired in favor of
# @INFO/@DIAG), and x/X are handshake/re-dump/disconnect.
REQUIRED_XDR_COMMANDS = [
    "T", "M", "A", "B", "D", "W", "Y", "Q", "F", "G", "H", "I", "J", "K",
    "S", "C", "Z", "V", "X", "x",
]

REQUIRED_SYS_DOMAINS = [
    "audio", "xtal", "settings", "auth", "wifi",
    "ble", "tcp", "net_audio", "rtsp",
]

RETIRED_BARE_USB_HANDLERS = [
    "auth_mgmt_handle_line",
    "version_mgmt_handle_line",
    "tef_config_mgmt_handle_line",
    "app_settings_mgmt_handle_line",
    "audio_profile_mgmt_handle_line",
    "ble_mgmt_handle_line",
    "tcp_mgmt_handle_line",
    "net_audio_mgmt_handle_line",
    "rtsp_audio_mgmt_handle_line",
    "wifi_mgmt_handle_line",
]

REQUIRED_PUSH_FRAMES = ["S", "P", "R", "U"]


class Checker:
    def __init__(self, verbose=True):
        self.verbose = verbose
        self.passed = 0
        self.failed = 0
        self.failures = []

    def check(self, condition, name, detail=""):
        if condition:
            self.passed += 1
            if self.verbose:
                print(f"[ok] {name}")
        else:
            self.failed += 1
            message = f"{name}: {detail}" if detail else name
            self.failures.append(message)
            print(f"[FAIL] {message}", file=sys.stderr)
        return bool(condition)


def slice_function(src, marker):
    """Return the source from marker to the next column-0 closing brace."""
    start = src.find(marker)
    if start < 0:
        return ""
    match = re.search(r"\n\}", src[start:])
    if not match:
        return src[start:]
    return src[start:start + match.end()]


def extract_c_string_literals(src, start_index):
    """Decode adjacent C string literals beginning at start_index."""
    out = []
    i = start_index
    n = len(src)
    while i < n:
        while i < n and src[i] in " \t\r\n":
            i += 1
        if i >= n or src[i] != '"':
            break
        i += 1
        chars = []
        while i < n and src[i] != '"':
            if src[i] == "\\" and i + 1 < n:
                esc = src[i + 1]
                mapping = {"n": "\n", "r": "\r", "t": "\t", "\\": "\\", '"': '"'}
                chars.append(mapping.get(esc, esc))
                i += 2
            else:
                chars.append(src[i])
                i += 1
        if i < n and src[i] == '"':
            i += 1
        out.append("".join(chars))
    return "".join(out)


def check_proto_v1_host_suite(checker):
    """Compile and run main/xdr_proto_util.c + main/board_config.h on the host
    to verify multi-line @CAP proto=1, strict int parser, RBAC, constant-time
    SHA-1 hex compare, and RTP IPv4 destination guard across all 3 boards."""
    cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if not checker.check(cc is not None, "host C compiler available for xdr_proto_util checks"):
        return

    harness = r'''#include "board_config.h"
#include "xdr_proto_util.h"
#include <stdio.h>
#include <string.h>

#define MUST(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } } while (0)

int main(void) {
    // 1) Multi-line @CAP proto=1 formatting for this board build
    xdr_cap_snapshot_t cap;
    memset(&cap, 0, sizeof(cap));
    cap.fw_version = "0.1.0-alpha.1";
    cap.board_id = BOARD_ID_STR;
    cap.chip_model = "TEF6686";
    cap.patch_version = 205U;
    cap.rtc_chip = (BOARD_HAS_I2S_AUDIO ? "None" : "RX8010SJ");
    cap.has_oirt = true;
    cap.has_air = true;
    cap.has_ssb = true;
    cap.has_sam = true;
    cap.has_nfm = true;
    cap.has_polar = true;
    cap.has_fmsi = true;
    cap.fmsi_unlocked = false;
    cap.has_mpx_spectrum = true;
    cap.has_band_sweep = true;
    cap.has_decoder = true;
    cap.has_rds2 = true;
    cap.has_dsp_ring_iq = true;
    cap.am_filter_count = 14U;
    cap.fm_filter_custom_count = 5U;
    cap.has_i2s = (BOARD_HAS_I2S_AUDIO != 0);
    cap.sample_rate_hz = 48000U;
    cap.iq_mem = true;
    cap.iq_lowif12 = true;
    cap.iq_stereo_offset = true;
    cap.iq_zero_if = true;
    cap.iq_draft_q = true;
    cap.http_port = 80U;
    cap.audio_ws = cap.has_i2s ? "/ws/audio" : "";
    cap.rtsp_port = cap.has_i2s ? 8554U : 0U;
    cap.rtp_push = cap.has_i2s;
    cap.rtp_port = 5004U;
    cap.rtp_fmt = "l16_48k_2ch";

    char lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    MUST(xdr_cap_format_lines(&cap, lines));
    for (size_t i = 0; i < XDR_CAP_LINE_COUNT; i++) {
        size_t len = strlen(lines[i]);
        MUST(len > 0U && len < XDR_CAP_LINE_MAX);
        MUST(lines[i][len - 1U] == '\n');
        MUST(strstr(lines[i], "mode_parallel_disc_iq") == NULL);
        fputs(lines[i], stdout);
    }
    // V205: independent dsp_ring_iq capability bit + mem in iq_modes
    MUST(strstr(lines[1], ",feat=fmsi_locked|mpx|sweep|polar|dec|cw_narrow|rds2|dsp_ring_iq\n") != NULL);
    MUST(strstr(lines[2], "iq_modes=mem|zero_if|offset6|offset8|offset12,sig_bw=12|17,iq_draft=1") != NULL);

    // 1b) Verify V102 (no draft stereo IQ) emits iq_modes=mem, paths=af|disc|if, sig_bw=12|17, iq_draft=0
    xdr_cap_snapshot_t cap_v102 = cap;
    cap_v102.patch_version = 102U;
    cap_v102.fmsi_unlocked = true;
    cap_v102.iq_stereo_offset = false;
    cap_v102.iq_zero_if = false;
    cap_v102.iq_draft_q = false;
    char v102_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    MUST(xdr_cap_format_lines(&cap_v102, v102_lines));
    MUST(strstr(v102_lines[1], "fmsi_unlocked") != NULL);
    MUST(strstr(v102_lines[1], ",feat=fmsi_unlocked|mpx|sweep|polar|dec|cw_narrow|rds2|dsp_ring_iq\n") != NULL);
    MUST(strstr(v102_lines[2], "paths=af|disc|if,") != NULL);
    MUST(strstr(v102_lines[2], "iq_modes=mem,sig_bw=12|17,iq_draft=0") != NULL);
    MUST(strstr(v102_lines[2], "iq_draft=none") == NULL);

    // 1b2) Unsupported chip must not advertise dsp_ring_iq or mem
    xdr_cap_snapshot_t cap_unsup = cap_v102;
    cap_unsup.has_dsp_ring_iq = false;
    cap_unsup.iq_mem = false;
    char unsup_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    MUST(xdr_cap_format_lines(&cap_unsup, unsup_lines));
    MUST(strstr(unsup_lines[1], "dsp_ring_iq") == NULL);
    MUST(strstr(unsup_lines[2], "iq_modes=,sig_bw=12|17,iq_draft=0") != NULL);

    // 1c) Verify patch_version==0 emits patch=auto and dynamic sig_bw override works
    xdr_cap_snapshot_t cap_auto = cap;
    cap_auto.patch_version = 0U;
    cap_auto.sig_bw = "12|17|40";
    char auto_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    MUST(xdr_cap_format_lines(&cap_auto, auto_lines));
    MUST(strstr(auto_lines[0], ",patch=auto,") != NULL);
    MUST(strstr(auto_lines[2], ",sig_bw=12|17|40,iq_draft=1") != NULL);

    // 2) Strict integer parser rejects non-digits like M?, WI, AI, BI, VI, Afoo
    int32_t v = -999;
    MUST(xdr_parse_strict_i32("0", false, 0, 3, &v) && v == 0);
    MUST(xdr_parse_strict_i32("108000", false, 1, 108000, &v) && v == 108000);
    MUST(xdr_parse_strict_i32("-1", true, -100, 100, &v) && v == -1);
    MUST(!xdr_parse_strict_i32("", false, 0, 3, &v));
    MUST(!xdr_parse_strict_i32("?", false, 0, 1, &v));
    MUST(!xdr_parse_strict_i32("I", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32("foo", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32("12abc", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32(" 1", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32("1 ", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32("-1", false, 0, 100, &v));
    MUST(!xdr_parse_strict_i32("-", true, -100, 100, &v));
    MUST(!xdr_parse_strict_i32("999999999999", false, 0, 1000000, &v));

    // 3) Centralized RBAC permission table (clean-slate v1: @DIAG replaces @DBG; retired cmds return 0)
    MUST((XDR_PERM_USB_ALL & xdr_ext_required_perm("@SYS", true)) == XDR_PERM_LOCAL_ADMIN);
    MUST((XDR_PERM_USB_ALL & xdr_ext_required_perm("@DIAG", false)) == XDR_PERM_LOCAL_ADMIN);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@SYS", true)) == 0U);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@DIAG", false)) == 0U);
    MUST(xdr_ext_required_perm("@DBG", false) == 0U);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@IQ", true)) == XDR_PERM_TUNER_WRITE);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@IQ", true)) == 0U);
    MUST(xdr_ext_required_perm("@DISC", true) == 0U);
    MUST(xdr_ext_required_perm("@FILTER", true) == 0U);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@CAP", false)) == XDR_PERM_READ);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@INFO", false)) == XDR_PERM_READ);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@SIG", true)) == XDR_PERM_TUNER_WRITE);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@CAP", false)) == XDR_PERM_READ);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@INFO", false)) == XDR_PERM_READ);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@OPT", false)) == XDR_PERM_READ);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@OPT", true)) == 0U);
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@OPT", true)) == XDR_PERM_TUNER_WRITE);
    MUST(xdr_ext_required_perm("@CFG", false) == 0U);
    MUST(xdr_ext_required_perm("@CFG", true) == 0U);
    MUST(xdr_ext_required_perm("@DECODER", false) == 0U);
    MUST(xdr_ext_required_perm("@DECODER", true) == 0U);
    MUST(xdr_ext_required_perm("@DEC", false) == 0U);
    MUST(xdr_ext_required_perm("@DEC", true) == 0U);
    MUST(xdr_ext_required_perm("@STEP", true) == 0U);
    MUST(xdr_ext_required_perm("@MUTE_TUNE", true) == 0U);
    MUST(xdr_ext_required_perm("@SSB_AGC", true) == 0U);
    MUST(xdr_ext_required_perm("@SAM_SIDE", true) == 0U);
    MUST(xdr_ext_required_perm("@POLAR", true) == 0U);
    MUST(xdr_ext_required_perm("@FMSI", false) == 0U);
    MUST(xdr_ext_required_perm("@FMSI", true) == 0U);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@TUNE", true)) == 0U);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@SYS", true)) == 0U);
    MUST(xdr_ext_required_perm("@NO_SUCH", false) == 0U);
    MUST((XDR_PERM_GUEST & xdr_std_required_perm('x')) == XDR_PERM_READ);
    MUST((XDR_PERM_GUEST & xdr_std_required_perm('X')) == XDR_PERM_READ);
    MUST((XDR_PERM_GUEST & xdr_std_required_perm('T')) == 0U);
    MUST((XDR_PERM_GUEST & xdr_std_required_perm('M')) == 0U);
    MUST((XDR_PERM_GUEST & xdr_std_required_perm('W')) == 0U);

    // 4) Constant-time SHA-1 hex comparison
    const char *h1 = "0123456789abcdef0123456789abcdef01234567";
    const char *h2 = "0123456789ABCDEF0123456789ABCDEF01234567";
    const char *h3 = "0123456789abcdef0123456789abcdef01234568";
    MUST(xdr_ct_hex_equal_40(h1, h2));
    MUST(!xdr_ct_hex_equal_40(h1, h3));
    MUST(!xdr_ct_hex_equal_40(h1, "0123"));
    MUST(!xdr_ct_hex_equal_40(h1, "0123456789abcdef0123456789abcdef012345670"));

    // 5) RTP destination IPv4 guard (single-source net_audio_guard.h)
    MUST(!xdr_ipv4_dest_is_allowed(0x00000000U)); // 0.0.0.0
    MUST(!xdr_ipv4_dest_is_allowed(0x00010203U)); // 0.1.2.3 (0.0.0.0/8)
    MUST(!xdr_ipv4_dest_is_allowed(0x7F000001U)); // 127.0.0.1 loopback
    MUST(!xdr_ipv4_dest_is_allowed(0x7FFFFFFEU)); // 127.255.255.254 loopback
    MUST(!xdr_ipv4_dest_is_allowed(0xFFFFFFFFU)); // 255.255.255.255
    MUST(!xdr_ipv4_dest_is_allowed(0xC0A801FFU)); // 192.168.1.255
    MUST(!xdr_ipv4_dest_is_allowed(0xE0000001U)); // 224.0.0.1 multicast
    MUST(!xdr_ipv4_dest_is_allowed(0xF0000001U)); // 240.0.0.1 reserved
    MUST(xdr_ipv4_dest_is_allowed(0xC0A80132U));  // 192.168.1.50
    MUST(xdr_ipv4_dest_is_allowed(0x0A00000AU));  // 10.0.0.10

    // 6) DISC profile bandwidth mapping & @SIG,iq echo formatting
    MUST(xdr_disc_profile_bw_hz("nfm12") == 12000U);
    MUST(xdr_disc_profile_bw_hz("fm48") == 48000U);
    MUST(xdr_disc_profile_bw_hz("off") == 0U);

    // 验证 @SIG,iq,mem 回显携带 tap=i2s_mem，其余子模式保持原格式
    char sig_line[160];
    size_t sig_len = xdr_sig_format_iq_echo("mem", true, 48000U, 0, 40000U, true,
                                            sig_line, sizeof(sig_line));
    MUST(sig_len > 0U &&
         strcmp(sig_line, "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1\n") == 0);
    sig_len = xdr_sig_format_iq_echo("zero_if", false, 48000U, 0, 12000U, true,
                                     sig_line, sizeof(sig_line));
    MUST(sig_len > 0U &&
         strcmp(sig_line, "@SIG,iq,zero_if,fmt=complex_iq,fs=48000,center=0,bw=12000,draft=1\n") == 0);
    sig_len = xdr_sig_format_iq_echo("offset8", false, 48000U, 8000, 17000U, true,
                                     sig_line, sizeof(sig_line));
    MUST(sig_len > 0U &&
         strcmp(sig_line, "@SIG,iq,offset8,fmt=complex_iq,fs=48000,center=8000,bw=17000,draft=1\n") == 0);
    MUST(xdr_sig_format_iq_echo(NULL, true, 48000U, 0, 40000U, true,
                                sig_line, sizeof(sig_line)) == 0U);
    MUST(xdr_sig_format_iq_echo("", true, 48000U, 0, 40000U, true,
                                sig_line, sizeof(sig_line)) == 0U);
    MUST(xdr_sig_format_iq_echo("mem", true, 48000U, 0, 40000U, true,
                                sig_line, 16U) == 0U);

    // 6a2) @INFO 动态快照增量携带 snr=，保持 key=value 向后兼容
    char info_line[192];
    size_t info_len = xdr_info_format_line("FM", "wfm", 87500000U, 236000U,
                                           "off", "off", false, 23,
                                           info_line, sizeof(info_line));
    MUST(info_len > 0U &&
         strcmp(info_line,
                "@INFO,band=FM,mode=wfm,freq=87500000,bw=236000,sig=off,fmt=off,draft=0,snr=23\n") == 0);
    // 负值 SNR 与 draft=1 也按整数原样输出
    info_len = xdr_info_format_line("MW", "am", 7050000U, 12000U,
                                    "iq", "complex_iq", true, -3,
                                    info_line, sizeof(info_line));
    MUST(info_len > 0U &&
         strcmp(info_line,
                "@INFO,band=MW,mode=am,freq=7050000,bw=12000,sig=iq,fmt=complex_iq,draft=1,snr=-3\n") == 0);
    // 非法参数与缓冲不足安全返回 0
    MUST(xdr_info_format_line(NULL, "wfm", 87500000U, 0U, "off", "off", false, 1,
                              info_line, sizeof(info_line)) == 0U);
    MUST(xdr_info_format_line("FM", "", 87500000U, 0U, "off", "off", false, 1,
                              info_line, sizeof(info_line)) == 0U);
    MUST(xdr_info_format_line("FM", "wfm", 87500000U, 0U, "off", "off", false, 1,
                              info_line, 16U) == 0U);

    // 6b) @IQ direct DSP snapshot: pairs parsing, meta/data/END formatting
    uint8_t iq_pairs = 0;
    MUST(xdr_iq_parse_pairs(NULL, &iq_pairs) && iq_pairs == 128U);
    MUST(xdr_iq_parse_pairs("1", &iq_pairs) && iq_pairs == 1U);
    MUST(xdr_iq_parse_pairs("128", &iq_pairs) && iq_pairs == 128U);
    MUST(!xdr_iq_parse_pairs("0", &iq_pairs));
    MUST(!xdr_iq_parse_pairs("129", &iq_pairs));
    MUST(!xdr_iq_parse_pairs("-1", &iq_pairs));
    MUST(!xdr_iq_parse_pairs("abc", &iq_pairs));
    MUST(!xdr_iq_parse_pairs("12x", &iq_pairs));
    MUST(!xdr_iq_parse_pairs("", &iq_pairs));

    char iq_line[192];
    size_t iq_len = xdr_iq_format_meta_line(7U, 3U, 40625U, 7050000, false,
                                            iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,meta,seq=7,tap=dsp_ring,mode=snapshot,pairs=3,fs=40625,center=7050000,inverted=0\n") == 0);
    iq_len = xdr_iq_format_meta_line(9U, 128U, 42187U, -12000, true,
                                     iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,meta,seq=9,tap=dsp_ring,mode=snapshot,pairs=128,fs=42187,center=-12000,inverted=1\n") == 0);
    iq_len = xdr_iq_format_end_line(9U, iq_line, sizeof(iq_line));
    MUST(iq_len > 0U && strcmp(iq_line, "@IQ,END,9\n") == 0);

    const int16_t iq_samples[4] = { 0x0102, -2, (int16_t)0x8000, 0x7FFF };
    iq_len = xdr_iq_format_data_line(9U, 0U, iq_samples, 0U, 2U,
                                     iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,data,9,0,0201feff0080ff7f\n") == 0);
    // Reject out-of-range pair spans and undersized output buffers.
    MUST(xdr_iq_format_data_line(1U, 0U, iq_samples, 127U, 2U,
                                 iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_data_line(1U, 0U, iq_samples, 0U, 1U,
                                 iq_line, 8U) == 0U);
    // Full 16-pair chunk stays well below the 256-byte XDR TX buffer cap.
    int16_t iq_full[4 * 16];
    for (int i = 0; i < 64; i++) {
        iq_full[i] = (int16_t)(i * 257 - 8000);
    }
    iq_len = xdr_iq_format_data_line(4294967295U, 7U, iq_full, 0U, 16U,
                                     iq_line, sizeof(iq_line));
    MUST(iq_len > 0U && iq_len < 200U && iq_line[iq_len - 1U] == '\n');

    // 6c) @IQ,stream multi-block helpers: blocks parsing, stream meta/summary formatting
    uint32_t iq_stream_blocks = 0;
    MUST(xdr_iq_parse_stream_blocks(NULL, &iq_stream_blocks) && iq_stream_blocks == 8U);
    MUST(xdr_iq_parse_stream_blocks("1", &iq_stream_blocks) && iq_stream_blocks == 1U);
    MUST(xdr_iq_parse_stream_blocks("8", &iq_stream_blocks) && iq_stream_blocks == 8U);
    MUST(xdr_iq_parse_stream_blocks("64", &iq_stream_blocks) && iq_stream_blocks == 64U);
    MUST(!xdr_iq_parse_stream_blocks("0", &iq_stream_blocks));
    MUST(!xdr_iq_parse_stream_blocks("65", &iq_stream_blocks));
    MUST(!xdr_iq_parse_stream_blocks("-1", &iq_stream_blocks));
    MUST(!xdr_iq_parse_stream_blocks("abc", &iq_stream_blocks));
    MUST(!xdr_iq_parse_stream_blocks("8x", &iq_stream_blocks));
    MUST(!xdr_iq_parse_stream_blocks("", &iq_stream_blocks));

    iq_len = xdr_iq_format_stream_meta_line(10U, 0U, 8U, 0U, 128U, 40625U,
                                            7050000, false, iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,meta,seq=10,tap=dsp_ring,mode=stream,block=0,blocks=8,t_ms=0,pairs=128,fs=40625,center=7050000,inverted=0\n") == 0);
    iq_len = xdr_iq_format_stream_meta_line(4294967295U, 63U, 64U, 4294967295U, 128U,
                                            42187U, -12000, true,
                                            iq_line, sizeof(iq_line));
    MUST(iq_len > 0U && iq_len < 256U &&
         strcmp(iq_line, "@IQ,meta,seq=4294967295,tap=dsp_ring,mode=stream,block=63,blocks=64,t_ms=4294967295,pairs=128,fs=42187,center=-12000,inverted=1\n") == 0);
    MUST(xdr_iq_format_stream_meta_line(1U, 8U, 8U, 0U, 128U, 40625U, 7050000, false,
                                        iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_meta_line(1U, 0U, 0U, 0U, 128U, 40625U, 7050000, false,
                                        iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_meta_line(1U, 0U, 65U, 0U, 128U, 40625U, 7050000, false,
                                        iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_meta_line(1U, 0U, 8U, 0U, 0U, 40625U, 7050000, false,
                                        iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_meta_line(1U, 0U, 8U, 0U, 128U, 40625U, 7050000, false,
                                        iq_line, 16U) == 0U);

    iq_len = xdr_iq_format_stream_end_line(8U, 0U, 48U, 8U, iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,stream,end,ok=8,failed=0,elapsed_ms=48,avg_block_ms=6.0,blocks=8\n") == 0);
    iq_len = xdr_iq_format_stream_end_line(3U, 1U, 25U, 4U, iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,stream,end,ok=3,failed=1,elapsed_ms=25,avg_block_ms=6.3,blocks=4\n") == 0);
    iq_len = xdr_iq_format_stream_end_line(0U, 0U, 0U, 8U, iq_line, sizeof(iq_line));
    MUST(iq_len > 0U &&
         strcmp(iq_line, "@IQ,stream,end,ok=0,failed=0,elapsed_ms=0,avg_block_ms=0.0,blocks=8\n") == 0);
    MUST(xdr_iq_format_stream_end_line(0U, 0U, 0U, 0U, iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_end_line(0U, 0U, 0U, 65U, iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_end_line(64U, 1U, 10U, 8U, iq_line, sizeof(iq_line)) == 0U);
    MUST(xdr_iq_format_stream_end_line(8U, 0U, 48U, 8U, iq_line, 16U) == 0U);

    // 6d) Merged stream block must be byte-identical to the concatenated lines.
    int16_t iq_block[256];
    for (int i = 0; i < 256; i++) {
        iq_block[i] = (int16_t)((uint16_t)(0x8000U + (uint16_t)i * 521U));
    }
    char iq_ref[XDR_IQ_BLOCK_TX_MAX];
    size_t iq_ref_len = 0U;
    iq_len = xdr_iq_format_stream_meta_line(42U, 3U, 8U, 123U, 128U, 40625U,
                                            7050000, false, iq_ref, sizeof(iq_ref));
    MUST(iq_len > 0U);
    iq_ref_len += iq_len;
    for (uint32_t c = 0U; c < 8U; c++) {
        iq_len = xdr_iq_format_data_line(42U, c, iq_block, c * 16U, 16U,
                                         iq_ref + iq_ref_len,
                                         sizeof(iq_ref) - iq_ref_len);
        MUST(iq_len > 0U);
        iq_ref_len += iq_len;
    }
    iq_len = xdr_iq_format_end_line(42U, iq_ref + iq_ref_len,
                                    sizeof(iq_ref) - iq_ref_len);
    MUST(iq_len > 0U);
    iq_ref_len += iq_len;
    char iq_blk[XDR_IQ_BLOCK_TX_MAX];
    size_t iq_blk_len = xdr_iq_format_stream_block(42U, 3U, 8U, 123U, iq_block,
                                                   128U, 40625U, 7050000,
                                                   false, iq_blk, sizeof(iq_blk));
    MUST(iq_blk_len == iq_ref_len && iq_blk_len > 0U);
    MUST(iq_blk_len + 1U <= XDR_IQ_BLOCK_TX_MAX && iq_blk_len < 1600U);
    MUST(strlen(iq_blk) == iq_blk_len && iq_blk[iq_blk_len] == '\0');
    MUST(memcmp(iq_blk, iq_ref, iq_blk_len + 1U) == 0);
    MUST(xdr_iq_format_stream_block(42U, 3U, 8U, 123U, NULL, 128U, 40625U,
                                    7050000, false, iq_blk, sizeof(iq_blk)) == 0U);
    MUST(xdr_iq_format_stream_block(42U, 8U, 8U, 123U, iq_block, 128U, 40625U,
                                    7050000, false, iq_blk, sizeof(iq_blk)) == 0U);

    // 1d) Verify http_port=0 and rtp_fmt=none are preserved faithfully (P1-7 / P2-4)
    xdr_cap_snapshot_t cap_no_net = cap;
    cap_no_net.http_port = 0U;
    cap_no_net.rtp_push = false;
    cap_no_net.rtsp_port = 0U;
    cap_no_net.rtp_fmt = "none";
    char nonet_lines[XDR_CAP_LINE_COUNT][XDR_CAP_LINE_MAX];
    MUST(xdr_cap_format_lines(&cap_no_net, nonet_lines));
    MUST(strstr(nonet_lines[3], "@CAP,net,http_port=0,") != NULL);
    MUST(strstr(nonet_lines[3], ",rtp_fmt=none\n") != NULL);

    // 7) Line framer: split packets, CRLF collapse, blank-line cancel, and overflow drop (P0-3 / P0-4)
    xdr_line_framer_t fr = {0};
    char out_line[XDR_LINE_FRAMER_CAP];
    xdr_line_framer_reset(&fr);
    MUST(xdr_line_framer_push(&fr, 'T', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '9', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '7', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '5', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '0', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '0', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '\r', out_line, sizeof(out_line)) == XDR_LINE_READY);
    MUST(strcmp(out_line, "T97500") == 0);
    // Trailing '\n' from CRLF must not emit a duplicate blank line.
    MUST(xdr_line_framer_push(&fr, '\n', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    // Standalone blank line emits XDR_LINE_EMPTY exactly once.
    MUST(xdr_line_framer_push(&fr, '\r', out_line, sizeof(out_line)) == XDR_LINE_EMPTY);
    MUST(out_line[0] == '\0');
    MUST(xdr_line_framer_push(&fr, '\n', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '\n', out_line, sizeof(out_line)) == XDR_LINE_EMPTY);
    // Overlong line (>255 B) drains to EOL and emits XDR_LINE_OVERFLOW_DROPPED instead of truncating.
    for (int i = 0; i < 300; i++) {
        MUST(xdr_line_framer_push(&fr, 'A', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    }
    MUST(xdr_line_framer_push(&fr, '\n', out_line, sizeof(out_line)) == XDR_LINE_OVERFLOW_DROPPED);
    // Subsequent valid line works cleanly after overflow recovery.
    MUST(xdr_line_framer_push(&fr, 'x', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr, '\n', out_line, sizeof(out_line)) == XDR_LINE_READY);
    MUST(strcmp(out_line, "x") == 0);

    // 7b) Non-disconnect transports (USB/BLE) keep dropping >4351 B lines until real EOL (NEW-P1-4)
    xdr_line_framer_t fr_usb = {0};
    fr_usb.keep_dropping_on_flood = true;
    xdr_line_framer_reset(&fr_usb); // Must preserve keep_dropping_on_flood.
    MUST(fr_usb.keep_dropping_on_flood);
    for (int i = 0; i < 5000; i++) {
        MUST(xdr_line_framer_push(&fr_usb, 'A', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    }
    const char *tail = "T97500";
    for (size_t i = 0; tail[i] != '\0'; i++) {
        MUST(xdr_line_framer_push(&fr_usb, tail[i], out_line, sizeof(out_line)) == XDR_LINE_NONE);
    }
    MUST(xdr_line_framer_push(&fr_usb, '\n', out_line, sizeof(out_line)) == XDR_LINE_OVERFLOW_DROPPED);
    MUST(xdr_line_framer_push(&fr_usb, 'x', out_line, sizeof(out_line)) == XDR_LINE_NONE);
    MUST(xdr_line_framer_push(&fr_usb, '\n', out_line, sizeof(out_line)) == XDR_LINE_READY);
    MUST(strcmp(out_line, "x") == 0);

    // 1e) feat= includes cw_narrow when SSB/CW supported (P2-2)
    MUST(strstr(lines[1], "cw_narrow") != NULL);

    // 8) Layer A I<31..1000> strict interval validation
    int32_t iv = 0;
    MUST(!xdr_parse_strict_i32("30", false, 31, 1000, &iv));
    MUST(xdr_parse_strict_i32("31", false, 31, 1000, &iv) && iv == 31);
    MUST(xdr_parse_strict_i32("1000", false, 31, 1000, &iv) && iv == 1000);
    MUST(!xdr_parse_strict_i32("1001", false, 31, 1000, &iv));
    MUST(!xdr_parse_strict_i32("abc", false, 31, 1000, &iv));
    MUST(!xdr_parse_strict_i32("", false, 31, 1000, &iv));

    // 9) @TIME protocol parse/format + RBAC
    MUST((XDR_PERM_REMOTE_OWNER & xdr_ext_required_perm("@TIME", true)) == XDR_PERM_TUNER_WRITE);
    MUST((XDR_PERM_GUEST & xdr_ext_required_perm("@TIME", true)) == 0U);
    char time_action[16];
    MUST(xdr_time_parse_action("BPC", time_action, sizeof(time_action)) &&
         strcmp(time_action, "bpc") == 0);
    MUST(xdr_time_parse_action("jjy40", time_action, sizeof(time_action)) &&
         strcmp(time_action, "jjy40") == 0);
    MUST(xdr_time_parse_action("status", time_action, sizeof(time_action)) &&
         strcmp(time_action, "status") == 0);
    MUST(xdr_time_parse_action("sync", time_action, sizeof(time_action)) &&
         strcmp(time_action, "sync") == 0);
    MUST(xdr_time_parse_action("off", time_action, sizeof(time_action)) &&
         strcmp(time_action, "off") == 0);
    MUST(!xdr_time_parse_action("", time_action, sizeof(time_action)));
    MUST(!xdr_time_parse_action("bpc,1", time_action, sizeof(time_action)));
    MUST(!xdr_time_parse_action("jjy", time_action, sizeof(time_action)));
    MUST(!xdr_time_parse_action("start", time_action, sizeof(time_action)));
    MUST(!xdr_time_parse_action("bpc", time_action, 2U));

    xdr_time_status_t tst = {
        .station = "bpc",
        .freq_hz = 68500U,
        .state = "receiving",
        .sec = 12U,
        .frame_len = 20U,
        .locked = false,
        .frames = 1U,
        .err = 0U,
        .utc = "2024-02-29T05:46:00Z",
        .local = "2024-02-29T13:46:00+08:00",
    };
    char time_line[256];
    size_t tlen = xdr_time_format_status(&tst, time_line, sizeof(time_line));
    MUST(tlen > 0U && time_line[tlen - 1U] == '\n');
    MUST(strcmp(time_line,
                "@TIME,station=bpc,freq=68500,state=receiving,sec=12/20,"
                "locked=0,frames=1,err=0,utc=2024-02-29T05:46:00Z,"
                "local=2024-02-29T13:46:00+08:00\n") == 0);
    tst.station = "off";
    tst.freq_hz = 0U;
    tst.state = "idle";
    tst.locked = true;
    tst.sec = 0U;
    tst.frame_len = 0U;
    tlen = xdr_time_format_status(&tst, time_line, sizeof(time_line));
    MUST(tlen > 0U && strstr(time_line, "@TIME,station=off,freq=0,state=idle,sec=0/0,locked=1,") != NULL);
    MUST(xdr_time_format_status(NULL, time_line, sizeof(time_line)) == 0U);
    MUST(xdr_time_format_status(&tst, time_line, 8U) == 0U);

    // 10) V 衰减按上游公式对齐到最近 6 dB 档并限幅 36 dB（V 硬件下发单测）
    MUST(xdr_align_attenuation_db(0) == 0U);
    MUST(xdr_align_attenuation_db(1) == 0U);
    MUST(xdr_align_attenuation_db(2) == 0U);
    MUST(xdr_align_attenuation_db(3) == 6U);
    MUST(xdr_align_attenuation_db(4) == 6U);
    MUST(xdr_align_attenuation_db(8) == 6U);
    MUST(xdr_align_attenuation_db(9) == 12U);
    MUST(xdr_align_attenuation_db(18) == 18U);
    MUST(xdr_align_attenuation_db(19) == 18U);
    MUST(xdr_align_attenuation_db(21) == 24U);
    MUST(xdr_align_attenuation_db(100) == 36U);

    // 11) RDS err_a==3 过滤 + 连续同 PI 多组均产生 P+R
    MUST(xdr_rds_block_a_valid(0x0000U));
    MUST(xdr_rds_block_a_valid(0x4000U)); // err_a=1
    MUST(xdr_rds_block_a_valid(0x8000U)); // err_a=2
    MUST(!xdr_rds_block_a_valid(0xC000U)); // err_a=3 -> 丢弃
    MUST(!xdr_rds_block_a_valid(0xFFFFU));
    MUST(xdr_rds_pack_error_bits(0x3F00U) == 0x3FU);
    MUST(xdr_rds_pack_error_bits(0xC000U) == 0x00U);
    uint16_t pi = 0x1234U;
    uint16_t b1 = 0x0101U, b2 = 0x0102U, c = 0x2222U, d = 0x3333U;
    uint8_t pe = xdr_rds_pack_error_bits(0x0000U);
    char p_line[8], r_line[20];
    MUST(!xdr_rds_group_changed(b1, c, d, pe, 0U, 0U, 0U, 0U) == false);
    for (int g = 0; g < 2; g++) {
        uint16_t b = (g == 0) ? b1 : b2;
        MUST(xdr_rds_group_changed(b, c, d, pe, (g == 0) ? 0U : b1, c, d, pe));
        MUST(xdr_rds_block_a_valid(0x0000U));
        MUST(xdr_rds_format_pi_line(pi, p_line, sizeof(p_line)) == 6U);
        MUST(strcmp(p_line, "P1234\n") == 0);
        MUST(xdr_rds_format_group_line(b, c, d, pe, r_line, sizeof(r_line)) == 16U);
        MUST(strcmp(r_line, (g == 0) ? "R01012222333300\n" : "R01022222333300\n") == 0);
    }
    MUST(xdr_rds_format_pi_line(pi, p_line, 5U) == 0U);
    MUST(xdr_rds_format_group_line(b1, c, d, pe, r_line, 10U) == 0U);

    // 12) 立体声标志：B0 s/m、B1 S/M、B2 M、AM m
    MUST(xdr_stereo_flag_char(false, false, false, true) == 's');
    MUST(xdr_stereo_flag_char(false, false, false, false) == 'm');
    MUST(xdr_stereo_flag_char(false, true, false, true) == 'S');
    MUST(xdr_stereo_flag_char(false, true, false, false) == 'M');
    MUST(xdr_stereo_flag_char(false, false, true, true) == 'M');
    MUST(xdr_stereo_flag_char(true, false, false, true) == 'm');

    return 0;
}
'''
    targets = [
        ("headless_esp32s3", ["-DCONFIG_TEF_BOARD_HEADLESS_ESP32S3=1"], "1", "/ws/audio", "8554", "1"),
        ("display_esp32s3", ["-DCONFIG_TEF_BOARD_DISPLAY_ESP32S3=1", "-DCONFIG_TEF_UI_ENABLED=1"], "1", "/ws/audio", "8554", "1"),
        ("dp666", ["-DCONFIG_TEF_BOARD_DP666=1"], "0", "", "0", "0"),
        ("pe5pvb_esp32_ili9341", ["-DCONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341=1"], "0", "", "0", "0"),
    ]
    with tempfile.TemporaryDirectory() as tmpdir:
        src_path = Path(tmpdir) / "proto_v1_check.c"
        src_path.write_text(harness, encoding="utf-8")
        for board_name, defines, want_i2s, want_ws, want_rtsp, want_rtp in targets:
            bin_path = Path(tmpdir) / f"proto_v1_{board_name}"
            compile_cmd = [
                cc, "-Wall", "-Wextra", "-Werror", "-O2",
                "-fsanitize=address,undefined",
                f"-I{REPO_ROOT / 'main'}",
                f"-I{REPO_ROOT / 'components' / 'tuner_frontend'}",
                *defines,
                str(src_path),
                str(REPO_ROOT / "main" / "xdr_proto_util.c"),
                "-o", str(bin_path),
            ]
            res = subprocess.run(compile_cmd, capture_output=True, text=True)
            if not checker.check(
                res.returncode == 0,
                f"xdr_proto_util host build ({board_name}) clean under ASan/UBSan",
                res.stderr.strip(),
            ):
                continue
            run_res = subprocess.run([str(bin_path)], capture_output=True, text=True)
            out_lines = [ln for ln in run_res.stdout.splitlines() if ln]
            ok = (
                run_res.returncode == 0
                and len(out_lines) == 5
                and all(len(ln) + 1 < 220 for ln in out_lines)
                and out_lines[0].startswith(f"@CAP,proto=1,fw=0.1.0-alpha.1,board={board_name},")
                and out_lines[1].startswith("@CAP,rx,bands=")
                and "dsp_ring_iq" in out_lines[1]
                and f",i2s={want_i2s}," in out_lines[2]
                and "paths=af|disc|if|iq," in out_lines[2]
                and "iq_modes=mem|zero_if|offset6|offset8|offset12," in out_lines[2]
                and "sig_bw=12|17,iq_draft=1" in out_lines[2]
                and f"audio_ws={want_ws},rtsp_port={want_rtsp},rtp_push={want_rtp}," in out_lines[3]
                and "audio_http=" not in out_lines[3]
                and out_lines[4] == "@CAP,END"
            )
            checker.check(
                ok,
                f"@CAP proto=1 + RBAC + strict-int + guard ({board_name}): i2s={want_i2s}, audio_ws={want_ws!r}",
                f"rc={run_res.returncode} stderr={run_res.stderr.strip()!r} lines={out_lines!r}",
            )


def static_checks(checker):
    core_path = REPO_ROOT / "main" / "xdr_core.c"
    usb_path = REPO_ROOT / "main" / "xdr_usb.c"

    for path in (core_path, usb_path):
        if not checker.check(path.is_file(), f"file exists: {path.relative_to(REPO_ROOT)}"):
            return None, None

    core = core_path.read_text(encoding="utf-8")
    usb = usb_path.read_text(encoding="utf-8")
    proto_util_src = (REPO_ROOT / "main" / "xdr_proto_util.c").read_text(encoding="utf-8")

    # ---- xdr_core.c: handshake and command dispatch ----
    drive_block = slice_function(core, "void xdr_core_drive(")
    checker.check("line[0] == 'x' && line[1] == '\\0'" in drive_block,
                  "xdr_core: handshake 'x' requires exact single-char line")
    checker.check("xdr_core_on_attach(c)" in drive_block,
                  "xdr_core: handshake calls xdr_core_on_attach")
    checker.check("if (n >= 0)" in drive_block,
                  "xdr_core: blank-line cancel (n == 0) reaches xdr_core_handle_line")
    checker.check("TUNER_XDR_AUDIO_MODE_FORCED_MONO) ? 1 : 2" in core,
                  "xdr_core: send_xdr_b_state_client preserves B2 MPX on reconnect")
    checker.check("state.active_band == TEF_BAND_FM || state.active_band == TEF_BAND_OIRT" in core,
                  "xdr_core: RDS P/R push enabled for OIRT band")
    checker.check("tuner_controller_enter_iq_mode_bw(" in core,
                  "xdr_core: @SIG,if/iq auto-switches non-AM demod on LW/MW/SW")
    checker.check("broadcast_sig_off_ext(" in core,
                  "xdr_core: Layer A T/M exiting @SIG broadcasts @SIG,off")
    checker.check("bandwidth_khz == 28U" in core and "if (is_wfm)" in core
                  and "am_bw = (bandwidth_khz == 0U) ? 4U : bandwidth_khz" in core,
                  "xdr_core: Layer A W supports FM 28..48k narrow and AM W0 defaults to 4k")
    checker.check("const bool is_opt_query = (strcasecmp(cmd, \"@OPT\") == 0 && count == 2);" in core,
                  "xdr_core: @SIG allows all bare read-only @OPT,<key> queries")
    checker.check("out->http_port = wifi_on ? 80U : 0U;" in core,
                  "xdr_core: @CAP reports http_port=0 when Wi-Fi is off")
    checker.check('xdr_parse_strict_i32(arg, false, 0, 2, &mode)' in core
                  and 'xdr_parse_strict_i32(arg, false, 0, 2, &val)' in core,
                  "xdr_core: Layer A B and D strictly bounded to 0..2")
    usb_cdc_src = (REPO_ROOT / "main" / "usb_cdc.c").read_text(encoding="utf-8")
    ble_src = (REPO_ROOT / "main" / "xdr_ble.c").read_text(encoding="utf-8")
    sys_src = (REPO_ROOT / "main" / "xdr_sys.c").read_text(encoding="utf-8")
    tuner_ctl_src = (REPO_ROOT / "components" / "tuner_frontend" / "tuner_controller.c").read_text(encoding="utf-8")
    checker.check("xdr_line_framer_push(" in usb_cdc_src and "line_too_long" in usb_cdc_src
                  and "keep_dropping_on_flood = true" in usb_cdc_src
                  and "s_rx_framer_mux" in usb_cdc_src,
                  "usb_cdc: thread-safe xdr_line_framer_t keeps dropping on flood")
    checker.check("xdr_line_framer_push(" in ble_src and "line_too_long" in ble_src
                  and "keep_dropping_on_flood = true" in ble_src,
                  "xdr_ble: xdr_line_framer_t keeps dropping on flood")
    checker.check("seek_profile_for(" in tuner_ctl_src
                  and "TUNER_RULE_FM_RATED_MIN_KHZ" in tuner_ctl_src
                  and "TUNER_RULE_SW_RATED_MAX_KHZ" in tuner_ctl_src,
                  "tuner_controller: FM/AM seek uses rated broadcast bounds")
    checker.check('strcasecmp(op, "password")' not in sys_src
                  and 'strcasecmp(op, "enable") == 0 || strcasecmp(op, "set")' not in sys_src
                  and 'strcasecmp(op, "set") == 0 || strcasecmp(op, "enable")' not in sys_src,
                  "xdr_sys: retired ble/tcp verb synonyms removed")
    checker.check("net_audio_ipv4_dest_is_allowed(" in sys_src,
                  "xdr_sys: net_audio host validates IPv4 address")
    rules_h = (REPO_ROOT / "components" / "tuner_frontend" / "tuner_rules.h").read_text(encoding="utf-8")
    checker.check("#define TUNER_RULE_LW_MIN_KHZ       5U" in rules_h
                  and "#define TUNER_RULE_SW_MAX_KHZ       32766U" in rules_h
                  and "#define TUNER_RULE_FM_MIN_KHZ       46000U" in rules_h
                  and "#define TUNER_RULE_FM_MAX_KHZ       327100U" in rules_h
                  and "#define TUNER_RULE_AIR_MIN_KHZ      108000U" in rules_h
                  and "#define TUNER_RULE_AIR_MAX_KHZ      327100U" in rules_h,
                  "tuner_rules.h: full unlocked AM/FM/AIR frequency ranges enabled")
    checker.check("->pre_handshake_line" not in drive_block
                  and "pre_handshake_line" not in (REPO_ROOT / "main" / "xdr_transport.h").read_text(encoding="utf-8"),
                  "xdr_core/xdr_transport: retired empty pre_handshake_line hook removed")
    checker.check("c->active = true" in drive_block,
                  "xdr_core: handshake marks session active")
    checker.check("xdr_core_push_status(c)" in drive_block,
                  "xdr_core: periodic status push wired")

    attach_block = slice_function(core, "void xdr_core_on_attach(")
    checker.check('"OK\\n"' in attach_block,
                  "xdr_core: attach sends OK frame")
    checker.check("send_xdr_tune_state_client(c)" in attach_block,
                  "xdr_core: attach sends T<freq>,<step>")
    checker.check("send_xdr_b_state_client(c)" in attach_block,
                  "xdr_core: attach sends B<mode>")

    handle_block = slice_function(core, "static void handle_xdr_command(")
    checker.check("switch (cmd)" in handle_block,
                  "xdr_core: command dispatcher switch present")
    case_labels = set(re.findall(r"case '(.)':", handle_block))
    for cmd in REQUIRED_XDR_COMMANDS:
        checker.check(cmd in case_labels,
                      f"xdr_core: legacy command case '{cmd}'")
    for sub in ["a", "b", "c", "f", "w", "z", "m"]:
        checker.check(f"case '{sub}':" in handle_block,
                      f"xdr_core: scanner command case S{sub}")
    checker.check(r"case '\0':" in handle_block,
                  "xdr_core: single-pass scanner command S")

    # x / V / X semantics & strict integer parsing
    x_case = re.search(r"case 'x': \{(.*?)\n    \}", handle_block, re.S)
    checker.check(x_case is not None and "OK" in x_case.group(1)
                  and "send_xdr_tune_state_client" in x_case.group(1)
                  and "send_xdr_b_state_client" in x_case.group(1),
                  "xdr_core: 'x' re-dumps OK + T + B")
    v_case = re.search(r"case 'V': \{(.*?)\n    \}", handle_block, re.S)
    v_text = v_case.group(1) if v_case else ""
    checker.check("arg[0] == '?'" not in v_text and "arg[0] == 'Q'" not in v_text
                  and "xdr_parse_strict_i32" in v_text
                  and "xdr_align_attenuation_db" in v_text
                  and "tef6686_set_attenuation(aligned)" in v_text
                  and "esp_err_to_name(verr)" in v_text,
                  "xdr_core: legacy V?/VQ retired; V applies real TEF6686 attenuation and echoes only on success")
    checker.check("xdr_reset_alignment_on_tune(" in handle_block and 'tef6686_set_attenuation(0)' in core,
                  "xdr_core: T/M/@TUNE/@BAND restore RF attenuation V0 after tune")
    checker.check("atoi(" not in handle_block and "strtol(" not in handle_block
                  and "strtoul(" not in handle_block,
                  "xdr_core: all numeric standard XDR commands use strict integer parsing (zero atoi/strtol)")
    checker.check("xdr_std_required_perm" in handle_block,
                  "xdr_core: centralized RBAC enforced on standard XDR commands")
    checker.check("c->active = false" in handle_block,
                  "xdr_core: X disconnects session")

    # Golden command response formats and value mappings.
    tune_dump = slice_function(core, "static void send_xdr_tune_state_client(")
    checker.check(r'"T%" PRIu32 ",%" PRIu32 "\n"' in tune_dump,
                  "xdr_core: T<freq>,<step> frame format")
    checker.check("band == TEF_BAND_LW" in core and "? 1U : 10U" in core,
                  "xdr_core: T step 1 kHz AM / 10 kHz FM")
    checker.check('"M%" PRId32 "\\nT%" PRIu32 ",%" PRIu32 "\\n"' in handle_block,
                  "xdr_core: M<mode> + T<freq>,<step> response")
    checker.check('"B%" PRId32 "\\n"' in handle_block and "audio_mode = TUNER_XDR_AUDIO_MODE_MPX" in handle_block,
                  "xdr_core: B<0|1|2> output mode response")
    checker.check('"A%" PRId32 "\\n"' in handle_block and "xdr_parse_strict_i32(arg, false, 0, 3, &agc)" in handle_block,
                  "xdr_core: A<0..3> AGC response")
    checker.check('"D%" PRId32 "\\n"' in handle_block and "deemp = 50" in handle_block
                  and "deemp = 75" in handle_block,
                  "xdr_core: D<val> deemphasis response")
    checker.check('"W%" PRId32 "\\n"' in handle_block and "bandwidth_khz == 3" in core
                  and "bandwidth_khz == 4" in core and "bandwidth_khz == 6" in core
                  and "bandwidth_khz == 8" in core,
                  "xdr_core: W<val> bandwidth response (AM 3/4/6/8)")
    checker.check('"Y%" PRId32 "\\n"' in handle_block and '"Y0\\n"' in handle_block,
                  "xdr_core: Y volume / Y0 mute response")
    checker.check('"Q%" PRId32 "\\n"' in handle_block
                  and "tuner_controller_set_stereo_squelch(true)" in handle_block
                  and "tuner_controller_set_stereo_squelch(false)" in handle_block
                  and "xdr_parse_strict_i32(arg, true, -120, 1000, &value)" in handle_block,
                  "xdr_core: Q<0 stereo squelch / Q0 off / Q>0 signal squelch response")
    checker.check('"F%" PRId32 "\\n"' in handle_block,
                  "xdr_core: F<idx> FM filter response")
    checker.check('"G%c%c\\n"' in handle_block and "arg[0] != '0' && arg[0] != '1'" in handle_block,
                  "xdr_core: strict 2-bit G<00|01|10|11> EQ/iMS response")
    checker.check('"H%d\\n"' in handle_block,
                  "xdr_core: H autosquelch response")
    checker.check('"I%u\\n"' in handle_block and "fm_scan_sensitivity" not in core,
                  "xdr_core: I<31..1000> interval only (I<1..30> dual semantics removed)")
    checker.check('"J%d\\n"' in handle_block,
                  "xdr_core: J DX-scan response")
    checker.check('"K%u\\n"' in handle_block,
                  "xdr_core: K scan-hold response")
    checker.check('"Z%" PRId32 "\\n"' in handle_block,
                  "xdr_core: Z antenna response")
    c_case = re.search(r"case 'C': \{(.*?)\n    \}", handle_block, re.S)
    c_text = c_case.group(1) if c_case else ""
    checker.check("xdr_parse_strict_i32(arg, false, 0, 2, &rotator)" in c_text
                  and '"C%" PRId32 "\\n"' in c_text
                  and "app_settings_start_seek" not in c_text
                  and "tuner_controller_abort_seek" not in c_text,
                  "xdr_core: C0/C1/C2 rotator compat echo (no seek side effects)")
    checker.check('"E_BUSY\\n"' in handle_block and '"E_SCAN\\n"' in core,
                  "xdr_core: E_BUSY/E_SCAN error frames")
    checker.check('"B%" PRId32 "\\n"' in handle_block
                  and "xdr_parse_strict_i32(arg, false, 0, 2, &mode)" in handle_block,
                  "xdr_core: B mode strictly bounded to 0/1/2")

    # Scanners (seek-complete C0 push removed: C0/C1/C2 are rotator compat echo).
    checker.check('xdr_client_tx_str(owner, "U")' in core
                  and 'xdr_client_tx(owner, chunk' in core
                  and r'"%s%" PRIu32 "=%d"' in core,
                  "xdr_core: U scan start and U<freq>=<level> samples")
    checker.check("c->last_seeking && !state.seeking" not in core
                  and 'xdr_client_tx_str_drop(c, "C0\\n")' not in core,
                  "xdr_core: no C0 seek-complete push")

    # 15 Hz status push frame formats (single trailing newline).
    push_block = slice_function(core, "static void push_status(")
    checker.check("xdr_stereo_flag_char(" in push_block
                  and "TUNER_XDR_AUDIO_MODE_FORCED_MONO" in push_block
                  and "settings.audio_mode == TUNER_XDR_AUDIO_MODE_MPX" in push_block,
                  "xdr_core: S stereo flags B0 s/m, B1 S/M, B2 M")
    checker.check(r'"S%c%s,%u,%u,%u\n"' in push_block
                  and r'"S%c%s,%u,%u,%u\n\n"' not in push_block,
                  "xdr_core: S<stereo><level>,<wam>,<usn>,<bw>\\n single-LF format")
    checker.check(r'"%s%d.%d"' in core,
                  "xdr_core: level one-decimal dBf formatting")
    checker.check("xdr_rds_format_pi_line(" in push_block
                  and "xdr_rds_format_group_line(" in push_block
                  and "xdr_rds_block_a_valid(" in push_block
                  and "xdr_client_tx_drop(c, p_line, p_len)" in push_block
                  and "xdr_client_tx_drop(c, r_line, r_len)" in push_block
                  and "c->rds_group_seen = true" in push_block,
                  "xdr_core: RDS P+R paired push, same-PI no dedup, err_a==3 filtered")
    checker.check(r'"P%04X\n"' in proto_util_src and r'"R%04X%04X%04X%02X\n"' in proto_util_src,
                  "xdr_proto_util: P<PI>/R<B><C><D><EE> formatters")
    checker.check("status_interval_ms = 67" in core
                  and "status_interval_ms = (uint32_t)value" in handle_block,
                  "xdr_core: default 67 ms (~15 Hz) status interval")
    checker.check('case \'I\':' in handle_block and "xdr_parse_strict_i32(arg, false, 31, 1000, &value)" in handle_block,
                  "xdr_core: I<31..1000> strict status interval")
    checker.check('case \'S\':' in handle_block and 's_scan_state.repeat = (arg[0] == \'m\')' in handle_block,
                  "xdr_core: S single-pass / Sm repeat scan")

    # ---- Transport RBAC + retired bare two-letter USB management commands ----
    for retired in RETIRED_BARE_USB_HANDLERS:
        checker.check(retired not in usb,
                      f"xdr_usb: retired bare two-letter handler {retired} removed")
    checker.check("XDR_PERM_USB_ALL" in usb,
                  "xdr_usb: client initialized with XDR_PERM_USB_ALL")
    checker.check("xdr_core_drive(&s_client, &last_push_ms)" in usb,
                  "xdr_usb: reactor drives XDR core")
    checker.check("usb_cdc_client_tx" in usb,
                  "xdr_usb: USB CDC tx bound to transport")

    tcp = (REPO_ROOT / "main" / "xdr_tcp.c").read_text(encoding="utf-8")
    ble = (REPO_ROOT / "main" / "xdr_ble.c").read_text(encoding="utf-8")
    checker.check("XDR_PERM_REMOTE_OWNER" in tcp and "xdr_ct_hex_equal_40" in tcp,
                  "xdr_tcp: XDR_PERM_REMOTE_OWNER RBAC + constant-time SHA-1 check")
    checker.check("XDR_PERM_REMOTE_OWNER" in ble,
                  "xdr_ble: XDR_PERM_REMOTE_OWNER RBAC")

    xdr_sys = (REPO_ROOT / "main" / "xdr_sys.c").read_text(encoding="utf-8")
    for dom in REQUIRED_SYS_DOMAINS:
        checker.check(f'strcasecmp(domain, "{dom}") == 0' in xdr_sys,
                      f"xdr_sys: @SYS domain '{dom}' registered")
    checker.check("!BOARD_HAS_I2S_AUDIO" in xdr_sys and '"no_i2s"' in xdr_sys,
                  "xdr_sys: audio/net_audio/rtsp gated by BOARD_HAS_I2S_AUDIO")

    net_audio_src = (REPO_ROOT / "components" / "tuner_frontend" / "net_audio.c").read_text(
        encoding="utf-8"
    )
    checker.check('#include "net_audio_guard.h"' in net_audio_src
                  and "net_audio_ipv4_dest_is_allowed" in net_audio_src,
                  "net_audio: shares single-source net_audio_guard.h blocking 0/8, 127/8, broadcast, multicast")

    esp_usb_desc = (REPO_ROOT / "components" / "tuner_frontend" / "usb_audio_desc.h").read_text(encoding="utf-8")
    stm32_usb_desc = (REPO_ROOT / "other" / "firmware-tef6686-stm32" / "tef6686-stm32-ssb" / "tusb_config.h").read_text(encoding="utf-8")
    checker.check("AUDIO_FUNC_IO_BOX" in esp_usb_desc
                  and "AUDIO_TERM_TYPE_EXT_LINE_CONNECTOR" in esp_usb_desc
                  and "0x0603" in esp_usb_desc
                  and "AUDIO_FUNC_MICROPHONE" not in esp_usb_desc
                  and "AUDIO_TERM_TYPE_IN_GENERIC_MIC" not in esp_usb_desc,
                  "usb_audio_desc: ESP32 UAC2 declares IO Box + Line-In (0x0603)")
    checker.check("AUDIO_FUNC_IO_BOX" in stm32_usb_desc
                  and "AUDIO_TERM_TYPE_EXT_LINE_CONNECTOR" in stm32_usb_desc
                  and "0x0603" in stm32_usb_desc
                  and "AUDIO_FUNC_MICROPHONE" not in stm32_usb_desc
                  and "AUDIO_TERM_TYPE_IN_GENERIC_MIC" not in stm32_usb_desc,
                  "stm32 tusb_config: UAC2 declares IO Box + Line-In (0x0603)")

    # ---- STM32 @IQ DSP Ring IQ contract (tap=dsp_ring) ----
    stm32_src = REPO_ROOT / "other" / "firmware-tef6686-stm32" / "tef6686-stm32-ssb" / "src"
    stm32_proto = (stm32_src / "xdr_proto.c").read_text(encoding="utf-8")
    stm32_dsp = (stm32_src / "tef6686_dsp.c").read_text(encoding="utf-8")
    stm32_dsp_h = (stm32_src / "tef6686_dsp.h").read_text(encoding="utf-8")
    stm32_stream = (stm32_src / "tef6686_patch_stream.c").read_text(encoding="utf-8")
    stm32_stream_h = (stm32_src / "tef6686_patch_stream.h").read_text(encoding="utf-8")
    stm32_verify = (REPO_ROOT / "other" / "firmware-tef6686-stm32" / "verify_patches.py").read_text(encoding="utf-8")
    stm32_host = (REPO_ROOT / "other" / "firmware-tef6686-stm32" / "test_patch_stream_host.c").read_text(encoding="utf-8")
    checker.check('str_ieq(tok[0], "@IQ")' in stm32_proto
                  and "handle_ext_iq" in stm32_proto
                  and "handle_ext_iq_stream" in stm32_proto
                  and 'usage=@IQ,<read|stream|stop>[,<pairs|blocks>]' in stm32_proto,
                  "stm32 xdr_proto: @IQ read/stream/stop registered with usage contract")
    checker.check('iq_emit_meta_snapshot' in stm32_proto
                  and 'iq_emit_meta_stream' in stm32_proto
                  and '"@IQ,meta,seq="' in stm32_proto
                  and ',tap=dsp_ring,mode=' in stm32_proto
                  and 'usb_cdc_puts("@IQ,data,")' in stm32_proto
                  and 'usb_cdc_puts("@IQ,END,")' in stm32_proto
                  and 'usb_cdc_puts("@IQ,stream,end,ok=")' in stm32_proto
                  and ',avg_block_ms=' in stm32_proto
                  and ',blocks=' in stm32_proto
                  and 'usb_cdc_puts("@IQ,stop' in stm32_proto,
                  "stm32 xdr_proto: @IQ meta/data/END/stream,end/stop frame formats match ESP32")
    checker.check('pairs=%' not in stm32_proto
                  and "IQ_MAX_PAIRS       128U" in stm32_proto
                  and "IQ_PAIRS_PER_LINE  16U" in stm32_proto
                  and "IQ_STREAM_DEFAULT_BLOCKS 8U" in stm32_proto
                  and "IQ_STREAM_MAX_BLOCKS     64U" in stm32_proto
                  and 'dsp_ring_iq_requires_non_wfm' in stm32_proto
                  and 'dsp_ring_iq_raw_active' in stm32_proto
                  and 'ext_err("busy")' in stm32_proto
                  and 'ext_err2("unsupported", "chip")' in stm32_proto,
                  "stm32 xdr_proto: @IQ ranges, WFM rejection, @SIG mutex, busy and chip errors")
    checker.check('feat=cw_narrow' in stm32_proto
                  and 'usb_cdc_puts("|dsp_ring_iq")' in stm32_proto
                  and 'poll_line(&empty)' in stm32_proto
                  and 'handle_xdr_line(s_line, false)' in stm32_proto
                  and 'usb_cdc_tx_available() > 256U' in stm32_proto,
                  "stm32 xdr_proto: @CAP feat=dsp_ring_iq + stream input polling/abort + CDC TX chunk pacing")
    checker.check('TEF_PATCH_LIVE   = 32' in stm32_stream_h
                  and 'liveSnapDelta205' in stm32_stream
                  and 'liveSnapDeltaSsb205' in stm32_stream
                  and 'liveSnapDeltaAm102' in stm32_stream
                  and 'liveSnapDeltaNfm102' in stm32_stream
                  and 'live_snapshot_delta' in stm32_verify
                  and 'liveSnapDelta205' in stm32_verify
                  and 'liveSnapDeltaAm102' in stm32_verify,
                  "stm32 patches: TEF_PATCH_LIVE reuses liveAudio tables + verified 2-word snapshot deltas")
    checker.check('tef_dsp_ring_iq_prepare' in stm32_dsp
                  and 'tef_dsp_ring_iq_capture' in stm32_dsp
                  and 'tef_dsp_ring_iq_stop' in stm32_dsp
                  and 'tef_mem_read_burst' in stm32_dsp
                  and '0xFAU, 0x81U' in stm32_dsp
                  and 'TEF_RING_READER205_VEC 0x63A7U' in stm32_dsp
                  and 'TEF_MEM_GUARD_L    0x2E61U' in stm32_dsp
                  and 'TEF_MEM_GUARD_R    0x52B3U' in stm32_dsp
                  and 'TEF_DSP_RING_IQ_PAIRS 128U' in stm32_dsp_h,
                  "stm32 dsp: DSP Ring IQ engine with 4-word 0xFA81 bursts, V205 probe and ring guards")
    ring_start = stm32_dsp.find("bool tef_dsp_ring_iq_prepare(void)")
    ring_end = stm32_dsp.find("bool tef_dsp_ring_iq_active(void)")
    ring_body = stm32_dsp[ring_start:ring_end] if 0 <= ring_start < ring_end else ""
    checker.check(bool(ring_body)
                  and "tef_disable_postprocessing_raw" not in ring_body
                  and "tef_set_audio_ptrs" not in ring_body
                  and "stm32_i2s_set_iq_mem_gain" not in ring_body
                  and "tef_mem_arm(is_nfm, is_ssb)" in ring_body
                  and "TEF_PATCH_LIVE" in ring_body,
                  "stm32 dsp: @IQ TEF_PATCH_LIVE leaves audio pointers/mute/gain untouched")
    checker.check('test_dsp_ring_iq' in stm32_host
                  and 'test_ring_iq_for_chip' in stm32_host
                  and '@IQ,read,3' in stm32_host
                  and '@IQ,stream,2' in stm32_host
                  and 'dsp_ring_iq_requires_non_wfm' in stm32_host
                  and 'dsp_ring_iq_raw_active' in stm32_host,
                  "stm32 host test: DSP Ring IQ read/stream/stop, WFM/@SIG rejection and @CAP feat coverage")
    checker.check("volatile uint8_t diff" in proto_util_src
                  and '#include "net_audio_guard.h"' in proto_util_src,
                  "xdr_proto_util: volatile constant-time SHA-1 guard & shared net_audio_guard.h")

    # ---- Clean-slate v1: @CAP proto=1, dynamic @INFO, @SIG, @BW, @DIAG, @SYS ----
    checker.check('strcasecmp(cmd, "@SIG") == 0' in core
                  and 'strcasecmp(cmd, "@INFO") == 0' in core
                  and 'strcasecmp(cmd, "@DIAG") == 0' in core
                  and 'xdr_sys_handle_line' in core,
                  "xdr_core: @SIG / @INFO / @DIAG / @SYS dispatch registered")
    checker.check('strcasecmp(cmd, "@IQ") == 0' in core
                  and 'ext_handle_iq' in core
                  and 'tuner_spectrum_capture_dsp_ring_iq_raw' in core
                  and 'xdr_iq_format_meta_line' in core
                  and 'xdr_iq_format_data_line' in core
                  and 'strcasecmp(cmd, "@IQ") == 0 ||' in core,
                  "xdr_core: @IQ,read direct DSP snapshot registered and raw-mode exempt")
    spectrum_src = (REPO_ROOT / "components" / "tuner_frontend" / "tuner_spectrum.c").read_text(
        encoding="utf-8"
    )
    checker.check('strcasecmp(tokens[1], "stream") == 0' in core
                  and 'ext_handle_iq_stream' in core
                  and 'tuner_spectrum_stream_dsp_ring_iq_raw' in core
                  and 'xdr_iq_parse_stream_blocks' in core
                  and 'xdr_iq_format_stream_meta_line' in core
                  and 'xdr_iq_format_stream_end_line' in core
                  and 'usage=@IQ,<read|stream|stop>' in core,
                  "xdr_core: @IQ,stream multi-block stream registered with summary/error path")
    checker.check('tuner_spectrum_stream_dsp_ring_iq_raw' in spectrum_src
                  and 'tef6686_dsp_ring_iq_stream_begin' in spectrum_src
                  and 'tef6686_dsp_ring_iq_stream_next' in spectrum_src
                  and 'ext_iq_stream_on_block' in core,
                  "tuner_spectrum: @IQ,stream prepares once then triggers blocks in a loop")
    tef_src = (REPO_ROOT / "components" / "tef6686" / "tef6686.c").read_text(encoding="utf-8")
    checker.check('tef6686_dsp_ring_iq_stream_begin' in tef_src
                  and 'tef6686_dsp_ring_iq_stream_next' in tef_src
                  and 'tef_dsp_ring_iq_prepare_locked' in tef_src
                  and 'tef_dsp_ring_iq_poll_locked' in tef_src,
                  "tef6686: stream prepare/poll helpers share single capture engine with rollback")
    enter_start = tef_src.find("esp_err_t tef6686_lf_time_enter(")
    enter_end = tef_src.find("esp_err_t tef6686_lf_time_read(", enter_start)
    enter_src = tef_src[enter_start:enter_end] if enter_start >= 0 and enter_end > enter_start else ""
    checker.check("freq_hz - 700U" in enter_src
                  and "tune_hz < TEF_FREQ_AM_MIN_HZ" in enter_src
                  and "#define TEF_FREQ_AM_MIN_HZ" in tef_src
                  and "5000UL" in tef_src
                  and "tef6686_tune_hz(tune_hz, TEF_DEMOD_USB" in enter_src
                  and "TEF_DEMOD_AM" not in enter_src
                  and "tef6686_set_tone_step(700)" in enter_src,
                  "tef6686: LF time enter uses USB SetFreqFine at freq_hz-700Hz with tone_step=700 and 5 kHz floor")
    checker.check('strcasecmp(cmd, "@DISC")' not in core
                  and 'strcasecmp(cmd, "@FILTER")' not in core
                  and 'strcasecmp(cmd, "@DBG")' not in core,
                  "xdr_core: retired @DISC / @FILTER / @DBG commands removed")
    checker.check("offset=" not in core and "experimental=" not in core,
                  "xdr_core: duplicate echo keys offset= and experimental= removed")
    checker.check("xdr_ext_required_perm" in core and 'ext_send_error(e, "denied")' in core,
                  "xdr_core: centralized RBAC enforced on @ extensions")
    checker.check("xdr_info_format_line" in core
                  and '"@INFO,band=%s,mode=%s,freq=%" PRIu32 ",bw=%" PRIu32' in proto_util_src
                  and '",sig=%s,fmt=%s,draft=%d,snr=%d\\n"' in proto_util_src,
                  "xdr_core/xdr_proto_util: @INFO emits dynamic runtime snapshot with trailing snr=")
    checker.check('"@SIG,disc,%s,fmt=real_disc' in core
                  and '"@SIG,if,fmt=real_if' in core
                  and 'xdr_sig_format_iq_echo(sub_name, mode == TEF_IQ_MEMORY,' in core
                  and '"@SIG,iq,%s,tap=i2s_mem,fmt=complex_iq' in proto_util_src
                  and '"@SIG,iq,%s,fmt=complex_iq' in proto_util_src
                  and '"@SIG,off,fmt=off' in core,
                  "xdr_core/xdr_proto_util: flat @SIG echo formats with matching @SIG prefix and tap=i2s_mem on mem")
    checker.check("wifi_manager_is_enabled()" in core,
                  "xdr_core: @CAP,net gates network audio endpoints by wifi_manager_is_enabled()")
    checker.check("arg[0] != '\\0' && !xdr_parse_strict_i32(arg, false, 0, 2, &value)" in handle_block
                  and "arg[0] != '\\0' && !xdr_parse_strict_i32(arg, false, 0, 1, &value)" in handle_block,
                  "xdr_core: bare H/J toggle preserved while rejecting non-numeric garbage")
    mode_fn = slice_function(core, "static void ext_handle_mode(")
    checker.check('strcasecmp(arg, "disc")' not in mode_fn
                  and 'strcasecmp(arg, "iq")' not in mode_fn
                  and 'tuner_demod_from_name' in mode_fn,
                  "xdr_core: @MODE is pure demod (iq/disc removed)")
    checker.check('ext_send_error_detail(e, "band", "iq_am_band_only")' in core
                  and 'ext_send_error_detail(e, "band", "disc_fm_only")' in core
                  and 'ext_send_error_detail(e, "band", "disc_am_only")' in core
                  and 'ext_send_error_detail(e, "band", "demod_band_mismatch")' in core
                  and 'ext_send_error_detail(e, "unsupported", "chip")' in core
                  and 'ext_send_error_detail(e, "unsupported", "profile")' in core
                  and 'ext_send_error_detail(e, "failed", "nomem")' in core,
                  "xdr_core: @ERR normalized to 12 fixed codes with detail in 3rd token")
    checker.check('"@ERR,range,line_too_long\\n"' in tcp and "pre_handshake_line" not in tcp,
                  "xdr_tcp: @ERR,range,line_too_long and empty hook removed")
    checker.check("pre_handshake_line" not in usb and "pre_handshake_line" not in ble,
                  "xdr_usb/xdr_ble: empty pre_handshake_line hook removed")
    checker.check('tuner_controller_set_cw_narrow' in core and 'ext_handle_bw' in core,
                  "xdr_core: @BW absorbs CW narrow and echoes effective Hz")
    cap_fn = slice_function(core, "static void ext_handle_cap(")
    checker.check("xdr_cap_collect_snapshot" in cap_fn
                  and "xdr_cap_format_lines" in cap_fn,
                  "xdr_core: @CAP uses shared snapshot + multi-line proto=1 formatter")
    checker.check("out->has_dsp_ring_iq = caps.supports_dsp_ring_iq;" in core
                  and "out->iq_mem = have_iq && iq.memory_iq_supported;" in core,
                  "xdr_core: @CAP snapshot wires dsp_ring_iq and iq_mem from chip capabilities")
    check_proto_v1_host_suite(checker)
    checker.check('tuner_controller_set_disc_profile' in core
                  and 'tuner_controller_enter_iq_mode_bw' in core,
                  "xdr_core: raw mode controller wiring")
    checker.check('raw_control_cmd' in core and 'xdr_raw_mode_active' in core,
                  "xdr_core: raw mode command guard")
    web = (REPO_ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    checker.check("xdr_cap_collect_snapshot" in web
                  and '"has_i2s_audio"' in web
                  and 'cJSON_AddBoolToObject(caps_obj, "i2s"' in web,
                  "web_server: /api/state capabilities shares xdr_cap_collect_snapshot & /api/system exposes has_i2s_audio")
    checker.check('"/audio"' not in web
                  and "h_get_http_audio" not in web
                  and "http_audio_session_free" not in web
                  and "http_audio_on_fd_closed" not in web
                  and "diag_audio_http_" not in web
                  and "web_audio_stream_handler" in web,
                  "web_server: legacy GET /audio endpoint and its session/task/diagnostics fully removed")
    checker.check("diag_audio_ws_active" in web
                  and "diag_audio_ws_kicked_sessions" in web
                  and "config.lru_purge_enable  = true" in web
                  and "config.max_open_sockets = 8" in web,
                  "web_server: single /ws/audio diagnostics and socket/LRU headroom configured")
    ws_src = (REPO_ROOT / "main" / "web_audio_stream.c").read_text(encoding="utf-8")
    checker.check("web_audio_kick_policy_accept" in ws_src
                  and "web_audio_kick_policy_release" in ws_src
                  and "web_audio_kick_policy_is_active" in ws_src
                  and "ws kick old session=" in ws_src
                  and "httpd_sess_trigger_close(kick_hd[i], kick_fd[i])" in ws_src
                  and "s_policy.kicked_count" in ws_src,
                  "web_audio_stream: /ws/audio single-active kick-old via shared pure-C policy + diagnostics")
    checker.check('fmt == NULL || fmt[0] == \'\\0\' || strcasecmp(fmt, "adpcm") == 0' in ws_src
                  and '*out = WEB_AUDIO_CODEC_ADPCM;' in ws_src
                  and 'strcasecmp(fmt, "pcm") == 0' in ws_src
                  and 'web_audio_codec_t codec = WEB_AUDIO_CODEC_ADPCM;' in ws_src,
                  "web_audio_stream: omitted /ws/audio fmt defaults to ADPCM, explicit fmt=pcm stays lossless")
    index_html = (REPO_ROOT / "main" / "html" / "index.html").read_text(encoding="utf-8")
    checker.check('<option value="adpcm" selected>ADPCM</option>' in index_html
                  and "($('audioFmt') || {}).value || 'adpcm'" in index_html,
                  "web_ui: audio format select defaults to ADPCM with `?fmt=pcm` opt-in lossless")
    kick_test = (REPO_ROOT / "scripts" / "test_web_audio_kick_policy.c")
    policy_src = (REPO_ROOT / "main" / "web_audio_kick_policy.c")
    checker.check(kick_test.exists() and policy_src.exists()
                  and "web_audio_kick_policy_accept" in policy_src.read_text(encoding="utf-8"),
                  "web_audio_kick_policy: pure-C kick policy + host unit test present")
    checker.check('"raw_mode"' in web and '"disc_profile"' in web
                  and '"iq_bw_khz"' in web,
                  "web_server: /api/state raw_mode/disc_profile/iq_bw_khz appended")
    checker.check('"raw_mode"' in web and '"disc_profile"' in web
                  and '"iq_bw_khz"' in web and "tuner_controller_set_disc_profile" in web
                  and "tuner_controller_enter_iq_preferred" in web,
                  "web_server: /api/tuner-ext raw mode controls")

    # IMA-ADPCM codec parity: the browser AudioWorklet decoder must use the
    # exact same step/index tables as the C encoder.
    ima_c = (REPO_ROOT / "components" / "tuner_frontend" / "ima_adpcm.c").read_text(
        encoding="utf-8"
    )
    index_html = (REPO_ROOT / "main" / "html" / "index.html").read_text(
        encoding="utf-8"
    )

    def c_int_array(src, name):
        match = re.search(
            rf"static\s+const\s+\w+\s+{re.escape(name)}\s*\[\s*\d+\s*\]\s*=\s*\{{(.*?)\}};",
            src,
            re.S,
        )
        return [int(x) for x in re.findall(r"-?\d+", match.group(1))] if match else None

    def js_int_array(src, name):
        match = re.search(
            rf"const\s+{re.escape(name)}\s*=\s*\[(.*?)\]\s*;",
            src,
            re.S,
        )
        return [int(x) for x in re.findall(r"-?\d+", match.group(1))] if match else None

    c_step = c_int_array(ima_c, "s_step_table")
    js_step = js_int_array(index_html, "IMA_STEP")
    c_index = c_int_array(ima_c, "s_index_table")
    js_index = js_int_array(index_html, "IMA_INDEX")
    checker.check(
        c_step is not None and js_step is not None
        and len(c_step) == 89 and js_step == c_step and js_step[7] == 14,
        "ima_adpcm: C/JS step table 89 entries identical (index 7 == 14)",
        f"c_len={len(c_step) if c_step else None} js_len={len(js_step) if js_step else None}",
    )
    checker.check(
        c_index is not None and js_index is not None
        and len(c_index) == 16 and js_index == c_index,
        "ima_adpcm: C/JS index table 16 entries identical",
        f"c={c_index} js={js_index}",
    )
    checker.check(
        "FM:[46000000,327100000]" in index_html
        and "extSubbandHint" in index_html
        and 'id="instExt"' in index_html,
        "web_ui: FM range unlocked to 46-327.1 MHz with non-blocking EXT sub-band badge",
    )

    tef_c = (REPO_ROOT / "components" / "tef6686" / "tef6686.c").read_text(
        encoding="utf-8"
    )
    checker.check(
        "tef_enable_all" in tef_c
        and "0xF0, 0x39, 0xCC, 0x1C" in tef_c
        and "0xA1, 0xEC, 0x50, 0xF6" in tef_c
        and "0xFA, 0x01, 0x01, 0x00, 0x00, 0x00, 0x03" in tef_c
        and "700, 600, 500, 400" in tef_c
        and "100, 75, 50, 25" in tef_c,
        "tef6686: PE5PVB v3.0.0 FMSI unlock codes and 4-band blend parameters present",
    )
    checker.check(
        'strcasecmp(cmd, "@OPT") == 0' in core
        and 'strcasecmp(cmd, "@CFG")' not in core
        and 'strcasecmp(cmd, "@DECODER")' not in core
        and 'strcasecmp(cmd, "@DEC")' not in core
        and 'strcasecmp(cmd, "@STEP")' not in core
        and 'strcasecmp(cmd, "@MUTE_TUNE")' not in core
        and 'strcasecmp(cmd, "@SSB_AGC")' not in core
        and 'strcasecmp(cmd, "@SAM_SIDE")' not in core
        and 'strcasecmp(cmd, "@POLAR")' not in core
        and 'strcasecmp(cmd, "@FMSI")' not in core
        and 'ext_send_error_detail(e, "unsupported", key)' in core,
        "xdr_core: unified @OPT handler replaces retired @CFG/@DECODER/@DEC/@STEP/@MUTE_TUNE/@SSB_AGC/@SAM_SIDE/@POLAR/@FMSI",
    )
    checker.check(
        'is_opt_query' in core
        and '"@OPT,step,' in core
        and '"@OPT,mute_tune,' in core
        and '"@OPT,ssb_agc,' in core
        and '"@OPT,sam_side,' in core
        and '"@OPT,polar,' in core
        and '"@OPT,fmsi,' in core
        and '"@OPT,decoder,off\\n"' in core
        and '"@OPT,decoder,%s,' in core
        and '"@OPT,decoder_text,%s,%s\\n"' in core
        and '"@OPT,dec,' not in core
        and '"@DECODER,' not in core
        and '"@DEC,' not in core
        and 'app_settings_set_fmsi' in core
        and '"fmsi"' in web
        and 'app_settings_set_fmsi' in web,
        "opt: @OPT keys (step/mute_tune/ssb_agc/sam_side/polar/fmsi/decoder/decoder_text) and raw-mode fmsi query guard present",
    )
    # P0 parity: CW 200 Hz narrow, 7 headless control-plane options, DSP fine tuning.
    bw_fn = slice_function(core, "static void ext_handle_bw(")
    eff_fn = slice_function(core, "static uint32_t ext_effective_bw_hz(")
    checker.check('return 200U;' in eff_fn and 'eff_effective_bw' not in eff_fn
                  and 'hz <= 300U' in bw_fn and 'effective_hz = 200U;' in bw_fn,
                  "xdr_core: @BW,200 enables CW 200 Hz narrow and echoes @BW,200")
    opt_keys = [
        "cw_narrow", "am_nr", "am_nb", "am_cochannel", "rds_raw", "pi_squelch", "eon_ta",
        "fm_nb", "highcut_level", "highcut_offset", "lowcut_on", "lowcut_max", "lowcut_min",
        "stereo_level", "st_hiblend_level", "st_hiblend_offset", "am_attenuation",
        "fm_level_offset", "am_level_offset", "fm_extend_bw",
    ]
    missing_opt = [
        k for k in opt_keys
        if f'"@OPT,{k},' not in core or f'strcasecmp(key, "{k}")' not in core
    ]
    checker.check(not missing_opt,
                  "xdr_core: @OPT supports 7 headless controls + 13 DSP fine-tuning keys",
                  f"missing={missing_opt}")
    checker.check('ext_opt_parse_bool' in core and 'ext_opt_parse_i32' in core
                  and 'app_settings_set_dsp_settings' in core,
                  "xdr_core: @OPT validates booleans/integers and persists DSP tuning")
    web_c = (REPO_ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    web_keys = ["cw_narrow", "am_nr", "am_nb", "am_cochannel", "rds_raw",
                "pi_squelch", "eon_ta", "fm_nb", "highcut_level", "highcut_offset",
                "lowcut_on", "lowcut_max", "lowcut_min", "stereo_level",
                "st_hiblend_level", "st_hiblend_offset", "am_attenuation",
                "fm_level_offset", "am_level_offset", "fm_extend_bw"]
    missing_web = [
        k for k in web_keys
        if f'cJSON_AddNumberToObject(root, "{k}"' not in web_c
        and f'cJSON_AddBoolToObject(root, "{k}"' not in web_c
    ]
    checker.check(not missing_web,
                  "web_server: /api/state + /api/tuner-ext expose 7 controls and DSP fine tuning",
                  f"missing={missing_web}")
    checker.check('"/api/rds2"' in web_c and '"/api/rds2/logo"' in web_c
                  and 'h_get_rds2' in web_c and 'h_get_rds2_logo' in web_c
                  and 'logo_not_ready' in web_c,
                  "web_server: GET /api/rds2 and /api/rds2/logo (404 until complete) registered")
    tef_c = (REPO_ROOT / "components" / "tef6686" / "tef6686.c").read_text(encoding="utf-8")
    checker.check('out->supports_rds2 = true;' in tef_c
                  and 'tef6686_rds2_start(' in tef_c
                  and 'tef6686_rds2_read(' in tef_c
                  and 'tef6686_rds2_switch(' in tef_c
                  and 'tef6686_rds2_step(' in tef_c,
                  "tef6686: RDS2 V102/V205 start/stop/read/switch/step wired and supports_rds2=true")
    checker.check('tef_cnr_measure_strength' in tef_c
                  and 'tef_cnr_measure_phase' in tef_c
                  and 'tef_cnr_snr_db(&s_cnr_state)' in tef_c
                  and 's_am_nr_enabled ? TEF_AM_NR_MAX_CUT_DB : 12.0f' in tef_c
                  and 's_iq_active || s_disc_active' in tef_c,
                  "tef6686: MeasureStrength/MeasurePhase CNR, AM 12/20 dB cut and raw bypass wired")

    return core_path, usb_path


class ReferenceXdrParser:
    """Self-contained legacy XDR-GTK frame parser verifying mixed @-frame safety."""

    STEREO_MAP = {"s": "stereo", "m": "mono", "S": "pilotForcedMono", "M": "forcedMono"}

    def __init__(self, sink):
        self.sink = sink

    @staticmethod
    def _parse_int(text):
        if not text or not re.fullmatch(r"-?\d+", text):
            return None
        return int(text, 10)

    def parse(self, line):
        self.sink["onRaw"](line)
        if not line:
            return
        cmd = line[0]
        rest = line[1:]

        if cmd == "O":
            if rest == "K":
                self.sink["onOk"]()
        elif cmd == "X":
            if rest == "":
                self.sink["onDisconnect"]()
        elif cmd == "E":
            if rest.startswith("_"):
                self.sink["onError"](rest[1:])
        elif cmd == "T":
            parts = rest.split(",")
            if len(parts) == 2:
                freq = self._parse_int(parts[0])
                step = self._parse_int(parts[1])
                if freq is not None and step is not None:
                    self.sink["onFreq"](freq, step)
        elif cmd == "M":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onMode"](val)
        elif cmd == "S":
            if len(rest) >= 2 and rest[0] in self.STEREO_MAP:
                fields = rest[1:].split(",")
                if len(fields) == 4:
                    try:
                        level = float(fields[0])
                        wam = int(fields[1], 10)
                        usn = int(fields[2], 10)
                        bw = int(fields[3], 10)
                    except ValueError:
                        return
                    self.sink["onSignal"]({
                        "stereo": self.STEREO_MAP[rest[0]],
                        "level": level,
                        "wam": wam,
                        "usn": usn,
                        "bw": bw,
                    })
        elif cmd == "P":
            if len(rest) == 4 and re.fullmatch(r"[0-9A-Fa-f]{4}", rest):
                self.sink["onPi"](int(rest, 16), rest.upper())
        elif cmd == "R":
            if len(rest) in (14, 18) and re.fullmatch(r"[0-9A-Fa-f]+", rest):
                b = int(rest[0:4], 16)
                c = int(rest[4:8], 16)
                d = int(rest[8:12], 16)
                err = int(rest[12:14], 16)
                self.sink["onRds"]({"b": b, "c": c, "d": d, "err": err})
        elif cmd == "U":
            if rest:
                self.sink["onScan"](rest)
        elif cmd == "C":
            if rest == "0":
                self.sink["onSeekDone"]()
        elif cmd == "V":
            if rest == "0":
                self.sink["onAlignPass"]()
        elif cmd == "Y":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onVolume"](val)
        elif cmd == "D":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onDeemphasis"](val)
        elif cmd == "A":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onAgc"](val)
        elif cmd == "W":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onBandwidth"](val)
        elif cmd == "Q":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onSquelch"](val)
        elif cmd == "B":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onOutputMode"](val)
        elif cmd == "Z":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onAntenna"](val)
        elif cmd == "F":
            val = self._parse_int(rest)
            if val is not None:
                self.sink["onFilter"](val)
        elif cmd == "G":
            if rest in ("00", "01", "10", "11"):
                self.sink["onEqIms"]({"eq": rest[0] == "1", "ims": rest[1] == "1"})
        else:
            # Unknown and @-prefixed extension frames are safely ignored by legacy parsers.
            return


def protocol_stream_checks(checker):
    def make_sink():
        calls = []
        raw = []

        def rec(name):
            return lambda *args: calls.append((name, *args))

        names = [
            "onOk", "onDisconnect", "onError", "onFreq", "onMode",
            "onSignal", "onPi", "onRds", "onScan", "onSeekDone", "onAlignPass",
            "onVolume", "onDeemphasis", "onAgc", "onBandwidth", "onSquelch",
            "onOutputMode", "onAntenna", "onFilter", "onEqIms",
        ]
        sink = {"onRaw": lambda line: raw.append(line)}
        for name in names:
            sink[name] = rec(name)
        return sink, calls, raw

    expected = [
        ("OK", [("onOk",)]),
        ("T87500,10", [("onFreq", 87500, 10)]),
        ("T144,1", [("onFreq", 144, 1)]),
        ("M0", [("onMode", 0)]),
        ("M1", [("onMode", 1)]),
        ("Ss-12.3,15,20,236", [("onSignal", {"stereo": "stereo", "level": -12.3, "wam": 15, "usn": 20, "bw": 236})]),
        ("SS-12.3,15,20,236", [("onSignal", {"stereo": "pilotForcedMono", "level": -12.3, "wam": 15, "usn": 20, "bw": 236})]),
        ("SM-12.3,15,20,236", [("onSignal", {"stereo": "forcedMono", "level": -12.3, "wam": 15, "usn": 20, "bw": 236})]),
        ("Sm45.0,1,2,3", [("onSignal", {"stereo": "mono", "level": 45.0, "wam": 1, "usn": 2, "bw": 3})]),
        ("P1A2B", [("onPi", 0x1A2B, "1A2B")]),
        ("R0001ABCD12340F", [("onRds", {"b": 1, "c": 0xABCD, "d": 0x1234, "err": 0x0F})]),
        ("R0001ABCD12340F0000", [("onRds", {"b": 1, "c": 0xABCD, "d": 0x1234, "err": 0x0F})]),
        ("U87500=12,87600=15", [("onScan", "87500=12,87600=15")]),
        ("C0", [("onSeekDone",)]),
        ("V0", [("onAlignPass",)]),
        ("Y50", [("onVolume", 50)]),
        ("D1", [("onDeemphasis", 1)]),
        ("A2", [("onAgc", 2)]),
        ("W200", [("onBandwidth", 200)]),
        ("Q-1", [("onSquelch", -1)]),
        ("B0", [("onOutputMode", 0)]),
        ("Z1", [("onAntenna", 1)]),
        ("F3", [("onFilter", 3)]),
        ("G11", [("onEqIms", {"eq": True, "ims": True})]),
        ("G00", [("onEqIms", {"eq": False, "ims": False})]),
        ("E_BUSY", [("onError", "BUSY")]),
        ("E_SCAN", [("onError", "SCAN")]),
        ("X", [("onDisconnect",)]),
    ]

    ignored = [
        "",
        "ZZZ",
        "R123",
        "G12",
        "Q",
        "unknown-legacy-line",
        "@CAP,proto=1,fw=0.1.0-alpha.1,board=headless_esp32s3,chip=TEF6686,patch=205,rtc=none",
        "@CAP,rx,bands=fm|lw|mw|sw|oirt|air,demod=wfm|nfm|am|sam|usb|lsb|cw|rtty|psk,am_flt=14,fm_flt=5,feat=fmsi_locked|mpx|sweep|polar|dec",
        "@CAP,sig,i2s=1,fs=48000,paths=af|disc|if|iq,disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,iq_modes=zero_if|offset6|offset8|offset12,sig_bw=12|17,iq_draft=1",
        "@CAP,net,http_port=80,audio_ws=/ws/audio,rtsp_port=8554,rtp_push=1,rtp_port=5004,rtp_fmt=l16_48k_2ch",
        "@CAP,END",
        "@INFO,band=FM,mode=wfm,freq=87500000,bw=0,sig=off,fmt=off,draft=0",
        "@INFO,band=FM,mode=wfm,freq=87500000,bw=236000,sig=off,fmt=off,draft=0,snr=23",
        "@DIAG,op=0002,id=0008/0205/0205,q=0000,0000,0000,0000,0000,0000,0000",
        "@SYS,wifi,mode=APSTA,connected=1",
        "@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0",
        "@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1",
        "@SIG,iq,zero_if,fmt=complex_iq,fs=48000,center=0,bw=12000,draft=1",
        "@SIG,disc,fm28,fmt=real_disc,fs=48000,center=0,bw=28000,draft=0",
        "@IQ,meta,seq=1,tap=dsp_ring,mode=snapshot,pairs=128,fs=40625,center=7050000,inverted=0",
        "@IQ,data,1,0,0201feff0080ff7f",
        "@IQ,END,1",
        "@IQ,meta,seq=3,tap=dsp_ring,mode=stream,block=0,blocks=2,t_ms=0,pairs=128,fs=40625,center=7050000,inverted=0",
        "@IQ,data,3,0,0201feff0080ff7f",
        "@IQ,END,3",
        "@IQ,meta,seq=4,tap=dsp_ring,mode=stream,block=1,blocks=2,t_ms=7,pairs=128,fs=40625,center=7050000,inverted=0",
        "@IQ,data,4,0,0201feff0080ff7f",
        "@IQ,END,4",
        "@IQ,stream,end,ok=2,failed=0,elapsed_ms=13,avg_block_ms=6.5,blocks=2",
        "@IQ,stream,end,ok=1,failed=1,elapsed_ms=8,avg_block_ms=4.0,blocks=2",
        "@IQ,stop",
        "@ERR,state,dsp_ring_iq_requires_non_wfm",
        "@ERR,denied,local_admin_only",
        "@OPT,decoder_text,CW,CQ DE TEF",
        "@OPT,decoder_text,RTTY,HELLO WORLD",
        "@OPT,decoder_text,PSK31,CQ 73",
        "@OPT,decoder,cw",
        "@MODE,cw",
        "@TUNE,14074000",
        "@ERR,band,iq_am_band_only",
        "@ERR,range",
        "@ERR,unsupported,profile",
        "@OPT,decoder_text,CW,00112233445566778899aabbccddeeff",
    ]

    legacy_ok = True
    for line, want in expected:
        sink, calls, raw = make_sink()
        ReferenceXdrParser(sink).parse(line)
        if calls != want or raw != [line]:
            legacy_ok = False
            checker.check(False, f"reference parser legacy frame {line!r}",
                          f"got={calls!r} want={want!r}")
    checker.check(legacy_ok, f"reference parser: all {len(expected)} legacy XDR frames parsed cleanly")

    ignored_ok = True
    for line in ignored:
        sink, calls, raw = make_sink()
        ReferenceXdrParser(sink).parse(line)
        if calls or raw != [line]:
            ignored_ok = False
            checker.check(False, f"reference parser ignored/@ frame {line!r}",
                          f"unexpected calls={calls!r}")
    checker.check(ignored_ok, f"reference parser: all {len(ignored)} malformed/@ extension frames safely ignored")

    mixed = []
    for i, (line, _) in enumerate(expected):
        mixed.append(line)
        if i % 2 == 0:
            mixed.append("@CAP,proto=1,fw=0.1.0-alpha.1,board=headless_esp32s3,chip=TEF6686,patch=205,rtc=none")
            mixed.append(f"@CAP,sig,i2s={i % 2},fs=48000,paths=af|disc|if,disc=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48,iq_modes=,sig_bw=12|17,iq_draft=0")
            mixed.append("@CAP,END")
            mixed.append("@SIG,if,fmt=real_if,fs=48000,center=12000,bw=12000,draft=0")
            mixed.append(f"@OPT,decoder_text,CW,CQ DE TEF {i}")
            if i % 4 == 0:
                mixed.append("@SIG,off,fmt=off,fs=48000,center=0,bw=0,draft=0")
            if i % 3 == 0:
                mixed.append("@SIG,disc,fm28")
            if i % 3 == 1:
                mixed.append("@SIG,disc,nfm17")
            if i % 5 == 0:
                mixed.append("@SIG,if,17")
                mixed.append("@SIG,iq,mem,tap=i2s_mem,fmt=complex_iq,fs=48000,center=0,bw=40000,draft=1")
            if i % 5 == 1:
                mixed.append("@BW,4000")
            if i % 4 == 1:
                mixed.append("@IQ,meta,seq=2,tap=dsp_ring,mode=snapshot,pairs=2,fs=40625,center=7050000,inverted=0")
                mixed.append(f"@IQ,data,2,0,0201feff{i:04x}")
                mixed.append("@IQ,END,2")
                mixed.append(f"@IQ,meta,seq={100 + i},tap=dsp_ring,mode=stream,block=0,blocks=2,t_ms=0,pairs=128,fs=40625,center=7050000,inverted=0")
                mixed.append(f"@IQ,data,{100 + i},0,0201feff{i:04x}")
                mixed.append(f"@IQ,END,{100 + i}")
                mixed.append(f"@IQ,meta,seq={101 + i},tap=dsp_ring,mode=stream,block=1,blocks=2,t_ms=7,pairs=128,fs=40625,center=7050000,inverted=0")
                mixed.append(f"@IQ,data,{101 + i},0,0201feff{i:04x}")
                mixed.append(f"@IQ,END,{101 + i}")
                mixed.append("@IQ,stream,end,ok=2,failed=0,elapsed_ms=13,avg_block_ms=6.5,blocks=2")

    sink, calls, raw = make_sink()
    parser = ReferenceXdrParser(sink)
    totals = {}
    mixed_ok = True
    for line in mixed:
        before = len(calls)
        parser.parse(line)
        if line.startswith("@") and len(calls) != before:
            mixed_ok = False
        for item in calls[before:]:
            totals[item[0]] = totals.get(item[0], 0) + 1

    expected_totals = {}
    for _, want in expected:
        for item in want:
            expected_totals[item[0]] = expected_totals.get(item[0], 0) + 1

    checker.check(
        mixed_ok and totals == expected_totals and len(raw) == len(mixed),
        f"reference parser: mixed legacy + @ extension stream ({len(mixed)} frames, {len(totals)} handlers)",
        f"totals={totals} expected={expected_totals}",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="CI gate mode: concise output, non-zero on any failure")
    args = parser.parse_args()

    checker = Checker(verbose=not args.check)
    if not args.check:
        print("== XDR/FMDX protocol compatibility checks ==")
        print(f"repo: {REPO_ROOT}")

    static_checks(checker)
    protocol_stream_checks(checker)

    summary = (f"XDR compatibility: {checker.passed} passed, "
               f"{checker.failed} failed")
    if checker.failed:
        print(f"FAILED: {summary}", file=sys.stderr)
        return 1
    print(summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
