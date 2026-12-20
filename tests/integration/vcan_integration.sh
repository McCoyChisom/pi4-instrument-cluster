#!/usr/bin/env bash
# Multi-process integration test over a virtual CAN interface.
#
#   tests/integration/vcan_integration.sh BIN_DIR [IFACE]
#
# Starts cluster-core (mock inputs via FIFO) and ecu-sim on IFACE (default
# vcan0), decodes the bus with cluster-dump and checks:
#   1. gauges carry the simulated speed/rpm
#   2. a mock stalk command changes the telltales and the lamp blinks
#   3. missing ECU frames -> ecu_timeout / invalid gauges
#   4. malformed ECU frames (bad CRC, bad DLC) never become valid data
#   5. (root only) interface down/up -> core reports FAULT, then recovers
#   D. the core's diagnostics socket (cluster-diag) reports the same state and
#      counts the rejected frames
#   6. if cluster-display was built ($BIN/display/cluster-display or
#      $CLUSTER_DISPLAY_BIN): it runs offscreen as a separate process and its
#      decoded state must follow the bus (speed/rpm, blinking left lamp, hazard,
#      ECU loss, recovery and, as root, the CAN link loss and reconnect)
# Exit 77 (ctest SKIP) when vcan is unavailable. Never touches physical CAN.
set -u
BIN="${1:?usage: $0 BIN_DIR [IFACE]}"
IF="${2:-vcan0}"
SKIP=77

case "$IF" in vcan*) ;; *) echo "refusing to run on non-virtual interface '$IF'"; exit 2;; esac

if ! ip link show "$IF" >/dev/null 2>&1; then
    if [ "$(id -u)" = 0 ]; then
        modprobe vcan 2>/dev/null || true
        ip link add dev "$IF" type vcan 2>/dev/null || { echo "SKIP: cannot create $IF (no vcan kernel support)"; exit $SKIP; }
    else
        echo "SKIP: $IF does not exist; run scripts/setup-vcan.sh as root first"; exit $SKIP
    fi
fi
if ! ip link show "$IF" | grep -q "state UP\|,UP"; then
    if [ "$(id -u)" = 0 ]; then ip link set up "$IF"; else echo "SKIP: $IF is down"; exit $SKIP; fi
fi

WORK="$(mktemp -d)"
FIFO="$WORK/mock-input"
FAILS=0
PIDS=()
cleanup() {
    for p in "${PIDS[@]:-}"; do [ -n "$p" ] && kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT

pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
dump() { "$BIN/cluster-dump" --can "$IF" --duration-ms "$1"; }
last() { grep " $1 ok" | tail -n 1; }

DIAG_SOCK="$WORK/core.sock"
diag() { "$BIN/cluster-diag" --socket "$DIAG_SOCK" "$@"; }
"$BIN/cluster-core" --can "$IF" --mock-fifo "$FIFO" --diag-socket "$DIAG_SOCK" -v 2>"$WORK/core.log" &
PIDS+=($!)
CORE_PID=$!
DISPLAY_BIN="${CLUSTER_DISPLAY_BIN:-$BIN/display/cluster-display}"
if [ -x "$DISPLAY_BIN" ]; then
    QT_QPA_PLATFORM=offscreen "$DISPLAY_BIN" --can "$IF" --state-log >"$WORK/display.log" 2>"$WORK/display.err" &
    PIDS+=($!)
    DISPLAY_PID=$!
else
    DISPLAY_PID=""
fi
"$BIN/ecu-sim" --can "$IF" --speed 88.5 --rpm 2500 --coolant 90 2>"$WORK/ecu.log" &
PIDS+=($!)
ECU_PID=$!
sleep 0.8

# 1. gauges
G="$(dump 300 | last GAUGES)"
echo "  $G"
case "$G" in *"speed_ckph=8850 rpm=2500 coolant_c=90 ecu_timeout=0"*) pass "gauges carry ECU data";;
              *) fail "gauges: expected speed 8850 / rpm 2500 / coolant 90";; esac
T="$(dump 300 | last TELLTALES)"
case "$T" in *"mode=1"*) pass "core mode RUN";; *) fail "core mode not RUN: $T";; esac
D="$(diag STATUS 2>&1)"
case "$D" in "OK mode=RUN ecu=valid link=up "*"speed_ckph=8850 rpm=2500"*) pass "diag STATUS matches the bus";;
              *) fail "diag STATUS: $D";; esac

# 2. stalk -> telltales
echo "ignition=1" >"$FIFO"
echo "turn_left=1" >"$FIFO"
OUT="$(dump 1200)"
TT="$(echo "$OUT" | grep " TELLTALES ok")"
if echo "$TT" | grep -q "left=1 .*turn=1" && echo "$TT" | grep -q "left=0 .*turn=1"; then
    pass "turn_left stalk -> blinking left telltale"
else
    fail "turn_left: blinking not observed"; echo "$TT" | tail -n 5
fi
ON=$(echo "$TT" | grep -c "left=1 .*turn=1")
OFF=$(echo "$TT" | grep -c "left=0 .*turn=1")
echo "  telltale frames lamp on=$ON off=$OFF in 1.2 s"
echo "turn_left=0" >"$FIFO"
echo "press hazard" >"$FIFO"
T="$(dump 400 | last TELLTALES)"
case "$T" in *"hazard=1"*"turn=3"*) pass "hazard press -> hazard active";; *) fail "hazard: $T";; esac
echo "press hazard" >"$FIFO"
sleep 0.3

# 3. missing ECU frames
kill "$ECU_PID"; wait "$ECU_PID" 2>/dev/null
sleep 0.3
G="$(dump 200 | last GAUGES)"
case "$G" in *"speed_ckph=invalid"*"ecu_timeout=1"*) pass "ECU loss -> invalid gauges + timeout";;
              *) fail "ECU loss: $G";; esac
T="$(dump 300 | last TELLTALES)"
case "$T" in *"ecu_fault=1"*"mode=2"*) pass "ECU loss -> ecu_fault telltale, DEGRADED";; *) fail "ECU loss telltale: $T";; esac

# 4. malformed frames only
for FAULT in bad-crc bad-dlc bad-value; do
    "$BIN/ecu-sim" --can "$IF" --speed 50 --fault "$FAULT" --fault-every 1 --duration-ms 600 2>/dev/null &
    P=$!
    sleep 0.3
    G="$(dump 200 | last GAUGES)"
    wait "$P" 2>/dev/null
    case "$G" in *"speed_ckph=invalid"*"ecu_errors=1"*) pass "malformed ($FAULT) rejected";;
                  *) fail "malformed ($FAULT): $G";; esac
done

D="$(diag COUNTERS 2>&1)"
case "$D" in OK*" bad_dlc=0 "*|OK*" bad_crc=0 "*|OK*" bad_value=0 "*) fail "diag COUNTERS missed rejected frames: $D";;
              OK*) pass "diag COUNTERS count bad DLC/CRC/value frames";;
              *) fail "diag COUNTERS: $D";; esac

# ECU back -> recovery
"$BIN/ecu-sim" --can "$IF" --speed 120 --rpm 3000 2>/dev/null &
PIDS+=($!)
sleep 0.4
G="$(dump 200 | last GAUGES)"
case "$G" in *"speed_ckph=12000 rpm=3000"*"ecu_timeout=0"*) pass "ECU recovery";; *) fail "ECU recovery: $G";; esac

# 5. transport failure (needs root to toggle the interface)
if [ "$(id -u)" = 0 ]; then
    ip link set down "$IF"
    sleep 0.5
    ip link set up "$IF"
    sleep 1.6
    if grep -q "link down" "$WORK/core.log" && grep -q "link up" "$WORK/core.log"; then
        pass "interface down/up -> core link down then up"
    else
        fail "link down/up not logged"
    fi
    G="$(dump 300 | last GAUGES)"
    case "$G" in *"speed_ckph=12000"*) pass "traffic resumes after link recovery";; *) fail "after link recovery: $G";; esac
else
    echo "SKIP: interface down/up test needs root"
fi

# 6. display process
if [ -n "$DISPLAY_PID" ]; then
    if ! kill -0 "$DISPLAY_PID" 2>/dev/null; then
        fail "cluster-display exited"; cat "$WORK/display.err"
    else
        grep -q "speed=88.50 rpm=2500 coolant=90 .*link=up" "$WORK/display.log" && pass "display shows ECU speed/rpm/coolant" \
            || fail "display never showed 88.50 km/h / 2500 rpm"
        if grep -q "left=1 .*ign=1 mode=RUN" "$WORK/display.log" && grep -q "left=0 .*ign=1 mode=RUN" "$WORK/display.log"; then
            pass "display left indicator follows the core's blink"
        else
            fail "display did not show a blinking left indicator"
        fi
        grep -q "hazard=1" "$WORK/display.log" && pass "display shows hazard" || fail "display never showed hazard"
        grep -q "speed=-- rpm=-- coolant=-- .*ecu_fault=1 .*gauges_stale=0" "$WORK/display.log" \
            && pass "display shows -- and ECU fault on ECU loss" || fail "display: ECU loss not shown"
        grep -q "speed=120.00 rpm=3000" "$WORK/display.log" && pass "display recovers with ECU" || fail "display: no recovery"
        if [ "$(id -u)" = 0 ]; then
            # After the interface went down and up, the display must have shown
            # the link loss and must end with live data on a working link.
            if awk '/speed=120.00/{s=1} s && /link=down/{d=1} END{exit !d}' "$WORK/display.log" \
                && tail -n 1 "$WORK/display.log" | grep -q "speed=120.00 .*link=up"; then
                pass "display shows CAN link loss and reconnects"
            else
                fail "display: link down/up not handled"; tail -n 3 "$WORK/display.log"
            fi
        fi
        echo "  display state lines: $(wc -l <"$WORK/display.log")"
    fi
else
    echo "SKIP: cluster-display not built (no Qt 6); display-over-vcan checks not run"
fi

if ! kill -0 "$CORE_PID" 2>/dev/null; then fail "cluster-core exited unexpectedly"; fi
echo "--- cluster-core log (tail) ---"; tail -n 15 "$WORK/core.log"
if [ "$FAILS" -ne 0 ]; then echo "$FAILS check(s) failed"; exit 1; fi
echo "all integration checks passed"
