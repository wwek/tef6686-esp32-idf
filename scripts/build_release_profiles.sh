#!/usr/bin/env bash
set -euo pipefail

repo_root="$(git rev-parse --show-toplevel)"
cd "$repo_root"

# Default release matrix: every crystal combination for each supported board
# module (N16R8 and N8R8). Audio input is runtime-configured through NVS and is
# no longer a firmware artifact variant.
for xtal in xtal4m xtal9216k xtal12m xtal55m; do
    for board in N16R8 N8R8; do
        scripts/build_profile.sh "$xtal" --board "$board"
    done
done
