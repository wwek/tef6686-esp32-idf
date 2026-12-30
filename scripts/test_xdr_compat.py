#!/usr/bin/env python3
"""Host-side XDR/FMDX protocol compatibility regression checks.

This script freezes the Phase 0/1 USB CDC control-plane contract and verifies
that new protocol extensions (for example Phase 2C `@CAP` / `@DEC` and Phase 3
`@IQ`) cannot silently break the legacy XDR-GTK frames or legacy client parsers.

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
# commands, V covers both V? and VQ, and x/X are handshake/re-dump/disconnect.
REQUIRED_XDR_COMMANDS = [
    "T", "M", "A", "B", "D", "W", "Y", "Q", "F", "G", "H", "I", "J", "K",
    "S", "C", "Z", "V", "X", "x",
]

REQUIRED_PRE_HANDSHAKE_COMMANDS = [
    "VI", "AI", "AS", "AD", "TI", "TS", "SI", "SR", "PI", "PR",
    "WI", "WE", "WM", "WF", "WC",
    # Existing Phase 1 management extensions that must not regress either.
    "BI", "BE", "NI", "NE", "NP", "NT",
    "OI", "OE", "OH", "OP", "OT",
    "RI", "RE", "RP",
]

PRE_HANDSHAKE_PATTERNS = {
    "VI": r'strcmp\(line,\s*"VI"\)',
    "AI": r'strcmp\(line,\s*"AI"\)',
    "AS": r'strncmp\(line,\s*"AS",\s*2\)',
    "AD": r'strcmp\(line,\s*"AD"\)',
    "TI": r'strcmp\(line,\s*"TI"\)',
    "TS": r'strncmp\(line,\s*"TS",\s*2\)',
    "SI": r'strcmp\(line,\s*"SI"\)',
    "SR": r'strcmp\(line,\s*"SR"\)',
    "PI": r'strcmp\(line,\s*"PI"\)',
    "PR": r'strcmp\(line,\s*"PR"\)',
    "WI": r'strcmp\(line,\s*"WI"\)',
    "WE": r'strncmp\(line,\s*"WE",\s*2\)',
    "WM": r'strncmp\(line,\s*"WM",\s*2\)',
    "WF": r'strncmp\(line,\s*"WF",\s*2\)',
    "WC": r'strcmp\(line,\s*"WC"\)',
    "BI": r'strcmp\(line,\s*"BI"\)',
    "BE": r'strncmp\(line,\s*"BE",\s*2\)',
    "NI": r'strcmp\(line,\s*"NI"\)',
    "NE": r'strncmp\(line,\s*"NE",\s*2\)',
    "NP": r'strncmp\(line,\s*"NP",\s*2\)',
    "NT": r'strncmp\(line,\s*"NT",\s*2\)',
    "OI": r'strcmp\(line,\s*"OI"\)',
    "OE": r'strncmp\(line,\s*"OE",\s*2\)',
    "OH": r'strncmp\(line,\s*"OH",\s*2\)',
    "OP": r'strncmp\(line,\s*"OP",\s*2\)',
    "OT": r'strncmp\(line,\s*"OT",\s*2\)',
    "RI": r'strcmp\(line,\s*"RI"\)',
    "RE": r'strncmp\(line,\s*"RE",\s*2\)',
    "RP": r'strncmp\(line,\s*"RP",\s*2\)',
}

PRE_HANDSHAKE_HANDLERS = [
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

REQUIRED_PUSH_FRAMES = ["S", "P", "R", "U", "C0"]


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


def extract_cap_template(core_text):
    """Extract the @CAP format string literal from main/xdr_core.c."""
    marker = 'ext_printf(e,'
    search_from = 0
    while True:
        idx = core_text.find(marker, search_from)
        if idx < 0:
            return None
        quote = core_text.find('"', idx + len(marker))
        if quote >= 0:
            candidate = extract_c_string_literals(core_text, quote)
            if candidate.startswith("@CAP,"):
                return candidate
        search_from = idx + len(marker)


def validate_cap_template(core_text):
    """Validate the @CAP response template as comma-separated key=value fields."""
    fmt = extract_cap_template(core_text)
    if fmt is None:
        return False, "@CAP template not found"
    fmt = fmt.rstrip("\r\n")
    tokens = fmt.split(",")
    if not tokens or tokens[0] != "@CAP":
        return False, f"first token {tokens[0] if tokens else ''!r} != @CAP"
    seen = set()
    for token in tokens[1:]:
        if "=" not in token:
            return False, f"malformed @CAP token without '=': {token!r}"
        key, value = token.split("=", 1)
        if not key or not value:
            return False, f"empty @CAP key/value: {token!r}"
        if not re.fullmatch(r"[A-Za-z0-9_]+", key):
            return False, f"invalid @CAP key: {key!r}"
        if key in seen:
            return False, f"duplicate @CAP key: {key!r}"
        seen.add(key)
    if "iq_bw_options=12|17" not in tokens:
        return False, "iq_bw_options must be 12|17"
    if "disc_bw_options=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48" not in tokens:
        return False, "disc_bw_options must use '|' separators"
    if "i2s=%d" not in tokens:
        return False, "i2s=%d must be present in @CAP"
    return True, ""


def check_cap_i2s_compile_modes(checker, core_text):
    """Host-compile main/board_config.h with the extracted @CAP template for i2s=1 and i2s=0 boards."""
    cc = shutil.which("cc") or shutil.which("clang") or shutil.which("gcc")
    if not checker.check(cc is not None, "host C compiler available for @CAP i2s compile-mode check"):
        return

    fmt = extract_cap_template(core_text)
    if not checker.check(fmt is not None, "extract @CAP format template for compile-mode check"):
        return

    # Escape template for embedding as a single C string literal.
    c_fmt = fmt.replace("\\", "\\\\").replace('"', '\\"').replace("\n", "\\n")
    ext_buf_match = re.search(
        r"static\s+void\s+ext_printf\b.*?char\s+buf\[(\d+)\]",
        core_text,
        re.S,
    )
    ext_buf_size = int(ext_buf_match.group(1)) if ext_buf_match else 512

    harness = f"""#include "board_config.h"
#include <stdio.h>
int main(void) {{
    char buf[1024];
    int n = snprintf(buf, sizeof(buf), "{c_fmt}",
                     "0.1.0-alpha.1",
                     205U,
                     "TEF6686",
                     1, 1, 1, 1,
                     1, 1, 1, 1, 1,
                     14U, 5U,
                     1, 1, 1, 1, 1,
                     "off|lowif12|stereo_offset|zero_if",
                     "6000|8000|12000",
                     BOARD_HAS_I2S_AUDIO ? 1 : 0);
    if (n <= 0 || n >= (int)sizeof(buf)) return 2;
    fputs(buf, stdout);
    return 0;
}}
"""
    targets = [
        ("headless_esp32s3", ["-DCONFIG_TEF_BOARD_HEADLESS_ESP32S3=1"], "1"),
        ("dp666", ["-DCONFIG_TEF_BOARD_DP666=1"], "0"),
        ("pe5pvb_esp32_ili9341", ["-DCONFIG_TEF_BOARD_PE5PVB_ESP32_ILI9341=1"], "0"),
    ]
    with tempfile.TemporaryDirectory() as tmpdir:
        src_path = Path(tmpdir) / "cap_i2s_check.c"
        src_path.write_text(harness, encoding="utf-8")
        for board_name, defines, want_i2s in targets:
            bin_path = Path(tmpdir) / f"cap_check_{board_name}"
            compile_cmd = [
                cc, "-Wall", "-Wextra", "-Werror",
                f"-I{REPO_ROOT / 'main'}",
                *defines,
                str(src_path), "-o", str(bin_path),
            ]
            res = subprocess.run(compile_cmd, capture_output=True, text=True)
            if not checker.check(
                res.returncode == 0,
                f"@CAP compile check ({board_name}) builds cleanly",
                res.stderr.strip(),
            ):
                continue
            run_res = subprocess.run([str(bin_path)], capture_output=True, text=True)
            out = run_res.stdout
            line = out.rstrip("\r\n")
            tokens = line.split(",")
            kv = {}
            dup = False
            for tok in tokens[1:]:
                if "=" in tok:
                    k, v = tok.split("=", 1)
                    if k in kv:
                        dup = True
                    kv[k] = v
            ok = (
                run_res.returncode == 0
                and out.endswith("\n")
                and len(out) < ext_buf_size
                and tokens[0] == "@CAP"
                and not dup
                and kv.get("i2s") == want_i2s
            )
            checker.check(
                ok,
                f"@CAP runtime output ({board_name}): i2s={want_i2s} and fits ext_printf[{ext_buf_size}] (len={len(out)})",
                f"rc={run_res.returncode} got_i2s={kv.get('i2s')!r} len={len(out)} line={line!r}",
            )


def static_checks(checker):
    core_path = REPO_ROOT / "main" / "xdr_core.c"
    usb_path = REPO_ROOT / "main" / "xdr_usb.c"

    for path in (core_path, usb_path):
        if not checker.check(path.is_file(), f"file exists: {path.relative_to(REPO_ROOT)}"):
            return None, None

    core = core_path.read_text(encoding="utf-8")
    usb = usb_path.read_text(encoding="utf-8")

    # ---- xdr_core.c: handshake and command dispatch ----
    drive_block = slice_function(core, "void xdr_core_drive(")
    checker.check("line[0] == 'x'" in drive_block,
                  "xdr_core: handshake 'x' starts a session")
    checker.check("xdr_core_on_attach(c)" in drive_block,
                  "xdr_core: handshake calls xdr_core_on_attach")
    checker.check("pre_handshake_line(c, line)" in drive_block,
                  "xdr_core: pre-handshake management dispatch present")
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

    # x / V? / VQ / X semantics
    x_case = re.search(r"case 'x': \{(.*?)\n    \}", handle_block, re.S)
    checker.check(x_case is not None and "OK" in x_case.group(1)
                  and "send_xdr_tune_state_client" in x_case.group(1)
                  and "send_xdr_b_state_client" in x_case.group(1),
                  "xdr_core: 'x' re-dumps OK + T + B")
    v_case = re.search(r"case 'V': \{(.*?)\n    \}", handle_block, re.S)
    v_text = v_case.group(1) if v_case else ""
    checker.check("arg[0] == '?'" in v_text and '"VER"' in v_text,
                  "xdr_core: V? version query")
    checker.check("arg[0] == 'Q'" in v_text and "DBG op=%04X" in v_text,
                  "xdr_core: VQ debug snapshot query")
    checker.check("c->active = false" in handle_block,
                  "xdr_core: X disconnects session")

    # Golden command response formats and value mappings.
    tune_dump = slice_function(core, "static void send_xdr_tune_state_client(")
    checker.check(r'"T%" PRIu32 ",%" PRIu32 "\n"' in tune_dump,
                  "xdr_core: T<freq>,<step> frame format")
    checker.check("band == TEF_BAND_LW" in core and "? 1U : 10U" in core,
                  "xdr_core: T step 1 kHz AM / 10 kHz FM")
    checker.check('"M%d\\nT%" PRIu32 ",%" PRIu32 "\\n"' in handle_block,
                  "xdr_core: M<mode> + T<freq>,<step> response")
    checker.check('"B%d\\n"' in core and "audio_mode = TUNER_XDR_AUDIO_MODE_MPX" in handle_block,
                  "xdr_core: B<0|1|2> output mode response")
    checker.check('"A%d\\n"' in handle_block and "agc < 0 || agc > 3" in handle_block,
                  "xdr_core: A<0..3> AGC response")
    checker.check('"D%d\\n"' in handle_block and "deemp = 50" in handle_block
                  and "deemp = 75" in handle_block,
                  "xdr_core: D<val> deemphasis response")
    checker.check('"W%d\\n"' in handle_block and "bandwidth_khz == 3" in core
                  and "bandwidth_khz == 4" in core and "bandwidth_khz == 6" in core
                  and "bandwidth_khz == 8" in core,
                  "xdr_core: W<val> bandwidth response (AM 3/4/6/8)")
    checker.check('"Y%d\\n"' in handle_block and '"Y0\\n"' in handle_block,
                  "xdr_core: Y volume / Y0 mute response")
    checker.check('"Q-1\\n"' in handle_block and '"Q%d\\n"' in handle_block,
                  "xdr_core: Q squelch response")
    checker.check('"F%d\\n"' in handle_block,
                  "xdr_core: F<idx> FM filter response")
    checker.check('"G%02d\\n"' in handle_block and "value == 10" in handle_block
                  and "value == 11" in handle_block,
                  "xdr_core: G<00|01|10|11> EQ/iMS response")
    checker.check('"H%d\\n"' in handle_block,
                  "xdr_core: H autosquelch response")
    checker.check('"I%u\\n"' in handle_block,
                  "xdr_core: I interval/sensitivity response")
    checker.check('"J%d\\n"' in handle_block,
                  "xdr_core: J DX-scan response")
    checker.check('"K%u\\n"' in handle_block,
                  "xdr_core: K scan-hold response")
    checker.check('"Z%d\\n"' in handle_block,
                  "xdr_core: Z antenna response")
    checker.check('"C1\\n"' in handle_block and '"C2\\n"' in handle_block,
                  "xdr_core: C1/C2 seek response")
    checker.check('"E_BUSY\\n"' in handle_block and '"E_SCAN\\n"' in core,
                  "xdr_core: E_BUSY/E_SCAN error frames")
    checker.check('"B%d\\n"' in core and "mode > 1 ? 2 : mode" in handle_block,
                  "xdr_core: B mode clamped to 0/1/2")

    # Scanners and seek finish frames.
    checker.check('xdr_client_tx_str(owner, "U")' in core
                  and 'xdr_client_tx(owner, chunk' in core
                  and r'"%s%" PRIu32 "=%d"' in core,
                  "xdr_core: U scan start and U<freq>=<level> samples")
    checker.check('"C0\\n"' in core,
                  "xdr_core: C0 seek-complete push")

    # 15 Hz status push frame formats.
    push_block = slice_function(core, "static void push_status(")
    checker.check("stereo_ch = state.status.stereo ? 's' : 'm'" in core
                  and "stereo_ch = 'M'" in core,
                  "xdr_core: S stereo flags s/m/M")
    checker.check(r'"S%c%s,%u,%u,%u\n\n"' in push_block,
                  "xdr_core: S<stereo><level>,<wam>,<usn>,<bw>\\n\\n format")
    checker.check(r'"%s%d.%d"' in core,
                  "xdr_core: level one-decimal dBf formatting")
    checker.check(r'"P%04X\n"' in push_block,
                  "xdr_core: P<PI> format")
    checker.check(r'"R%04X%04X%04X%02X\n"' in push_block,
                  "xdr_core: R<B><C><D><EE> format")
    checker.check("status_interval_ms = 67" in core
                  and "status_interval_ms = (uint32_t)value" in handle_block,
                  "xdr_core: default 67 ms (~15 Hz) status interval")
    checker.check('case \'I\':' in handle_block and "value >= 31 && value <= 1000" in handle_block,
                  "xdr_core: I<31..1000> status interval")
    checker.check('case \'S\':' in handle_block and 's_scan_state.repeat = (arg[0] == \'m\')' in handle_block,
                  "xdr_core: S single-pass / Sm repeat scan")

    # ---- xdr_usb.c: pre-handshake management commands ----
    pre_block = slice_function(usb, "static bool usb_transport_pre_handshake(")
    checker.check(pre_block != "", "xdr_usb: pre-handshake dispatcher present")
    for handler in PRE_HANDSHAKE_HANDLERS:
        checker.check(handler in pre_block,
                      f"xdr_usb: pre-handshake calls {handler}")
    for cmd in REQUIRED_PRE_HANDSHAKE_COMMANDS:
        pattern = PRE_HANDSHAKE_PATTERNS[cmd]
        checker.check(re.search(pattern, usb) is not None,
                      f"xdr_usb: management command {cmd}")
    checker.check(".pre_handshake_line = usb_transport_pre_handshake" in usb,
                  "xdr_usb: transport binds pre_handshake_line")
    checker.check("xdr_core_drive(&s_client, &last_push_ms)" in usb,
                  "xdr_usb: reactor drives XDR core")
    checker.check("usb_cdc_client_tx" in usb,
                  "xdr_usb: USB CDC tx bound to transport")

    # ---- parallel DISC/IQ raw mode protocol surface ----
    checker.check('strcasecmp(cmd, "@DISC") == 0' in core,
                  "xdr_core: @DISC dispatch registered")
    checker.check('strcasecmp(arg, "disc") == 0' in core
                  and 'strcasecmp(arg, "iq") == 0' in core,
                  "xdr_core: @MODE disc/iq parallel modes")
    checker.check('"@MODE,disc\\n"' in core and '"@MODE,iq\\n"' in core,
                  "xdr_core: @MODE disc/iq echoes")
    checker.check('iq_am_band_only' in core,
                  "xdr_core: @MODE,iq AM band guard error")
    checker.check('strcasecmp(sub, "lowif12") == 0' in core
                  and "parse_iq_bw_token" in core
                  and "tuner_controller_set_iq_mode_bw" in core,
                  "xdr_core: @IQ 12/17 kHz bandwidth parsing")
    cap_ok, cap_detail = validate_cap_template(core)
    cap_fn = slice_function(core, "static void ext_handle_cap(")
    checker.check("disc_supported=1" in core
                  and "mode_parallel_disc_iq=1" in core
                  and "iq_bw_options=12|17" in core
                  and "disc_bw_options=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48" in core
                  and "i2s=%d" in cap_fn
                  and "BOARD_HAS_I2S_AUDIO" in cap_fn
                  and cap_ok,
                  "xdr_core: @CAP disc/iq/i2s capability fields + key=value syntax",
                  cap_detail)
    check_cap_i2s_compile_modes(checker, core)
    fw_info = (REPO_ROOT / "main" / "firmware_info.c").read_text(encoding="utf-8")
    checker.check(",i2s=%d" in fw_info and "BOARD_HAS_I2S_AUDIO" in fw_info,
                  "firmware_info: VI/VER exposes i2s=0|1 aligned with BOARD_HAS_I2S_AUDIO")
    checker.check('tuner_controller_set_disc_profile' in core
                  and 'tuner_controller_enter_iq_preferred' in core,
                  "xdr_core: raw mode controller wiring")
    checker.check('raw_control_cmd' in core and 'xdr_raw_mode_active' in core,
                  "xdr_core: raw mode command guard")
    web = (REPO_ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
    checker.check('"has_i2s_audio"' in web and 'cJSON_AddBoolToObject(caps_obj, "i2s"' in web,
                  "web_server: /api/system has_i2s_audio and /api/state capabilities.i2s exposed")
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
        '"@FMSI"' in core and "app_settings_set_fmsi" in core
        and '"fmsi"' in web and "app_settings_set_fmsi" in web,
        "fmsi: @FMSI XDR command and /api/tuner-ext fmsi wiring present",
    )

    return core_path, usb_path


class ReferenceXdrParser:
    """Self-contained legacy XDR-GTK frame parser verifying mixed @-frame safety."""

    STEREO_MAP = {"s": "stereo", "m": "mono", "M": "forcedMono"}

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
        "@CAP,version=0.1.4,decoder=1,iq_supported=0,i2s=1",
        "@CAP,version=0.1.4,decoder=1,iq_supported=0,i2s=0",
        "@DEC,CW,CQ DE TEF",
        "@DEC,RTTY,HELLO WORLD",
        "@DEC,PSK31,CQ 73",
        "@DECODER,on",
        "@MODE,cw",
        "@MODE,disc",
        "@MODE,iq",
        "@MODE,iq,17",
        "@DISC,nfm17",
        "@DISC,fm28",
        "@DISC,off",
        "@TUNE,14074000",
        "@IQ,off",
        "@IQ,lowif12",
        "@IQ,lowif12,17",
        "@IQ,iq0,12",
        "@ERR,iq_am_band_only",
        "@ERR,range",
        "@T,DONE",
        "@ERR,unsupported_profile",
        "@DEC,CW,00112233445566778899aabbccddeeff",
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
            mixed.append(f"@CAP,version=0.1.4,decoder=1,iq_supported=0,i2s={i % 2}")
            mixed.append(f"@DEC,CW,CQ DE TEF {i}")
            if i % 4 == 0:
                mixed.append("@IQ,off")
            if i % 3 == 0:
                mixed.append("@MODE,disc")
            if i % 3 == 1:
                mixed.append("@DISC,nfm17")
            if i % 5 == 0:
                mixed.append("@IQ,lowif12,17")
            if i % 5 == 1:
                mixed.append("@MODE,iq")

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
