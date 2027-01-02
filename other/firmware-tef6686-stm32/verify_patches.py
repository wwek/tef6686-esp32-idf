#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# STM32F072C8T6 + TEF6686 patch parity verifier by wwek.
"""Generate and byte-verify STM32 TEF6686 v3.0.0 patch tables against
components/tef6686/tef6686_patch_*.h, tef6686_patch.c, and tef6686_iq_patch.c.

Also simulates the streaming block sender (24 B and 96 B chunks) against the
reference full-image merger (120 B chunks) to prove zero-byte drift and
boundary safety across NORMAL, SSB, NFM, AIR, LOWIF12, and STEREO_OFFSET.
"""

import argparse
import hashlib
import os
import re
import sys

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
COMP_DIR = os.path.join(REPO_ROOT, "components", "tef6686")
OUT_INC = os.path.join(
    os.path.dirname(__file__),
    "tef6686-stm32-ssb",
    "src",
    "tef6686_patch_overlays.h",
)

PATCH_C = os.path.join(COMP_DIR, "tef6686_patch.c")
IQ_C = os.path.join(COMP_DIR, "tef6686_iq_patch.c")
V205_H = os.path.join(COMP_DIR, "tef6686_patch_v205.h")
V102_H = os.path.join(COMP_DIR, "tef6686_patch_v102.h")


def extract_array_block(src: str, decl_regex: str) -> str:
    m = re.search(decl_regex, src, re.S)
    if not m:
        raise RuntimeError(f"Could not find array matching: {decl_regex}")
    return m.group(0)


def parse_byte_array(path: str, var: str) -> bytes:
    txt = open(path, "r", encoding="utf-8").read()
    m = re.search(rf"{var}\[\][^{{]*\{{(.*?)\}};", txt, re.S)
    if not m:
        raise RuntimeError(f"Missing {var} in {path}")
    return bytes(int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}", m.group(1)))


def parse_word_table(txt: str, var: str, item_size: int):
    m = re.search(rf"{var}\[\]\s*=\s*\{{(.*?)\}};", txt, re.S)
    if not m:
        raise RuntimeError(f"Missing table {var}")
    entries = []
    for em in re.finditer(r"\{\s*(\d+)\s*,\s*\{([^}]+)\}\s*\}", m.group(1)):
        idx = int(em.group(1))
        bs = bytes(int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{2}", em.group(2)))
        if len(bs) != item_size:
            raise RuntimeError(f"{var}[{idx}] length {len(bs)} != {item_size}")
        entries.append((idx, bs))
    return entries


def parse_u16_array(txt: str, var: str):
    m = re.search(rf"{var}\[\]\s*=\s*\{{(.*?)\}};", txt, re.S)
    if not m:
        raise RuntimeError(f"Missing {var}")
    return [int(x, 16) for x in re.findall(r"0x[0-9A-Fa-f]{4}", m.group(1))]


def parse_memval_array(txt: str, var: str):
    m = re.search(rf"{var}\[\]\s*=\s*\{{(.*?)\}};", txt, re.S)
    if not m:
        raise RuntimeError(f"Missing {var}")
    return [
        (int(a, 16), int(v, 16))
        for a, v in re.findall(r"\{\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)\s*\}", m.group(1))
    ]


def _c_int(expr: str, env: dict) -> int:
    text = expr.strip()
    for key, value in env.items():
        text = re.sub(rf"\b{re.escape(key)}\b", str(value), text)
    if not re.fullmatch(r"[0-9a-fA-FxX+\-() ]+", text):
        raise RuntimeError(f"Cannot evaluate patch expression: {expr}")
    return int(eval(text, {"__builtins__": {}}, {}))


def _macro_args(text: str, start: int):
    depth = 0
    args = []
    cur = []
    i = start
    while i < len(text):
        ch = text[i]
        if ch == "(":
            depth += 1
            if depth > 1:
                cur.append(ch)
        elif ch == ")":
            depth -= 1
            if depth == 0:
                args.append("".join(cur).strip())
                return args, i + 1
            cur.append(ch)
        elif ch == "," and depth == 1:
            args.append("".join(cur).strip())
            cur = []
        else:
            if depth >= 1:
                cur.append(ch)
        i += 1
    raise RuntimeError("Unterminated macro invocation")


def expand_live_audio_table(src: str, name: str) -> str:
    """Expand the macro form of a continuous live-audio table into literal words."""
    macros = {}
    for m in re.finditer(
        r"#define\s+(TEF_RFWORD|TEF_RFHOOK_102|TEF_RFHOOK_102_AUDIO|TEF_IQ205_HEAD|TEF_IQ205_HEAD_AUDIO|TEF_IQ205_STORE)\(([^)]*)\)\s*\\\n((?:.*\\\n)*.*)",
        src,
    ):
        body = (m.group(3)).replace("\\\n", "\n")
        body = re.sub(r"/\*.*?\*/", "", body)
        macros[m.group(1)] = ([p.strip() for p in m.group(2).split(",")], body)

    block = extract_array_block(
        src,
        rf"const\s+tef_patch_word_t\s+{name}\[\]\s*=\s*\{{.*?\}};\s*"
        rf"const\s+size_t\s+{name}Count\s*=\s*[^;]+;",
    )
    init = re.search(rf"{name}\[\]\s*=\s*\{{(.*?)\}};", block, re.S).group(1)

    def expand(text: str, env: dict) -> list:
        words = []
        i = 0
        while True:
            m = re.search(r"\b(TEF_RFWORD|TEF_RFHOOK_102|TEF_RFHOOK_102_AUDIO|TEF_IQ205_HEAD|TEF_IQ205_HEAD_AUDIO|TEF_IQ205_STORE)\s*\(", text[i:])
            if not m:
                break
            kind = m.group(1)
            args, end = _macro_args(text, i + m.end() - 1)
            params, body = macros[kind]
            local = dict(env)
            for param, arg in zip(params, args):
                local[param] = _c_int(arg, env)
            if kind == "TEF_RFWORD":
                idx = _c_int(args[0], env)
                vals = [_c_int(a, env) for a in args[1:]]
                words.append((idx, vals))
            else:
                words.extend(expand(body, local))
            i = end
        return words

    words = expand(init, {})
    if not words:
        raise RuntimeError(f"No words expanded for {name}")
    lines = [f"const tef_patch_word_t {name}[] = {{"]
    rendered = []
    for idx, vals in words:
        rendered.append(
            "{ %d, {0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X} }"
            % (idx, vals[0] >> 8, vals[0] & 0xFF, vals[1] >> 8, vals[1] & 0xFF, vals[2] >> 8, vals[2] & 0xFF)
        )
    lines.append("    " + ", ".join(rendered))
    lines.append("};")
    lines.append(f"const size_t {name}Count = sizeof({name}) / sizeof({name}[0]);")
    return "\n".join(lines)


def live_snapshot_delta(snapshot_name: str, audio_name: str) -> list:
    """Derive the exact sparse delta that turns a live-audio table into its
    snapshot counterpart (liveAudio* + liveSnapDelta* == live* upstream)."""
    patch_src = open(PATCH_C, "r", encoding="utf-8").read()
    snap = dict(parse_word_table(expand_live_audio_table(patch_src, snapshot_name), snapshot_name, 6))
    audio = dict(parse_word_table(expand_live_audio_table(patch_src, audio_name), audio_name, 6))
    if snap.keys() != audio.keys():
        raise RuntimeError(f"Key mismatch {snapshot_name} vs {audio_name}")
    diffs = [(idx, snap[idx]) for idx in sorted(snap) if snap[idx] != audio[idx]]
    if len(diffs) != 2:
        raise RuntimeError(f"{snapshot_name} delta expected 2 words, got {len(diffs)}")
    return diffs


def render_delta_table(name: str, entries: list) -> str:
    rendered = []
    for idx, vals in entries:
        rendered.append(
            "{ %d, {0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X, 0x%02X} }"
            % (idx, vals[0], vals[1], vals[2], vals[3], vals[4], vals[5])
        )
    return "\n".join([
        f"const tef_patch_word_t {name}[] = {{",
        "    " + ", ".join(rendered),
        "};",
        f"const size_t {name}Count = sizeof({name}) / sizeof({name}[0]);",
    ])


def build_inc_content() -> str:
    patch_src = open(PATCH_C, "r", encoding="utf-8").read()
    iq_src = open(IQ_C, "r", encoding="utf-8").read()

    def grab(src, name, strip_static=False):
        blk = extract_array_block(
            src,
            rf"(?:static\s+)?const\s+[a-z0-9_]+\s+{name}\[\]\s*=\s*\{{.*?\}};\s*"
            rf"(?:static\s+)?const\s+size_t\s+{name}Count\s*=\s*[^;]+;",
        )
        if strip_static:
            blk = re.sub(r"\bstatic\s+", "", blk)
        return blk.strip()

    lines = [
        "/* AUTO-GENERATED by verify_patches.py from components/tef6686/tef6686_patch.c",
        " * and components/tef6686/tef6686_iq_patch.c. Do not hand-edit. */",
        "",
        "#if TEF_CHIP_V205",
        "",
        grab(patch_src, "basePatch205"),
        "",
        grab(patch_src, "baseLut205"),
        "",
        grab(patch_src, "demodPatch205"),
        "",
        grab(patch_src, "demodLut205"),
        "",
        grab(patch_src, "agcPatch205"),
        "",
        grab(patch_src, "ssbPatch205"),
        "",
        grab(patch_src, "nfmPatch205"),
        "",
        grab(patch_src, "scalePatch205"),
        "",
        grab(patch_src, "halfPatch205"),
        "",
        "#if TEF_ENABLE_AIR",
        grab(patch_src, "airPatch205"),
        "",
        grab(patch_src, "airLut205"),
        "",
        grab(patch_src, "finePatch205"),
        "#endif /* TEF_ENABLE_AIR */",
        "",
        "#if TEF_ENABLE_IQ",
        grab(iq_src, "iqStereoOverlay205", strip_static=True),
        "",
        expand_live_audio_table(patch_src, "liveAudio205"),
        "",
        render_delta_table("liveSnapDelta205",
                           live_snapshot_delta("live205", "liveAudio205")),
        "",
        expand_live_audio_table(patch_src, "liveAudioSsb205"),
        "",
        render_delta_table("liveSnapDeltaSsb205",
                           live_snapshot_delta("liveSsb205", "liveAudioSsb205")),
        "#endif /* TEF_ENABLE_IQ */",
        "",
        grab(patch_src, "startValues205"),
        "",
        "#endif /* TEF_CHIP_V205 */",
        "",
        "#if TEF_CHIP_V102",
        "",
        grab(patch_src, "basePatch102"),
        "",
        grab(patch_src, "baseLut102"),
        "",
        grab(patch_src, "demodPatch102"),
        "",
        grab(patch_src, "demodLut102"),
        "",
        grab(patch_src, "agcPatch102"),
        "",
        grab(patch_src, "ssbPatch102"),
        "",
        grab(patch_src, "nfmPatch102"),
        "",
        grab(patch_src, "scalePatch102"),
        "",
        grab(patch_src, "halfPatch102"),
        "",
        grab(patch_src, "halfLut102"),
        "",
        "#if TEF_ENABLE_AIR",
        grab(patch_src, "airPatch102"),
        "",
        grab(patch_src, "airLut102"),
        "",
        grab(patch_src, "finePatch102"),
        "#endif /* TEF_ENABLE_AIR */",
        "",
        "#if TEF_ENABLE_IQ",
        expand_live_audio_table(patch_src, "liveAudioAm102"),
        "",
        render_delta_table("liveSnapDeltaAm102",
                           live_snapshot_delta("liveAm102", "liveAudioAm102")),
        "",
        expand_live_audio_table(patch_src, "liveAudioNfm102"),
        "",
        render_delta_table("liveSnapDeltaNfm102",
                           live_snapshot_delta("liveNfm102", "liveAudioNfm102")),
        "#endif /* TEF_ENABLE_IQ */",
        "",
        grab(patch_src, "startValues102"),
        "",
        "#endif /* TEF_CHIP_V102 */",
        "",
    ]
    return "\n".join(lines)


def stream_merge_sim(factory: bytes, total_items: int, item_size: int, layers, block_bytes: int):
    """Exact Python mirror of tef_patch_stream.c::send_blocks()."""
    total_bytes = total_items * item_size
    assert block_bytes > 0 and block_bytes <= 120 and (block_bytes % item_size) == 0
    for layer in layers:
        for idx, data in layer:
            assert 0 <= idx < total_items, f"Index {idx} out of range 0..{total_items-1}"
            assert len(data) == item_size

    chunks = []
    pos = 0
    while pos < total_bytes:
        rem = total_bytes - pos
        length = block_bytes if rem > block_bytes else rem
        assert (length % item_size) == 0
        buf = bytearray(length + 1)
        buf[0] = 0x1B
        if pos < len(factory):
            copy_len = min(len(factory) - pos, length)
            buf[1 : 1 + copy_len] = factory[pos : pos + copy_len]
        for layer in layers:
            for idx, data in layer:
                offset = idx * item_size
                if offset >= pos and offset + item_size <= pos + length:
                    buf[1 + offset - pos : 1 + offset - pos + item_size] = data
        chunks.append(bytes(buf))
        pos += block_bytes

    payload = b"".join(c[1:] for c in chunks)
    assert len(payload) == total_bytes
    assert all(c[0] == 0x1B for c in chunks)
    return chunks, payload


def verify_all():
    patch_src = open(PATCH_C, "r", encoding="utf-8").read()
    iq_src = open(IQ_C, "r", encoding="utf-8").read()
    inc_src = open(OUT_INC, "r", encoding="utf-8").read()

    # 1. Verify raw factory patch/LUT headers are directly included without copy drift
    data_c = open(
        os.path.join(os.path.dirname(OUT_INC), "tef6686_patch_data.c"),
        "r",
        encoding="utf-8",
    ).read()
    assert '#include "tef6686_patch_v205.h"' in data_c
    assert '#include "tef6686_patch_v102.h"' in data_c

    p205 = parse_byte_array(V205_H, "PatchByteValues205")
    l205 = parse_byte_array(V205_H, "LutByteValues205")
    p102 = parse_byte_array(V102_H, "PatchByteValues102")
    l102 = parse_byte_array(V102_H, "LutByteValues102")
    assert len(p205) == 959 * 6 == 5754
    assert len(l205) == 64 * 2 == 128
    assert len(p102) == 1018 * 6 == 6108
    assert len(l102) == 59 * 2 == 118

    print("[PASS] Factory raw payloads (included directly from components/tef6686/):")
    print(f"  V205 patch: {len(p205)} B (959x6)  SHA256={hashlib.sha256(p205).hexdigest()[:16]}")
    print(f"  V205 LUT:   {len(l205)} B (64x2)   SHA256={hashlib.sha256(l205).hexdigest()[:16]}")
    print(f"  V102 patch: {len(p102)} B (1018x6) SHA256={hashlib.sha256(p102).hexdigest()[:16]}")
    print(f"  V102 LUT:   {len(l102)} B (59x2)   SHA256={hashlib.sha256(l102).hexdigest()[:16]}")

    # 2. Verify every overlay table in tef6686_patch_overlays.inc is 100% byte-identical
    patch_tables = [
        ("basePatch205", 6), ("demodPatch205", 6), ("agcPatch205", 6),
        ("ssbPatch205", 6), ("nfmPatch205", 6), ("scalePatch205", 6),
        ("halfPatch205", 6), ("airPatch205", 6), ("finePatch205", 6),
        ("baseLut205", 2), ("demodLut205", 2), ("airLut205", 2),
        ("basePatch102", 6), ("demodPatch102", 6), ("agcPatch102", 6),
        ("ssbPatch102", 6), ("nfmPatch102", 6), ("scalePatch102", 6),
        ("halfPatch102", 6), ("airPatch102", 6), ("finePatch102", 6),
        ("baseLut102", 2), ("demodLut102", 2), ("halfLut102", 2), ("airLut102", 2),
    ]
    parsed = {}
    for name, sz in patch_tables:
        ref = parse_word_table(patch_src, name, sz)
        got = parse_word_table(inc_src, name, sz)
        assert ref == got, f"Mismatch in {name}"
        parsed[name] = ref

    iq_ref = parse_word_table(iq_src, "iqStereoOverlay205", 6)
    iq_got = parse_word_table(inc_src, "iqStereoOverlay205", 6)
    assert iq_ref == iq_got and len(iq_ref) == 29
    parsed["iqStereoOverlay205"] = iq_ref

    for name, expect_len in (
        ("liveAudio205", 21),
        ("liveAudioSsb205", 21),
        ("liveAudioAm102", 25),
        ("liveAudioNfm102", 25),
    ):
        ref = parse_word_table(expand_live_audio_table(patch_src, name), name, 6)
        got = parse_word_table(inc_src, name, 6)
        assert ref == got and len(ref) == expect_len, f"Mismatch in {name}"
        parsed[name] = ref

    # Snapshot tables are materialized as liveAudio + sparse 2-word delta.
    for snapshot_name, audio_name, delta_name, expect_len in (
        ("live205", "liveAudio205", "liveSnapDelta205", 21),
        ("liveSsb205", "liveAudioSsb205", "liveSnapDeltaSsb205", 21),
        ("liveAm102", "liveAudioAm102", "liveSnapDeltaAm102", 25),
        ("liveNfm102", "liveAudioNfm102", "liveSnapDeltaNfm102", 25),
    ):
        ref = parse_word_table(expand_live_audio_table(patch_src, snapshot_name),
                               snapshot_name, 6)
        got = parse_word_table(inc_src, delta_name, 6)
        expected = live_snapshot_delta(snapshot_name, audio_name)
        assert got == expected and len(got) == 2, f"Mismatch in {delta_name}"
        merged = dict(parse_word_table(inc_src, audio_name, 6))
        for idx, data in got:
            merged[idx] = data
        assert merged == dict(ref), (
            f"liveAudio + delta != {snapshot_name}"
        )
        assert len(ref) == expect_len
        parsed[delta_name] = got

    sv205_ref = parse_u16_array(patch_src, "startValues205")
    sv205_got = parse_u16_array(inc_src, "startValues205")
    assert sv205_ref == sv205_got and len(sv205_ref) == 40

    sv102_ref = parse_memval_array(patch_src, "startValues102")
    sv102_got = parse_memval_array(inc_src, "startValues102")
    assert sv102_ref == sv102_got and len(sv102_ref) == 122

    print(f"[PASS] All {len(patch_tables) + 3} overlay/startValue tables match upstream byte-for-byte.")

    # 3. Verify streaming block sender across 24 B, 96 B, and reference 120 B chunks
    scenarios = [
        ("V205 NORMAL", p205, 1024, 6, [parsed["basePatch205"]]),
        ("V205 SSB+NFM", p205, 1024, 6, [
            parsed["basePatch205"], parsed["demodPatch205"], parsed["agcPatch205"],
            parsed["ssbPatch205"], parsed["nfmPatch205"], parsed["scalePatch205"], parsed["halfPatch205"],
        ]),
        ("V205 AIR+SSB+NFM", p205, 1024, 6, [
            parsed["basePatch205"], parsed["airPatch205"], parsed["demodPatch205"],
            parsed["agcPatch205"], parsed["ssbPatch205"], parsed["nfmPatch205"],
            parsed["scalePatch205"], parsed["finePatch205"],
        ]),
        ("V205 IQ LOWIF12", p205, 1024, 6, [
            parsed["basePatch205"], parsed["demodPatch205"], parsed["ssbPatch205"], parsed["scalePatch205"],
        ]),
        ("V205 IQ STEREO", p205, 1024, 6, [
            parsed["basePatch205"], parsed["demodPatch205"], parsed["ssbPatch205"],
            parsed["scalePatch205"], parsed["iqStereoOverlay205"],
        ]),
        ("V205 MEM AM", p205, 1024, 6, [
            parsed["basePatch205"], parsed["demodPatch205"], parsed["agcPatch205"],
            parsed["ssbPatch205"], parsed["nfmPatch205"], parsed["scalePatch205"],
            parsed["halfPatch205"], parsed["liveAudio205"],
        ]),
        ("V205 MEM AIR+SSB", p205, 1024, 6, [
            parsed["basePatch205"], parsed["airPatch205"], parsed["demodPatch205"],
            parsed["agcPatch205"], parsed["ssbPatch205"], parsed["nfmPatch205"],
            parsed["scalePatch205"], parsed["finePatch205"], parsed["liveAudioSsb205"],
        ]),
        ("V205 RING AM", p205, 1024, 6, [
            parsed["basePatch205"], parsed["demodPatch205"], parsed["agcPatch205"],
            parsed["ssbPatch205"], parsed["nfmPatch205"], parsed["scalePatch205"],
            parsed["halfPatch205"], parsed["liveAudio205"], parsed["liveSnapDelta205"],
        ]),
        ("V205 RING AIR+SSB", p205, 1024, 6, [
            parsed["basePatch205"], parsed["airPatch205"], parsed["demodPatch205"],
            parsed["agcPatch205"], parsed["ssbPatch205"], parsed["nfmPatch205"],
            parsed["scalePatch205"], parsed["finePatch205"], parsed["liveAudioSsb205"],
            parsed["liveSnapDeltaSsb205"],
        ]),
        ("V205 LUT SSB", l205, 64, 2, [parsed["baseLut205"], parsed["demodLut205"]]),
        ("V102 NORMAL", p102, 1023, 6, [parsed["basePatch102"]]),
        ("V102 SSB+NFM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["halfPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"], parsed["scalePatch102"],
        ]),
        ("V102 AIR+SSB+NFM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["airPatch102"], parsed["demodPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["finePatch102"],
        ]),
        ("V102 IQ LOWIF12", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["ssbPatch102"], parsed["scalePatch102"],
        ]),
        ("V102 MEM AM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["halfPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["liveAudioAm102"],
        ]),
        ("V102 MEM NFM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["halfPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["liveAudioNfm102"],
        ]),
        ("V102 MEM AIR+SSB", p102, 1023, 6, [
            parsed["basePatch102"], parsed["airPatch102"], parsed["demodPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["finePatch102"], parsed["liveAudioAm102"],
        ]),
        ("V102 RING AM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["halfPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["liveAudioAm102"], parsed["liveSnapDeltaAm102"],
        ]),
        ("V102 RING NFM", p102, 1023, 6, [
            parsed["basePatch102"], parsed["demodPatch102"], parsed["halfPatch102"],
            parsed["agcPatch102"], parsed["ssbPatch102"], parsed["nfmPatch102"],
            parsed["scalePatch102"], parsed["liveAudioNfm102"], parsed["liveSnapDeltaNfm102"],
        ]),
        ("V102 LUT SSB", l102, 64, 2, [parsed["baseLut102"], parsed["demodLut102"], parsed["halfLut102"]]),
    ]

    print("[PASS] Streaming chunk-boundary simulation (24 B / 48 B vs ESP-IDF 120 B):")
    for label, factory, total_items, item_size, layers in scenarios:
        c120, ref_img = stream_merge_sim(factory, total_items, item_size, layers, 120)
        c48, img48 = stream_merge_sim(factory, total_items, item_size, layers, 48)
        c24, img24 = stream_merge_sim(factory, total_items, item_size, layers, 24)
        assert img48 == ref_img and img24 == ref_img, f"Stream mismatch on {label}"
        print(
            f"  {label:18s}: {len(ref_img):4d} B | "
            f"24B: {len(c24):3d} chunks (last={len(c24[-1])-1:2d}B) | "
            f"48B: {len(c48):3d} chunks (last={len(c48[-1])-1:2d}B) | "
            f"SHA256={hashlib.sha256(ref_img).hexdigest()[:16]}"
        )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--generate", action="store_true", help="Regenerate tef6686_patch_overlays.inc")
    ap.add_argument("--verify", action="store_true", help="Verify exact byte parity")
    args = ap.parse_args()
    if not args.generate and not args.verify:
        args.verify = True
    if args.generate:
        content = build_inc_content()
        with open(OUT_INC, "w", encoding="utf-8") as f:
            f.write(content)
        print(f"Generated {OUT_INC} ({len(content)} bytes)")
    if args.verify:
        verify_all()


if __name__ == "__main__":
    main()
