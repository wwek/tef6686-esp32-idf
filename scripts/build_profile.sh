#!/usr/bin/env bash
set -euo pipefail

usage() {
    cat >&2 <<'EOF'
Usage:
  scripts/build_profile.sh <audio-profile> <xtal-profile> [--chip auto|102|205]

Audio profiles:
  tef-analog-adc    TEF analog output -> external ADC -> ESP32-S3 I2S
  tef-digital-i2s   TEF6686 digital I2S output -> ESP32-S3 I2S

Crystal profiles:
  xtal4m
  xtal9216k
  xtal12m
  xtal55m

Examples:
  scripts/build_profile.sh tef-analog-adc xtal4m
  scripts/build_profile.sh tef-digital-i2s xtal9216k
EOF
}

if [[ $# -eq 1 && ( "$1" == "-h" || "$1" == "--help" ) ]]; then
    usage
    exit 0
fi

if [[ $# -lt 2 ]]; then
    usage
    exit 2
fi

audio_profile="$1"
xtal_profile="$2"
shift 2

chip_profile="auto"
while [[ $# -gt 0 ]]; do
    case "$1" in
        --chip)
            if [[ $# -lt 2 ]]; then
                echo "--chip requires a value" >&2
                exit 2
            fi
            chip_profile="$2"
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

case "$audio_profile" in
    tef-analog-adc)
        audio_defaults="sdkconfig.defaults.audio-tef-analog-adc"
        audio_label="tef-analog-adc"
        ;;
    tef-digital-i2s)
        audio_defaults="sdkconfig.defaults.audio-tef-digital-i2s"
        audio_label="tef-digital-i2s"
        ;;
    *)
        echo "Unknown audio profile: $audio_profile" >&2
        usage
        exit 2
        ;;
esac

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

case "$chip_profile" in
    auto)
        chip_value="0"
        chip_suffix=""
        ;;
    102|205)
        chip_value="$chip_profile"
        chip_suffix="_chip${chip_profile}"
        ;;
    *)
        echo "Unknown chip profile: $chip_profile" >&2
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

variant="${audio_label}-${xtal_label}${chip_suffix}"
build_dir="$repo_root/build/$variant"
sdkconfig_file="$repo_root/sdkconfig.$variant"
output_dir="$repo_root/output/$variant"
chip_defaults="$output_dir/sdkconfig.defaults.chip"

rm -rf "$output_dir"
mkdir -p "$output_dir"
rm -f "$sdkconfig_file" "$sdkconfig_file.old"
cat > "$chip_defaults" <<EOF
CONFIG_TEF_CHIP_VERSION=${chip_value}
EOF

defaults="sdkconfig.defaults;${audio_defaults};${xtal_defaults};${chip_defaults}"

idf.py \
    -B "$build_dir" \
    -DSDKCONFIG="$sdkconfig_file" \
    -DSDKCONFIG_DEFAULTS="$defaults" \
    build

metadata="$(
    python3 - "$build_dir/project_description.json" "$audio_label" "$xtal_label" "$chip_suffix" <<'PY'
import json
import re
import sys

description_path, audio_label, xtal_label, chip_suffix = sys.argv[1:]
with open(description_path, "r", encoding="utf-8") as f:
    data = json.load(f)

project = data["project_name"]
version = data.get("project_version") or "unknown"
target = data.get("target") or "esp32s3"
app_bin = data["app_bin"]

safe_version = re.sub(r"[^A-Za-z0-9._-]+", "-", version)
prefix = f"{project}_{safe_version}_{target}_{audio_label}_{xtal_label}{chip_suffix}"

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
audio_profile=${audio_label}
xtal_profile=${xtal_label}
chip_profile=${chip_profile}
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
