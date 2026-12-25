#!/usr/bin/env python3
"""Static NVS flash-safety audit for the TEF headless tuner firmware.

Guards against the storage-corruption regressions that matter most on ESP32:

1. No unguarded whole-partition erase (`nvs_flash_erase` / `nvs_erase_all`).
   Any future call must live in a function marked `NVS_GUARD_ALLOW_FACTORY_ERASE`
   and gated by an explicit `factory reset` condition.
2. Per-key erases (`nvs_erase_key`) only live in explicit clear/reset helpers,
   never in boot/read/validation paths.
3. Session-only state (`IQ`, `DISC`, `raw_mode`, decoder, scan/seek mute) never
   enters persisted settings structs or NVS write paths.
4. Legacy `tuner_cfg/settings` v1 struct layout (44-byte payload, 48-byte blob)
   is byte-for-byte frozen.
5. Anti-wear guards stay in place in app_settings: 2-3 s debounce timer,
   memcmp dedup before every blob write, ext CRC key, flush API and NVS health API.

Usage:
    python3 scripts/test_nvs_guard.py
    python3 scripts/test_nvs_guard.py --check   # CI gate, non-zero on failure
"""

import argparse
import re
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

SKIP_DIRS = {".git", "build", "managed_components", "__pycache__", "node_modules"}

LEGACY_TUNER_FIELDS = [
    ("uint16_t", "deemphasis_us"),
    ("uint16_t", "fm_bandwidth_khz"),
    ("uint16_t", "am_bandwidth_khz"),
    ("uint32_t", "fm_freq_khz"),
    ("uint32_t", "lw_freq_khz"),
    ("uint32_t", "mw_freq_khz"),
    ("uint32_t", "sw_freq_khz"),
    ("int16_t", "squelch_threshold_db"),
    ("uint8_t", "volume"),
    ("uint8_t", "agc_index"),
    ("tef_band_t", "active_band"),
    ("tuner_xdr_audio_mode_t", "audio_mode"),
    ("bool", "muted"),
    ("bool", "softmute_fm"),
    ("bool", "softmute_am"),
    ("bool", "ims_enabled"),
    ("bool", "eq_enabled"),
    ("bool", "auto_squelch_enabled"),
]

BANNED_PERSIST_FIELD_RE = re.compile(r"(iq|disc|raw_mode|decoder)", re.IGNORECASE)

BANNED_NVS_STATE_RE = re.compile(
    r"\b("
    r"raw_mode|iq_mode|iq_offset_hz|iq_active|iq_draft|iq_am_filter|iq_bw_khz|"
    r"disc_active|disc_profile|decoder_mode|decoder_running|decoder_rtty_mode|"
    r"decoder_reverse|decoder_pitch_hz|scan_mute|seek_mute|temporary_mute|"
    r"TUNER_RAW_MODE_IQ|TUNER_RAW_MODE_DISC|TUNER_DISC_PROFILE_[A-Z0-9_]+"
    r")\b"
)

ERASE_ALL_RE = re.compile(r"\b(nvs_flash_erase|nvs_erase_all)\s*\(")
ERASE_KEY_RE = re.compile(r"\bnvs_erase_key\s*\(")
NVS_SET_RE = re.compile(r"\bnvs_set_[a-z0-9_]+\s*\(")

ALLOWED_ERASE_KEY_FUNCTIONS = {
    "erase_settings_key",
    "tef6686_xtal_config_clear_saved",
    "audio_profile_clear_saved",
    "erase_active_sta_credentials",
    "auth_manager_reset_password",
}


class Checker:
    def __init__(self, verbose=True):
        self.verbose = verbose
        self.passed = 0
        self.failed = 0

    def check(self, ok, name, detail=""):
        if ok:
            self.passed += 1
            if self.verbose:
                print(f"PASS  {name}")
        else:
            self.failed += 1
            prefix = "FAIL  " if self.verbose else "FAIL: "
            print(f"{prefix}{name}", file=sys.stderr)
            if detail:
                print(f"      {detail}", file=sys.stderr)
        return ok


def repo_c_files():
    files = []
    for path in REPO_ROOT.rglob("*"):
        if any(part in SKIP_DIRS for part in path.relative_to(REPO_ROOT).parts):
            continue
        if path.suffix not in (".c", ".h") or not path.is_file():
            continue
        files.append(path)
    return sorted(files)


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def enclosing_block(text, pos):
    """Return (start, end) offsets of the innermost brace block containing pos."""
    depth = 0
    start = -1
    for i in range(pos, -1, -1):
        ch = text[i]
        if ch == "}":
            depth += 1
        elif ch == "{":
            if depth == 0:
                start = i
                break
            depth -= 1
    if start < 0:
        return 0, len(text)
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                return start, i + 1
    return start, len(text)


CONTROL_KEYWORDS = {"if", "for", "while", "switch", "else", "do"}


def enclosing_function(text, pos):
    """Return (name, start, end) for the function block enclosing pos."""
    cur = pos
    while cur >= 0:
        start, end = enclosing_block(text, cur)
        header = text[:start]
        match = re.search(r"([A-Za-z_]\w*)\s*\([^;{}]*\)\s*$", header)
        if match and match.group(1) not in CONTROL_KEYWORDS:
            return match.group(1), start, end
        cur = start - 1
    return "<unknown>", 0, len(text)


def extract_struct_body(text, name):
    match = re.search(rf"typedef\s+struct\s*\{{", text)
    if not match:
        return None
    # Find the typedef struct whose closing brace is followed by `name;`.
    for candidate in re.finditer(r"typedef\s+struct\s*\{", text):
        start = candidate.end()
        depth = 1
        i = start
        while i < len(text) and depth > 0:
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
            i += 1
        tail = text[i:i + len(name) + 4]
        if re.match(rf"\s*{re.escape(name)}\s*;", tail):
            return text[start:i - 1]
    return None


def parse_fields(body):
    fields = []
    for decl in body.split(";"):
        tokens = decl.split()
        if not tokens:
            continue
        if "(" in decl:
            # Function pointer or macro; not expected in settings structs.
            fields.append((" ".join(tokens), ""))
            continue
        name = tokens[-1].lstrip("*")
        ftype = " ".join(tokens[:-1])
        fields.append((ftype, name))
    return fields


def check_erase_all(checker, files):
    offenders = []
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in ERASE_ALL_RE.finditer(text):
            start, end = enclosing_block(text, match.start())
            block = text[start:end]
            gated = (
                "NVS_GUARD_ALLOW_FACTORY_ERASE" in block
                and re.search(r"factory[ _-]?reset", block, re.IGNORECASE) is not None
            )
            if not gated:
                rel = path.relative_to(REPO_ROOT)
                offenders.append(
                    f"{rel}:{line_of(text, match.start())} {match.group(1)}() "
                    "is not gated by explicit factory reset"
                )
    checker.check(
        not offenders,
        "no unguarded nvs_flash_erase / nvs_erase_all in C sources",
        "; ".join(offenders),
    )


def check_erase_key(checker, files):
    offenders = []
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        for match in ERASE_KEY_RE.finditer(text):
            func, _, _ = enclosing_function(text, match.start())
            if func not in ALLOWED_ERASE_KEY_FUNCTIONS:
                rel = path.relative_to(REPO_ROOT)
                offenders.append(
                    f"{rel}:{line_of(text, match.start())} nvs_erase_key() "
                    f"inside unexpected function {func}()"
                )
    checker.check(
        not offenders,
        "nvs_erase_key only used in explicit reset/clear helpers",
        "; ".join(offenders),
    )


def check_session_only_state(checker, files):
    app_h = (REPO_ROOT / "main" / "app_settings.h").read_text(encoding="utf-8")
    tuner_h = (REPO_ROOT / "components" / "tuner_frontend" / "tuner_controller.h").read_text(
        encoding="utf-8"
    )

    for header_text, struct_name in (
        (app_h, "app_tuner_settings_t"),
        (app_h, "app_device_settings_t"),
        (tuner_h, "tuner_ext_settings_t"),
    ):
        body = extract_struct_body(header_text, struct_name)
        if body is None:
            checker.check(False, f"persisted struct {struct_name} found", "struct missing")
            continue
        fields = parse_fields(body)
        bad = [
            f"{ftype} {name}"
            for ftype, name in fields
            if BANNED_PERSIST_FIELD_RE.search(name)
            or BANNED_PERSIST_FIELD_RE.search(ftype)
        ]
        checker.check(
            not bad,
            f"{struct_name} has no IQ/DISC/raw_mode/decoder fields",
            ", ".join(bad),
        )

    app_c_path = REPO_ROOT / "main" / "app_settings.c"
    app_c = app_c_path.read_text(encoding="utf-8")
    app_hits = BANNED_NVS_STATE_RE.findall(app_c)
    checker.check(
        not app_hits,
        "app_settings.c never persists IQ/DISC/raw_mode/decoder/scan-mute state",
        ", ".join(sorted(set(app_hits))),
    )

    offenders = []
    for path in files:
        text = path.read_text(encoding="utf-8", errors="replace")
        lines = text.splitlines()
        for match in NVS_SET_RE.finditer(text):
            line_no = line_of(text, match.start())
            lo = max(0, line_no - 1 - 15)
            hi = min(len(lines), line_no - 1 + 15)
            window = "\n".join(lines[lo:hi])
            banned = BANNED_NVS_STATE_RE.findall(window)
            if banned:
                rel = path.relative_to(REPO_ROOT)
                offenders.append(
                    f"{rel}:{line_no} {match.group(0).strip()} near {sorted(set(banned))}"
                )
    checker.check(
        not offenders,
        "no nvs_set_* call is adjacent to session-only IQ/DISC/decoder state",
        "; ".join(offenders),
    )


def check_legacy_blob(checker):
    app_h = (REPO_ROOT / "main" / "app_settings.h").read_text(encoding="utf-8")
    app_c = (REPO_ROOT / "main" / "app_settings.c").read_text(encoding="utf-8")

    body = extract_struct_body(app_h, "app_tuner_settings_t")
    if body is None:
        checker.check(False, "legacy app_tuner_settings_t found", "struct missing")
        return
    fields = parse_fields(body)
    expected = [(t, n) for t, n in LEGACY_TUNER_FIELDS]
    checker.check(
        fields == expected,
        "legacy app_tuner_settings_t field list unchanged (v1 compatibility)",
        f"found={fields}",
    )

    checker.check(
        re.search(r"#define\s+TUNER_SETTINGS_VERSION\s+1U\b", app_c) is not None,
        "TUNER_SETTINGS_VERSION remains 1",
        "version macro changed",
    )
    checker.check(
        re.search(r'#define\s+TUNER_SETTINGS_NVS_NAMESPACE\s+"tuner_cfg"', app_c) is not None,
        "tuner settings namespace remains tuner_cfg",
        "namespace changed",
    )
    checker.check(
        re.search(r'#define\s+TUNER_SETTINGS_NVS_KEY_BLOB\s+"settings"', app_c) is not None,
        "tuner settings key remains settings",
        "key changed",
    )

    blob_body = extract_struct_body(app_c, "tuner_settings_blob_t")
    blob_fields = parse_fields(blob_body) if blob_body is not None else []
    checker.check(
        blob_fields == [("uint16_t", "version"), ("app_tuner_settings_t", "settings")],
        "tuner_settings_blob_t layout is still { uint16_t version; app_tuner_settings_t settings; }",
        f"found={blob_fields}",
    )
    checker.check(
        re.search(
            r'_Static_assert\s*\(\s*sizeof\s*\(\s*tuner_settings_blob_t\s*\)\s*==\s*48',
            app_c,
        )
        is not None,
        "compile-time assert freezes 48-byte tuner_cfg/settings v1 blob",
        "missing _Static_assert(sizeof(tuner_settings_blob_t) == 48)",
    )


def check_app_settings_guards(checker):
    app_h = (REPO_ROOT / "main" / "app_settings.h").read_text(encoding="utf-8")
    app_c_text = (REPO_ROOT / "main" / "app_settings.c").read_text(encoding="utf-8")

    checker.check(
        "app_settings_flush_pending" in app_h and "app_settings_flush_pending" in app_c_text,
        "app_settings_flush_pending() API present",
        "missing flush API",
    )
    checker.check(
        "app_settings_get_nvs_health" in app_h and "app_settings_get_nvs_health" in app_c_text,
        "app_settings_get_nvs_health() API present",
        "missing health API",
    )
    checker.check(
        "nvs_get_stats" in app_c_text
        and "commit_count" in app_c_text
        and "skipped_unchanged_count" in app_c_text,
        "NVS health reports stats and wear counters",
        "missing nvs_get_stats / counters",
    )

    debounce = re.search(
        r"#define\s+APP_SETTINGS_PERSIST_DEBOUNCE_US\s+\((\d+)\s*\*\s*1000\)",
        app_c_text,
    )
    debounce_us = int(debounce.group(1)) * 1000 if debounce else 0
    checker.check(
        2_000_000 <= debounce_us <= 3_000_000,
        "settings debounce window is 2-3 seconds",
        f"found {debounce_us} us",
    )
    checker.check(
        "esp_timer_start_once" in app_c_text and "esp_timer_create" in app_c_text,
        "settings persistence uses esp_timer debounce",
        "missing esp_timer usage",
    )

    checker.check(
        re.search(r'#define\s+TUNER_EXT_SETTINGS_NVS_KEY_CRC\s+"ext_crc"', app_c_text) is not None
        and "nvs_get_u32" in app_c_text
        and "nvs_set_u32" in app_c_text,
        "tuner_ext has independent CRC key ext_crc without breaking legacy reads",
        "missing ext_crc read/write",
    )

    offenders = []
    for match in re.finditer(r"\bnvs_set_blob\s*\(", app_c_text):
        _, start, end = enclosing_function(app_c_text, match.start())
        if "memcmp" not in app_c_text[start:end]:
            offenders.append(f"app_settings.c:{line_of(app_c_text, match.start())}")
    checker.check(
        not offenders,
        "every app_settings nvs_set_blob() is guarded by memcmp dedup",
        ", ".join(offenders),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true",
                        help="CI gate mode: concise output, non-zero on any failure")
    args = parser.parse_args()

    checker = Checker(verbose=not args.check)
    files = repo_c_files()
    if not args.check:
        print("== NVS flash-safety guard checks ==")
        print(f"repo: {REPO_ROOT} ({len(files)} C/H files)")

    check_erase_all(checker, files)
    check_erase_key(checker, files)
    check_session_only_state(checker, files)
    check_legacy_blob(checker)
    check_app_settings_guards(checker)

    summary = f"NVS guard: {checker.passed} passed, {checker.failed} failed"
    if checker.failed:
        print(f"FAILED: {summary}", file=sys.stderr)
        return 1
    print(summary)
    return 0


if __name__ == "__main__":
    sys.exit(main())
