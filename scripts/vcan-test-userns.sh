#!/usr/bin/env bash
# Runs the vcan integration test without sudo, inside a private user + network
# namespace (needs unprivileged user namespaces and the vcan module available).
# The vcan0 created here is private to the namespace and disappears afterwards.
#
#   scripts/vcan-test-userns.sh BIN_DIR
set -euo pipefail
BIN="$(cd "${1:?usage: $0 BIN_DIR}" && pwd)"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
exec unshare -rn bash -c "ip link add vcan0 type vcan && ip link set up vcan0 && \
    '$HERE/tests/integration/vcan_integration.sh' '$BIN' vcan0"
