#!/usr/bin/env bash
set -euo pipefail

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

for audio in tef-analog-adc tef-digital-i2s; do
    for xtal in xtal4m xtal9216k xtal12m xtal55m; do
        scripts/build_profile.sh "$audio" "$xtal"
    done
done
