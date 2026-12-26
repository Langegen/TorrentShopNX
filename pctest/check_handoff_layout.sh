#!/usr/bin/env bash
# Offline host test using the same Yoga and tinyxml2 as Borealis.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d "${TMPDIR:-/tmp}/tsnx-layout.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
lib=_external/borealis/library
yoga=$lib/lib/extern/yoga
"${CXX:-c++}" -std=c++17 -I"$yoga" -I"$lib/include/borealis/extern/tinyxml2" \
    pctest/test_handoff_layout.cpp "$lib/lib/extern/tinyxml2/tinyxml2.cpp" \
    "$yoga"/yoga/*.cpp "$yoga"/yoga/event/*.cpp -o "$work/layout"
"$work/layout"
