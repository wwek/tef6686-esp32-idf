#!/usr/bin/env python3
"""Validate TEF6686 factory binaries, V3.0.0 patch variant tables and filters."""

import hashlib
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TEF_DIR = ROOT / "components" / "tef6686"

# sha256 of the decoded byte arrays shipped by PE5PVB/TEF6686_ESP32 tag v3.0.0.
FACTORY_EXPECTED = {
    ("tef6686_patch_v102.h", "PatchByteValues102"): (
        6108,
        "42e4185b29aa92efe4e0c077c53405f71ed279741e7f129a5bf6e7a40a4bb85a",
    ),
    ("tef6686_patch_v102.h", "LutByteValues102"): (
        118,
        "1e75adb0f3244090a25397a8e869250b5f04531ebca7001e15314199c46e3066",
    ),
    ("tef6686_patch_v205.h", "PatchByteValues205"): (
        5754,
        "63015f61875b8c0dbc0cb8475d8f0af56d1b1d5e10d0a7566bf7631f4a55536c",
    ),
    ("tef6686_patch_v205.h", "LutByteValues205"): (
        128,
        "cea118a509dc51a712f01f4915635b6e2ea6573c81419fa4eb763bcd01e7cd15",
    ),
}

# sha256 of (index big-endian u16 + data bytes) for each table in Tuner_Patch_Base.h.
# For baseLut tables only the first 2 bytes are kept, matching tef_lut_word_t.
BASE_EXPECTED = {
    "basePatch205": {
        "item_size": 6,
        "count": 137,
        "max_index": 1023,
        "sha256": "177487d77c3139364b3aa9f589fef418ce2a2a2f955bb2348c7d65afa68da5b8",
    },
    "basePatch102": {
        "item_size": 6,
        "count": 196,
        "max_index": 1022,
        "sha256": "c29d09e22242f01838e35c2fa880fa5c349026727773559607e6c520182851df",
    },
    "baseLut205": {
        "item_size": 2,
        "count": 3,
        "max_index": 63,
        "sha256": "bc1b58213b8482faaa072fb26a5966e3ebe200e7ef3c559af305748f565325fd",
    },
    "baseLut102": {
        "item_size": 2,
        "count": 5,
        "max_index": 63,
        "sha256": "91dbefc9faa548ec67eb5bb662235c4c9602e7c20d57c17aa0e6b7a42c8d4c2b",
    },
}

# Variant tables ported verbatim from Tuner_Interface.cpp in v3.0.0.
# Same serialization as BASE_EXPECTED: big-endian u16 index + item bytes.
VARIANT_EXPECTED = {
    "airPatch205": {"item_size": 6, "count": 19, "max_index": 966, "sha256": "50fc7f4a90cda3e0e74acfb25f920675ac83f04b32e6051ba22d9d87c6b4af88"},
    "airPatch102": {"item_size": 6, "count": 21, "max_index": 888, "sha256": "b5b5157f6176368f5a73f34f86628ae6822cf820992041be401b6f9b5cdcef71"},
    "demodPatch205": {"item_size": 6, "count": 9, "max_index": 464, "sha256": "7211b24ca5b625bd1fd3c954bc8686a95557b7fbf0df9c2b6c1fc3ee3a5838bf"},
    "demodPatch102": {"item_size": 6, "count": 14, "max_index": 708, "sha256": "7fb8db3a50b4299e1b30763c0773204e55fb9932f32bfeb32e59ae0a6c0b4cbb"},
    "agcPatch205": {"item_size": 6, "count": 25, "max_index": 435, "sha256": "7a5d5c822746c4e942f03aa518ede744ff5b5362d4ca5fc2959a3128744c4672"},
    "agcPatch102": {"item_size": 6, "count": 25, "max_index": 407, "sha256": "f02f4662cb16e276d84e15cb1ccc3a68eaa81acbb9af2fbdf4f81e607d974502"},
    "ssbPatch205": {"item_size": 6, "count": 60, "max_index": 934, "sha256": "8995b1c6b1426507412a34279cc7cf1c5bcf7e2621d296865ca814dd93b7e94d"},
    "ssbPatch102": {"item_size": 6, "count": 62, "max_index": 727, "sha256": "b85143bfb2b7dda720ccf622450f99f16722cb894ac56411fec2c3a7f26e5d02"},
    "nfmPatch205": {"item_size": 6, "count": 19, "max_index": 826, "sha256": "c5a87143c11223d2e4ab082a2d84f7805af9db149c887fb4feccc73c67ad7164"},
    "nfmPatch102": {"item_size": 6, "count": 18, "max_index": 699, "sha256": "9407eb53eb358c15447efe4372e9a601da08c9e052b8bd05dc8b92def5d2fb45"},
    "scalePatch205": {"item_size": 6, "count": 10, "max_index": 716, "sha256": "81e97293bbfc6e7d0c524c9677a094abab7896f601a94b1ebfb55e59315fe4b1"},
    "scalePatch102": {"item_size": 6, "count": 9, "max_index": 726, "sha256": "a583e88b3fe522f8f2e0403d2397fa5e5fae6332c83d256f967158f3ef38e8fc"},
    "halfPatch205": {"item_size": 6, "count": 4, "max_index": 467, "sha256": "56cf737567b3a34eef8600312e8b01729f011de180e12dc872dd39ed403ce5bc"},
    "halfPatch102": {"item_size": 6, "count": 4, "max_index": 711, "sha256": "9c387d4656e065f4849083ad36bebebab8a76159d4adb7924991fe1cbb90480e"},
    "finePatch205": {"item_size": 6, "count": 10, "max_index": 473, "sha256": "eb897e1d9cda6857bc57466393204fad3422c4b2bb08bca696ead35855bc278e"},
    "finePatch102": {"item_size": 6, "count": 10, "max_index": 717, "sha256": "f268f8457ea4b07a1846d606370ee31c38fe847f326d463f6eaa357b4bf7cd24"},
    "polarPatch205": {"item_size": 6, "count": 159, "max_index": 933, "sha256": "c7a5ffe302b4e29eead819a8c939049140e01864987e2e3ab469f0f806c50a4e"},
    "polarPatch102": {"item_size": 6, "count": 136, "max_index": 729, "sha256": "c2b71d624d601a7a2d3aee7d6a9131ea69a3f5dd29bc50aad2b8f7ad89f6aad6"},
    "airLut205": {"item_size": 2, "count": 3, "max_index": 62, "sha256": "19f0f4d2e79924387ea34c9296e0d716a72f6f497acef70d8fce66cdd00a81a3"},
    "airLut102": {"item_size": 2, "count": 3, "max_index": 62, "sha256": "653937ba9a73dfdb021fbb580165749a01ddcf4e3f4280f6ba0d9a5b94bc616a"},
    "demodLut205": {"item_size": 2, "count": 10, "max_index": 49, "sha256": "941639562ec4e9e1e9279bae59477ebcc2832ddcb59ed21f06c6c4f0581871a0"},
    "demodLut102": {"item_size": 2, "count": 4, "max_index": 36, "sha256": "a4bbb172c6f7196bc4a797ae1c20624eafecca0277e79118c956e511c90fae64"},
    "halfLut102": {"item_size": 2, "count": 1, "max_index": 61, "sha256": "7930fdbb57d02d1657f2b88406726bce0cbe84944078cad172c87debe0340f51"},
    "polarLut205": {"item_size": 2, "count": 21, "max_index": 62, "sha256": "2729f403f190b5b9ec4325661ee4de65bc916a7c35f59777bb638f060329b091"},
    "polarLut102": {"item_size": 2, "count": 1, "max_index": 33, "sha256": "65c27b5f0820d1f744ad11a03265f091b29c600239451799140575332841600d"},
}

# Coefficient tables from TEF668X.cpp in v3.0.0. Serialization is flattened
# little-endian signed int16 values in row order.
COEFF_EXPECTED = {
    "amWidths": {
        "count": 14,
        "sha256": "1a5f86f126ec1982b8857eb48578391499fd77adba96db6d05c5d9632ab8a305",
    },
    "amTaps": {
        "rows": 14,
        "cols": 8,
        "sha256": "d470b2b08020a0d75601839d2389cd5d1b2270715b83cc618b615e45e64e8674",
    },
    "fmOwnWidths": {
        "count": 5,
        "sha256": "d54a2a93e2963b13d889bc4553a024bb765fe326d0192e3e0ae132fcb317a935",
    },
    "fmOwn": {
        "rows": 5,
        "cols": 28,
        "sha256": "8eaab3d3b44641bdd43f54f40f8ae36fa719ea38fe9a070e058665d8eb8626e0",
    },
}

# Geometry: factory patch/LUT items and the extended image sent to the tuner.
GEOMETRY = {
    "V205": {
        "patch_factory_items": 959,
        "patch_total_items": 1024,
        "lut_factory_items": 64,
        "lut_factory_max_index": 63,
        "lut_total_items": 64,
    },
    "V102": {
        "patch_factory_items": 1018,
        "patch_total_items": 1023,
        "lut_factory_items": 59,
        "lut_factory_max_index": 58,
        "lut_total_items": 64,
    },
}

# Valid combinations and the exact layer order of Tuner_Patch_Changes().
VARIANTS = {
    205: [
        ("NORMAL", []),
        ("AIR", ["airPatch205"]),
        ("SSB", ["demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "halfPatch205"]),
        ("NFM", ["demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "halfPatch205"]),
        ("SSB|NFM", ["demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "halfPatch205"]),
        ("AIR|SSB", ["airPatch205", "demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "finePatch205"]),
        ("AIR|NFM", ["airPatch205", "demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "finePatch205"]),
        ("AIR|SSB|NFM", ["airPatch205", "demodPatch205", "agcPatch205", "ssbPatch205", "nfmPatch205", "scalePatch205", "finePatch205"]),
        ("POLAR", ["polarPatch205"]),
    ],
    102: [
        ("NORMAL", []),
        ("AIR", ["airPatch102"]),
        ("SSB", ["demodPatch102", "halfPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102"]),
        ("NFM", ["demodPatch102", "halfPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102"]),
        ("SSB|NFM", ["demodPatch102", "halfPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102"]),
        ("AIR|SSB", ["airPatch102", "demodPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102", "finePatch102"]),
        ("AIR|NFM", ["airPatch102", "demodPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102", "finePatch102"]),
        ("AIR|SSB|NFM", ["airPatch102", "demodPatch102", "agcPatch102", "ssbPatch102", "nfmPatch102", "scalePatch102", "finePatch102"]),
        ("POLAR", ["polarPatch102"]),
    ],
}

# Matching LUT layer order, including V102 halfLut102 placement before agc.
LUT_VARIANTS = {
    205: [
        ("NORMAL", []),
        ("AIR", ["airLut205"]),
        ("SSB", ["demodLut205"]),
        ("NFM", ["demodLut205"]),
        ("SSB|NFM", ["demodLut205"]),
        ("AIR|SSB", ["airLut205", "demodLut205"]),
        ("AIR|NFM", ["airLut205", "demodLut205"]),
        ("AIR|SSB|NFM", ["airLut205", "demodLut205"]),
        ("POLAR", ["polarLut205"]),
    ],
    102: [
        ("NORMAL", []),
        ("AIR", ["airLut102"]),
        ("SSB", ["demodLut102", "halfLut102"]),
        ("NFM", ["demodLut102", "halfLut102"]),
        ("SSB|NFM", ["demodLut102", "halfLut102"]),
        ("AIR|SSB", ["airLut102", "demodLut102"]),
        ("AIR|NFM", ["airLut102", "demodLut102"]),
        ("AIR|SSB|NFM", ["airLut102", "demodLut102"]),
        ("POLAR", ["polarLut102"]),
    ],
}


def fail(message):
    print(f"FAIL: {message}", file=sys.stderr)
    return 1


def extract_array_body(text, name):
    pattern = r"\b" + re.escape(name) + r"\s*\[\]\s*(?:PROGMEM\s*)?=\s*\{(.*?)\};"
    match = re.search(pattern, text, re.S)
    return match.group(1) if match else None


def extract_braced_body(text, name):
    match = re.search(
        r"\b" + re.escape(name) + r"\s*(?:\[[^\]]*\]\s*)+=\s*\{", text
    )
    if not match:
        return None
    start = match.end() - 1
    depth = 0
    for index in range(start, len(text)):
        char = text[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return text[start + 1 : index]
    return None


def strip_c_comments(text):
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def parse_factory_array(path, name):
    body = extract_array_body(path.read_text(encoding="utf-8"), name)
    if body is None:
        return None
    return bytes(int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", body))


def parse_patch_table(text, name, item_size):
    body = extract_array_body(text, name)
    if body is None:
        return None
    entries = re.findall(r"\{\s*(\d+)\s*,\s*\{([^}]*)\}\s*\}", body)
    result = []
    for index_text, data_text in entries:
        data = [int(value, 16) for value in re.findall(r"0x([0-9A-Fa-f]{2})", data_text)]
        if len(data) != item_size:
            raise ValueError(
                f"{name} index {index_text}: expected {item_size} data bytes, got {len(data)}"
            )
        result.append((int(index_text), bytes(data)))
    return result


def parse_numeric_1d(text, name):
    body = extract_braced_body(text, name)
    if body is None:
        return None
    return [int(value) for value in re.findall(r"-?\d+", strip_c_comments(body))]


def parse_numeric_2d(text, name, rows, cols):
    body = extract_braced_body(text, name)
    if body is None:
        return None
    clean = strip_c_comments(body)
    result = []
    for match in re.finditer(r"\{([^{}]*)\}", clean):
        values = [int(value) for value in re.findall(r"-?\d+", match.group(1))]
        if values:
            result.append(values)
    if len(result) != rows or any(len(row) != cols for row in result):
        return None
    return result


def coeff_sha(values):
    raw = b"".join(struct.pack("<h", value) for value in values)
    return hashlib.sha256(raw).hexdigest()


def validate_factory_tables(errors):
    for (filename, array_name), (expected_len, expected_sha) in FACTORY_EXPECTED.items():
        data = parse_factory_array(TEF_DIR / filename, array_name)
        if data is None:
            errors.append(f"{filename}: array {array_name} not found")
            continue
        actual_sha = hashlib.sha256(data).hexdigest()
        if len(data) != expected_len:
            errors.append(
                f"{filename}:{array_name} length {len(data)} != expected {expected_len}"
            )
        if actual_sha != expected_sha:
            errors.append(
                f"{filename}:{array_name} sha256 {actual_sha} != upstream v3.0.0 {expected_sha}"
            )
        else:
            print(
                f"OK   {filename}:{array_name} len={len(data)} sha256={actual_sha[:12]}... "
                "(matches upstream v3.0.0)"
            )


def validate_patch_table_set(patch_c, expected_tables, errors, label):
    tables = {}
    for name, expected in expected_tables.items():
        try:
            entries = parse_patch_table(patch_c, name, expected["item_size"])
        except ValueError as exc:
            errors.append(str(exc))
            continue
        if entries is None:
            errors.append(f"tef6686_patch.c: table {name} not found")
            continue
        tables[name] = entries

        indices = [index for index, _ in entries]
        if len(entries) != expected["count"]:
            errors.append(
                f"{name}: entry count {len(entries)} != upstream {expected['count']}"
            )
        if len(set(indices)) != len(indices):
            errors.append(f"{name}: duplicate indices found")
        if not indices:
            errors.append(f"{name}: table is empty")
            continue

        capacity = (
            GEOMETRY["V205" if "205" in name else "V102"][
                "patch_total_items" if not name.endswith("Lut205") and not name.endswith("Lut102") else "lut_total_items"
            ]
        )
        max_index = max(indices)
        if max_index != expected["max_index"]:
            errors.append(
                f"{name}: max index {max_index} != upstream {expected['max_index']}"
            )
        if max_index >= capacity:
            errors.append(
                f"{name}: max index {max_index} exceeds table capacity {capacity} entries "
                f"(max valid index {capacity - 1})"
            )

        raw = b"".join(index.to_bytes(2, "big") + data for index, data in entries)
        actual_sha = hashlib.sha256(raw).hexdigest()
        if actual_sha != expected["sha256"]:
            errors.append(
                f"{name}: sha256 {actual_sha} != upstream v3.0.0 {expected['sha256']}"
            )
        else:
            print(
                f"OK   {label} {name}: count={len(entries)} max_index={max_index} "
                f"sha256={actual_sha[:12]}..."
            )
    return tables


def validate_variant_tables(errors):
    patch_c = (TEF_DIR / "tef6686_patch.c").read_text(encoding="utf-8")
    return validate_patch_table_set(patch_c, VARIANT_EXPECTED, errors, "variant")


def validate_iq_tables(errors):
    iq_patch_c = (TEF_DIR / "tef6686_iq_patch.c").read_text(encoding="utf-8")
    patch_c = (TEF_DIR / "tef6686_patch.c").read_text(encoding="utf-8")
    cmake = (TEF_DIR / "CMakeLists.txt").read_text(encoding="utf-8")

    if '"tef6686_iq_patch.c"' not in cmake:
        errors.append("components/tef6686/CMakeLists.txt: tef6686_iq_patch.c not registered")
    else:
        print("OK   CMake registers tef6686_iq_patch.c")

    if "if (bits != (unsigned)TEF_PATCH_IQ)" not in patch_c:
        errors.append("tef6686_patch.c: TEF_PATCH_IQ exclusivity check missing")
    else:
        print("OK   TEF_PATCH_IQ exclusivity check present")

    if "tef6686_iq_get_patch_tables" not in patch_c:
        errors.append("tef6686_patch.c: IQ patch layers are not wired")
    else:
        print("OK   tef6686_patch.c merges IQ patch layers")

    try:
        entries = parse_patch_table(iq_patch_c, "iqStereoOverlay205", 6)
    except ValueError as exc:
        errors.append(str(exc))
        entries = None
    if entries is None:
        errors.append("tef6686_iq_patch.c: table iqStereoOverlay205 not found")
        return
    indices = [index for index, _ in entries]
    if len(entries) != 27:
        errors.append(
            f"iqStereoOverlay205: entry count {len(entries)} != expected 27"
        )
    if len(set(indices)) != len(indices):
        errors.append("iqStereoOverlay205: duplicate indices found")
    capacity = GEOMETRY["V205"]["patch_total_items"]
    max_index = max(indices) if indices else -1
    if max_index >= capacity:
        errors.append(
            f"iqStereoOverlay205: max index {max_index} exceeds V205 capacity {capacity}"
        )
    expected_indices = {48, 726, 727, 728} | set(range(903, 926))
    missing = sorted(expected_indices - set(indices))
    extra = sorted(set(indices) - expected_indices)
    if missing or extra:
        errors.append(
            f"iqStereoOverlay205: index set mismatch (missing={missing}, extra={extra})"
        )
    if not any("DRAFT" in line for line in iq_patch_c.splitlines()):
        errors.append("tef6686_iq_patch.c: DRAFT verification markers missing")
    if not errors:
        print(
            f"OK   IQ overlay iqStereoOverlay205: count={len(entries)} "
            f"max_index={max_index} (indices 48,726..728,903..925)"
        )


def validate_combined_images(tables, factory_patch, factory_lut, errors):
    for version in (205, 102):
        geometry = GEOMETRY[f"V{version}"]
        patch_total = geometry["patch_total_items"] * 6
        lut_total = geometry["lut_total_items"] * 2
        factory_patch_bytes = factory_patch[version]
        factory_lut_bytes = factory_lut[version]
        patch_combos = VARIANTS[version]
        lut_combos = LUT_VARIANTS[version]
        lut_by_name = dict(lut_combos)
        for name, layer_names in patch_combos:
            image = bytearray(factory_patch_bytes)
            image.extend(b"\x00" * (patch_total - len(image)))
            for layer_name in layer_names:
                for index, data in tables[layer_name]:
                    offset = index * 6
                    if offset + 6 > patch_total:
                        errors.append(
                            f"V{version} {name}: {layer_name} index {index} overflows patch image"
                        )
                        continue
                    image[offset : offset + 6] = data
            if len(image) != patch_total:
                errors.append(f"V{version} {name}: patch image length {len(image)} != {patch_total}")

            lut_image = bytearray(factory_lut_bytes)
            lut_image.extend(b"\x00" * (lut_total - len(lut_image)))
            for layer_name in lut_by_name[name]:
                for index, data in tables[layer_name]:
                    offset = index * 2
                    if offset + 2 > lut_total:
                        errors.append(
                            f"V{version} {name}: {layer_name} index {index} overflows LUT image"
                        )
                        continue
                    lut_image[offset : offset + 2] = data
            if len(lut_image) != lut_total:
                errors.append(f"V{version} {name}: LUT image length {len(lut_image)} != {lut_total}")
            print(
                f"OK   V{version} combo {name}: patch={len(image)} bytes "
                f"({len(image)//6} items), lut={len(lut_image)} bytes ({len(lut_image)//2} items)"
            )


def validate_filter_tables(errors):
    source = (TEF_DIR / "tef6686.c").read_text(encoding="utf-8")
    checks = [
        ("amWidths", "s_am_widths", parse_numeric_1d),
        ("amTaps", "s_am_taps", lambda text, name: parse_numeric_2d(text, name, 14, 8)),
        ("fmOwnWidths", "s_fm_own_widths", parse_numeric_1d),
        ("fmOwn", "s_fm_own", lambda text, name: parse_numeric_2d(text, name, 5, 28)),
    ]
    for upstream_name, our_name, parser in checks:
        expected = COEFF_EXPECTED[upstream_name]
        parsed = parser(source, our_name)
        if parsed is None:
            errors.append(f"tef6686.c: table {our_name} missing or wrong shape")
            continue
        if "count" in expected and len(parsed) != expected["count"]:
            errors.append(
                f"{our_name}: count {len(parsed)} != upstream {expected['count']}"
            )
        if "rows" in expected:
            flat = [value for row in parsed for value in row]
        else:
            flat = parsed
        actual_sha = coeff_sha(flat)
        if actual_sha != expected["sha256"]:
            errors.append(
                f"{our_name}: coefficient sha256 {actual_sha} != upstream v3.0.0 {expected['sha256']}"
            )
            continue
        print(
            f"OK   {our_name} (upstream {upstream_name}): entries={len(flat)} "
            f"sha256={actual_sha[:12]}..."
        )


def print_statistics(tables, all_tables=None):
    for version, geometry in GEOMETRY.items():
        suffix = version.lower().replace("v", "")
        patch_name = f"basePatch{suffix}"
        lut_name = f"baseLut{suffix}"
        if patch_name not in tables or lut_name not in tables:
            continue

        patch_entries = tables[patch_name]
        patch_indices = [index for index, _ in patch_entries]
        factory_patch = geometry["patch_factory_items"]
        total_patch = geometry["patch_total_items"]
        extension_slots = total_patch - factory_patch
        extension_used = sorted(i for i in patch_indices if i >= factory_patch)
        modified_factory = sum(1 for i in patch_indices if i < factory_patch)

        factory_lut = geometry["lut_factory_items"]
        total_lut = geometry["lut_total_items"]
        lut_indices = [index for index, _ in tables[lut_name]]
        lut_extension = sorted(i for i in lut_indices if i >= factory_lut)

        print(f"STAT {version}:")
        print(
            f"STAT   patch image: {total_patch} items = {total_patch * 6} bytes "
            f"(factory {factory_patch} items = {factory_patch * 6} bytes)"
        )
        print(
            f"STAT   patch extension: {extension_slots} slots "
            f"({factory_patch}..{total_patch - 1}), "
            f"basePatch uses {len(extension_used)} ({extension_slots - len(extension_used)} free)"
        )
        print(
            f"STAT   basePatch overrides: {modified_factory} factory entries + "
            f"{len(extension_used)} extension entries"
        )
        print(
            f"STAT   lut image: {total_lut} items = {total_lut * 2} bytes "
            f"(factory {factory_lut} items = {factory_lut * 2} bytes)"
        )
        if lut_extension:
            print(
                f"STAT   baseLut extension: {len(lut_extension)} slots "
                f"({lut_extension[0]}..{lut_extension[-1]}); "
                f"V102 factory LUT max index is {geometry['lut_factory_max_index']}, "
                f"extended sent LUT max index is {total_lut - 1}"
            )
        else:
            print("STAT   baseLut extension: 0 slots")
        if all_tables:
            variant_total = sum(
                len(entries)
                for name, entries in all_tables.items()
                if ("205" in name) == (version == "V205")
            )
            print(f"STAT   variant table entries (V{version[1:]}): {variant_total}")


def validate_geometry(errors):
    for version, geometry in GEOMETRY.items():
        suffix = version.lower().replace("v", "")
        if geometry["patch_total_items"] * 6 not in (6144, 6138):
            errors.append(f"{version}: unexpected patch total bytes")
        if geometry["lut_total_items"] * 2 != 128:
            errors.append(f"{version}: unexpected LUT total bytes")
        if suffix not in ("102", "205"):
            errors.append(f"{version}: unexpected version key")


def main():
    errors = []
    validate_geometry(errors)
    validate_factory_tables(errors)
    patch_c = (TEF_DIR / "tef6686_patch.c").read_text(encoding="utf-8")
    base_tables = validate_patch_table_set(patch_c, BASE_EXPECTED, errors, "base")
    variant_tables = validate_variant_tables(errors)
    print_statistics(base_tables, {**base_tables, **variant_tables})
    factory_patch = {
        102: parse_factory_array(TEF_DIR / "tef6686_patch_v102.h", "PatchByteValues102"),
        205: parse_factory_array(TEF_DIR / "tef6686_patch_v205.h", "PatchByteValues205"),
    }
    factory_lut = {
        102: parse_factory_array(TEF_DIR / "tef6686_patch_v102.h", "LutByteValues102"),
        205: parse_factory_array(TEF_DIR / "tef6686_patch_v205.h", "LutByteValues205"),
    }
    if all(factory_patch.values()) and all(factory_lut.values()):
        validate_combined_images(
            {**base_tables, **variant_tables}, factory_patch, factory_lut, errors
        )
    validate_filter_tables(errors)
    validate_iq_tables(errors)
    if errors:
        for error in errors:
            print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: patch tables, variant images, filter tables and factory binaries verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
