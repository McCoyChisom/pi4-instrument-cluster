# pi4-instrument-cluster

A Raspberry Pi 4 instrument-cluster prototype for the bench, built in November
2026. An Embedded C core reads stalk and switch inputs through a hardware
abstraction layer and consumes ECU data over SocketCAN. It sends the cluster's
state as CAN messages, which a separate display process draws. A separate
vsomeip service provides diagnostics and configuration over SOME/IP. The same
core runs on Linux and on QNX 8.0.

This is a personal bench project: a simulated CAN bus on real Pi hardware,
with mock inputs and a simulated ECU. No vehicle is involved.

## Status (2026-11-17)

**The cluster runs on a real Raspberry Pi 4 under QNX 8.0, over QNX's own
SocketCAN on the virtual CAN interface `vcan0`, and shows on a TV over HDMI.**

- **On the Pi under QNX:** the 106 unit tests pass. The multi-process checks
  (core, ECU simulator, bus decoder, diagnostics socket and display) pass on
  `vcan0`: 18 of 18 as a normal user, and 21 of 21 as root, which adds taking
  `vcan0` down and up. The whole bench ran on the TV for about 15¾ minutes
  and sent 97,990 frames on `vcan0`, with frames on time to the end.
- **QNX's CAN module needed help.** Getting there turned up three faults in
  QNX's SocketCAN module (commit `14933748`). The cluster works around two of
  them in its own code. The third, a leak that stopped every frame after about
  6½ minutes, is fixed in a patched copy of QNX's module until QNX publishes a
  fixed one. See [QNX: what had to change, and why](#qnx-what-had-to-change-and-why).
- **On Linux:** everything builds with gcc and clang with warnings as errors,
  and every test passes, also under ASan and UBSan. The integration test passes
  21 of 21 on a real Linux `vcan0` in a VM.
- **Displays:** the Qt/QML display runs on Linux (tested offscreen). On QNX the
  display is `cluster-display-lite`, the same screen written in plain C.
- **SOME/IP** has run on one Linux machine only, not yet on QNX or across a
  network.
- **Yocto:** an image for the Pi 4 builds, but it has not been flashed.
- **Not done yet:** nothing has run on physical CAN, on GPIO, on a dedicated
  cluster panel or in a vehicle. The CI workflow is written but has not run,
  because the repository isn't on GitHub yet.

### What is real and what is simulated

| Part | What was used | Real or simulated |
|---|---|---|
| Computer | Raspberry Pi 4 Model B, 8 GB, running the QNX 8.0.0 quick start image from a spare SD card | Real hardware |
| CAN bus | QNX SocketCAN's virtual `vcan0` on the Pi; Linux `vcan0` in a VM; a simulated CAN bus over loopback UDP | Virtual or simulated: no CAN controller, transceiver or wire |
| ECU | `ecu-sim`, which sends the powertrain frame | Simulated |
| Stalks and switches | Mock inputs: text lines written into a named pipe | Simulated, no GPIO |
| Screen | `cluster-display-lite` in a QNX Screen window on a TV over HDMI | Real screen, but a TV, not a cluster panel |
| SOME/IP | Service and client on the same Linux machine | Same machine only |
| Yocto image | Built in the cloud; its files were inspected | Not flashed or booted |
| CI | GitHub Actions workflow | Written, not run |

## How the project got here

All in November 2026.

1. **C core, CAN protocol and bench tools**, with unit tests, an integration
   test over `vcan`, and a CI workflow.
2. **Qt/QML display and the vsomeip diagnostics service**, with their own tests.
3. **Yocto image for the Pi 4**, built in the cloud and checked file by file.
   Not flashed.
4. **Unit tests moved to GoogleTest.** Eight deliberate bugs were planted one
   at a time to check that the new tests catch the same ones as the old C
   harness.
5. **2026-11-13: port to QNX 8.0.** The first build with the QNX SDK needed two
   small fixes ([below](#build-fixes)).
6. **2026-11-14: first boot of QNX on the Pi**, from a spare SD card, so the
   Pi's original card stays untouched. The unit tests passed on the Pi.
   QNX's CAN module would not load, so a simulated CAN bus over loopback UDP
   was added to keep going.
7. **2026-11-15: a display for QNX.** `cluster-display-lite` draws the same
   cluster screen in plain C. The whole bench ran on the TV over the simulated
   bus, with every stalk command and lamp shown, and was filmed.
8. **2026-11-16: help from QNX.** John Hanam at QNX responded to a LinkedIn
   post about the project and took the bug write-up by email. Larry Milne at
   QNX, who develops QNX's SocketCAN, found that a source file had not been
   published and pushed it (commit `14933748`).
9. **2026-11-17: real QNX SocketCAN on `vcan0`.** With that commit `vcan0` came
   up on the Pi. Two faults in the module were worked around in the cluster
   (18/18, then 21/21). A third, a memory leak, stopped the TV bench after
   about 6½ minutes. It was found, patched in QNX's prebuilt module, and the
   bench then ran for about 15¾ minutes until stopped.

## Architecture

```
            (bench: ecu-sim)
  ECU  ──── 0x0C0 ECU_POWERTRAIN ───┐            ┌──► cluster-display (Qt 6 QML, Linux) or
                                    ▼            │    cluster-display-lite (C, QNX): speed, rpm,
                           ┌─────────────────┐   │    coolant, telltales, stale/lost-data handling
  stalks / switches ──HAL──►  cluster-core   ├───┤ 0x310 CLUSTER_GAUGES    (20 ms)
  (mock now; GPIO only     │  Embedded C11   │   │ 0x311 CLUSTER_TELLTALES (100 ms + on change)
   after hardware is       │  debounce,      │   │
   confirmed)              │  state machine, │   └──► cluster-dump (bench decoder)
                           │  RX/TX supervision
                           └────────┬────────┘
                                    │ UNIX SOCK_SEQPACKET /run/cluster/core.sock
                                    │ (diagnostics + config only, text requests)
                     cluster-diag ──┤
                                    │
                           ┌────────▼────────┐
                           │ cluster-someip  │◄──── SOME/IP clients: service 0x6100,
                           │ C++ / vsomeip   │      methods + StatusChanged event
                           └─────────────────┘      (UDP 30510, SD 224.244.224.245:30490)
   SocketCAN: vcan0 for development and tests (Linux, or QNX SocketCAN on QNX);
   can0 only after the adapter is confirmed
```

Design rules:

- **The core is pure C11 and OS-independent where it matters.** Debouncing,
  the state machine, RX supervision and TX scheduling take time and frames
  as arguments (`core/src/cluster_core.c`). The OS-specific parts
  (SocketCAN, clocks, logging, `sd_notify`, the diagnostics socket) are in
  `core/src/can_socketcan.c`, `core/src/platform.c` and `core/src/diag_server.c`.
  `core/src/can_udp.c` is a simulated CAN bus over loopback UDP (`--can udp`),
  a stand-in for `vcan` where no virtual CAN driver works. It carried the
  cluster on QNX until QNX's CAN module loaded.
- **Display logic stays out of the core.** Both displays get all their state
  from CAN, through the shared codec (`core/src/can_codec.c`). That means one
  protocol definition and no shared logic. Each display does its own
  supervision: gauges go to `--` after 100 ms without a valid frame,
  telltales after 300 ms, a frozen alive counter counts as lost data, and a
  "CLUSTER DATA LOST" banner appears when both are stale.
- **SOME/IP is separate from the CAN data path.** vsomeip is C++, so it runs
  in its own process. It talks to the core only through the core's local
  diagnostics socket, so cluster data never goes through SOME/IP, the core
  has no C++ dependency, and the core and display keep running if
  `cluster-someip` stops.

## Repository layout

| Path | Contents |
|---|---|
| `core/include/cluster/` | Public headers: codec, input HAL, debouncer, state machine, RX monitor, transport, core, diagnostics; `sock_compat.h` hides the socket differences between Linux and QNX |
| `core/src/` | Implementations. `can_socketcan.c` is the SocketCAN transport (Linux and QNX), `can_udp.c` the simulated UDP bus, `input_mock.c` the mock input backend, `diag.c` (request handling) and `diag_server.c` (socket) the diagnostics interface. |
| `core/app/cluster_core_main.c` | `cluster-core` daemon: 5 ms loop, mock-input FIFO, link supervision, diagnostics socket, `sd_notify` |
| `tools/ecu_sim.c` | `ecu-sim`: sends ECU_POWERTRAIN, with fault injection |
| `tools/cluster_dump.c` | `cluster-dump`: decodes bus traffic into `key=value` lines |
| `tools/cluster_diag.c` | `cluster-diag`: sends one request to the core's diagnostics socket |
| `display/src/` | `cluster-display` (Qt): `ClusterModel` (view model, decodes frames via `cluster_proto`), `CanReader` (SocketCAN + `QSocketNotifier`, reconnects every 1 s), `main.cpp` (options, demo source, state log, screenshots) |
| `display/qml/` | `Main.qml` (1280×480 layout), `Gauge.qml`, `Telltale.qml`, `TurnArrow.qml` |
| `display/tests/` | QtTest model tests, offscreen render test, screenshot pixel checks |
| `litedisplay/` | `cluster-display-lite`: the same display in plain C, without Qt, for QNX. `lite_model.c` (the Qt model's rules in C), `lite_render.c` (draws the 1280×480 screen into memory), `lite_screen_qnx.c` (QNX Screen window), `app/lite_main.c` (options, CAN, demo, state log, PPM snapshots) |
| `someip/src/` | `cluster-someip` (service), `cluster-someip-client` (test client), payload encoding, core-socket client |
| `someip/config/` | vsomeip JSON configuration for the service and the local client |
| `someip/tests/` | Payload unit tests, end-to-end service test |
| `tests/unit/` | Unit tests for the C core, the UDP bus and `cluster-display-lite`, written with GoogleTest/GoogleMock (C++20), plus an in-memory mock CAN transport (C) |
| `tests/integration/vcan_integration.sh` | Multi-process test over `vcan` (bash): core, ECU simulator, diagnostics socket, and the Qt display if it was built |
| `tests/integration/vcan_check_posix.sh` | The same checks in POSIX `sh`, for QNX (also run on Linux with `dash`), on `vcan0` or the UDP bus; its display checks use `cluster-display-lite` without a window |
| `tests/canoe/` | CANoe CAPL test module (`ClusterTests.can`), a DBC of the bench protocol, and checks of both against the C code. Written, not yet run in CANoe; see [tests/canoe/README.md](tests/canoe/README.md) |
| `scripts/` | `setup-vcan.sh` (root) and `vcan-test-userns.sh` (no root) for Linux |
| `scripts/qnx/` | For QNX on the Pi: `can-stack.sh` (CAN stack and `vcan0`), `run-bench.sh` (the whole bench), and `socketcan-leakfix/` (the fix for QNX's leaking CAN module: binary patcher, source patch, README) |
| `cmake/qnx-aarch64le.cmake` | CMake toolchain file for QNX SDP 8.0 on the Pi 4 |
| `docs/can-protocol.md` | CAN IDs, layouts, units, byte order, timing, error handling |
| `docs/someip-service.md` | SOME/IP service/instance/method/event IDs, payloads, return codes, vsomeip config, endpoints |
| `docs/yocto-image.md` | Yocto image: contents, services, logging, build, **flash and first-boot steps** |
| `docs/qnx.md` | QNX 8.0 on the Pi 4, step by step: licence and SDK, build, spare SD card and first boot, copying to the Pi, the checks and the bench on `vcan0` or the UDP bus, the stalk commands, the display, every QNX fix with its evidence, and all QNX results |
| `yocto/kas/` | kas build configuration (`pi4-cluster.yml`, all layers pinned), the restricted-network overlay, and `local.yml.example` for your SSH key |
| `yocto/meta-pi4-cluster/` | Yocto layer: `pi4-cluster` distro, `pi4-cluster-image`, the application recipe and systemd units, vsomeip 3.7.6, journald/vcan/sshd configuration, kernel CAN config |
| `.github/workflows/ci.yml` | CI: C builds (gcc/clang), sanitizers, cppcheck (C and C++), clang-tidy, display tests, SOME/IP tests, vcan integration with the display. In the copy on your PC it's at `ci/github-ci.yml`; see [Putting it on GitHub](#putting-it-on-github). |

## Build and test (Linux)

SocketCAN exists only on Linux (and, through QNX's own module, on QNX). On
Windows, use WSL2 for building and the unit tests. WSL2's default kernel
usually lacks `vcan`, so run the integration test on the Pi, in CI or in
another Linux machine or VM.

### Dependencies

```sh
# C core and tools (Debian/Ubuntu/Raspberry Pi OS)
sudo apt-get install -y cmake ninja-build gcc g++ can-utils

# Qt/QML display (Ubuntu 24.04 ships Qt 6.4.2)
sudo apt-get install -y qt6-base-dev qt6-base-dev-tools qt6-declarative-dev libgl-dev \
    qml6-module-qtquick qml6-module-qtquick-window qml6-module-qtquick-shapes \
    qml6-module-qtquick-layouts qml6-module-qtqml-workerscript qml6-module-qttest

# vsomeip 3.7.6 from source (needs Boost >= 1.75)
sudo apt-get install -y libboost-system-dev libboost-thread-dev libboost-filesystem-dev git
git clone --depth 1 --branch 3.7.6 https://github.com/COVESA/vsomeip.git
git -C vsomeip rev-parse HEAD     # expect 4187431d2815bd351845a09d01aa85b2a3163cab
cmake -S vsomeip -B vsomeip/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_INSTALL_PREFIX=/opt/vsomeip -DENABLE_SIGNAL_HANDLING=1 -DBUILD_TESTS=OFF
cmake --build vsomeip/build && sudo cmake --install vsomeip/build
```

### Build and run the tests

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=/opt/vsomeip
cmake --build build
export LD_LIBRARY_PATH=/opt/vsomeip/lib                   # vsomeip loads its plugins at runtime
ctest --test-dir build --output-on-failure                # everything that can run here

ctest --test-dir build -L unit       # C core (GoogleTest), display-model and SOME/IP payload unit tests
ctest --test-dir build -L display    # display model + offscreen render (QT_QPA_PLATFORM=offscreen)
ctest --test-dir build -L someip     # payload tests + end-to-end SOME/IP service test

# The C unit tests are one GoogleTest binary; run it directly to filter or repeat
./build/cluster-unit-tests --gtest_filter='Debounce.*:RxMonitor.*'
./build/cluster-unit-tests --gtest_repeat=100 --gtest_shuffle --gtest_brief=1

# vcan integration test (ctest also runs the POSIX-sh copy used on QNX), either:
sudo scripts/setup-vcan.sh vcan0 && sudo tests/integration/vcan_integration.sh "$PWD/build" vcan0
# or without root (unprivileged user namespaces):
scripts/vcan-test-userns.sh build
```

CMake options:

| Option | Default | Meaning |
|---|---|---|
| `CLUSTER_BUILD_DISPLAY` | `AUTO` | `ON` requires Qt 6.4+, `AUTO` builds the display if Qt is found, `OFF` skips it |
| `CLUSTER_BUILD_SOMEIP` | `AUTO` | Same for vsomeip3 3.4+ (pass `-DCMAKE_PREFIX_PATH=/opt/vsomeip`) |
| `CLUSTER_SANITIZE` | `OFF` | ASan + UBSan (use gcc) |
| `CLUSTER_WERROR` | `ON` | Warnings are errors |
| `CLUSTER_BUILD_TESTS` | `ON` | Unit and integration tests. The unit tests download GoogleTest 1.18.0 at configure time. |
| `CLUSTER_USE_SYSTEM_GTEST` | `OFF` | Use an installed GoogleTest (1.14+) instead of downloading one |
| `CLUSTER_QNX_SOCKETCAN_DIR` | empty | QNX builds only: checkout of github.com/qnx/socketcan, for `<hw/socketcan.h>` (see [docs/qnx.md](docs/qnx.md)) |

`integration.vcan` and `integration.vcan_posix` report **Skipped** (exit 77)
when no `vcan0` is available. They never touch a physical interface, and the
scripts refuse any interface name that doesn't start with `vcan`. When the
display was built, the same test also starts `cluster-display` offscreen as a
separate process and checks its decoded state against the bus.

`integration.udpbus_posix` runs the same POSIX checks on the simulated CAN bus
over loopback UDP (`--can udp:29700`), so it needs neither `vcan` nor root and
always runs. Any program here also takes `--can udp`, for example on a machine
without `vcan`.

## Run the bench on vcan (Linux)

```sh
sudo scripts/setup-vcan.sh vcan0
./build/cluster-core --can vcan0 --mock-fifo /tmp/cluster-input --diag-socket /tmp/core.sock &
./build/ecu-sim --can vcan0 --sweep &          # fake ECU: 0-200 km/h, 800-6800 rpm
./build/display/cluster-display --can vcan0    # the cluster window (add --fullscreen on the Pi)
./build/cluster-dump --can vcan0               # or watch decoded output in a terminal

# Drive the mock stalks (one command per line):
echo "ignition=1"   > /tmp/cluster-input
echo "lights=1"     > /tmp/cluster-input
echo "turn_left=1"  > /tmp/cluster-input
echo "press hazard" > /tmp/cluster-input   # momentary 100 ms press, toggles hazard
echo "reset"        > /tmp/cluster-input

# Diagnostics without SOME/IP:
./build/cluster-diag --socket /tmp/core.sock STATUS
./build/cluster-diag --socket /tmp/core.sock SET debounce_ms=30
```

Inputs: `turn_left`, `turn_right`, `high_beam`, `flash_pass`, `hazard`,
`lights`, `ignition`. Commands: `<name>=0|1`, `press <name>`, `reset`.

`ecu-sim` fault injection: `--fault bad-crc|bad-dlc|repeat-counter|skip-counter|bad-value`
with `--fault-every N`. `--mil` asks for the CHECK ENGINE lamp.

`cluster-display` without CAN: `--demo sweep|static|stale` feeds it locally
encoded frames. `--state-log` prints the decoded state on every change, and
`--screenshot FILE --screenshot-after-ms N` renders and exits (used by the
offscreen test).

### SOME/IP service

```sh
export LD_LIBRARY_PATH=/opt/vsomeip/lib
VSOMEIP_CONFIGURATION=someip/config/vsomeip-cluster.json \
    ./build/someip/cluster-someip --core-socket /tmp/core.sock &
export VSOMEIP_CONFIGURATION=someip/config/vsomeip-client.json
./build/someip/cluster-someip-client status
./build/someip/cluster-someip-client counters
./build/someip/cluster-someip-client set debounce_ms 30
./build/someip/cluster-someip-client subscribe 5000      # StatusChanged events for 5 s
```

The shipped configuration binds to `127.0.0.1`, so the service is reachable
only on the same machine. To reach it from another host, change `unicast` in
`vsomeip-cluster.json` to the Pi's address on the bench network and allow UDP
30490 and 30510 (see [docs/someip-service.md](docs/someip-service.md)).
`SetConfig` changes debounce times and the log level only; nothing reachable
over SOME/IP can send CAN frames or change the CAN interface.

## Test it from CANoe (written, not run yet)

[tests/canoe/ClusterTests.can](tests/canoe/ClusterTests.can) is a CAPL test
module for Vector CANoe, written in December 2026. It plays the ECU on
`ECU_POWERTRAIN` and checks `cluster-core`'s gauges and telltales frames in
22 test cases: end-to-end protection and cycle times of the cluster's own
frames, scaling and range limits, ECU loss and recovery, eight kinds of
malformed ECU frame, alive-counter faults, and an optional blink-timing test
with a tester. CANoe reaches `vcan0` on a Linux machine through Vector SIL Kit
and Vector's open-source vcan adapter, so no CAN hardware is involved.

It has not been compiled or run in CANoe yet. What can be checked without
CANoe is checked by `ctest -L canoe`: the module's helper functions are
compiled as C and compared with the codec and the core, and a time-step
simulation with the real core logic confirms the expected results and time
limits. Set-up and the full test list are in
[tests/canoe/README.md](tests/canoe/README.md).

## Run it on QNX on the Pi

The first-time setup is in [docs/qnx.md](docs/qnx.md), sections 1 to 4: the
free non-commercial QNX licence and SDK, the first build, writing QNX's image
to a **spare** SD card, changing the default passwords, adding your SSH key,
and the first copy to the Pi. It also sets up `~/cluster/leakfix`, the folder
with the patched CAN module
([docs/qnx.md](docs/qnx.md#the-can-modules-loopback-leak)).

This section is the everyday path after that. Two machines are involved: the
Ubuntu laptop with the QNX SDK, and the Pi (`qnxpi.local`, user `qnxuser`),
which you reach from the laptop over SSH. The programs live in `~/cluster` on
the Pi. Run one command at a time.

### 1. Build and copy (laptop terminal)

These run at the laptop's own prompt, not on the Pi.

```sh
source ~/qnx800/qnxsdp-env.sh
```

This tells the terminal window where the QNX compiler is. It lasts only for
that window, so run it again in each new one.

```sh
cd ~/qnxwork/pi4-instrument-cluster
```

```sh
cmake --build build-qnx
```

This compiles only what changed since the last build.

```sh
scp build-qnx/cluster-core build-qnx/ecu-sim build-qnx/cluster-dump build-qnx/cluster-diag build-qnx/cluster-unit-tests build-qnx/cluster-display-lite scripts/qnx/can-stack.sh scripts/qnx/run-bench.sh tests/integration/vcan_check_posix.sh qnxuser@qnxpi.local:cluster/
```

This copies the programs and scripts to `~/cluster` on the Pi. Your SSH key
logs you in. If Ubuntu shows a pop-up to unlock the key, it wants the key's
passphrase, not your Ubuntu password.

### 2. Start the CAN stack (on the Pi, once per boot)

```sh
ssh qnxuser@qnxpi.local
```

The prompt changes to `[qnxuser@qnxpi ~]$`. The commands from here on run on
the Pi.

```sh
sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix
```

This starts a second network stack under `/can` with the patched CAN module
and creates `vcan0`. The Pi's normal network and your SSH session are not
touched. It ends with `vcan0: flags=41<UP,RUNNING>` and `ready`. On this QNX
image `sudo` doesn't ask for a password. Skip this step if the CAN stack is
already running since the last boot (`sh ~/cluster/can-stack.sh status`
shows it).

### 3. Run the checks (on the Pi)

```sh
cd ~/cluster
```

```sh
./cluster-unit-tests
```

Expect `[  PASSED  ] 106 tests.`

```sh
sh ~/cluster/vcan_check_posix.sh ~/cluster
```

This runs the core, the ECU simulator, the decoder and the display without a
window, and checks 18 things on `vcan0`. Put `sudo` in front to add the
interface down/up checks (21 in all).

### 4. Run the bench on the TV (on the Pi)

Plug the TV into the Pi before the Pi starts: the Pi only sets up HDMI while
it boots.

```sh
sh ~/cluster/run-bench.sh
```

This starts the core, the ECU simulator, the display on the TV and the
decoder, and switches the ignition on after 1 second. Leave this window alone:
Ctrl-C here stops the whole bench.

To work the stalks, open a **second** laptop terminal and log in to the Pi
there:

```sh
ssh qnxuser@qnxpi.local
```

Check that the prompt reads `[qnxuser@qnxpi ~]$`, then send one line at a
time and watch the TV:

```sh
echo turn_left=1 > ~/cluster-run/mock-input
```

| Line | What the TV shows |
|---|---|
| `turn_left=1` / `turn_left=0` (and `turn_right`) | The arrow blinks, timed by the core, or stops. Needs the ignition on. |
| `press hazard` | Both arrows blink. Press again to switch it off. Works with the ignition off. |
| `lights=1` / `lights=0` | Green LOW |
| `high_beam=1` / `high_beam=0` | Blue HIGH, with the ignition and the lights on |
| `flash_pass=1` / `flash_pass=0` | Blue HIGH, also with the lights off |
| `ignition=0` / `ignition=1` | IGNITION OFF or ON |
| `reset` | Every stalk and switch off, the ignition too (not the hazard) |

Two lamps come from the ECU instead of a switch. In the second window:

```sh
slay ecu-sim
```

This stops the simulated ECU, as if it lost power: ECU DATA turns red, speed
and rpm show `--` and the core goes to DEGRADED.

```sh
SOCK=/can ~/cluster/ecu-sim --can vcan0 --sweep --mil
```

This starts an ECU that asks for the CHECK ENGINE lamp. The gauges come back
and the amber lamp lights. Ctrl-C stops it.

To stop the bench: Ctrl-C in the second window first, then Ctrl-C in the
first. `exit` in each window goes back to the laptop.

To look at the CAN stack during or after a run, `SOCK=/can netstat -m` shows
its packet memory (with the patched module it stays small however long the
bench runs), and `SOCK=/can netstat -in` counts the frames sent on `vcan0`.
Any program started by hand on `vcan0` needs `SOCK=/can` in front; the two
scripts set it themselves.

Without the CAN stack, the simulated UDP bus still works:
`sh ~/cluster/vcan_check_posix.sh ~/cluster udp` and
`CAN_IF=udp sh ~/cluster/run-bench.sh`. On that bus, start the ECU by hand
with `~/cluster/ecu-sim --can udp --sweep --mil` (no `SOCK=/can`).

## QNX: what had to change, and why

Every change below says what the code does, why QNX objected, what the fix
does, and whether anything behaves differently. The full story, with the
commands and evidence, is in [docs/qnx.md](docs/qnx.md).

### Build fixes

**1. `TIMER_ABSTIME` in `core/src/platform.c`.**
The main loop wakes at a fixed rhythm. To avoid drift it asks the OS to sleep
*until* an exact time rather than *for* a length of time, using the flag
`TIMER_ABSTIME`, which `clock_nanosleep()` takes as a signed `int`. On Linux
that flag is 1. On QNX it is the top bit, `0x80000000`, written as an unsigned
number, so storing it in an `int` turns it negative. gcc warned that the value
changes, and since warnings are errors here, the build stopped. The fix is a
cast, `(int)TIMER_ABSTIME`, which says the conversion is intended. Nothing
changes at run time: QNX gets exactly the bits its own headers define, and on
Linux 1 stays 1.

**2. GoogleTest's regular expressions, `cmake/qnx-aarch64le.cmake`.**
The unit-test program failed to link with "undefined reference to `regcomp`".
GoogleTest uses the POSIX regular-expression functions, which Linux keeps in
its C library and QNX keeps in a separate library, `libregex`. GoogleTest's
build already links it on QNX, but only when CMake knows the QNX version, and
the toolchain file didn't say. The fix is one line,
`set(CMAKE_SYSTEM_VERSION 8.0.0)`. Only the test program changes; the cluster
programs don't use regular expressions.

### Source differences between Linux and QNX

**3. CAN headers and structures, `core/src/can_socketcan.c`.**
QNX's SocketCAN keeps the Linux API but not every detail of it. On QNX the
code includes `<hw/socketcan.h>` instead of `<linux/can*.h>`, reads the
interface number from `ifr_ifru.ifru_index` (QNX's `struct ifreq` has no
`ifr_ifindex`), and leaves the extra `sa_len` field at the start of QNX's
`struct sockaddr_can` at 0, as QNX's own samples do. Same behaviour on both.

**4. Socket flags, `core/include/cluster/sock_compat.h`.**
Linux lets a program ask for a non-blocking, close-on-exec socket in the same
call that creates it (`SOCK_NONBLOCK`, `SOCK_CLOEXEC` in `socket()` and
`accept4()`). Not every C library has that, so `cl_socket()` and
`cl_accept()` fall back to setting the same flags with `fcntl()` right after.
The sockets end up the same either way.

**5. Oversize diagnostics requests, `core/src/diag_server.c`.**
The diagnostics server used `MSG_TRUNC`, a Linux-specific flag, to spot a
request longer than its 128-byte limit. It now reads into a buffer one byte
larger than the limit instead, so an oversize request still shows up and is
still answered with `ERR too_long`. Checked with requests of 127 to 5000
bytes; the connection keeps working afterwards.

### Things this QNX setup doesn't have

**6. No Qt, so a second display: `litedisplay/`.**
Qt for QNX is a commercial product, and the free community build needs a
Linux machine with about 32 GB of memory. So `cluster-display-lite` draws the
same 1280×480 screen in plain C into a QNX Screen window, using only the C
library, the maths library and Screen. It follows the same rules as the Qt
display (same frames, same timeouts, `--` for missing values, never a made-up
zero) and makes no cluster decisions of its own. On the Pi it needs about
9 to 13 ms per frame, well inside the 33 ms it has at 30 frames a second.

**7. A CAN module that wouldn't load (2026-11-14 to 2026-11-16).**
QNX ships its CAN module, `mods-can.so`, prebuilt. The version then published
expected a symbol, `sockcan_protosw`, that neither the Pi's image nor the SDK
provided, so the module didn't load and `vcan0` couldn't be created. That was
not a cluster problem, so a **simulated CAN bus over loopback UDP**
(`core/src/can_udp.c`, `--can udp`) was added to keep going: it carries the
same frames between the cluster programs on one machine, the way `vcan0`
does, and never leaves the machine. Results on it are always recorded as
"simulated CAN bus", apart from SocketCAN results. On 2026-11-16 QNX's
developer found that one source file had not been published and pushed it
(commit `14933748`); its new prebuilt module loads into the image as it is.
The UDP bus stays available.

### Faults in QNX's CAN module (commit `14933748`)

**8. A read that should return at once waits instead.**
Every cluster program opens its CAN socket as *non-blocking*: "if no frame is
waiting, return at once and say so". The programs rely on that to empty the
socket and get back to their timers. QNX's module waited for the next frame
anyway (`sockcan_soreceive()` waits before checking whether the socket is
non-blocking), so the programs stalled and the checks hung. The fix, in
`sc_recv()` in `can_socketcan.c`: ask with `poll()` and a timeout of 0 first,
and read only when a frame or an error is waiting. An error is fetched with
`SO_ERROR`, just as a read would have reported it. On Linux nothing changes
apart from one extra system call per read; on QNX the stall is gone.

**9. Programs aren't told when `vcan0` goes down.**
On Linux, when a CAN interface goes down, the next read or write on a socket
bound to it fails with "Network is down" (`ENETDOWN`), and the cluster has
always listened for that error. QNX's module checks the interface only when
a program first connects, so the cluster never noticed (19 of 21 checks). The
fix, in `can_socketcan.c`: ask the system for the interface's flags
(`SIOCGIFFLAGS`) at most every 100 ms while reading, and once when
connecting. If the "up" flag is gone, report "Network is down", the same
error Linux gives, so the rest of the cluster handles it as before: link
down, a new connection attempt every second, link up again. If a system can't
answer that question, the check switches itself off. On Linux it changes
nothing in practice (both paths report the same thing); on QNX all 21 checks
pass.

**10. A memory leak that stopped every frame after about 6½ minutes.**
When a program sends a frame, QNX's module makes a "loopback" copy so the
other programs on `vcan0` receive it; on `vcan0` that copy is the only way a
frame reaches anyone. The module hands each receiver its own copy but never
frees the loopback copy itself (`sockcan_input()` in `lib/can/sockcan.c`).
Each lost copy holds a 16 KB buffer. At the bench's ~110 frames a second the
stack's 43,349 buffers ran out after about 6½ minutes (717 MB held), and
every send then waited forever: the TV showed "CLUSTER DATA LOST" while every
program was still running. A second bug in the same place, a test the wrong
way round, logged "Unable to copy loopback frame" and counted an output error
for every frame that was copied fine. The cluster can't work around this in
its own code: switching loopback off would mean nobody on `vcan0` receives
anything. The fix is two lines in the module: free the copy after delivering
it, and turn the test round (`scripts/qnx/socketcan-leakfix/sockcan-loopback-leak.patch`).
Because QNX's module can't yet be built from source, the same fix was made
directly in the prebuilt file: `patch_modscan.py` changes six instruction
words and refuses any file other than QNX's original (sha256 `f6fa7c03…5257d6`).
The result, `mods-can-leakfix.so` (sha256 `4459172a…9c1f`), lives in its own
folder on the Pi, so QNX's original stays untouched. With it the bench ran
about 15¾ minutes, 97,990 frames, 0 output errors, and the stack held only 4
of its 16 KB buffers at the end. Once QNX publishes a fixed module, the
patched copy is no longer needed.

### On the Pi itself

- **No battery-backed clock.** After each start the Pi's date is wrong, which
  breaks `apk update` (but nothing in the cluster). From the laptop,
  `ssh qnxuser@qnxpi.local "sudo date -s @$(date +%s); date"` sets the Pi's
  clock from the laptop's.
- **HDMI is set up only at boot.** If the TV says "no signal" while the Pi is
  running, connect the TV and restart the Pi.

## State machine (inputs → telltales)

| Rule | Behaviour |
|---|---|
| Debounce | 20 ms stable for stalks and switches, 50 ms for ignition (5 ms sampling, counter-based, glitches are rejected in both directions). Adjustable at runtime: `debounce_ms` 5–200, `ignition_debounce_ms` 5–500, both in 5 ms steps. |
| Turn signals | Need ignition. Left and right together sets `input_fault` and shows no indicator. |
| Hazard | Toggles on each press (rising edge) and works with ignition off. Overrides turn signals with both lamps in phase. |
| Blinker | 1.5 Hz at 50 % duty. The lamp is lit as soon as a blink source starts or changes. The core sends the lamp state; the display does not blink on its own. |
| High beam | Lights on, high-beam stalk and ignition on, or flash-to-pass held (which works on its own) |
| Low beam | Follows the light switch |
| MIL | From ECU data, only while that data is valid |
| Modes | INIT (startup grace) → RUN. DEGRADED on ECU timeout or an input fault. FAULT while the CAN link is down. |

## Interface definitions

- **CAN:** [docs/can-protocol.md](docs/can-protocol.md) covers identifiers,
  payload layouts, units, little-endian byte order, CRC-8/alive-counter
  protection, timing and error handling.
- **SOME/IP:** [docs/someip-service.md](docs/someip-service.md) covers
  service `0x6100` instance `0x0001` (v1.0), methods `0x0001`–`0x0011`
  (GetVersion, GetStatus, GetCounters, ResetCounters, GetConfig, SetConfig),
  event `0x8001` StatusChanged in eventgroup `0x0001`, big-endian payload
  layouts, return codes, the vsomeip configuration and endpoints.
- **Core diagnostics socket** (internal, between `cluster-someip` /
  `cluster-diag` and `cluster-core`): text requests on a local
  `SOCK_SEQPACKET` socket, documented in the same SOME/IP document.

## Selected versions

| Component | Version | Notes |
|---|---|---|
| vsomeip | 3.7.6, commit `4187431d2815bd351845a09d01aa85b2a3163cab` | Built from source. 3.8.0 had been out for only 9 days, so the previous release was chosen. CI checks the commit hash. |
| Qt | 6.4.2 (Ubuntu 24.04 packages) for development; 6.12.0 in the Yocto image | Minimum required: 6.4. Qt 6.12 is the current Qt LTS series. Not used on QNX. |
| Yocto Project | 6.0.4 "wrynose" (LTS) with meta-raspberrypi and meta-openembedded wrynose, meta-qt6 v6.12.0 | All commits pinned in `yocto/kas/pi4-cluster.yml`; see [docs/yocto-image.md](docs/yocto-image.md#selected-revisions) |
| Boost | 1.83 | vsomeip dependency |
| GoogleTest | 1.18.0 (release tarball, SHA-256 `6e3191c1…d37d8b5`) | Unit-test framework, downloaded by CMake at configure time and checked against the hash. Offline: set `FETCHCONTENT_SOURCE_DIR_GOOGLETEST` to an unpacked copy, or `-DCLUSTER_USE_SYSTEM_GTEST=ON` for an installed GoogleTest 1.14 or newer. Needs a C++20 compiler for the tests (GCC 10+, Clang 10+). Builds and runs unchanged on QNX 8.0. |
| Build host | Ubuntu 24.04, gcc 13.3, clang 18.1, CMake 3.28 | Cloud build machine used for development |
| QNX | SDP 8.0 (free non-commercial licence, baseline 8.0 Build 141, QCC 12.2.0) with the Raspberry Pi 4 quick start image (8.0 Build 50, marked experimental by QNX; QNX 8.0.0, io-sock `8.0.5-r0`) | Installed by you under your own licence on an Ubuntu 24.04 laptop. See [docs/qnx.md](docs/qnx.md). |
| QNX SocketCAN | github.com/qnx/socketcan, commit `14933748af251dc8bc256e90f537c53984cb2bd9` (2026-11-16; the earlier `9db62b47` lacked part of the module) | Apache-2.0, marked experimental by QNX. Prebuilt `mods-can.so` (sha256 `f6fa7c03…5257d6`); the `vcan` driver is built from source. For runs longer than a few minutes, a copy of the prebuilt module with the leak fix applied to its machine code (`mods-can-leakfix.so`, sha256 `4459172a…9c1f`); see [docs/qnx.md](docs/qnx.md#the-can-modules-loopback-leak). |

## Wiring assumptions and electrical safety

**No physical inputs are supported yet, and there is no pin map. That is on
purpose.**

- Raspberry Pi GPIO uses 3.3 V logic and is not 5 V tolerant. Never connect
  5 V, 12 V or unknown vehicle stalk signals directly to GPIO.
- A GPIO backend will be added only once the actual stalk/switch part and
  its signal levels are known, and a protected interface matched to those
  signals is chosen (for example an optocoupler or automotive input-protection
  stage). This repository will not guess a resistor divider or a pinout for
  vehicle wiring.
- Until then, the input HAL uses the mock backend (`--input mock`). Asking
  for any other backend makes the program exit with an error.
- `cluster-core`, the displays and the tools default to `vcan0`. Nothing sends
  on a physical CAN bus unless you pass the interface name explicitly, and
  that should only happen after the adapter, driver and bitrate are confirmed
  and the bench test is authorised. Never connect this prototype to a live
  vehicle bus.
- QNX runs from a spare SD card. The Pi's original card and OS are not
  touched.

## Verified results

Each row says where the check actually ran. **Real hardware** means the
Raspberry Pi 4 under QNX. There the CAN bus was either QNX SocketCAN's virtual
`vcan0` or the simulated UDP bus, never a physical CAN bus. Everything else
used simulation: mock inputs, the ECU simulator, `vcan` or the simulated UDP
bus, and an offscreen Qt platform or an in-memory picture instead of a screen.

### On the Raspberry Pi 4 under QNX (real hardware)

| Check | Environment | Command | Result |
|---|---|---|---|
| QNX quick start image on a spare SD card | Pi 4, real hardware, HDMI TV, Ethernet (2026-11-14) | Image written to the spare card, then first boot | Boots. QNX 8.0.0, 4 × Cortex-A72 at 1500 MHz, 8128 MB RAM. Default passwords changed, SSH key login works. |
| `cluster-unit-tests` | Pi 4 (8 GB), QNX 8.0.0, real hardware | `./cluster-unit-tests` over SSH | Pass, 71/71 (2026-11-14); 81/81 with the UDP bus tests and 106/106 with the display tests (2026-11-15) |
| CAN stack with socketcan commit `9db62b47` | Pi 4, QNX 8.0.0 (2026-11-14) | `sudo sh can-stack.sh start` | **Fails, not our code**: QNX's prebuilt `mods-can.so` doesn't load (`unknown symbol: sockcan_protosw`), so `vcan0` can't be created. Solved by commit `14933748`, below. |
| `vcan_check_posix.sh` on the simulated UDP bus, with `cluster-display-lite` headless | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` (2026-11-15) | `sh vcan_check_posix.sh . udp` | Pass, 12/12 bus checks, then 18/18 with the 6 display checks; display 8.96 ms per frame on average, no window. **Simulated CAN bus, not SocketCAN.** |
| `cluster-display-lite` window on the Pi's screen | Pi 4, QNX 8.0.0, real hardware, HDMI TV (2026-11-15) | `./cluster-display-lite --demo sweep` | Works: moving cluster on the TV, colours correct. Demo frames, no CAN bus. |
| Whole bench (core, simulated ECU, display, decoder) on the TV | Pi 4, QNX 8.0.0, real hardware, HDMI TV, as `qnxuser` (2026-11-15) | `CAN_IF=udp sh run-bench.sh`, stalk lines from a second SSH session | Works, seen on the TV and filmed: gauges follow the ECU; indicators, hazard, LOW, HIGH, ECU DATA on ECU loss and CHECK ENGINE all shown, and all off again. Mock inputs, no GPIO. **Simulated CAN bus, not SocketCAN.** |
| CAN stack and `vcan0` with socketcan commit `14933748` | Pi 4, QNX 8.0.0 (io-sock `8.0.5-r0`), real hardware (2026-11-17) | `sudo sh can-stack.sh start` | Works: `vcan0: flags=41<UP,RUNNING>`. 5 ECU frames then crossed `vcan0` 20 ms apart with valid checksums (`ecu-sim` to `cluster-dump`). |
| `vcan_check_posix.sh` before the `poll()` fix | same (2026-11-17) | `sh vcan_check_posix.sh .` | **Hangs**: QNX's CAN module waits inside a read on a non-blocking socket ([fix 8](#faults-in-qnxs-can-module-commit-14933748)). |
| `vcan_check_posix.sh` over `vcan0` with `cluster-display-lite` headless | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root (2026-11-17) | `sh vcan_check_posix.sh ~/cluster` | Pass, 18/18 (12 bus + 6 display checks); display 9.14 ms per frame on average, no window; interface down/up skipped (needs root). **Real QNX SocketCAN on the virtual `vcan0`**, no CAN hardware. |
| The same as root, adding interface down/up, before the interface check | Pi 4, QNX 8.0.0, real hardware (2026-11-17) | `sudo sh vcan_check_posix.sh ~/cluster` | **19/21**: the 2 link down/up checks fail, because QNX's CAN module doesn't tell open sockets that `vcan0` went down ([fix 9](#faults-in-qnxs-can-module-commit-14933748)). |
| The same as root, with the interface check | Pi 4, QNX 8.0.0, real hardware (2026-11-17) | `sudo sh vcan_check_posix.sh ~/cluster` | Pass, 21/21: the 18 above plus interface down/up (core link down then up, traffic resumes, display shows the link loss and reconnects); display 8.60 ms per frame on average. **Real QNX SocketCAN on the virtual `vcan0`**, no CAN hardware. |
| Whole bench over `vcan0` with QNX's original `mods-can.so` | Pi 4, QNX 8.0.0, real hardware, HDMI TV, as `qnxuser` (2026-11-17) | `sh ~/cluster/run-bench.sh`, stalk lines from a second SSH session | **Stops after about 6½ minutes, not our code**: QNX's module never frees the loopback copy of each frame sent; the CAN stack runs out of buffers (717 MB held) and every send waits ([fix 10](#faults-in-qnxs-can-module-commit-14933748)). |
| The same bench with the patched module (`mods-can-leakfix.so`) | same (2026-11-17) | `sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix`, then `sh ~/cluster/run-bench.sh` | Works for about 15¾ minutes until stopped: stalk commands worked, frames on time to the end, 97,990 frames sent on `vcan0` (more than twice the 43,349 that filled the stack before), 0 output errors, CAN stack buffers stayed low (4 of the 16 KB buffers in use at the end); display drew 21,157 frames, 12.73 ms on average in its window. **Real QNX SocketCAN on the virtual `vcan0`**, patched QNX module, no CAN hardware. |

### QNX build (Ubuntu laptop with the QNX SDK)

| Check | Environment | Command | Result |
|---|---|---|---|
| QNX build: vcan driver, core, tools, unit tests | Ubuntu 24.04 laptop, QNX SDP 8.0, QCC 12.2.0 (2026-11-13) | `make -C socketcan/boards/can-vcan`; `cmake … -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake`; `cmake --build build-qnx` | Pass, 42/42 with warnings as errors, after [fixes 1 and 2](#build-fixes). `file` shows ARM aarch64 executables for QNX. |
| QNX builds after each later change (UDP bus, `cluster-display-lite`, `poll()` fix, interface check) | same | `cmake --build build-qnx` | Builds; the programs were copied to the Pi and run (results above) |
| Patched CAN module | Cloud build host; the downloaded file's sha256 checked again on the laptop | `python3 …/patch_modscan.py …/mods-can.so mods-can-leakfix.so` | Produces sha256 `4459172a…9c1f` from QNX's original; refuses any other input file. The source patch applies cleanly to commit `14933748` (`git apply --check`). |

### Linux (cloud build host and the PC's Linux VM)

| Check | Environment | Command | Result |
|---|---|---|---|
| Full build, gcc, `-Werror` (C core, tools, display, SOME/IP) | Cloud build host: Ubuntu 24.04, gcc 13.3, CMake 3.28, Qt 6.4.2, vsomeip 3.7.6 | `cmake --build build` | Pass |
| GoogleTest port catches the same bugs as the old C harness: 8 deliberate bugs put into debounce, CRC, RX supervision, diagnostics, state machine, link, core scaling and mock input, one at a time | same | scratch script, not in the repo | Same failing tests in old and new for all 8. 7 were caught; the 8th (dropping `-EAGAIN`) changes nothing on Linux, where it equals `-EWOULDBLOCK`, so neither suite fails. |
| Whole test suite today: gcc, clang, and gcc with ASan + UBSan | same | `ctest` in each build | All pass (gcc and ASan: 113 registered; clang: 109). 106 GoogleTest cases in each. The 2 vcan tests skip there (no `vcan` in the cloud kernel). |
| cppcheck 2.13 (C, and the C++ in `someip/src` and `display/src`) and clang-tidy 18 (C) | same | see CI `static-analysis` | No findings |
| Display model tests (QtTest) | same | `unit.display_model` | 12/12 pass |
| Qt display offscreen render (static, stale and sweep, no QML warnings, plus 12 pixel checks on the screenshots) | same, `QT_QPA_PLATFORM=offscreen` | `display.offscreen` | Pass. Screenshots also inspected by eye. |
| SOME/IP payload tests | same | `unit.someip_payload` | 45/45 pass |
| SOME/IP end-to-end (service + client + core over vsomeip local IPC; 15 checks: all 6 methods, bad value/key/payload, StatusChanged events, core down → `E_NOT_REACHABLE`, recovery) | same, no CAN (core link down) | `integration.someip` | 15/15 pass |
| Diagnostics socket without `MSG_TRUNC`: raw requests of 127, 128, 129, 200 and 5000 bytes to a running `cluster-core` | same, no CAN | scratch Python client | 127 → `ERR unknown_request`; 128 and longer → `ERR too_long`; the same connection keeps answering afterwards |
| QNX branch of the CAN code against QNX's real `<hw/socketcan.h>` | same, gcc syntax check with Linux headers standing in for QNX's | `gcc -fsyntax-only -D__QNX__ …` | Compiles. Checks names and types only. |
| `vcan_check_posix.sh` on the simulated UDP bus, with `cluster-display-lite` headless | same, `dash` and `ctest` (`integration.udpbus_posix`) | `dash tests/integration/vcan_check_posix.sh build udp:29700` | 18/18 pass (12 bus + 6 display checks); down/up skipped. Simulated bus. |
| `cluster-display-lite` window code against a stand-in for QNX Screen (in memory) | same | scratch test, not in the repo | The window gets the same picture as the headless snapshot; full-screen size and red/blue swap work. Not QNX Screen. |
| C core unit tests in GoogleTest | Linux VM on the developer PC: Ubuntu 22.04, kernel 6.8.0, gcc/g++ 11.4 (GoogleTest 1.18.0 compiled by hand) | `cluster-unit-tests`, then 3 more runs with `--gtest_shuffle` | 71/71 pass, all 4 runs |
| vcan integration with the Qt display, 20 checks: core gauges, mode, diagnostics, blinking telltale, hazard, ECU loss, bad CRC/DLC/value rejection, recovery, link down/up; then the display shows the values, the blinking lamp, hazard, `--` on ECU loss, recovery, and CAN link loss + reconnect | same VM, unprivileged user + network namespace; display built on the cloud host and run offscreen with a bundled Qt runtime | `CLUSTER_DISPLAY_BIN=… unshare -rn …vcan_integration.sh` | 20/20 pass, 3 runs in a row |
| `vcan_check_posix.sh` with the interface check, real Linux `vcan0` | same VM (gcc 11.4, `-Werror`), user + network namespace, `dash` (2026-11-17) | `unshare -rn … dash vcan_check_posix.sh … vcan0` | 21/21 pass, 3 runs |
| vcan integration tests | Cloud build host | `ctest -L vcan` | **Skipped**: the cloud kernel has no vcan module |
| CANoe CAPL test module: helper functions compiled as C and checked against the codec and core; time-step simulation of test groups 2 to 5 with the real core logic (2026-12-07) | Cloud build host, gcc 13.3 and clang, `-Werror` | `ctest -L canoe` (`tests/canoe/check_capl_helpers.sh`) | 901,668 checks pass. Five deliberate bugs in the helpers and limits were all caught. Not CANoe: the CAPL itself has not been compiled. |
| `tests/canoe/cluster_bench.dbc` against the codec | same, cantools 45.3.1 | `ctest -L canoe` (`tests/canoe/check_dbc.py`) | 120,002 checks pass |

### Yocto image

| Check | Environment | Command | Result |
|---|---|---|---|
| Image build (`pi4-cluster-image`, Yocto 6.0.4, Qt 6.12) | Cloud build host (x86-64, 4 cores) with `restricted-network.yml` | `kas build …` | Pass (final run: 5003 tasks, all succeeded); `wic.xz` 67 MiB. The cluster recipe compiled with no warnings. |
| Image contents: boot files, `config.txt`/`cmdline.txt`, enabled units, journald, vcan0, SSH drop-in, accounts | same, partitions read directly from the `.wic` (no execution) | see [docs/yocto-image.md](docs/yocto-image.md#what-is-verified-and-what-is-not) | As designed |
| Image binaries (ARM64): core start-up, display static demo rendered offscreen, SOME/IP `status` and `set` through the core | same, qemu-aarch64 user mode with the image's own libraries (not its kernel or systemd) | see docs/yocto-image.md | Pass |

### Not done yet

| Check | Status |
|---|---|
| GitHub Actions CI | **Not run**: the repository isn't on GitHub yet. The YAML parses. |
| SOME/IP between two machines, and on QNX | **Not done**: only same-host local IPC on Linux was tested |
| Physical CAN, GPIO inputs, a dedicated cluster panel | **Not done**: needs the hardware details below |
| Yocto image on the Pi | **Not done**: not flashed or booted (needs your go-ahead and the exact target card) |
| Bench runs longer than about 16 minutes | **Not done**: the longest run so far is about 15¾ minutes |
| CAPL test module in CANoe | **Not run**: needs CANoe 17 SP3 or newer with SIL Kit, and the SIL Kit registry and vcan adapter on the laptop |

## Roadmap

1. ✅ C core with mocks, CAN protocol, tests, CI (written, not run)
2. ✅ Qt/QML display (speed, RPM, telltales; offscreen render test) and the vsomeip diagnostics/config service, with service tests
3. ✅ Yocto layer and image for Raspberry Pi 4 (meta-raspberrypi + meta-qt6, systemd units, persistent journald logs), with flash and first-boot steps in [docs/yocto-image.md](docs/yocto-image.md). Nothing has been flashed.
4. **Bench validation on the Pi, partly done.** Done under QNX: unit tests, the
   multi-process checks and the whole bench on a TV over QNX SocketCAN's
   virtual `vcan0`, with mock inputs and a simulated ECU. Still to do: a
   confirmed CAN adapter, real inputs, a dedicated display and SOME/IP over the
   bench network, with a record of what ran on real hardware and what was
   simulated.

Next, in no fixed order:

- Swap the patched `mods-can.so` for QNX's own once QNX publishes a fixed
  module, and run the bench again with it.
- Longer bench runs over `vcan0` (an hour or more) to show the CAN stack's
  memory stays flat.
- Give `ecu-sim` a receive-nothing CAN filter. It only sends, so the frames
  the stack offers it are dropped (`Idrop` in `netstat -in`). That is harmless,
  but a filter would keep the count at 0.
- The SOME/IP service on QNX (qnx-ports has vsomeip 3.4/3.5; this project uses 3.7.6).
- Put the repository on GitHub and let CI run.
- The hardware steps below, once the parts are known.

## Hardware details still needed

These block the physical steps only:

- **Known now:** Raspberry Pi 4 Model B with 8 GB RAM. QNX 8.0 runs from a
  spare SD card; the original card stays untouched until you confirm
  otherwise. A TV on HDMI shows the cluster.
- Display panel: HDMI, DSI or none, and its resolution (the layout is a fixed
  1280×480 for now; on the TV it runs in a window or scaled to 1920×720)
- Stalk/switch hardware: part numbers and signal levels, needed before any GPIO backend
- CAN interface: exact adapter or HAT model, driver, bitrate, and any other
  nodes or a DBC file. QNX's SocketCAN has drivers for MCP2515 and MCP251xFD
  HATs, so one of those would also work under QNX.
- For the Yocto image only: your SSH **public** key (`.pub`), built into the
  image. Never a private key or a password.
- Only if you want to rebuild the Yocto image yourself: a Linux build host or
  WSL2 with about 100 GB free (see [docs/yocto-image.md](docs/yocto-image.md#build-host))

## Acknowledgements

- **John Hanam** and **Larry Milne** at QNX. John picked up the CAN module
  problem from a LinkedIn post about this project, and Larry, who develops
  QNX's SocketCAN, published the missing source file (socketcan commit
  `14933748`) that made real QNX SocketCAN on `vcan0` possible here.
- QNX's SocketCAN ([github.com/qnx/socketcan](https://github.com/qnx/socketcan),
  Apache-2.0), COVESA vsomeip, Qt, GoogleTest and the Yocto Project, which
  this project builds on.
- Built with Claude Code as a pair programmer. The author set the
  requirements and safety rules, installed the toolchains, brought up the
  Pi, and ran and checked every result on the hardware.

## Putting it on GitHub

The file-copy tool couldn't write into `.github/`, so on your PC the CI
workflow is at `ci/github-ci.yml`. Move it into place before the first
commit, otherwise GitHub won't run it. In PowerShell:

```powershell
cd pi4-instrument-cluster
New-Item -ItemType Directory -Force .github\workflows | Out-Null
Move-Item -Force ci\github-ci.yml .github\workflows\ci.yml
Remove-Item ci
```

Then:

```sh
git init -b main
git add .
git commit -m "Instrument-cluster core, CAN protocol, Qt/QML display, SOME/IP service, QNX port, tests and CI"
git remote add origin git@github.com:<you>/pi4-instrument-cluster.git
git push -u origin main
```

CI runs on the first push. Two jobs depend on things not yet tried on
GitHub's runners: `vcan-integration` needs the runner kernel's `vcan` module,
and `someip` builds vsomeip from source on the first run (later runs use the
cache).
