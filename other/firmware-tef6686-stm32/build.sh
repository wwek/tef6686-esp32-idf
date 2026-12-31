#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# STM32F072C8T6 + TEF6686 build script by wwek.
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

FQBN="STMicroelectronics:stm32:GenF0:pnum=GENERIC_F072C8TX,upload_method=dfuMethod,xserial=disabled,opt=oslto"

build_profile() {
    local name="$1"
    local defs="$2"
    local out_dir="${BUILD_ROOT}/${name}"
    local c_flags="-I${COMP_DIR} ${defs}"

    echo "================================================================"
    echo "Building profile: ${name} (${defs})"
    echo "================================================================"

    arduino-cli compile \
        --fqbn "${FQBN}" \
        --warnings all \
        --library "${TUSB_PATH}" \
        --build-path "${out_dir}" \
        --build-property "compiler.c.extra_flags=${c_flags}" \
        --build-property "compiler.cpp.extra_flags=${c_flags}" \
        --clean \
        "${SKETCH_DIR}"

    local elf="${out_dir}/tef6686-stm32-ssb.ino.elf"
    if [[ -n "${ARM_SIZE}" && -f "${elf}" ]]; then
        echo "--- Exact ELF size (${name}) ---"
        "${ARM_SIZE}" "${elf}"
        python3 - "${elf}" "${ARM_SIZE}" "${name}" <<'PY'
import subprocess, sys
elf, tool, name = sys.argv[1], sys.argv[2], sys.argv[3]
out = subprocess.check_output([tool, elf], text=True).strip().splitlines()
cols = out[1].split()
text, data, bss = int(cols[0]), int(cols[1]), int(cols[2])
flash = text + data
ram = data + bss
fmax, rmax = 65536, 16384
print(f"[{name}] text={text} data={data} bss={bss}")
print(f"  Flash: {flash} / {fmax} B ({flash*100.0/fmax:.2f}%), free={fmax-flash} B")
print(f"  RAM:   {ram} / {rmax} B ({ram*100.0/rmax:.2f}%), free={rmax-ram} B")
if flash > fmax:
    print(f"  OVERFLOW: +{flash-fmax} B over 64KB Flash!", file=sys.stderr)
    sys.exit(2)
PY
    fi
}

TARGET="${1:-auto-full}"
case "${TARGET}" in
    auto-full)
        build_profile "auto-full" "-DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    auto-slim)
        build_profile "auto-slim" "-DTEF_PATCH_AUTO=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    v205-full)
        build_profile "v205-full" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    v205-slim)
        build_profile "v205-slim" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    v102-full)
        build_profile "v102-full" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        ;;
    v102-slim)
        build_profile "v102-slim" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    all)
        build_profile "auto-full" "-DTEF_PATCH_AUTO=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "auto-slim" "-DTEF_PATCH_AUTO=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        build_profile "v205-full" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "v205-slim" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=1 -DTEF_CHIP_V102=0 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        build_profile "v102-full" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_ENABLE_IQ=1 -DTEF_ENABLE_AIR=1"
        build_profile "v102-slim" "-DTEF_PATCH_AUTO=0 -DTEF_CHIP_V205=0 -DTEF_CHIP_V102=1 -DTEF_SLIM_BUILD=1 -DTEF_ENABLE_IQ=1"
        ;;
    *)
        echo "Usage: $0 [auto-full|auto-slim|v205-full|v205-slim|v102-full|v102-slim|all]" >&2
        exit 1
        ;;
esac
