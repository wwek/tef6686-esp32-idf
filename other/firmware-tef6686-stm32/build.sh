#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# STM32F072 + TEF6686 build script by wwek.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
SKETCH_DIR="${SCRIPT_DIR}/tef6686-stm32-ssb"
COMP_DIR="${REPO_ROOT}/components/tef6686"
BUILD_ROOT="${SCRIPT_DIR}/build"

# Locate TinyUSB 0.19.0 library without duplicating vendor sources into git.
if [[ -n "${TINYUSB_LIB:-}" && -d "${TINYUSB_LIB}" ]]; then
    TUSB_PATH="${TINYUSB_LIB}"
elif [[ -d "${REPO_ROOT}/.local/FM-DX-Tuner/vendor/TinyUSB" ]]; then
    TUSB_PATH="${REPO_ROOT}/.local/FM-DX-Tuner/vendor/TinyUSB"
elif [[ -d "${HOME}/Documents/Arduino/libraries/TinyUSB" ]]; then
    TUSB_PATH="${HOME}/Documents/Arduino/libraries/TinyUSB"
else
    echo "ERROR: TinyUSB 0.19.0 library not found. Set TINYUSB_LIB=/path/to/TinyUSB." >&2
    exit 1
fi

ARM_SIZE="$(find "${HOME}/Library/Arduino15/packages/STMicroelectronics/tools/xpack-arm-none-eabi-gcc" \
                 "${HOME}/.arduino15/packages/STMicroelectronics/tools/xpack-arm-none-eabi-gcc" \
                 -name arm-none-eabi-size 2>/dev/null | head -n 1 || true)"

# DIY C8T6 uses STM32F072C8 (64 KB Flash); FMDX uses STM32F072CB (128 KB Flash).
FQBN_C8="STMicroelectronics:stm32:GenF0:pnum=GENERIC_F072C8TX,upload_method=dfuMethod,xserial=disabled,opt=oslto"
FQBN_CB="STMicroelectronics:stm32:GenF0:pnum=GENERIC_F072CBTX,upload_method=dfuMethod,xserial=disabled,opt=oslto"

build_profile() {
    local name="$1"
    local fqbn="$2"
    local fmax="$3"
    local defs="$4"
    local out_dir="${BUILD_ROOT}/${name}"
    local c_flags="-I${COMP_DIR} ${defs}"
    local cpp_flags="${c_flags} -Wno-cpp"

    echo "================================================================"
    echo "Building profile: ${name} (${defs})"
    echo "================================================================"

    arduino-cli compile \
        --fqbn "${fqbn}" \
        --warnings all \
        --library "${TUSB_PATH}" \
        --build-path "${out_dir}" \
        --build-property "compiler.c.extra_flags=${c_flags}" \
        --build-property "compiler.cpp.extra_flags=${cpp_flags}" \
        --build-property "compiler.c.elf.extra_flags=-flto-partition=one" \
        --clean \
        "${SKETCH_DIR}"

    local elf="${out_dir}/tef6686-stm32-ssb.ino.elf"
    if [[ -n "${ARM_SIZE}" && -f "${elf}" ]]; then
        echo "--- Exact ELF size (${name}) ---"
        "${ARM_SIZE}" "${elf}"
        python3 - "${elf}" "${ARM_SIZE}" "${name}" "${fmax}" <<'PY'
import hashlib, os, subprocess, sys
elf, tool, name, fmax = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
out = subprocess.check_output([tool, elf], text=True).strip().splitlines()
cols = out[1].split()
text, data, bss = int(cols[0]), int(cols[1]), int(cols[2])
flash = text + data
ram = data + bss
rmax = 16384
bin_path = elf[:-4] + ".bin"
if os.path.isfile(bin_path):
    raw = open(bin_path, "rb").read()
    bin_len = len(raw)
    sha = hashlib.sha256(raw).hexdigest()
else:
    bin_len = 0
    sha = "-"
print(f"[{name}] text={text} data={data} bss={bss} bin={bin_len} sha256={sha}")
print(f"  Flash: {flash} / {fmax} B ({flash*100.0/fmax:.2f}%), free={fmax-flash} B")
print(f"  RAM:   {ram} / {rmax} B ({ram*100.0/rmax:.2f}%), free={rmax-ram} B")
with open(os.path.join(os.path.dirname(elf), "size.txt"), "w") as f:
    f.write(f"{name}\t{text}\t{data}\t{bss}\t{flash}\t{fmax}\t{ram}\t{bin_len}\t{sha}\n")
if flash > fmax:
    print(f"  OVERFLOW: +{flash-fmax} B over {fmax} B Flash!", file=sys.stderr)
    sys.exit(2)
PY
    fi
}

print_summary() {
    local names=("$@")
    if [[ -z "${ARM_SIZE}" ]]; then
        return
    fi
    python3 - "${BUILD_ROOT}" "${names[@]}" <<'PY'
import os, sys
root = sys.argv[1]
names = sys.argv[2:]
print("================================================================")
print("Flash / RAM summary")
print("================================================================")
print(f"{'profile':12s} {'text':>7s} {'data':>5s} {'bss':>6s} {'Flash':>17s} {'RAM':>18s} {'bin':>7s}  sha256")
for name in names:
    p = os.path.join(root, name, "size.txt")
    if not os.path.isfile(p):
        print(f"{name:12s} (size.txt missing)")
        continue
    cols = open(p).read().strip().split("\t")
    _, text, data, bss, flash, fmax, ram, bin_len, sha = cols
    text, data, bss = int(text), int(data), int(bss)
    flash, fmax, ram, bin_len = int(flash), int(fmax), int(ram), int(bin_len)
    print(f"{name:12s} {text:7d} {data:5d} {bss:6d} {flash:7d}/{fmax:<6d} {ram:6d}/16384       {bin_len:7d}  {sha}")
PY
}

TARGET="${1:-auto-full}"
case "${TARGET}" in
    auto-full)
        build_profile "auto-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    auto-slim)
        build_profile "auto-slim" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    v205-full)
        build_profile "v205-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    v205-slim)
        build_profile "v205-slim" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    v102-full)
        build_profile "v102-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    v102-slim)
        build_profile "v102-slim" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    fmdx)
        build_profile "fmdx" "${FQBN_CB}" 131072 "-DTEF_BOARD_FMDX=1 -DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    all)
        PROFILES=("auto-full" "auto-slim" "v205-full" "v102-full" "fmdx")
        build_profile "auto-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "auto-slim" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        build_profile "v205-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "v102-full" "${FQBN_C8}" 65536 "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "fmdx" "${FQBN_CB}" 131072 "-DTEF_BOARD_FMDX=1 -DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        print_summary "${PROFILES[@]}"
        ;;
    *)
        echo "Usage: $0 [auto-full|auto-slim|v205-full|v205-slim|v102-full|v102-slim|fmdx|all]" >&2
        exit 1
        ;;
esac
