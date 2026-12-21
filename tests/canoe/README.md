# CANoe test module for the cluster (CAPL)

**Status (December 2026): written, not yet compiled or run in CANoe.** The
parts that can be checked without CANoe have been checked against the
cluster's own C code (see [Checks without CANoe](#checks-without-canoe)). The
CAPL syntax, the CANoe API calls and the SIL Kit set-up below have not been
tried. Expect a first CANoe run to need small fixes.

| File | What it is |
|---|---|
| `ClusterTests.can` | The CAPL test module. It plays the ECU and checks `cluster-core`'s frames. |
| `cluster_bench.dbc` | The bench protocol as a DBC, for CANoe's Trace and Graphics windows. The test module doesn't need it. |
| `check_capl_helpers.sh`, `check_capl_helpers.c` | Compile the test module's helper functions as C and check them, and the test cases' expected results, against the cluster's codec and core logic. |
| `check_dbc.py` | Checks the DBC against the cluster's codec with `cantools`. |

## What the tests check

The test module sends `ECU_POWERTRAIN` (`0x0C0`) every 20 ms with a correct
alive counter and CRC, the way `ecu-sim` does, and changes or breaks it on
purpose. It reads `CLUSTER_GAUGES` (`0x310`) and `CLUSTER_TELLTALES`
(`0x311`) back from `cluster-core`. Everything follows
[docs/can-protocol.md](../../docs/can-protocol.md).

| Test | What happens | Pass when |
|---|---|---|
| **0.1** Bench | ECU stand-in starts | Gauges and telltales frames arrive within 2 s and show the ECU's values. If not, the other groups are skipped. |
| **1.1** Output frames | 3 s of normal traffic | Every gauges and telltales frame has DLC 8, a correct CRC, the alive counter +1 each time and no reserved bit set (about 150 and 30 frames) |
| **1.2** Cycle times | 3 s of normal traffic | Gauges average 18 to 22 ms with no gap over 60 ms; telltales average 90 to 110 ms with no gap over 200 ms |
| **2.1** Reference frame | 2500 rpm, 88.50 km/h, 90 °C | Gauges show 8850 / 2500 / 130 raw, status bits clear, mode RUN, lamps off |
| **2.2** Scaling and limits | 7 value sets: maximum, minimum and rpm rounding (2499.25 → 2499, 2499.5 → 2500, 2500.5 → 2501) | Gauges show the expected raw values within 300 ms |
| **2.3** Invalid values from the ECU | ECU sends 0xFFFF / 0xFFFF / 0xFF | Gauges carry the invalid values (never zero), no timeout, mode stays RUN |
| **2.4** MIL | ECU requests the MIL, then stops requesting it | MIL lamp on, then off |
| **3.1** ECU loss | ECU stops sending, with the MIL requested | Gauges invalid with `ecu_timeout` 90 to 205 ms after the last frame; ECU fault lamp on; mode DEGRADED; MIL lamp off |
| **3.2** ECU recovery | One frame, then a steady stream | Still invalid 60 ms after the single frame; valid again once frames keep coming; ECU fault lamp off; mode RUN |
| **4.1 to 4.8** Malformed frames | Two bad frames replace two good ones: wrong CRC, CRC made for ID `0x0C1`, DLC 7, reserved bit in byte 5, reserved nibble in byte 6, engine speed, vehicle speed or coolant out of range | `ecu_errors` set; the gauges keep the last good values (the bad frames carry 199.99 km/h, which must never appear); no timeout |
| **4.9** Error hold time | One bad frame | `ecu_errors` clears 980 to 1200 ms after it (the core holds it 1 s) |
| **5.1** Repeated counter | Two frames repeat the last counter (a frozen sender) | Same as 4.x: dropped, `ecu_errors` set |
| **5.2** Lost frames | Counter skips two values, with new values | New values shown, `ecu_errors` stays clear |
| **5.3** Counter jump | Counter jumps by 8, then back | Same as 4.x: dropped, `ecu_errors` set, then the stream is accepted again |
| **6.1** Left indicator (optional) | A tester sends `ignition=1` and `turn_left=1` to the core's mock-input FIFO | Blink period 666 ± 30 ms, lamp on 333 ± 30 ms. Off by default: set `kRunManualTests = 1` at the top of the module. |

The time limits are wider than the core's own timing because SIL Kit carries
the frames over the network. They are constants at the top of
`ClusterTests.can`.

### What it doesn't check, and why

- **Stalks and switches** (except the optional 6.1). `cluster-core` reads them
  from its input HAL (the mock-input FIFO on the bench), not from CAN.
  `tests/integration/vcan_check_posix.sh` covers them.
- **Link loss and bus-off.** A virtual bus has no bus-off, and taking `vcan0`
  down is done on the Linux side as root. `vcan_check_posix.sh` covers link
  loss.
- **Startup (INIT mode and the 500 ms grace).** That needs `cluster-core`
  restarted, which CANoe can't do.
- **The display.** Only the CAN frames are checked.
- **QNX on the Pi.** Vector's vcan adapter is Linux only, so CANoe tests the
  Linux build of the same C code, not the QNX build.

## Safety

This is a bench protocol, not a vehicle's, and `0x0C0` may be a real message
on a vehicle bus. Run the test module only on the virtual SIL Kit network
described here. Never assign its channel to a CAN interface connected to a
vehicle, and never let it transmit on a physical bus unless that bench test
has been approved. Don't run `ecu-sim` at the same time: the test module must
be the only ECU.

## How CANoe reaches the cluster

```
Windows PC                          Ubuntu laptop
CANoe (17 SP3 or newer)   <-->   SIL Kit registry (port 8501)
  test module                    sil-kit-adapter-vcan  <-->  vcan0  <-->  cluster-core
```

[Vector SIL Kit](https://github.com/vectorgrp/sil-kit) is Vector's open-source
library for joining simulations. Their
[SIL Kit Adapter for virtual CAN](https://github.com/vectorgrp/sil-kit-adapters-vcan)
(Linux only) forwards every frame between a Linux `vcan` interface and a SIL
Kit CAN network, in both directions. CANoe 17 SP3 or newer can join the same
SIL Kit network. Nothing leaves the virtual bus: there is no CAN hardware
anywhere in this set-up.

You need a CANoe licence for a version that supports SIL Kit. I haven't
checked which licence options include it.

## Set-up

The commands come from the adapter's README and this project's own scripts.
I haven't run the SIL Kit parts. Start things in this order: registry,
adapter, `cluster-core`, then CANoe.

### On the Ubuntu laptop

Each command goes in a terminal on the laptop, at the
`som@Chisom-HP-EliteBook-Folio-1040-G3` prompt. Where a command starts with
`sudo`, the password it asks for is your laptop login password.

**1. Build the cluster for Linux.** This is a second build next to
`build-qnx`, made with the laptop's own gcc. Skip it if you already have a
Linux build. If `cmake` complains that there is no C compiler, install one
first with `sudo apt install build-essential`.

```sh
cmake -S ~/qnxwork/pi4-instrument-cluster -B ~/qnxwork/pi4-instrument-cluster/build-linux -DCLUSTER_BUILD_TESTS=OFF
```

```sh
cmake --build ~/qnxwork/pi4-instrument-cluster/build-linux
```

**2. Create `vcan0`** (once per boot):

```sh
sudo sh ~/qnxwork/pi4-instrument-cluster/scripts/setup-vcan.sh vcan0
```

**3. Get SIL Kit.** Download the Ubuntu package (`SilKit-<version>-ubuntu-…`)
from the [SIL Kit releases page](https://github.com/vectorgrp/sil-kit/releases)
and unpack it into `~/silkit`. Then, in its own terminal, start the registry.
Replace the folder name with the one you unpacked:

```sh
~/silkit/SilKit-<version>-<ubuntu>/SilKit/bin/sil-kit-registry --listen-uri 'silkit://0.0.0.0:8501'
```

**4. Build the adapter** (once):

```sh
git clone --recurse-submodules https://github.com/vectorgrp/sil-kit-adapters-vcan.git ~/sil-kit-adapters-vcan
```

```sh
cmake -S ~/sil-kit-adapters-vcan -B ~/sil-kit-adapters-vcan/build -DSILKIT_PACKAGE_DIR=$HOME/silkit/SilKit-<version>-<ubuntu>/ -DCMAKE_BUILD_TYPE=Release
```

```sh
cmake --build ~/sil-kit-adapters-vcan/build --parallel
```

**5. Start the adapter** in a second terminal. It joins `vcan0` to the SIL
Kit network `CAN1`. The options are from the adapter's README; I chose the
values for this set-up.

```sh
~/sil-kit-adapters-vcan/bin/sil-kit-adapter-vcan --can-name vcan0 --network CAN1 --registry-uri silkit://localhost:8501
```

**6. Start `cluster-core`** in a third terminal. Don't start `ecu-sim`.

```sh
mkdir -p ~/cluster-canoe
```

```sh
~/qnxwork/pi4-instrument-cluster/build-linux/cluster-core --can vcan0 --mock-fifo ~/cluster-canoe/mock-input --diag-socket ~/cluster-canoe/core.sock -v
```

**7. Find the laptop's address** for CANoe (the first number printed):

```sh
hostname -I
```

If the laptop's firewall is on (`sudo ufw status` says `active`), CANoe must
be able to reach port 8501 on the laptop. SIL Kit participants also connect
to each other directly, so if CANoe joins but sees no frames, check the
firewall first.

### On the Windows PC (CANoe)

Menu names differ a little between CANoe versions.

1. Download the adapter repository as a zip from its GitHub page and unpack
   it. Vector's demo is in `SocketCAN/demos/`.
2. In `SocketCAN/demos/CANoe_SILKit_config.silkit.yaml`, set `RegistryUri` to
   `silkit://<laptop address>:8501`.
3. Open `SocketCAN/demos/CANoe/CANoe_vcan_configuration.cfg` in CANoe. It
   already joins the SIL Kit network `CAN1`. Save a copy under a new name,
   for example `ClusterBench.cfg`.
4. Turn off the demo's own traffic generator (its CAN IG panel), so the test
   module is the only node sending.
5. Add `cluster_bench.dbc` to the CAN network's databases, so the Trace
   window shows signal names.
6. In the Test Setup, add a CAPL test module, point it at `ClusterTests.can`
   and compile it. It must sit on the SIL Kit network `CAN1`, not on a
   hardware channel.
7. Start the measurement, then start the test module. The verdicts and
   measured values appear in its test report.

While it runs, `cluster-diag --socket ~/cluster-canoe/core.sock COUNTERS` on
the laptop shows the core's own count of rejected frames (`bad_crc`,
`bad_dlc`, `bad_value`, `repeated`, `sequence_errors`), which should rise
during groups 4 and 5.

### Optional test 6.1 (left indicator)

Set `kRunManualTests = 1` near the top of `ClusterTests.can` and compile.
When the test asks for it (it waits 30 s), send these on the laptop, one at
a time:

```sh
echo ignition=1 > ~/cluster-canoe/mock-input
```

```sh
echo turn_left=1 > ~/cluster-canoe/mock-input
```

When it asks again:

```sh
echo turn_left=0 > ~/cluster-canoe/mock-input
```

## Checks without CANoe

These run anywhere the cluster builds, and in `ctest -L canoe`:

```sh
sh tests/canoe/check_capl_helpers.sh
```

```sh
python3 tests/canoe/check_dbc.py
```

`check_capl_helpers.sh` copies the constants, the table of test 2.2 and the
block between the `PURE-HELPERS` markers out of `ClusterTests.can`, compiles
them as C with `-Werror`, and checks them against the cluster's codec and
core:

- the CRC check value, and the reference frame `0C0#1027922282020167`;
- the ECU frame encoder against the codec, for 200,000 random frames;
- the expected gauges rpm against the real core, for every engine speed;
- the gauges and telltales checks against the codec, for 400,000 random and
  damaged frames, and at every range limit;
- every faulty frame the module sends is rejected by the codec for the
  intended reason;
- a 1 ms time-step simulation of the ECU stand-in with the real core logic
  for groups 2 to 5, including the time limits.

On 2026-12-07 in the cloud build host this gave 901,668 checks, 0 failed,
with gcc and clang. The simulation measured 107 ms from the last ECU frame to
invalid gauges, 1007 ms of `ecu_errors` hold, and 27 ms to recover. Five
deliberate bugs put into the helpers and limits were all caught.
`check_dbc.py` gave 120,002 checks, 0 failed (cantools 45.3.1), and caught a
signal moved to the wrong byte.

What these don't show: whether CANoe compiles the CAPL, whether the CANoe
calls (`TestWaitForTimeout`, `TestStepPass`, `output`, `this.time` and so on)
behave as written, and the timing over SIL Kit. Only a run in CANoe shows
that.
