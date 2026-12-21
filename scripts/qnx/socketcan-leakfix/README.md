# Leak fix for QNX's SocketCAN module

QNX's CAN module (github.com/qnx/socketcan, commit `14933748`) never frees the
loopback copy of each CAN frame a program sends. On `vcan0` the CAN stack then
runs out of buffers after a few minutes and every send waits for ever. The
full story is in [docs/qnx.md](../../../docs/qnx.md#the-can-modules-loopback-leak).

- `sockcan-loopback-leak.patch`: the source fix for QNX's
  `lib/can/sockcan.c` (frees the copy after delivery, and turns round the
  inverted test that logs "Unable to copy loopback frame" on every successful
  copy). Applies to commit `14933748` with `git apply`.
- `patch_modscan.py`: makes the same fix in QNX's prebuilt aarch64
  `mods-can.so` (sha256 `f6fa7c03…5257d6`), since QNX's repository says the
  module can't yet be built from source. It changes six instruction words in
  `sockcan_input()` and refuses any other input file. The result has sha256
  `4459172a18dbaa21fc32a9627d3d67e3966a6c1f1e086a84e560f6ce378b9c1f`.

On the Ubuntu laptop, from `~/qnxwork`:

```sh
python3 pi4-instrument-cluster/scripts/qnx/socketcan-leakfix/patch_modscan.py socketcan/lib/can/nto/aarch64/dll.le/mods-can.so mods-can-leakfix.so
```

Copy the result to the Pi as `~/cluster/leakfix/mods-can.so`, next to a copy
of `devs-can-vcan.so`, and start the CAN stack from that folder:
`sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix`. QNX's original file
stays untouched. Both files here are changes to QNX's Apache-2.0 code; once
QNX publishes a fixed module, neither is needed.
