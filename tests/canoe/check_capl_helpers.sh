#!/bin/sh
# Checks the CAPL test module's helper functions against the cluster's own C
# code, without CANoe. It copies the constants, the table of test case 2.2 and
# the PURE-HELPERS block out of ClusterTests.can, compiles them as C together
# with check_capl_helpers.c and the core sources, and runs the result.
#
# Usage: sh tests/canoe/check_capl_helpers.sh      (CC=clang to pick a compiler)
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
CC=${CC:-cc}
CAN="$HERE/ClusterTests.can"
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT INT TERM

{
    echo "/* Generated from ClusterTests.can by check_capl_helpers.sh. Do not edit. */"
    sed -n '/^variables/,/^}/p' "$CAN" | grep -E '^[[:space:]]*const (int|dword) '
    sed -n '/^variables/,/^}/p' "$CAN" | grep -E '^[[:space:]]*dword gScale'
    sed -n '/PURE-HELPERS BEGIN/,/PURE-HELPERS END/p' "$CAN"
} >"$WORK/capl_extract.h"

"$CC" -std=c99 -O1 -Wall -Wextra -Werror -Wno-unused-const-variable \
    -I"$ROOT/core/include" -I"$WORK" \
    -o "$WORK/check_capl_helpers" \
    "$HERE/check_capl_helpers.c" \
    "$ROOT/core/src/can_codec.c" "$ROOT/core/src/cluster_core.c" "$ROOT/core/src/cluster_state.c" \
    "$ROOT/core/src/debounce.c" "$ROOT/core/src/rx_monitor.c"

"$WORK/check_capl_helpers"
