#!/bin/sh
# can-stack.sh - virtual CAN on QNX 8.0 for the cluster bench.
#
# Starts a second io-sock network stack that only does CAN, loads the vcan
# driver into it and creates vcan0. The Pi's normal network stack, and with it
# your SSH session, is not touched: the CAN stack lives under its own path
# prefix (/can) and programs reach it with SOCK=/can in their environment.
# Nothing here uses real CAN hardware.
#
#   can-stack.sh start [DRIVER_DIR]   start the stack, create and bring up vcan0
#   can-stack.sh status               show the stack and vcan0
#   can-stack.sh stop                 remove vcan0 and stop only the /can stack
#
# start and stop need root; become root with su (you type root's password
# yourself), run "sh /data/home/qnxuser/cluster/can-stack.sh start", then exit.
# DRIVER_DIR (default: this script's folder) must hold mods-can.so (prebuilt in
# github.com/qnx/socketcan) and devs-can-vcan.so (built from that repository).
# A reboot also removes the CAN stack.
set -eu

PREFIX=/can
IF=vcan0
CMD="${1:-status}"
DIR="${2:-$(cd "$(dirname "$0")" && pwd)}"

die() { echo "can-stack: $*" >&2; exit 1; }
need_root() { [ "$(id -u)" = 0 ] || die "'$CMD' needs root (see the comment at the top of this script)"; }
# The stack registers its names under $PREFIX once it is running.
stack_up() { [ -e "$PREFIX" ] && SOCK=$PREFIX ifconfig -l >/dev/null 2>&1; }
if_exists() { SOCK=$PREFIX ifconfig "$IF" >/dev/null 2>&1; }

# Process IDs of io-sock instances started with prefix=$PREFIX (never the main stack).
can_stack_pids() {
    { pidin arg 2>/dev/null || ps -A -o pid,args 2>/dev/null; } |
        awk -v p="prefix=$PREFIX" '/io-sock/ && index($0, p) && $1 ~ /^[0-9]+$/ { print $1 }'
}

case "$CMD" in
start)
    need_root
    for f in mods-can.so devs-can-vcan.so; do
        [ -f "$DIR/$f" ] || die "$DIR/$f not found (see docs/qnx.md, 'Build')"
    done
    if stack_up; then
        echo "CAN stack already running under $PREFIX"
    else
        echo "starting io-sock for CAN under $PREFIX"
        io-sock -m "$DIR/mods-can.so" -d "$DIR/devs-can-vcan.so" -o prefix=$PREFIX &
        i=0
        until stack_up; do
            i=$((i + 1))
            [ "$i" -le 10 ] || die "the CAN stack did not appear under $PREFIX within 10 s"
            sleep 1
        done
    fi
    if ! if_exists; then
        SOCK=$PREFIX ifconfig "$IF" create
    fi
    SOCK=$PREFIX ifconfig "$IF" up
    SOCK=$PREFIX ifconfig "$IF"
    echo "ready: run the cluster with SOCK=$PREFIX (run-bench.sh and vcan_check_posix.sh set it)"
    ;;
status)
    if stack_up; then
        echo "CAN stack: running under $PREFIX (pid $(can_stack_pids | tr '\n' ' '))"
        if if_exists; then SOCK=$PREFIX ifconfig "$IF"; else echo "$IF: not created"; fi
    else
        echo "CAN stack: not running"
        exit 1
    fi
    ;;
stop)
    need_root
    if stack_up && if_exists; then
        SOCK=$PREFIX ifconfig "$IF" destroy || true
    fi
    pids="$(can_stack_pids)"
    [ -n "$pids" ] || die "no io-sock with prefix=$PREFIX found; nothing stopped (a reboot also removes it)"
    # shellcheck disable=SC2086 # split the list on purpose
    set -- $pids
    [ "$#" -eq 1 ] || die "several matches ($*); stop it by hand or reboot"
    echo "stopping the CAN stack (pid $pids)"
    kill "$pids"
    ;;
*)
    echo "usage: $0 start [DRIVER_DIR] | status | stop" >&2
    exit 2
    ;;
esac
