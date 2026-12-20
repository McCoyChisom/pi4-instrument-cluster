#!/bin/sh
# POSIX-shell version of vcan_integration.sh, for targets without bash (QNX).
# Works on Linux and QNX. The display checks use cluster-display-lite (the
# plain-C display) instead of the Qt one, which does not run on QNX.
#
#   tests/integration/vcan_check_posix.sh BIN_DIR [IFACE]
#
# Starts cluster-core (mock inputs via FIFO) and ecu-sim on IFACE (default
# vcan0), decodes the bus with cluster-dump and checks:
#   1. gauges carry the simulated speed/rpm, core in RUN, diagnostics agree
#   2. a mock stalk command makes the left telltale blink; hazard works
#   3. missing ECU frames -> ecu_timeout / invalid gauges / DEGRADED
#   4. malformed ECU frames (bad CRC, bad DLC, bad value) never become valid
#      data, and the diagnostics counters count them; then ECU recovery
#   5. (root only) interface down/up -> core reports link down, then recovers
#   6. if BIN_DIR has cluster-display-lite: it ran headless next to the core
#      the whole time, and its state log shows what checks 1-5 put on the bus;
#      its screen snapshot is a whole 1280x480 picture
# IFACE may also be "udp" or "udp:PORT": the simulated CAN bus over loopback
# UDP (core/src/can_udp.c), for systems where no vcan driver works. It needs no
# setup and no root, and check 5 is skipped (it has no interface to take down).
# On QNX with vcan, start the CAN stack first (scripts/qnx/can-stack.sh start);
# this script then sets SOCK=/can itself unless SOCK is already set.
# Exit 77 when the interface is missing. Never touches physical CAN.
set -u
BIN="${1:?usage: $0 BIN_DIR [IFACE]}"
IF="${2:-vcan0}"
SKIP=77
OS="$(uname -s)"

case "$IF" in
    vcan*) BUS=vcan ;;
    udp|udp:*) BUS=udp ;;
    *) echo "refusing to run on '$IF': only vcan* or the simulated udp bus"; exit 2;;
esac

if [ "$BUS" = udp ]; then
    unset SOCK # the loopback interface of the normal network stack
    if_exists() { true; }
    echo "bus: simulated CAN over loopback UDP ($IF), not SocketCAN"
elif [ "$OS" = QNX ]; then
    SOCK="${SOCK:-/can}"
    export SOCK
    if_exists() { ifconfig "$IF" >/dev/null 2>&1; }
    if_down() { ifconfig "$IF" down; }
    if_up() { ifconfig "$IF" up; }
else
    if_exists() { ip link show "$IF" >/dev/null 2>&1; }
    if_down() { ip link set down "$IF"; }
    if_up() { ip link set up "$IF"; }
fi
if ! if_exists; then
    echo "SKIP: $IF does not exist (QNX: scripts/qnx/can-stack.sh start; Linux: scripts/setup-vcan.sh)"
    exit $SKIP
fi

# Fractions of a second where sleep supports them, else whole seconds rounded up
# (every wait below is a minimum, so waiting longer is safe).
nap() { sleep "$1" 2>/dev/null || sleep $((${1%.*} + 1)); }

WORK="${CLUSTER_RUN_DIR:-${TMPDIR:-/tmp}}/vcan-check.$$"
mkdir -p "$WORK" || exit 2
FIFO="$WORK/mock-input"
DIAG_SOCK="$WORK/core.sock"
FAILS=0
PIDS=""
cleanup() {
    for p in $PIDS; do kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$WORK"
}
trap cleanup EXIT
trap 'exit 1' INT TERM

pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
dump() { "$BIN/cluster-dump" --can "$IF" --duration-ms "$1"; }
last() { grep " $1 ok" | tail -n 1; }
diag() { "$BIN/cluster-diag" --socket "$DIAG_SOCK" "$@"; }

"$BIN/cluster-core" --can "$IF" --mock-fifo "$FIFO" --diag-socket "$DIAG_SOCK" -v 2>"$WORK/core.log" &
CORE_PID=$!
PIDS="$PIDS $CORE_PID"
LITE_BIN="${CLUSTER_LITE_DISPLAY_BIN:-$BIN/cluster-display-lite}"
if [ -x "$LITE_BIN" ]; then
    "$LITE_BIN" --can "$IF" --headless --state-log --snapshot "$WORK/display.ppm" --snapshot-every 500 \
        >"$WORK/display.log" 2>"$WORK/display.err" &
    DISPLAY_PID=$!
    PIDS="$PIDS $DISPLAY_PID"
else
    DISPLAY_PID=""
fi
"$BIN/ecu-sim" --can "$IF" --speed 88.5 --rpm 2500 --coolant 90 2>"$WORK/ecu.log" &
ECU_PID=$!
PIDS="$PIDS $ECU_PID"
nap 0.8

# 1. gauges, mode, diagnostics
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
TT="$(dump 1200 | grep " TELLTALES ok")"
ON=$(echo "$TT" | grep -c "left=1 .*turn=1")
OFF=$(echo "$TT" | grep -c "left=0 .*turn=1")
if [ "$ON" -gt 0 ] && [ "$OFF" -gt 0 ]; then
    pass "turn_left stalk -> blinking left telltale"
else
    fail "turn_left: blinking not observed"; echo "$TT" | tail -n 5
fi
echo "  telltale frames lamp on=$ON off=$OFF in 1.2 s"
echo "turn_left=0" >"$FIFO"
echo "press hazard" >"$FIFO"
T="$(dump 400 | last TELLTALES)"
case "$T" in *"hazard=1"*"turn=3"*) pass "hazard press -> hazard active";; *) fail "hazard: $T";; esac
echo "press hazard" >"$FIFO"
nap 0.3

# 3. missing ECU frames
kill "$ECU_PID"; wait "$ECU_PID" 2>/dev/null
nap 0.3
G="$(dump 200 | last GAUGES)"
case "$G" in *"speed_ckph=invalid"*"ecu_timeout=1"*) pass "ECU loss -> invalid gauges + timeout";;
              *) fail "ECU loss: $G";; esac
T="$(dump 300 | last TELLTALES)"
case "$T" in *"ecu_fault=1"*"mode=2"*) pass "ECU loss -> ecu_fault telltale, DEGRADED";; *) fail "ECU loss telltale: $T";; esac

# 4. malformed frames only (the simulator runs until it is stopped after the check)
for FAULT in bad-crc bad-dlc bad-value; do
    "$BIN/ecu-sim" --can "$IF" --speed 50 --fault "$FAULT" --fault-every 1 --duration-ms 5000 2>/dev/null &
    P=$!
    nap 0.3
    G="$(dump 200 | last GAUGES)"
    kill "$P" 2>/dev/null; wait "$P" 2>/dev/null
    case "$G" in *"speed_ckph=invalid"*"ecu_errors=1"*) pass "malformed ($FAULT) rejected";;
                  *) fail "malformed ($FAULT): $G";; esac
done

D="$(diag COUNTERS 2>&1)"
case "$D" in OK*" bad_dlc=0 "*|OK*" bad_crc=0 "*|OK*" bad_value=0 "*) fail "diag COUNTERS missed rejected frames: $D";;
              OK*) pass "diag COUNTERS count bad DLC/CRC/value frames";;
              *) fail "diag COUNTERS: $D";; esac

# ECU back -> recovery
"$BIN/ecu-sim" --can "$IF" --speed 120 --rpm 3000 2>/dev/null &
PIDS="$PIDS $!"
nap 0.4
G="$(dump 200 | last GAUGES)"
case "$G" in *"speed_ckph=12000 rpm=3000"*"ecu_timeout=0"*) pass "ECU recovery";; *) fail "ECU recovery: $G";; esac

# 5. transport failure (needs root to take the interface down)
if [ "$BUS" = udp ]; then
    echo "SKIP: interface down/up test: the simulated udp bus has no interface"
elif [ "$(id -u)" = 0 ]; then
    if_down
    nap 0.5
    if_up
    nap 1.6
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

# 6. display (cluster-display-lite, headless)
if [ -n "$DISPLAY_PID" ]; then
    L="$WORK/display.log"
    if ! kill -0 "$DISPLAY_PID" 2>/dev/null; then
        fail "cluster-display-lite exited"; cat "$WORK/display.err"
    else
        grep -q "speed=88.50 rpm=2500 coolant=90 .*link=up" "$L" && pass "display shows ECU speed/rpm/coolant" \
            || fail "display never showed 88.50 km/h / 2500 rpm"
        if grep -q "left=1 .*ign=1 mode=RUN" "$L" && grep -q "left=0 .*ign=1 mode=RUN" "$L"; then
            pass "display left indicator follows the core's blink"
        else
            fail "display did not show a blinking left indicator"
        fi
        grep -q "hazard=1" "$L" && pass "display shows hazard" || fail "display never showed hazard"
        grep -q "speed=-- rpm=-- coolant=-- .*ecu_fault=1 .*gauges_stale=0" "$L" \
            && pass "display shows -- and ECU fault on ECU loss" || fail "display: ECU loss not shown"
        grep -q "speed=120.00 rpm=3000" "$L" && pass "display recovers with ECU" || fail "display: no recovery"
        if [ "$BUS" = vcan ] && [ "$(id -u)" = 0 ]; then
            # After the interface went down and up, the display must have shown
            # the link loss and must end with live data on a working link.
            if sed -n '/speed=120.00/,$p' "$L" | grep -q "link=down" \
                && tail -n 1 "$L" | grep -q "speed=120.00 .*link=up"; then
                pass "display shows CAN link loss and reconnects"
            else
                fail "display: link down/up not handled"; tail -n 3 "$L"
            fi
        fi
        # Stop it: it writes a last snapshot and logs how long drawing took.
        kill "$DISPLAY_PID" 2>/dev/null; wait "$DISPLAY_PID" 2>/dev/null
        PPM="$WORK/display.ppm"
        if [ -f "$PPM" ] && [ "$(head -n 2 "$PPM" | tr '\n' ' ')" = "P6 1280 480 " ] \
            && [ "$(wc -c <"$PPM" | tr -d ' ')" = 1843216 ]; then
            pass "display snapshot is a whole 1280x480 picture"
        else
            fail "display snapshot missing or wrong size"
        fi
        echo "  display state lines: $(wc -l <"$L" | tr -d ' ')"
        echo "  $(grep "drew" "$WORK/display.err" | sed 's/^<[0-9]>//')"
    fi
else
    echo "SKIP: cluster-display-lite not built; display checks not run"
fi

if ! kill -0 "$CORE_PID" 2>/dev/null; then fail "cluster-core exited unexpectedly"; fi
echo "--- cluster-core log (tail) ---"; tail -n 15 "$WORK/core.log"
if [ "$FAILS" -ne 0 ]; then echo "$FAILS check(s) failed"; exit 1; fi
echo "all integration checks passed"
