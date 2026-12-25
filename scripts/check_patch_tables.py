#!/usr/bin/env python3
"""Validate TEF6686 factory patch binaries and V3.0.0 base patch tables."""

import hashlib
import re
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


def fail(message):
    print(f"FAIL: {message}", file=sys.stderr)
    return 1


def extract_array_body(text, name):
    pattern = r"\b" + re.escape(name) + r"\s*\[\]\s*(?:PROGMEM\s*)?=\s*\{(.*?)\};"
    match = re.search(pattern, text, re.S)
    return match.group(1) if match else None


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


def validate_base_tables(errors):
    patch_c = (TEF_DIR / "tef6686_patch.c").read_text(encoding="utf-8")
    tables = {}
    for name, expected in BASE_EXPECTED.items():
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
                "patch_total_items" if name.startswith("basePatch") else "lut_total_items"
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
                f"{name}: sha256 {actual_sha} != upstream Tuner_Patch_Base.h {expected['sha256']}"
            )
        else:
            print(
                f"OK   {name}: count={len(entries)} max_index={max_index} "
                f"sha256={actual_sha[:12]}... (matches upstream v3.0.0)"
            )
    return tables


def print_statistics(tables):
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
    tables = validate_base_tables(errors)
    print_statistics(tables)
    if errors:
        for error in errors:
            print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("PASS: patch tables and factory binaries verified")
    return 0


if __name__ == "__main__":
    sys.exit(main())
