#!/usr/bin/env bash
# Offscreen render test for cluster-display (no display hardware needed).
#   offscreen_render_test.sh CLUSTER_DISPLAY_BIN OUT_DIR
# Renders the static, stale and sweep demo states with QT_QPA_PLATFORM=offscreen,
# fails on QML warnings (--strict), and checks the screenshots with
# screenshot_check (same directory as the display binary's test build).
set -u
BIN="${1:?}"; OUT="${2:?}"
CHECK="$(dirname "$BIN")/screenshot_check"
mkdir -p "$OUT"
export QT_QPA_PLATFORM=offscreen
FAILS=0
for mode in static stale sweep; do
    if "$BIN" --demo "$mode" --strict --screenshot "$OUT/cluster-$mode.png" --screenshot-after-ms 1200; then
        echo "PASS: render $mode (no QML warnings)"
    else
        echo "FAIL: render $mode (exit $?)"; FAILS=$((FAILS + 1)); continue
    fi
    "$CHECK" "$OUT/cluster-$mode.png" "$mode" || FAILS=$((FAILS + 1))
done
echo "screenshots in $OUT"
[ "$FAILS" -eq 0 ] && echo "all display render checks passed" || { echo "$FAILS failure(s)"; exit 1; }
