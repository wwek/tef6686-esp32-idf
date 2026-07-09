#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat >&2 <<'EOF'
Usage:
  scripts/build_firmware.sh [--board N16R8|N8R8]

Board profile (default: N16R8):
  N16R8   16 MB flash + 8 MB octal PSRAM (16 MB partition table)
  N8R8     8 MB flash + 8 MB octal PSRAM (8 MB partition table)

Runtime-configured values:
  Audio input profile is loaded from NVS and defaults to tef-digital-i2s.
  TEF crystal is loaded from NVS and falls back to CONFIG_TEF_XTAL_TYPE in
  sdkconfig.defaults.
  TEF6686 patch version (v102/v205) is auto-detected at runtime.

Examples:
  scripts/build_firmware.sh
  scripts/build_firmware.sh --board N8R8
EOF
}

if [[ $# -eq 1 && ( "$1" == "-h" || "$1" == "--help" ) ]]; then
    usage
    exit 0
fi

board_profile="N16R8"
while [[ $# -gt 0 ]]; do
    case "$1" in
        --board)
            if [[ $# -lt 2 ]]; then
                echo "--board requires a value" >&2
                exit 2
            fi
            board_profile="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown argument: $1" >&2
            usage
            exit 2
            ;;
    esac
done

# Board profile selects ESP32-S3 module flash size and partition table. The
# base sdkconfig.defaults targets N16R8; N8R8 adds a small overlay.
case "$board_profile" in
    N16R8)
        flash_defaults=""
        ;;
    N8R8)
        flash_defaults="sdkconfig.defaults.flash8m"
        ;;
    *)
        echo "Unknown board profile: $board_profile" >&2
        usage
        exit 2
        ;;
esac

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

if ! command -v idf.py >/dev/null 2>&1; then
    echo "idf.py was not found. Source the ESP-IDF environment first." >&2
    exit 127
fi

variant="$board_profile"
build_dir="$repo_root/build/$variant"
sdkconfig_file="$repo_root/sdkconfig.$variant"
output_dir="$repo_root/output/$variant"

rm -rf "$output_dir"
mkdir -p "$output_dir"
rm -f "$sdkconfig_file" "$sdkconfig_file.old"

defaults="sdkconfig.defaults"
[[ -n "$flash_defaults" ]] && defaults="${defaults};${flash_defaults}"

idf.py \
    -B "$build_dir" \
    -DSDKCONFIG="$sdkconfig_file" \
    -DSDKCONFIG_DEFAULTS="$defaults" \
    build

mkdir -p "$output_dir"

metadata="$(
    python3 - "$build_dir/project_description.json" "$board_profile" <<'PY'
import json
import re
import sys

description_path, board_label = sys.argv[1:]
with open(description_path, "r", encoding="utf-8") as f:
    data = json.load(f)

project = data["project_name"]
version = data.get("project_version") or "unknown"
target = data.get("target") or "esp32s3"
app_bin = data["app_bin"]

safe_version = re.sub(r"[^A-Za-z0-9._-]+", "-", version)
prefix = f"{target}-{board_label}-tef6686_{safe_version}"

print(project)
print(version)
print(target)
print(app_bin)
print(prefix)
PY
)"

project_name="$(printf '%s\n' "$metadata" | sed -n '1p')"
project_version="$(printf '%s\n' "$metadata" | sed -n '2p')"
target_name="$(printf '%s\n' "$metadata" | sed -n '3p')"
app_bin="$(printf '%s\n' "$metadata" | sed -n '4p')"
artifact_prefix="$(printf '%s\n' "$metadata" | sed -n '5p')"

app_output="$output_dir/${artifact_prefix}_app.bin"
flash_output="$output_dir/${artifact_prefix}_flash.bin"

cp "$build_dir/$app_bin" "$app_output"
cp "$build_dir/bootloader/bootloader.bin" "$output_dir/${artifact_prefix}_bootloader.bin"
cp "$build_dir/partition_table/partition-table.bin" "$output_dir/${artifact_prefix}_partition-table.bin"
cp "$build_dir/flash_args" "$output_dir/flash_args"
cp "$build_dir/flasher_args.json" "$output_dir/flasher_args.json"
if [[ -f "$build_dir/ota_data_initial.bin" ]]; then
    cp "$build_dir/ota_data_initial.bin" "$output_dir/${artifact_prefix}_ota_data_initial.bin"
fi

merge_bin() {
    if command -v esptool.py >/dev/null 2>&1; then
        (cd "$build_dir" && esptool.py --chip "$target_name" merge_bin -o "$flash_output" @flash_args)
        return
    fi

    if python3 -m esptool version >/dev/null 2>&1; then
        (cd "$build_dir" && python3 -m esptool --chip "$target_name" merge_bin -o "$flash_output" @flash_args)
        return
    fi

    echo "esptool.py was not found; skipped merged flash image." >&2
}

merge_bin

cat > "$output_dir/MANIFEST.txt" <<EOF
project=${project_name}
version=${project_version}
target=${target_name}
audio_profile=runtime-nvs
default_audio_profile=tef-digital-i2s
tef_xtal=runtime-nvs
default_tef_xtal=CONFIG_TEF_XTAL_TYPE
board_profile=${board_profile}
app_bin=$(basename "$app_output")
flash_bin=$(basename "$flash_output")
build_dir=${build_dir}
sdkconfig=${sdkconfig_file}
EOF

if command -v sha256sum >/dev/null 2>&1; then
    rm -f "$output_dir/SHA256SUMS.txt"
    (cd "$output_dir" && sha256sum * > SHA256SUMS.txt)
else
    rm -f "$output_dir/SHA256SUMS.txt"
    (cd "$output_dir" && shasum -a 256 * > SHA256SUMS.txt)
fi

echo "$output_dir"
