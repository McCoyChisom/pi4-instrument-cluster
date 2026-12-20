#!/bin/sh
# run-bench.sh - runs the cluster on QNX over vcan0 or the simulated udp bus.
#
# Starts cluster-core (mock stalk inputs through a FIFO) and the ECU simulator
# sweeping speed and rpm, switches the ignition on and decodes the bus until
# you press Ctrl-C, which stops everything. Runs as a normal user.
#
#   run-bench.sh [BIN_DIR]        BIN_DIR defaults to this script's folder
#
# CAN_IF picks the bus: vcan0 (default; start the CAN stack first with
# can-stack.sh start, as root) or udp, the simulated CAN bus over loopback UDP,
# which needs no setup:  CAN_IF=udp sh run-bench.sh
#
# If cluster-display-lite is in BIN_DIR, it starts too and shows the cluster
# in a QNX Screen window on the Pi's own screen (HDMI). DISPLAY_ARGS passes
# options to it, e.g. DISPLAY_ARGS=--fullscreen; CLUSTER_DISPLAY=0 leaves it
# out. If no window can open (no screen attached), only the display stops.
#
# From a second SSH session you can move the mock stalk, for example:
#   echo turn_left=1 > ~/cluster-run/mock-input
#   ./cluster-diag --socket ~/cluster-run/core.sock STATUS   (with vcan0: SOCK=/can first)
set -u
BIN="${1:-$(cd "$(dirname "$0")" && pwd)}"
IF="${CAN_IF:-vcan0}"
RUN="${CLUSTER_RUN_DIR:-$HOME/cluster-run}"
case "$IF" in
    udp|udp:*) unset SOCK; echo "bus: simulated CAN over loopback UDP ($IF), not SocketCAN" ;;
    *) SOCK=/can; export SOCK ;;
esac

mkdir -p "$RUN"
"$BIN/cluster-core" --can "$IF" --mock-fifo "$RUN/mock-input" --diag-socket "$RUN/core.sock" &
CORE=$!
"$BIN/ecu-sim" --can "$IF" --sweep &
ECU=$!
DISPLAY_PID=""
if [ -x "$BIN/cluster-display-lite" ] && [ "${CLUSTER_DISPLAY:-1}" != 0 ]; then
    # DISPLAY_ARGS is split into words on purpose (several options).
    "$BIN/cluster-display-lite" --can "$IF" ${DISPLAY_ARGS:-} &
    DISPLAY_PID=$!
fi
trap 'kill $CORE $ECU $DISPLAY_PID 2>/dev/null; wait' EXIT
trap 'exit 0' INT TERM

sleep 1
echo "ignition=1" >"$RUN/mock-input"
"$BIN/cluster-diag" --socket "$RUN/core.sock" STATUS || echo "(diagnostics socket not answering)"
echo "decoding $IF, Ctrl-C to stop"
"$BIN/cluster-dump" --can "$IF"
