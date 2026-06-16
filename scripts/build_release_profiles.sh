#!/usr/bin/env bash
set -euo pipefail

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

# Default release matrix: every audio x crystal combination for each supported
# board module (N16R8 and N8R8). Other modules can be built on demand with
# explicit scripts/build_profile.sh invocations. See: scripts/build_profile.sh --help
for audio in tef-analog-adc tef-digital-i2s; do
    for xtal in xtal4m xtal9216k xtal12m xtal55m; do
        for board in N16R8 N8R8; do
            scripts/build_profile.sh "$audio" "$xtal" --board "$board"
        done
    done
done
