#!/bin/sh
# Creates and brings up a virtual CAN interface (default vcan0). Needs root.
# Usage: sudo scripts/setup-vcan.sh [IFACE]
set -eu
IF="${1:-vcan0}"
modprobe vcan 2>/dev/null || true
if ! ip link show "$IF" >/dev/null 2>&1; then
    ip link add dev "$IF" type vcan
fi
ip link set up "$IF"
ip -details link show "$IF"
