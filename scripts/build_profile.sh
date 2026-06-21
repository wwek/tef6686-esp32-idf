#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat >&2 <<'EOF'
Usage:
  scripts/build_profile.sh <xtal-profile> [--board N16R8|N8R8]

Legacy compatibility:
  scripts/build_profile.sh <audio-profile> <xtal-profile> [--board N16R8|N8R8]
  The audio-profile argument is accepted for old commands but ignored. Audio
  input is selected at runtime through NVS and defaults to tef-digital-i2s when
  no saved value exists.

Factory-default crystal profiles:
  xtal4m
  xtal9216k
  xtal12m
  xtal55m

Release builds use xtal4m by default. Other values are only for changing the
compiled fallback; normal devices should select the actual TEF crystal through
Web Admin or USB CDC NVS configuration.

Board profile (default: N16R8):
  N16R8   16 MB flash + 8 MB octal PSRAM (16 MB partition table)
  N8R8     8 MB flash + 8 MB octal PSRAM (8 MB partition table)

The TEF6686 patch version (v102/v205) is auto-detected at runtime; no flag is needed.
The selected board is always appended to artifact names (e.g. ..._N16R8_app.bin).

Examples:
  scripts/build_profile.sh xtal4m
  scripts/build_profile.sh xtal4m --board N8R8
EOF
}

if [[ $# -eq 1 && ( "$1" == "-h" || "$1" == "--help" ) ]]; then
    usage
    exit 0
fi

if [[ $# -lt 1 ]]; then
    usage
    exit 2
fi

case "$1" in
    tef-analog-adc|tef-digital-i2s)
        if [[ $# -lt 2 ]]; then
            usage
            exit 2
        fi
        echo "Warning: audio profile '$1' is ignored; audio input is runtime-configured through NVS." >&2
        xtal_profile="$2"
        shift 2
        ;;
    *)
        xtal_profile="$1"
        shift 1
        ;;
esac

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

case "$xtal_profile" in
    xtal4m|xtal9216k|xtal12m|xtal55m)
        xtal_defaults="sdkconfig.defaults.${xtal_profile}"
        xtal_label="$xtal_profile"
        ;;
    *)
        echo "Unknown crystal profile: $xtal_profile" >&2
        usage
        exit 2
        ;;
esac

# Board profile: selects the ESP32-S3 module, which sets the flash size and
# partition table (both supported modules use 8 MB octal PSRAM via the base
# config). The model is always appended to artifact names (e.g. _N16R8). N16R8
# is the default and emits no overlay, matching the base sdkconfig.defaults.
case "$board_profile" in
    N16R8)
        flash_defaults=""
        board_suffix="_N16R8"
        ;;
    N8R8)
        flash_defaults="sdkconfig.defaults.flash8m"
        board_suffix="_N8R8"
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

variant="${xtal_label}${board_suffix}"
build_dir="$repo_root/build/$variant"
sdkconfig_file="$repo_root/sdkconfig.$variant"
output_dir="$repo_root/output/$variant"

rm -rf "$output_dir"
mkdir -p "$output_dir"
rm -f "$sdkconfig_file" "$sdkconfig_file.old"

defaults="sdkconfig.defaults"
[[ -n "$flash_defaults" ]] && defaults="${defaults};${flash_defaults}"
defaults="${defaults};${xtal_defaults}"

idf.py \
    -B "$build_dir" \
    -DSDKCONFIG="$sdkconfig_file" \
    -DSDKCONFIG_DEFAULTS="$defaults" \
    build

metadata="$(
    python3 - "$build_dir/project_description.json" "$xtal_label" "$board_suffix" <<'PY'
import json
import re
import sys

description_path, xtal_label, board_suffix = sys.argv[1:]
with open(description_path, "r", encoding="utf-8") as f:
    data = json.load(f)

project = data["project_name"]
version = data.get("project_version") or "unknown"
target = data.get("target") or "esp32s3"
app_bin = data["app_bin"]

safe_version = re.sub(r"[^A-Za-z0-9._-]+", "-", version)
board_label = board_suffix.lstrip("_")
prefix = f"{target}-{board_label}-tef6686-{xtal_label}_{safe_version}"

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
xtal_profile=${xtal_label}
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
