#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat >&2 <<'EOF'
Usage:
  scripts/build_board.sh <board_id> [--flash8m] [--clean]
  scripts/build_board.sh --list

Supported boards:
  headless_esp32s3        ESP32-S3 headless tuner (USB CDC + UAC + Wi-Fi + BLE + XDR-TCP, 16MB default)
  display_esp32s3         ESP32-S3 N16R8 all-in-one tuner (ST7789/ILI9341 320x240 + EC11 + I2S + USB CDC/UAC, Experimental)
  pe5pvb_esp32_ili9341    ESP32 PE5PVB-compatible portable/desktop tuner (ILI9341 320x240 + encoder + buttons)
  dp666                   ESP32 Deepelec DP-666 portable tuner (ILI9341 320x240 + PCA9555 numeric keypad)
  attaky                  ESP32-S3 Attaky Radio skeleton (ST7789 320x240 + AW9523 + FT6636, Experimental)

Options:
  --flash8m   Overlay 8MB flash partition table (headless_esp32s3 N8R8 variant)
  --clean     Remove build/<board_id> before building
  --list      Print available board IDs under boards/

Examples:
  scripts/build_board.sh headless_esp32s3
  scripts/build_board.sh headless_esp32s3 --flash8m
  scripts/build_board.sh display_esp32s3
  scripts/build_board.sh pe5pvb_esp32_ili9341
  scripts/build_board.sh dp666
EOF
}

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

if [[ $# -eq 0 ]]; then
    usage
    exit 2
fi

if [[ "$1" == "-h" || "$1" == "--help" ]]; then
    usage
    exit 0
fi

if [[ "$1" == "--list" ]]; then
    for dir in "$repo_root"/boards/*/; do
        if [[ -f "${dir}board.cmake" ]]; then
            basename "$dir"
        fi
    done
    exit 0
fi

board_id="$1"
shift

use_flash8m=0
do_clean=0

while [[ $# -gt 0 ]]; do
    case "$1" in
        --flash8m)
            use_flash8m=1
            shift
            ;;
        --clean)
            do_clean=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Unknown option: $1" >&2
            usage
            exit 2
            ;;
    esac
done

board_dir="$repo_root/boards/$board_id"
if [[ ! -f "$board_dir/board.cmake" || ! -f "$board_dir/sdkconfig.defaults" ]]; then
    echo "Unknown board '$board_id'. Run 'scripts/build_board.sh --list' to see supported boards." >&2
    exit 2
fi

if ! command -v idf.py >/dev/null 2>&1; then
    echo "idf.py was not found. Source the ESP-IDF environment first." >&2
    exit 127
fi

variant="$board_id"
defaults="boards/${board_id}/sdkconfig.defaults"
if [[ $use_flash8m -eq 1 ]]; then
    if [[ "$board_id" != "headless_esp32s3" ]]; then
        echo "--flash8m is only supported for headless_esp32s3" >&2
        exit 2
    fi
    variant="${board_id}_n8r8"
    defaults="${defaults};sdkconfig.defaults.flash8m"
fi

build_dir="$repo_root/build/$variant"
sdkconfig_file="$repo_root/sdkconfig.$variant"
output_dir="$repo_root/output/$variant"

if [[ $do_clean -eq 1 ]]; then
    rm -rf "$build_dir"
fi

rm -rf "$output_dir"
mkdir -p "$output_dir"
rm -f "$sdkconfig_file" "$sdkconfig_file.old"

idf.py \
    -B "$build_dir" \
    -DBOARD="$board_id" \
    -DSDKCONFIG="$sdkconfig_file" \
    -DSDKCONFIG_DEFAULTS="$defaults" \
    build

metadata="$(
    python3 - "$build_dir/project_description.json" "$variant" <<'PY'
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
prefix = f"{board_label}-tef6686_{safe_version}"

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

if command -v esptool.py >/dev/null 2>&1; then
    (cd "$build_dir" && esptool.py --chip "$target_name" merge_bin -o "$flash_output" @flash_args)
elif python3 -m esptool version >/dev/null 2>&1; then
    (cd "$build_dir" && python3 -m esptool --chip "$target_name" merge_bin -o "$flash_output" @flash_args)
else
    echo "esptool.py was not found; skipped merged flash image." >&2
fi

cat > "$output_dir/MANIFEST.txt" <<EOF
project=${project_name}
version=${project_version}
board_id=${board_id}
variant=${variant}
target=${target_name}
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

idf.py -B "$build_dir" -DSDKCONFIG="$sdkconfig_file" size || true
echo "Build artifacts ready in: $output_dir"
