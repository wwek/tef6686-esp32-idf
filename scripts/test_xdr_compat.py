#!/usr/bin/env python3
"""Host-side XDR/FMDX protocol compatibility regression checks.

This script freezes the Phase 0/1 USB CDC control-plane contract and verifies
that new protocol extensions (for example Phase 2C `@CAP` / `@DEC` and Phase 3
`@IQ`) cannot silently break the legacy XDR-GTK frames or the web-tuner parser.

It is read-only: it inspects main/xdr_core.c, main/xdr_usb.c and
host/web-tuner/protocol.js without modifying the repository. When `node` is
available it also exercises host/web-tuner/protocol.js against legacy frames
and a mixed stream containing synthetic `@...` extension frames.

Usage:
    python3 scripts/test_xdr_compat.py
    python3 scripts/test_xdr_compat.py --check   # CI gate, non-zero on failure
"""

import argparse
import json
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

REQUIRED_PROTOCOL_CASES = [
    "O", "X", "E", "T", "M", "S", "P", "R", "U", "C", "V",
    "Y", "D", "A", "W", "Q", "B", "Z", "F", "G",
]

REQUIRED_PROTOCOL_HANDLERS = [
    "onRaw", "onOk", "onDisconnect", "onError", "onFreq", "onMode",
    "onSignal", "onPi", "onRds", "onScan", "onSeekDone", "onAlignPass",
    "onVolume", "onDeemphasis", "onAgc", "onBandwidth", "onSquelch",
    "onOutputMode", "onAntenna", "onFilter", "onEqIms",
]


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


def validate_cap_template(core_text):
    """Validate the @CAP response template as comma-separated key=value fields."""
    marker = 'ext_printf(e,'
    search_from = 0
    fmt = None
    while True:
        idx = core_text.find(marker, search_from)
        if idx < 0:
            break
        quote = core_text.find('"', idx + len(marker))
        if quote >= 0:
            candidate = extract_c_string_literals(core_text, quote)
            if candidate.startswith("@CAP,"):
                fmt = candidate
                break
        search_from = idx + len(marker)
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
    return True, ""


def static_checks(checker):
    core_path = REPO_ROOT / "main" / "xdr_core.c"
    usb_path = REPO_ROOT / "main" / "xdr_usb.c"
    proto_path = REPO_ROOT / "host" / "web-tuner" / "protocol.js"

    for path in (core_path, usb_path, proto_path):
        if not checker.check(path.is_file(), f"file exists: {path.relative_to(REPO_ROOT)}"):
            return None, None, None

    core = core_path.read_text(encoding="utf-8")
    usb = usb_path.read_text(encoding="utf-8")
    proto = proto_path.read_text(encoding="utf-8")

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

    # x drifts / V? / VQ / X semantics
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

    # ---- protocol.js: legacy parser surface ----
    checker.check("export class ProtocolParser" in proto,
                  "protocol.js: exports ProtocolParser")
    checker.check(re.search(r"\bparse\s*\(\s*line\s*\)", proto) is not None,
                  "protocol.js: parse(line) entry point")
    checker.check("export const Seeking" in proto,
                  "protocol.js: exports Seeking constants")
    proto_cases = set(re.findall(r"case '(.+?)':", proto))
    for c in REQUIRED_PROTOCOL_CASES:
        checker.check(c in proto_cases, f"protocol.js: parses legacy '{c}' frame")
    for handler in REQUIRED_PROTOCOL_HANDLERS:
        checker.check(handler in proto,
                      f"protocol.js: sink callback {handler}")
    checker.check("rest === 'K'" in proto, "protocol.js: OK frame")
    checker.check("rest === '0'" in proto, "protocol.js: V0 alignment marker")
    checker.check("rest.length !== 18 && rest.length !== 14" in proto,
                  "protocol.js: RDS legacy (14) and new (18) frame lengths")
    checker.check("parseInt(fStr, 10)" in proto and "parseFloat(fields[0])" in proto,
                  "protocol.js: T freq and S level numeric parsing")
    checker.check("default:" in proto and "ignored" in proto,
                  "protocol.js: unknown frames ignored without throwing")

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
    checker.check("disc_supported=1" in core
                  and "mode_parallel_disc_iq=1" in core
                  and "iq_bw_options=12|17" in core
                  and "disc_bw_options=nfm12|nfm17|fm28|fm32|fm36|fm42|fm48" in core
                  and cap_ok,
                  "xdr_core: @CAP disc/iq parallel capability fields + key=value syntax",
                  cap_detail)
    checker.check('tuner_controller_set_disc_profile' in core
                  and 'tuner_controller_enter_iq_preferred' in core,
                  "xdr_core: raw mode controller wiring")
    checker.check('raw_control_cmd' in core and 'xdr_raw_mode_active' in core,
                  "xdr_core: raw mode command guard")
    web = (REPO_ROOT / "main" / "web_server.c").read_text(encoding="utf-8")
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

    return core_path, usb_path, proto_path


NODE_HARNESS = r"""
import { ProtocolParser } from './protocol.mjs';

function makeSink() {
  const calls = [];
  const raw = [];
  const record = (name) => (...args) => calls.push([name, ...args]);
  const sink = {
    onRaw: (line) => raw.push(line),
    onOk: record('onOk'),
    onDisconnect: record('onDisconnect'),
    onError: record('onError'),
    onFreq: record('onFreq'),
    onMode: record('onMode'),
    onSignal: record('onSignal'),
    onPi: record('onPi'),
    onRds: record('onRds'),
    onScan: record('onScan'),
    onSeekDone: record('onSeekDone'),
    onAlignPass: record('onAlignPass'),
    onVolume: record('onVolume'),
    onDeemphasis: record('onDeemphasis'),
    onAgc: record('onAgc'),
    onBandwidth: record('onBandwidth'),
    onSquelch: record('onSquelch'),
    onOutputMode: record('onOutputMode'),
    onAntenna: record('onAntenna'),
    onFilter: record('onFilter'),
    onEqIms: record('onEqIms'),
  };
  return { sink, calls, raw };
}

function one(line) {
  const env = makeSink();
  const parser = new ProtocolParser(env.sink);
  parser.parse(line);
  return env;
}

const expected = [
  ['OK', [['onOk']]],
  ['T87500,10', [['onFreq', 87500, 10]]],
  ['T144,1', [['onFreq', 144, 1]]],
  ['M0', [['onMode', 0]]],
  ['M1', [['onMode', 1]]],
  ['Ss-12.3,15,20,236', [['onSignal', { stereo: 'stereo', level: -12.3, wam: 15, usn: 20, bw: 236 }]]],
  ['SM-12.3,15,20,236', [['onSignal', { stereo: 'forcedMono', level: -12.3, wam: 15, usn: 20, bw: 236 }]]],
  ['Sm45.0,1,2,3', [['onSignal', { stereo: 'mono', level: 45.0, wam: 1, usn: 2, bw: 3 }]]],
  ['P1A2B', [['onPi', 0x1A2B, '1A2B']]],
  ['R0001ABCD12340F', [['onRds', { b: 1, c: 0xABCD, d: 0x1234, err: 0x0F }]]],
  ['U87500=12,87600=15', [['onScan', '87500=12,87600=15']]],
  ['C0', [['onSeekDone']]],
  ['V0', [['onAlignPass']]],
  ['Y50', [['onVolume', 50]]],
  ['D1', [['onDeemphasis', 1]]],
  ['A2', [['onAgc', 2]]],
  ['W200', [['onBandwidth', 200]]],
  ['Q-1', [['onSquelch', -1]]],
  ['B0', [['onOutputMode', 0]]],
  ['Z1', [['onAntenna', 1]]],
  ['F3', [['onFilter', 3]]],
  ['G11', [['onEqIms', { eq: true, ims: true }]]],
  ['G00', [['onEqIms', { eq: false, ims: false }]]],
  ['E_BUSY', [['onError', 'BUSY']]],
  ['E_SCAN', [['onError', 'SCAN']]],
  ['X', [['onDisconnect']]],
];

function deepEqual(a, b) {
  return JSON.stringify(a) === JSON.stringify(b);
}

let failed = 0;
let checked = 0;
function assert(cond, message) {
  checked++;
  if (!cond) {
    failed++;
    console.error(`FAIL ${message}`);
  }
}

for (const [line, want] of expected) {
  let env;
  try {
    env = one(line);
  } catch (err) {
    assert(false, `legacy frame threw for ${JSON.stringify(line)}: ${err}`);
    continue;
  }
  assert(deepEqual(env.calls, want),
    `legacy frame ${JSON.stringify(line)} parsed as ${JSON.stringify(env.calls)}, want ${JSON.stringify(want)}`);
  assert(env.raw.length === 1 && env.raw[0] === line,
    `onRaw not called once for ${JSON.stringify(line)}`);
}

const ignored = [
  '',
  'ZZZ',
  'R123',
  'G12',
  'Q',
  'unknown-legacy-line',
  '@CAP,version=0.1.4,decoder=1,iq_supported=0',
  '@DEC,CW,CQ DE TEF',
  '@DEC,RTTY,HELLO WORLD',
  '@DEC,PSK31,CQ 73',
  '@DECODER,on',
  '@MODE,cw',
  '@MODE,disc',
  '@MODE,iq',
  '@MODE,iq,17',
  '@DISC,nfm17',
  '@DISC,fm28',
  '@DISC,off',
  '@TUNE,14074000',
  '@IQ,off',
  '@IQ,lowif12',
  '@IQ,lowif12,17',
  '@IQ,iq0,12',
  '@ERR,iq_am_band_only',
  '@ERR,range',
  '@T,DONE',
  '@ERR,unsupported_profile',
  '@DEC,CW,00112233445566778899aabbccddeeff',
];
for (const line of ignored) {
  let env;
  try {
    env = one(line);
  } catch (err) {
    assert(false, `ignored/@ frame threw for ${JSON.stringify(line)}: ${err}`);
    continue;
  }
  assert(env.calls.length === 0,
    `ignored/@ frame ${JSON.stringify(line)} triggered legacy handlers ${JSON.stringify(env.calls)}`);
  assert(env.raw.length === 1 && env.raw[0] === line,
    `onRaw not called once for ${JSON.stringify(line)}`);
}

// Mixed old/new stream: extension frames must not corrupt adjacent legacy state.
const mixed = [];
for (let i = 0; i < expected.length; i++) {
  mixed.push(expected[i][0]);
  if (i % 2 === 0) {
    mixed.push('@CAP,version=0.1.4,decoder=1,iq_supported=0');
    mixed.push(`@DEC,CW,CQ DE TEF ${i}`);
    if (i % 4 === 0) mixed.push('@IQ,off');
    if (i % 3 === 0) mixed.push('@MODE,disc');
    if (i % 3 === 1) mixed.push('@DISC,nfm17');
    if (i % 5 === 0) mixed.push('@IQ,lowif12,17');
    if (i % 5 === 1) mixed.push('@MODE,iq');
  }
}
const env = makeSink();
const parser = new ProtocolParser(env.sink);
const totals = {};
for (const line of mixed) {
  const before = env.calls.length;
  parser.parse(line);
  if (line.startsWith('@')) {
    assert(env.calls.length === before,
      `mixed stream @ frame ${line} triggered legacy handlers`);
  }
  for (let j = before; j < env.calls.length; j++) {
    totals[env.calls[j][0]] = (totals[env.calls[j][0]] || 0) + 1;
  }
}
const expectedTotals = {};
for (const [, want] of expected) {
  for (const [name] of want) expectedTotals[name] = (expectedTotals[name] || 0) + 1;
}
assert(deepEqual(totals, expectedTotals),
  `mixed stream handler totals ${JSON.stringify(totals)} != ${JSON.stringify(expectedTotals)}`);
assert(env.raw.length === mixed.length,
  `mixed stream onRaw count ${env.raw.length} != ${mixed.length}`);

console.log(JSON.stringify({
  ok: failed === 0,
  checked,
  failed,
  legacy_frames: expected.length,
  ignored_frames: ignored.length,
  mixed_frames: mixed.length,
  handlers: Object.keys(totals).length,
}));
process.exit(failed === 0 ? 0 : 1);
"""


def node_checks(checker):
    node = shutil.which("node")
    if not node:
        checker.check(True, "node runtime check skipped (node not installed)")
        return

    proto_path = REPO_ROOT / "host" / "web-tuner" / "protocol.js"
    if not proto_path.is_file():
        checker.check(False, "node runtime check", "protocol.js missing")
        return

    with tempfile.TemporaryDirectory(prefix="xdr-compat-") as tmp:
        tmpdir = Path(tmp)
        shutil.copyfile(proto_path, tmpdir / "protocol.mjs")
        harness = tmpdir / "harness.mjs"
        harness.write_text(NODE_HARNESS, encoding="utf-8")
        result = subprocess.run(
            [node, str(harness)],
            cwd=tmpdir,
            capture_output=True,
            text=True,
            timeout=30,
        )
        output = (result.stdout or "").strip()
        error = (result.stderr or "").strip()
        if checker.check(result.returncode == 0,
                         "node: protocol.js legacy + mixed @ extension stream",
                         error or output):
            try:
                summary = json.loads(output.splitlines()[-1])
            except (ValueError, IndexError):
                summary = {}
            if checker.verbose:
                print(f"     node verified: {summary}")
            checker.check(summary.get("ok") is True and summary.get("failed") == 0,
                          "node: protocol.js mixed stream summary ok",
                          output)
        else:
            checker.check(False, "node: protocol.js runtime output",
                          error or output)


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
    node_checks(checker)

    summary = (f"XDR compatibility: {checker.passed} passed, "
               f"{checker.failed} failed")
    if checker.failed:
        print(f"FAILED: {summary}", file=sys.stderr)
        return 1
    print(summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
