#!/usr/bin/env bash
set -euo pipefail

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

# Default release matrix: one firmware artifact for each supported board
# module. TEF crystal and audio input are runtime-configured through NVS, so
# they are no longer release artifact variants.
for board in N16R8 N8R8; do
    scripts/build_firmware.sh --board "$board"
done
