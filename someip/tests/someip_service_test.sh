#!/usr/bin/env bash
# SOME/IP service test: cluster-core (diag socket) <-> cluster-someip <-> client.
#
#   someip_service_test.sh CORE_BIN_DIR SOMEIP_BIN_DIR CONFIG_DIR
#
# Runs entirely on the local host without CAN hardware or vcan: the core runs
# with its CAN link down (mode FAULT), which is itself a useful status to
# read back. vsomeip uses its local (UNIX socket) transport between the two
# processes. The shipped configs are copied with a unique "network" name so
# parallel runs do not collide.
set -u
CORE_BIN="${1:?}"; SOMEIP_BIN="${2:?}"; CFG="${3:?}"
for b in "$CORE_BIN/cluster-core" "$SOMEIP_BIN/cluster-someip" "$SOMEIP_BIN/cluster-someip-client"; do
    [ -x "$b" ] || { echo "SKIP: missing $b"; exit 77; }
done

WORK="$(mktemp -d)"
NET="cltest$$"
FAILS=0
PIDS=()
cleanup() {
    for p in "${PIDS[@]:-}"; do [ -n "$p" ] && kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$WORK" /tmp/vsomeip-"$NET"* 2>/dev/null
}
trap cleanup EXIT
pass() { echo "PASS: $*"; }
fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }

sed "s/\"network\": \"cluster\"/\"network\": \"$NET\"/" "$CFG/vsomeip-cluster.json" >"$WORK/service.json"
sed "s/\"network\": \"cluster\"/\"network\": \"$NET\"/" "$CFG/vsomeip-client.json" >"$WORK/client.json"

# vsomeip prints its own log lines on stdout; keep only the client's result lines.
client() {
    VSOMEIP_CONFIGURATION="$WORK/client.json" "$SOMEIP_BIN/cluster-someip-client" --timeout-ms 4000 "$@" \
        2>>"$WORK/client.log" | grep -E '^(return_code|event)='
}

start_core() {
    # vcan-none: an interface that does not exist, so no CAN traffic is ever sent
    "$CORE_BIN/cluster-core" --can vcan-none --mock-fifo "$WORK/in" --diag-socket "$WORK/core.sock" 2>>"$WORK/core.log" &
    CORE_PID=$!
    PIDS+=($CORE_PID)
}
start_core
VSOMEIP_CONFIGURATION="$WORK/service.json" "$SOMEIP_BIN/cluster-someip" --core-socket "$WORK/core.sock" 2>"$WORK/service.log" &
SVC_PID=$!
PIDS+=($SVC_PID)
sleep 1.5

out="$(client version)"; echo "  $out"
case "$out" in "return_code=E_OK version=0.2.0 diag_protocol=1") pass "GetVersion";; *) fail "GetVersion: $out";; esac

out="$(client status)"; echo "  $out"
case "$out" in "return_code=E_OK mode=FAULT ecu=timeout link=down"*"speed_ckph=65535 rpm=65535"*) pass "GetStatus reflects core (CAN link down)";;
               *) fail "GetStatus: $out";; esac

out="$(client counters)"; echo "  $out"
case "$out" in "return_code=E_OK rx_ok=0 "*"tx_failed="*) pass "GetCounters";; *) fail "GetCounters: $out";; esac
out="$(client reset)"; case "$out" in "return_code=E_OK") pass "ResetCounters";; *) fail "ResetCounters: $out";; esac

out="$(client get-config)"; echo "  $out"
case "$out" in "return_code=E_OK debounce_ms=20 ignition_debounce_ms=50 log_level=6") pass "GetConfig defaults";; *) fail "GetConfig: $out";; esac
out="$(client set debounce_ms 35)"; case "$out" in "return_code=E_OK result=ok") pass "SetConfig debounce_ms=35";; *) fail "SetConfig: $out";; esac
out="$(client get-config)"; case "$out" in *"debounce_ms=35 "*) pass "SetConfig applied in core";; *) fail "after SetConfig: $out";; esac
grep -q "config: debounce_ms=35" "$WORK/core.log" && pass "core logged config change" || fail "core did not log config change"
out="$(client set debounce_ms 33)"; case "$out" in "return_code=E_OK result=bad_value") pass "SetConfig rejects bad value";; *) fail "bad value: $out";; esac
out="$(client set wipers 1)"; case "$out" in "return_code=E_OK result=bad_key") pass "SetConfig rejects unknown key";; *) fail "bad key: $out";; esac
out="$(client set-raw 01)"; case "$out" in "return_code=E_MALFORMED_MESSAGE") pass "SetConfig malformed payload -> E_MALFORMED_MESSAGE";; *) fail "malformed: $out";; esac

# Event: subscribe, then change state through the mock stalk FIFO
client subscribe 2500 >"$WORK/events.txt" &
SUB=$!
sleep 1.0
echo "press hazard" >"$WORK/in"
echo "ignition=1" >"$WORK/in"
wait "$SUB"
N=$(grep -c "^event=StatusChanged" "$WORK/events.txt")
echo "  events received: $N"; tail -n 2 "$WORK/events.txt" | sed 's/^/  /'
[ "$N" -ge 2 ] && pass "StatusChanged events received (cyclic + on change)" || fail "too few events ($N)"
grep -q "event=StatusChanged .*ignition=1 turn=3 hazard=1" "$WORK/events.txt" && pass "StatusChanged reflects stalk change" \
    || fail "no event with hazard=1"

# Core unavailable -> E_NOT_REACHABLE, then recovery
kill "$CORE_PID"; wait "$CORE_PID" 2>/dev/null
sleep 0.3
out="$(client status)"; case "$out" in "return_code=E_NOT_REACHABLE") pass "core down -> E_NOT_REACHABLE";; *) fail "core down: $out";; esac
start_core
sleep 0.8
out="$(client status)"; case "$out" in "return_code=E_OK mode="*) pass "service recovers when core restarts";; *) fail "recovery: $out";; esac

kill -0 "$SVC_PID" 2>/dev/null || fail "cluster-someip exited unexpectedly"
echo "--- cluster-someip log (tail) ---"; grep -v "^$" "$WORK/service.log" | tail -n 8
if [ "$FAILS" -ne 0 ]; then echo "--- client log ---"; tail -n 20 "$WORK/client.log"; echo "$FAILS check(s) failed"; exit 1; fi
echo "all SOME/IP checks passed"
