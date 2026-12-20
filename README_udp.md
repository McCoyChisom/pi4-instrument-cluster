# pi4-instrument-cluster

A Raspberry Pi 4 instrument-cluster prototype for the bench. An Embedded C
core reads stalk and switch inputs through a hardware abstraction layer and
consumes ECU data over SocketCAN. It publishes cluster-state CAN messages,
which a separate Qt/QML display process renders. A separate vsomeip service
provides diagnostics and configuration over SOME/IP.

> **Status: steps 1 to 3 of 4 are done.** The C core, CAN protocol, bench
> tools, the Qt/QML display, the vsomeip diagnostics/config service, their
> tests and CI are in place, and a Yocto image for the Pi 4 builds (see
> [docs/yocto-image.md](docs/yocto-image.md)). Bench validation on the Pi
> comes next (see [Roadmap](#roadmap)). The Yocto image has not been flashed.
> The core, tools and unit tests also build with the QNX 8.0 SDK for the Pi 4
> ([docs/qnx.md](docs/qnx.md)). On the Pi itself, so far only QNX's quick start
> image has booted, and the cluster has run under QNX: 106/106 unit tests pass,
> and since 2026-11-17 the 18/18 multi-process checks pass over real QNX
> SocketCAN on the virtual `vcan0`. That needed QNX's CAN module from
> socketcan commit `14933748` and one fix in the cluster for a read that waited
> when it shouldn't ([docs/qnx.md](docs/qnx.md#the-can-modules-non-blocking-read)).
> Before that, while QNX's CAN module couldn't load, the same checks ran over a
> simulated CAN bus on loopback UDP, which is still available. For the screen
> on QNX there is `cluster-display-lite`, the same display in plain C drawing
> into a QNX Screen window; on the Pi it passes its checks and shows the
> cluster on the Pi's HDMI screen, also with the whole bench running over the
> simulated bus and the mock stalk driving every lamp (2026-11-15).
> Nothing has run on physical CAN, on GPIO or on a dedicated cluster display
> panel yet (the display has run only on a TV over HDMI).

## Architecture

```
            (bench: ecu-sim)
  ECU  ──── 0x0C0 ECU_POWERTRAIN ───┐            ┌──► cluster-display (C++ / Qt 6 QML)
                                    ▼            │      speed, rpm, coolant, telltales,
                           ┌─────────────────┐   │      stale/lost-data handling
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
          SocketCAN: vcan0 for development and CI; can0 only after the adapter is confirmed
```

Design rules:

- **The core is pure C11 and OS-independent where it matters.** Debouncing,
  the state machine, RX supervision and TX scheduling take time and frames
  as arguments (`core/src/cluster_core.c`). The Linux-specific parts
  (SocketCAN, clocks, logging, `sd_notify`, the diagnostics socket) are in
  `core/src/can_socketcan.c`, `core/src/platform.c` and `core/src/diag_server.c`.
  `core/src/can_udp.c` is a simulated CAN bus over loopback UDP (`--can udp`),
  a stand-in for `vcan` where no virtual CAN driver works (it carried the
  cluster on QNX until QNX's CAN module loaded).
- **Display logic stays out of the core.** The display process links only
  `cluster_proto` (the codec, `core/src/can_codec.c`) and `cluster_canio`
  (the CAN transports) and gets all state from CAN. That means one shared
  protocol definition and no shared logic. The display does its own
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
| `core/src/` | Implementations. `input_mock.c` is the mock input backend; `diag.c` (request handling) and `diag_server.c` (socket) are the diagnostics interface. |
| `core/app/cluster_core_main.c` | `cluster-core` daemon: 5 ms loop, mock-input FIFO, link supervision, diagnostics socket, `sd_notify` |
| `tools/ecu_sim.c` | `ecu-sim`: sends ECU_POWERTRAIN, with fault injection |
| `tools/cluster_dump.c` | `cluster-dump`: decodes bus traffic into `key=value` lines |
| `tools/cluster_diag.c` | `cluster-diag`: sends one request to the core's diagnostics socket |
| `display/src/` | `cluster-display`: `ClusterModel` (view model, decodes frames via `cluster_proto`), `CanReader` (SocketCAN + `QSocketNotifier`, reconnects every 1 s), `main.cpp` (options, demo source, state log, screenshots) |
| `display/qml/` | `Main.qml` (1280×480 layout), `Gauge.qml`, `Telltale.qml`, `TurnArrow.qml` |
| `litedisplay/` | `cluster-display-lite`: the same display in plain C, without Qt, for QNX. `lite_model.c` (the Qt model's rules in C), `lite_render.c` (draws the 1280×480 screen into memory), `lite_screen_qnx.c` (QNX Screen window), `app/lite_main.c` (options, CAN, demo, state log, PPM snapshots). See [docs/qnx.md](docs/qnx.md#the-display-on-qnx-cluster-display-lite). |
| `display/tests/` | QtTest model tests, offscreen render test, screenshot pixel checks |
| `someip/src/` | `cluster-someip` (service), `cluster-someip-client` (test client), payload encoding, core-socket client |
| `someip/config/` | vsomeip JSON configuration for the service and the local client |
| `someip/tests/` | Payload unit tests, end-to-end service test |
| `tests/unit/` | Unit tests for the C core, written with GoogleTest/GoogleMock (C++20), plus an in-memory mock CAN transport (C) |
| `tests/integration/vcan_integration.sh` | Multi-process test over `vcan`: core, ECU simulator, diagnostics socket, and the display if it was built |
| `tests/integration/vcan_check_posix.sh` | The same checks in POSIX `sh`, for QNX (also run on Linux with `dash`); its display checks use `cluster-display-lite` without a window |
| `scripts/` | `setup-vcan.sh` (root) and `vcan-test-userns.sh` (no root); `qnx/can-stack.sh` and `qnx/run-bench.sh` for QNX on the Pi |
| `cmake/qnx-aarch64le.cmake` | CMake toolchain file for QNX SDP 8.0 on the Pi 4 |
| `docs/can-protocol.md` | CAN IDs, layouts, units, byte order, timing, error handling |
| `docs/someip-service.md` | SOME/IP service/instance/method/event IDs, payloads, return codes, vsomeip config, endpoints |
| `docs/yocto-image.md` | Yocto image: contents, services, logging, build, **flash and first-boot steps** |
| `docs/qnx.md` | QNX 8.0 on the Pi 4: licence, build, spare SD card, first boot, running the core, unit tests and the CAN checks (vcan, or the simulated UDP bus), and the display for QNX |
| `yocto/kas/` | kas build configuration (`pi4-cluster.yml`, all layers pinned), the restricted-network overlay, and `local.yml.example` for your SSH key |
| `yocto/meta-pi4-cluster/` | Yocto layer: `pi4-cluster` distro, `pi4-cluster-image`, the application recipe and systemd units, vsomeip 3.7.6, journald/vcan/sshd configuration, kernel CAN config |
| `.github/workflows/ci.yml` | CI: C builds (gcc/clang), sanitizers, cppcheck (C and C++), clang-tidy, display tests, SOME/IP tests, vcan integration with the display. In the copy on your PC it's at `ci/github-ci.yml`; see [Putting it on GitHub](#putting-it-on-github). |

## Build and test (Linux)

SocketCAN exists only on Linux. On Windows, use WSL2 for building and the
unit tests. WSL2's default kernel usually lacks `vcan`, so run the
integration test on the Pi, in CI or in another Linux machine or VM.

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

# The C core unit tests are one GoogleTest binary; run it directly to filter or repeat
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

`integration.vcan` and `integration.vcan_posix` report **Skipped** (exit 77) when no `vcan0` is
available. It never touches a physical interface, and the script refuses
any interface name that doesn't start with `vcan`. When the display was
built, the same test also starts `cluster-display` offscreen as a separate
process and checks its decoded state against the bus.

`integration.udpbus_posix` runs the same POSIX checks on the simulated CAN bus
over loopback UDP (`--can udp:29700`), so it needs neither `vcan` nor root and
always runs. That bus was the stand-in on QNX while QNX's CAN module couldn't
load; see [docs/qnx.md](docs/qnx.md#the-simulated-can-bus-over-udp). Any
program here also takes `--can udp`, for example on a machine without `vcan`.

## Run the bench on vcan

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
with `--fault-every N`.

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
| Qt | 6.4.2 (Ubuntu 24.04 packages) for development; 6.12.0 in the Yocto image | Minimum required: 6.4. Qt 6.12 is the current Qt LTS series. |
| Yocto Project | 6.0.4 "wrynose" (LTS) with meta-raspberrypi and meta-openembedded wrynose, meta-qt6 v6.12.0 | All commits pinned in `yocto/kas/pi4-cluster.yml`; see [docs/yocto-image.md](docs/yocto-image.md#selected-revisions) |
| Boost | 1.83 | vsomeip dependency |
| GoogleTest | 1.18.0 (release tarball, SHA-256 `6e3191c1…d37d8b5`) | Unit-test framework, downloaded by CMake at configure time and checked against the hash. Offline: set `FETCHCONTENT_SOURCE_DIR_GOOGLETEST` to an unpacked copy, or `-DCLUSTER_USE_SYSTEM_GTEST=ON` for an installed GoogleTest 1.14 or newer. Needs a C++20 compiler for the tests (GCC 10+, Clang 10+). |
| Build host | Ubuntu 24.04, gcc 13.3, clang 18.1, CMake 3.28 | Cloud build machine used for development |
| QNX | SDP 8.0 (free non-commercial licence, baseline 8.0 Build 141, QCC 12.2.0) with the Raspberry Pi 4 quick start image (8.0 Build 50, marked experimental by QNX) | Installed by you under your own licence on an Ubuntu 24.04 laptop. See [docs/qnx.md](docs/qnx.md). |
| QNX SocketCAN | github.com/qnx/socketcan, commit `14933748af251dc8bc256e90f537c53984cb2bd9` (2026-11-16; the earlier `9db62b47` lacked part of the module) | Apache-2.0, marked experimental by QNX. Prebuilt `mods-can.so`; the `vcan` driver is built from source. |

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
- `cluster-core`, `cluster-display` and the tools default to `vcan0`.
  Nothing sends on a physical CAN bus unless you pass the interface name
  explicitly, and that should only happen after the adapter, driver and
  bitrate are confirmed and the bench test is authorised. Never connect this
  prototype to a live vehicle bus.

## Verified results

Each row says where the check actually ran. **Real hardware:** only the
Raspberry Pi 4 under QNX (the rows marked "real hardware"). There the CAN bus
was either QNX SocketCAN's virtual `vcan0` or the simulated UDP bus, never a
physical CAN bus. Everything else used simulation: mock inputs, the ECU
simulator, `vcan` or the simulated UDP bus, and an offscreen Qt platform or
an in-memory picture instead of a screen.

| Check | Environment | Command | Result |
|---|---|---|---|
| Full build, gcc, `-Werror` (C core, tools, display, SOME/IP) | Cloud build host: Ubuntu 24.04, gcc 13.3, CMake 3.28, Qt 6.4.2, vsomeip 3.7.6 | `cmake --build build` | Pass |
| C core unit tests in GoogleTest (8 suites, 71 tests, incl. diagnostics) | same, GoogleTest 1.18.0 | `ctest -L unit` | 71/71 pass |
| GoogleTest port catches the same bugs as the old C harness: 8 deliberate bugs put into debounce, CRC, RX supervision, diagnostics, state machine, link, core scaling and mock input, one at a time; old and new suites run on each | same | scratch script, not in the repo | Same failing tests in old and new for all 8. 7 were caught; the 8th (dropping `-EAGAIN`) changes nothing on Linux, where it equals `-EWOULDBLOCK`, so neither suite fails. |
| C core unit tests, clang 18 build | same | `CC=clang CXX=clang++`, display/SOME/IP off | 71/71 pass |
| Display model tests (QtTest) | same | `unit.display_model` | 12/12 pass |
| Display offscreen render (static, stale and sweep rendered with no QML warnings, plus 12 pixel checks on the screenshots) | same, `QT_QPA_PLATFORM=offscreen` | `display.offscreen` | Pass. Screenshots also inspected by eye. |
| SOME/IP payload tests | same | `unit.someip_payload` | 45/45 pass |
| SOME/IP end-to-end (service + client + core over vsomeip local IPC; 15 checks: all 6 methods, bad value/key/payload, StatusChanged events, core down → `E_NOT_REACHABLE`, recovery) | same, no CAN (core link down) | `integration.someip` | 15/15 pass |
| Whole ctest suite in a gcc ASan + UBSan build | same | `-DCLUSTER_SANITIZE=ON`, `ctest` | 77 registered: 75 pass (71 of them the GoogleTest cases); `integration.vcan` and `integration.vcan_posix` skipped |
| Whole suite again after the QNX source changes: gcc, clang and ASan + UBSan builds, cppcheck, clang-tidy | same | `ctest` in each build; CI's cppcheck and clang-tidy commands | All pass, no findings (gcc and ASan: 75 pass; clang: 71 pass; the 2 vcan tests skipped) |
| Diagnostics socket after dropping `MSG_TRUNC`: raw SEQPACKET requests of 127, 128, 129, 200 and 5000 bytes to a running `cluster-core` | same, no CAN | scratch Python client | 127 → `ERR unknown_request`; 128 and longer → `ERR too_long`; the same connection keeps answering afterwards |
| QNX branch of the CAN code against QNX's real `<hw/socketcan.h>` (github.com/qnx/socketcan) | same, gcc syntax check with Linux headers standing in for QNX's | `gcc -fsyntax-only -D__QNX__ …` | Compiles. Checks names and types only. |
| QNX CMake path: toolchain file, `hw/socketcan.h` search, `_QNX_SOURCE`, `libsocket`, display/SOME/IP left out, one ctest entry for the unit tests | same, with a stand-in for `qcc` (host gcc) and an empty QNX sysroot | `cmake -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake …` | Configures and builds as intended, and gives a clear error without the SocketCAN checkout. Not a QNX build. |
| cppcheck 2.13 (C production code, and the C++ in `someip/src` and `display/src`) | same | see CI `static-analysis` | No findings |
| clang-tidy 18 (C, `.clang-tidy`) | same | `clang-tidy -p build core/src/*.c core/app/*.c tools/*.c` | No findings |
| vcan integration tests | Cloud build host | `ctest -L vcan` | **Skipped**: the kernel has no vcan module |
| C core unit tests in GoogleTest | Linux VM on the developer PC: Ubuntu 22.04, kernel 6.8.0, gcc/g++ 11.4 (GoogleTest 1.18.0 compiled by hand with `g++ -std=c++20`, no CMake) | `cluster-unit-tests`, then 3 more runs with `--gtest_shuffle` | 71/71 pass, all 4 runs. (The old C harness also passed 71/71 there before the port.) |
| vcan integration, 20 checks: core gauges, mode, diagnostics STATUS, stalk → blinking telltale, hazard, ECU loss, bad CRC/DLC/value rejection, diagnostics COUNTERS, recovery, link down/up, traffic resumes; then the **display process** shows speed/rpm/coolant, the blinking left lamp, hazard, `--` and ECU fault on ECU loss, recovery, and CAN link loss + reconnect | same VM, unprivileged user + network namespace. The display binary was built on the cloud host and run with a bundled Qt/glibc runtime (the VM has no Qt), offscreen, software Qt Quick renderer. | `CLUSTER_DISPLAY_BIN=… unshare -rn …vcan_integration.sh` | 20/20 pass, 3 runs in a row |
| C core and tools after the QNX source changes, gcc 11.4, all warnings as errors | same VM | `gcc -std=c11 -Wall -Wextra … -Werror`, by hand (no CMake there) | Pass |
| `vcan_check_posix.sh` (the copy for QNX), 14 checks: gauges, mode, diagnostics STATUS, blinking telltale, hazard, ECU loss ×2, bad CRC/DLC/value, diagnostics COUNTERS, recovery, link down/up, traffic resumes | same VM, `dash`, user + network namespace | `unshare -rn … dash vcan_check_posix.sh` | 14/14 pass, 3 runs; one run with a `sleep` that only takes whole seconds, as some shells' do |
| `vcan_integration.sh` (bash) with the same binaries | same VM | `unshare -rn …` | 14/14 pass; display checks skipped (not built there) |
| QNX build with the QNX SDK: vcan driver, core, tools, unit tests | Your Ubuntu 24.04 laptop, QNX SDP 8.0, QCC 12.2.0 | `make -C socketcan/boards/can-vcan`; `cmake … -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake`; `cmake --build build-qnx` | Pass, 42/42 with warnings as errors, after two fixes ([docs/qnx.md](docs/qnx.md#fixes-found-in-the-real-qnx-build)). `file` shows ARM aarch64 executables for QNX (`/usr/lib/ldqnx-64.so.2`). Built only, not run. |
| QNX: `cluster-unit-tests` on the Pi | Raspberry Pi 4 (8 GB), QNX 8.0.0 quick start image, real hardware | `./cluster-unit-tests` over SSH | Pass, 71/71 (8 suites, 9 ms) |
| QNX: `vcan_check_posix.sh` on the Pi, socketcan commit `9db62b47` | Raspberry Pi 4, QNX 8.0.0, virtual CAN (vcan0) | see [docs/qnx.md](docs/qnx.md) | **Not run**: that CAN module does not load into this image's io-sock (`unknown symbol: sockcan_protosw`), so vcan0 can't be created. Not a cluster code problem; see [docs/qnx.md](docs/qnx.md#the-can-module-and-the-images-io-sock). Solved by commit `14933748`, see the 2026-11-17 rows below. |
| Simulated CAN bus over loopback UDP (`--can udp`): unit tests | Cloud build machine; gcc 13.3, clang 18.1, gcc ASan + UBSan | `ctest` | 81/81 GoogleTest cases pass in each build (71 before, plus 10 for the UDP bus) |
| `vcan_check_posix.sh` on the simulated UDP bus | Cloud build machine, `dash` | `ctest -R udpbus` / `dash … udp:29700` | 12/12 pass, 3 runs; interface down/up skipped. Simulated bus, not SocketCAN. |
| QNX: unit tests (81) on the Pi, with the simulated-bus tests | Raspberry Pi 4 (8 GB), QNX 8.0.0, real hardware (2026-11-15) | `./cluster-unit-tests` over SSH | Pass, 81/81 (9 suites, 487 ms; some UDP tests wait on purpose) |
| QNX: `vcan_check_posix.sh` on the simulated UDP bus on the Pi | Raspberry Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root (2026-11-15) | `sh vcan_check_posix.sh . udp` | Pass, 12/12; interface down/up skipped (no interface). **Simulated CAN bus, not SocketCAN**; see [docs/qnx.md](docs/qnx.md#results). |
| `cluster-display-lite` (display for QNX, plain C): 25 unit tests (model rules, pixel checks), whole unit suite | Cloud build host: gcc 13.3, clang 18.1, gcc ASan + UBSan; also clang-tidy and cppcheck | `ctest` in each build | 106/106 pass in each build; no clang-tidy or cppcheck findings |
| `vcan_check_posix.sh` on the simulated UDP bus with `cluster-display-lite` headless | same, `dash` and `ctest` (`integration.udpbus_posix`) | `dash tests/integration/vcan_check_posix.sh build udp:29700` | 18/18 pass (12 bus + 6 display checks); down/up skipped. Simulated bus. |
| `cluster-display-lite` window code against a stand-in for QNX Screen (in memory) | same | scratch test, not in the repo | The window gets the same picture as the headless snapshot; full-screen size and red/blue swap work. Not QNX Screen. |
| QNX: unit tests (106) on the Pi, with the display tests | Raspberry Pi 4 (8 GB), QNX 8.0.0, real hardware (2026-11-15) | `./cluster-unit-tests` over SSH | Pass, 106/106 (13 suites, 761 ms) |
| QNX: `vcan_check_posix.sh` on the simulated UDP bus with `cluster-display-lite` headless | Raspberry Pi 4, QNX 8.0.0, real hardware, as `qnxuser` (2026-11-15) | `sh vcan_check_posix.sh . udp` | Pass, 18/18 (12 bus + 6 display checks); display 8.96 ms per frame on average, no window. **Simulated CAN bus, not SocketCAN.** |
| QNX: `cluster-display-lite` window on the Pi's screen | Raspberry Pi 4, QNX 8.0.0, real hardware, HDMI TV (2026-11-15) | `./cluster-display-lite --demo sweep` over SSH | Works: moving cluster on the TV, colours correct. Demo frames, no CAN bus. |
| QNX: whole bench (core, simulated ECU, display, decoder) on the Pi's screen | Raspberry Pi 4, QNX 8.0.0, real hardware, HDMI TV, as `qnxuser` (2026-11-15) | `CAN_IF=udp sh run-bench.sh`, stalk lines from a second SSH session ([docs/qnx.md](docs/qnx.md#working-the-stalks-while-the-bench-runs)) | Works, seen on the TV and filmed: gauges follow the ECU; indicators, hazard, LOW, HIGH, ECU DATA on ECU loss and CHECK ENGINE all shown, and all off again. Mock inputs, no GPIO. **Simulated CAN bus, not SocketCAN.** |
| QNX: CAN stack and `vcan0` with socketcan commit `14933748` | Raspberry Pi 4, QNX 8.0.0 (io-sock `8.0.5-r0`), real hardware (2026-11-17) | `sudo sh can-stack.sh start` | Works: `vcan0: flags=41<UP,RUNNING>`. 5 ECU frames then crossed `vcan0` 20 ms apart with valid checksums (`ecu-sim` to `cluster-dump`). |
| QNX: `vcan_check_posix.sh` before the `poll()` fix | same (2026-11-17) | `sh vcan_check_posix.sh .` | **Hangs**: QNX's CAN module waits inside a read on a non-blocking socket. Fixed in the cluster by asking with `poll()` first; see [docs/qnx.md](docs/qnx.md#the-can-modules-non-blocking-read). |
| Linux suites after the `poll()` fix | Cloud build host: gcc, clang, gcc ASan + UBSan | `ctest` in each build | All pass (gcc and ASan: 113 registered, clang: 109); the 2 vcan tests skipped (no vcan in the cloud kernel) |
| QNX: `vcan_check_posix.sh` over `vcan0` with `cluster-display-lite` headless | Raspberry Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root (2026-11-17) | `sh vcan_check_posix.sh ~/cluster` | Pass, 18/18 (12 bus + 6 display checks); display 9.14 ms per frame on average, no window; interface down/up skipped (needs root). **Real QNX SocketCAN on the virtual `vcan0`**, no CAN hardware. |
| GitHub Actions CI | — | `.github/workflows/ci.yml` | **Not run yet**: the repository isn't on GitHub. YAML parses. |
| SOME/IP between two machines (UDP + service discovery on a network) | — | — | **Not done**: only same-host local IPC was tested |
| Yocto image build (`pi4-cluster-image`, Yocto 6.0.4, Qt 6.12) | Cloud build host (x86-64, 4 cores) with `restricted-network.yml` | `kas build …` | Pass (final run: 5003 tasks, all succeeded); `wic.xz` 67 MiB. The cluster recipe compiled with no warnings. |
| Image contents: boot files, `config.txt`/`cmdline.txt`, enabled units, journald, vcan0, SSH drop-in, accounts | same, partitions read directly from the `.wic` (no execution) | see [docs/yocto-image.md](docs/yocto-image.md#what-is-verified-and-what-is-not) | As designed |
| Image binaries (ARM64): core start-up, display static demo rendered offscreen, SOME/IP `status` and `set` through the core | same, qemu-aarch64 user mode with the image's own libraries (not its kernel or systemd) | see docs/yocto-image.md | Pass |
| Raspberry Pi 4, physical CAN, GPIO inputs, physical display | — | — | **Not done**: the image has not been flashed or booted (needs hardware details and your go-ahead). Visual check on a real screen is still to do. |

## Roadmap

1. ✅ C core with mocks, CAN protocol, tests, CI
2. ✅ Qt/QML display (speed, RPM, telltales; offscreen render test) and the vsomeip diagnostics/config service, with service tests
3. ✅ Yocto layer and image for Raspberry Pi 4 (meta-raspberrypi + meta-qt6, systemd units, persistent journald logs), with flash and first-boot steps in [docs/yocto-image.md](docs/yocto-image.md). Nothing has been flashed.
4. Bench validation on the Pi: confirmed inputs and CAN adapter, the display on the real screen, SOME/IP over the bench network, with a record of what ran on real hardware and what was simulated

Also in progress: the C core unit tests now use GoogleTest, and the core, tools and unit tests are ported to QNX 8.0 for the Pi 4 ([docs/qnx.md](docs/qnx.md)). The QNX build passes and the unit tests pass on the Pi under QNX. QNX's CAN module doesn't load into the image's io-sock, so the cluster runs on QNX over a simulated CAN bus on loopback UDP until QNX fixes that ([docs/qnx.md](docs/qnx.md#the-simulated-can-bus-over-udp)). On the Pi, the 106 unit tests and the 18 multi-process checks (including the display) pass over that bus (2026-11-15). For the display on QNX, `cluster-display-lite` draws the same screen in plain C into a QNX Screen window, since Qt for QNX is commercial; on the Pi it passes its tests and checks and shows the cluster on the Pi's HDMI screen, also with the whole bench running and the mock stalk driving every lamp (2026-11-15). The SOME/IP service comes to QNX later.

## Hardware details still needed

These block the physical steps only:

- Pi 4 RAM size, current OS and SD card. The current OS stays untouched until you confirm otherwise.
- Display: HDMI, DSI or none, and its resolution (the layout is a fixed 1280×480 for now)
- Stalk/switch hardware: part numbers and signal levels, needed before any GPIO backend
- CAN interface: exact adapter or HAT model, driver, bitrate, and any other nodes or a DBC file
- For SSH login on the Pi: your SSH **public** key (`.pub`), built into the image. Never a private key or a password.
- Only if you want to rebuild the image yourself: a Linux build host or WSL2 with about 100 GB free (see [docs/yocto-image.md](docs/yocto-image.md#build-host))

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
git commit -m "Instrument-cluster core, CAN protocol, Qt/QML display, SOME/IP service, tests and CI"
git remote add origin git@github.com:<you>/pi4-instrument-cluster.git
git push -u origin main
```

CI runs on the first push. Two jobs depend on things not yet tried on
GitHub's runners: `vcan-integration` needs the runner kernel's `vcan` module,
and `someip` builds vsomeip from source on the first run (later runs use the
cache).
