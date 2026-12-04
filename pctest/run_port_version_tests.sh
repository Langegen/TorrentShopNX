#!/usr/bin/env bash
set -euo pipefail

repo_root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
test_build=$(mktemp -d "${TMPDIR:-/tmp}/tsnx-port-tests.XXXXXX")
trap 'rm -rf "$test_build"' EXIT
cd "$repo_root"

compiler=${CXX:-g++}
flags=(-std=c++17 -O1 -g -Wall -Wextra -pthread -Isource -I_external/borealis/library/include)

"$compiler" "${flags[@]}" pctest/test_port_version.cpp \
    source/installer/installed_ports.cpp source/utils/log.cpp -o "$test_build/port_version"
"$test_build/port_version"

"$compiler" "${flags[@]}" pctest/test_game_version.cpp -o "$test_build/game_version"
"$test_build/game_version"

"$compiler" "${flags[@]}" pctest/test_library_update_status.cpp -o "$test_build/library_status"
"$test_build/library_status"

"$compiler" "${flags[@]}" -Isource/utils pctest/test_port_planner.cpp \
    source/installer/PortInstallPlanner.cpp source/utils/archive_peek.cpp -o "$test_build/port_planner"
"$test_build/port_planner" pctest/port_fixtures

"$compiler" "${flags[@]}" pctest/test_library_perf.cpp source/utils/storage_utils.cpp \
    source/installer/installed_ports.cpp source/utils/log.cpp -o "$test_build/library_perf"
(cd "$test_build" && ./library_perf)
