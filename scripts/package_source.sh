#!/usr/bin/env bash
set -euo pipefail

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

project_name="${1:-$(basename "$repo_root")}"
timestamp="$(date +%Y%m%d-%H%M%S)"
output_dir="$repo_root/output"
archive="$output_dir/${project_name}-source-${timestamp}.zip"
manifest="$(mktemp "${TMPDIR:-/tmp}/${project_name}.manifest.XXXXXX")"

cleanup() {
    rm -f "$manifest"
}
trap cleanup EXIT

mkdir -p "$output_dir"

git ls-files --cached --others --exclude-standard > "$manifest"

if [[ ! -s "$manifest" ]]; then
    echo "No source files found to package." >&2
    exit 1
fi

zip -q -y "$archive" -@ < "$manifest"

echo "$archive"
