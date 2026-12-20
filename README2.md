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
> comes next (see [Roadmap](#roadmap)). Nothing has been flashed, and nothing
> has run on the Raspberry Pi, on physical CAN, on GPIO or on a physical
> display yet.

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
- **Display logic stays out of the core.** The display process links only
  `cluster_proto` (the codec, `core/src/can_codec.c`) and `cluster_canio`
  (the SocketCAN wrapper) and gets all state from CAN. That means one shared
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
| `core/include/cluster/` | Public headers: codec, input HAL, debouncer, state machine, RX monitor, transport, core, diagnostics |
| `core/src/` | Implementations. `input_mock.c` is the mock input backend; `diag.c` (request handling) and `diag_server.c` (socket) are the diagnostics interface. |
| `core/app/cluster_core_main.c` | `cluster-core` daemon: 5 ms loop, mock-input FIFO, link supervision, diagnostics socket, `sd_notify` |
| `tools/ecu_sim.c` | `ecu-sim`: sends ECU_POWERTRAIN, with fault injection |
| `tools/cluster_dump.c` | `cluster-dump`: decodes bus traffic into `key=value` lines |
| `tools/cluster_diag.c` | `cluster-diag`: sends one request to the core's diagnostics socket |
| `display/src/` | `cluster-display`: `ClusterModel` (view model, decodes frames via `cluster_proto`), `CanReader` (SocketCAN + `QSocketNotifier`, reconnects every 1 s), `main.cpp` (options, demo source, state log, screenshots) |
| `display/qml/` | `Main.qml` (1280×480 layout), `Gauge.qml`, `Telltale.qml`, `TurnArrow.qml` |
| `display/tests/` | QtTest model tests, offscreen render test, screenshot pixel checks |
| `someip/src/` | `cluster-someip` (service), `cluster-someip-client` (test client), payload encoding, core-socket client |
| `someip/config/` | vsomeip JSON configuration for the service and the local client |
| `someip/tests/` | Payload unit tests, end-to-end service test |
| `tests/unit/` | Dependency-free C unit tests plus an in-memory mock CAN transport |
| `tests/integration/vcan_integration.sh` | Multi-process test over `vcan`: core, ECU simulator, diagnostics socket, and the display if it was built |
| `scripts/` | `setup-vcan.sh` (root) and `vcan-test-userns.sh` (no root) |
| `docs/can-protocol.md` | CAN IDs, layouts, units, byte order, timing, error handling |
| `docs/someip-service.md` | SOME/IP service/instance/method/event IDs, payloads, return codes, vsomeip config, endpoints |
| `docs/yocto-image.md` | Yocto image: contents, services, logging, build, **flash and first-boot steps** |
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

ctest --test-dir build -L unit       # C, display-model and SOME/IP payload unit tests
ctest --test-dir build -L display    # display model + offscreen render (QT_QPA_PLATFORM=offscreen)
ctest --test-dir build -L someip     # payload tests + end-to-end SOME/IP service test

# vcan integration test, either:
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
| `CLUSTER_BUILD_TESTS` | `ON` | Unit and integration tests |

`integration.vcan` reports **Skipped** (exit 77) when no `vcan0` is
available. It never touches a physical interface, and the script refuses
any interface name that doesn't start with `vcan`. When the display was
built, the same test also starts `cluster-display` offscreen as a separate
process and checks its decoded state against the bus.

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
| Build host | Ubuntu 24.04, gcc 13.3, clang 18.1, CMake 3.28 | Cloud build machine used for development |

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

Each row says where the check actually ran. **Real hardware:** none so far.
Everything below used simulation: mock inputs, the ECU simulator, `vcan`,
and an offscreen Qt platform instead of a screen.

| Check | Environment | Command | Result |
|---|---|---|---|
| Full build, gcc, `-Werror` (C core, tools, display, SOME/IP) | Cloud build host: Ubuntu 24.04, gcc 13.3, CMake 3.28, Qt 6.4.2, vsomeip 3.7.6 | `cmake --build build` | Pass |
| C unit tests (8 suites, 71 tests, incl. diagnostics) | same | `ctest -L unit` | 71/71 pass |
| C unit tests, clang 18 build | same | `CC=clang`, display/SOME/IP off | 71/71 pass |
| Display model tests (QtTest) | same | `unit.display_model` | 12/12 pass |
| Display offscreen render (static, stale and sweep rendered with no QML warnings, plus 12 pixel checks on the screenshots) | same, `QT_QPA_PLATFORM=offscreen` | `display.offscreen` | Pass. Screenshots also inspected by eye. |
| SOME/IP payload tests | same | `unit.someip_payload` | 45/45 pass |
| SOME/IP end-to-end (service + client + core over vsomeip local IPC; 15 checks: all 6 methods, bad value/key/payload, StatusChanged events, core down → `E_NOT_REACHABLE`, recovery) | same, no CAN (core link down) | `integration.someip` | 15/15 pass |
| Whole ctest suite in a gcc ASan + UBSan build | same | `-DCLUSTER_SANITIZE=ON`, `ctest` | 12 run, 12 pass; `integration.vcan` skipped |
| cppcheck 2.13 (C production code, and the C++ in `someip/src` and `display/src`) | same | see CI `static-analysis` | No findings |
| clang-tidy 18 (C, `.clang-tidy`) | same | `clang-tidy -p build core/src/*.c core/app/*.c tools/*.c` | No findings |
| vcan integration test | Cloud build host | `ctest -L vcan` | **Skipped**: the kernel has no vcan module |
| C unit tests | Linux VM on the developer PC: Ubuntu 22.04, kernel 6.8.0, gcc 11.4 (built with plain `gcc`, no CMake) | test binaries | 71/71 pass |
| vcan integration, 20 checks: core gauges, mode, diagnostics STATUS, stalk → blinking telltale, hazard, ECU loss, bad CRC/DLC/value rejection, diagnostics COUNTERS, recovery, link down/up, traffic resumes; then the **display process** shows speed/rpm/coolant, the blinking left lamp, hazard, `--` and ECU fault on ECU loss, recovery, and CAN link loss + reconnect | same VM, unprivileged user + network namespace. The display binary was built on the cloud host and run with a bundled Qt/glibc runtime (the VM has no Qt), offscreen, software Qt Quick renderer. | `CLUSTER_DISPLAY_BIN=… unshare -rn …vcan_integration.sh` | 20/20 pass, 3 runs in a row |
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
