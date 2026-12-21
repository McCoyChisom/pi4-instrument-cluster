# Running the cluster on QNX on the Raspberry Pi 4

**Status (2026-11-17): the cluster runs on the Pi 4 under QNX over real QNX
SocketCAN, on the virtual CAN interface `vcan0`.** On 2026-11-16 QNX's
SocketCAN developer published the part of the CAN module that was missing
(socketcan commit `14933748`). With it, `vcan0` comes up on the Pi, and all
multi-process checks (core, ECU simulator, bus decoder, diagnostics socket,
display) pass on `vcan0`: 18 of 18 as the normal user `qnxuser`, and 21 of 21
as root, which adds taking `vcan0` down and up. On the way, three faults
showed up in QNX's module. The cluster works around two of them: reading from
a CAN socket that is set not to wait still waits for the next frame (see
[The CAN module's non-blocking read](#the-can-modules-non-blocking-read)),
and programs already connected to `vcan0` aren't told when it goes down (see
[The CAN module and a downed interface](#the-can-module-and-a-downed-interface)).
The third, a leak that stopped every frame after about 6½ minutes, can only be
fixed inside the module, so the bench uses a patched copy of QNX's module
until QNX publishes a fixed one (see
[The CAN module's loopback leak](#the-can-modules-loopback-leak)). With it,
the whole bench ran on the TV over `vcan0` for about 15¾ minutes with frames
arriving on time to the end.
`vcan0` is a virtual bus inside the Pi: no CAN controller, transceiver or wire
is involved.

Before that, QNX's CAN module did not load into the io-sock of the QNX image (see
[The CAN module and the image's io-sock](#the-can-module-and-the-images-io-sock)),
so from 2026-11-14 the cluster ran on QNX over a
[simulated CAN bus on loopback UDP](#the-simulated-can-bus-over-udp). That bus
still works (`--can udp`), and its results are recorded as simulated, apart
from the SocketCAN ones. On the Pi, the 106 unit tests pass.
The vcan driver, the four cluster programs and the unit tests build with the
QNX SDK. The build needed two fixes (see
[Fixes found in the real QNX build](#fixes-found-in-the-real-qnx-build)).
There is now a display for QNX as well:
`cluster-display-lite`, the same cluster screen written in plain C, which
draws into a QNX Screen window (see
[The display on QNX](#the-display-on-qnx-cluster-display-lite)). It builds with
the QNX SDK, passes its tests on the Pi, and shows the cluster in a window on
the Pi's HDMI screen (2026-11-15). The whole bench (core, simulated ECU,
display) has also run on the TV over the simulated bus, with every stalk
command and lamp seen there
(see [Working the stalks while the bench runs](#working-the-stalks-while-the-bench-runs)).
Nothing has run on physical CAN under QNX.
The [results table](#results) below records what has run and what has not.

## What runs on QNX in this first step

| Part | On QNX now? | Notes |
|---|---|---|
| `cluster-core`, `ecu-sim`, `cluster-dump`, `cluster-diag` | Yes, run on the Pi over QNX SocketCAN on `vcan0` (2026-11-17), and before that over the simulated bus (2026-11-15) | CAN through QNX SocketCAN (virtual `vcan0` only, the default), or the simulated bus over loopback UDP (`--can udp`) |
| `cluster-unit-tests` (106 GoogleTest cases with the display tests; 81 before them, 71 before the UDP bus) | Yes, 106/106 pass on the Pi (2026-11-15) | One binary, run on the Pi |
| `cluster-display-lite` (the display, in plain C) | Yes: builds with the QNX SDK, passes its 6 checks on the Pi, and shows on the Pi's HDMI screen (2026-11-15) | The same screen and CAN rules as the Qt display, drawn without Qt into a QNX Screen window. See [The display on QNX](#the-display-on-qnx-cluster-display-lite). |
| Qt display | No | Qt for QNX is a commercial product. The community build in [qnx-ports](https://github.com/qnx-ports/build-files) (Qt 6.8) needs a Linux host with about 32 GB RAM. `cluster-display-lite` takes its place on QNX. |
| SOME/IP service | Later | qnx-ports has vsomeip 3.4/3.5; this project uses 3.7.6 |

CAN on QNX comes from QNX's own SocketCAN module,
[github.com/qnx/socketcan](https://github.com/qnx/socketcan) (Apache-2.0). QNX
marks it as **experimental software**. It keeps the Linux SocketCAN API for
`CAN_RAW`, which is all the cluster uses (`CAN_BCM` is not supported, and the
cluster doesn't need it). It has a virtual CAN driver (`vcan`) and drivers for
MCP2515 and MCP251xFD CAN HATs. This step uses `vcan` only.

## Safety rules for this step

- Use a **spare** micro-SD card of 32 GB or more. Never write the QNX image to
  the card that holds the Pi's current OS. Before writing, check the drive's
  size and name in the tool and unplug other removable drives.
- Change the QNX image's default passwords at first boot (both `qnxuser` and
  `root`). Don't send passwords to anyone, including Claude.
- Log in over SSH with a key.
- `vcan` or the simulated bus over loopback UDP only: no CAN HAT, no
  transceiver, no connection to a vehicle.

## 1. Licence and SDK (on the Ubuntu laptop)

This project was built on an Ubuntu 24.04 laptop. Every command in sections 1
to 4 runs in a terminal on that laptop unless it says "on the Pi".

1. Create a myQNX account, then request the free non-commercial licence at
   [qnx.com/getqnx](https://www.qnx.com/getqnx) while signed in. You accept the
   licence terms yourself. Within about 30 minutes the licence appears in the
   [myQNX License Manager](https://www.qnx.com/account/dashboard); accept it
   there (blue button in its column), then deploy it to your own email address.
2. Download the QNX Software Center installer for Linux from myQNX
   (`qnx-setup-2.0.4-202501021438-linux.run` here). In the folder where you
   saved it:
   ```sh
   chmod +x qnx-setup-2.0.4-202501021438-linux.run
   ./qnx-setup-2.0.4-202501021438-linux.run
   ```
   `chmod +x` marks the file as a program, and the second line runs it. Type
   the exact file name. A pattern such as `qnx-setup-*.run` that matches two
   downloaded copies hands the second name to the installer as its install
   folder. Software Center lands in `~/qnx/qnxsoftwarecenter`.
3. Start Software Center, sign in, and install:
   - **QNX Software Development Platform 8.0** in `~/qnx800` (the default)
   - the **Raspberry Pi 4 Quick Start Target Image** (package
     `com.qnx.qnx800.quickstart.rpi4`). Its documentation asks for a Pi 4 with
     8 GB RAM and a 32 GB card.

## 2. Build (on the Ubuntu laptop)

Install the build tools once (this asks for your Ubuntu password):

```sh
sudo apt install cmake ninja-build git
```

Work in `~/qnxwork`. Its path has no spaces or accented letters, which the QNX
makefiles can't handle. Put the `pi4-instrument-cluster` folder in it, for
example by unpacking the project file:
`tar -xzf ~/Downloads/pi4-instrument-cluster-src.tar.gz -C ~/qnxwork`.
Then load the SDK and fetch QNX SocketCAN next to the project. The commit below
is the one these instructions were checked against. It is the first commit
whose CAN module loads on the Pi's image; with older ones it doesn't (see
[The CAN module and the image's io-sock](#the-can-module-and-the-images-io-sock)).

```sh
cd ~/qnxwork
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/qnx/socketcan.git
git -C socketcan checkout 14933748af251dc8bc256e90f537c53984cb2bd9
```

If `socketcan` is already there from an older checkout,
`git -C ~/qnxwork/socketcan fetch origin` gets the new commits first, then the
same `checkout` line moves to this one. `git -C` runs git in that folder, so it
works from any folder.

`source ~/qnx800/qnxsdp-env.sh` tells this terminal window where the QNX
compiler and libraries are (it prints `QNX_HOST` and `QNX_TARGET`). It lasts
only for that window, so run it again in every new terminal before building.

Build the `vcan` driver. QNX ships the CAN module itself prebuilt
(`socketcan/lib/can/nto/aarch64/dll.le/mods-can.so`, sha256 `f6fa7c03…5257d6`
at the commit above; the older, non-loading one was `55ce7985…2ad158`):

```sh
make -C socketcan/boards/can-vcan
```

The driver lands in `socketcan/boards/can-vcan/nto/aarch64/dll.le/devs-can-vcan.so`.

Build the cluster and its unit tests (CMake downloads GoogleTest 1.18.0 and
checks its SHA-256):

```sh
cd ~/qnxwork/pi4-instrument-cluster
cmake -S . -B build-qnx -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake -DCLUSTER_QNX_SOCKETCAN_DIR=../socketcan
cmake --build build-qnx
```

The first `cmake` line is needed only once. It sets up the build folder
`build-qnx` and picks the QNX compiler through the toolchain file. The second
line compiles. Mind the space: `--build` is the instruction and `build-qnx` is
the folder (`cmake --build-qnx` is an error). Later runs of
`cmake --build build-qnx` compile only what changed, and they redo the setup
by themselves when `CMakeLists.txt` changes.

The build also makes `cluster-display-lite`, the display for QNX. It links
QNX's Screen library (`libscreen`), which comes with the SDK, so nothing else
needs installing.

If a compiler warning stops the build (warnings are errors by default), add
`-DCLUSTER_WERROR=OFF` and keep the warning text for review. If GoogleTest does
not build for QNX, build the qnx-ports GoogleTest
(`ports/googletest` in qnx-ports/build-files) and add
`-DCLUSTER_USE_SYSTEM_GTEST=ON`.

On Windows the same build works in a Command Prompt with
`%USERPROFILE%\qnx800\qnxsdp-env.bat` and a folder such as `C:\qnxwork`. Don't
build in the OneDrive project folder, whose path has spaces and accented
letters.

## 3. Spare SD card and first boot

1. Unpack the image. The SDK stores it in three parts:
   ```sh
   mkdir -p ~/qnxwork/rpi4-image
   cd ~/qnxwork/rpi4-image
   cat ~/qnx800/images/rpi4/qnx_sdp8.0_rpi4_quickstart_20260902.tar.gz.* | tar -xzv
   ```
   `cat` joins the parts in order, and `tar -xzv` unpacks the joined file and
   lists what it writes. The image is `~/qnxwork/rpi4-image/rpi4/rpi4.img`.
2. Write it to the **spare** card with Raspberry Pi Imager
   (`sudo apt install rpi-imager`): "Use Custom", pick `rpi4.img`, choose the
   card, and answer "No" to OS customisation. Check the drive before you
   confirm. `lsblk` lists the drives: the card is the removable one of about
   30 GB, never the laptop's own disk.
3. Boot the Pi from it with Ethernet connected. The first start installs some
   packages, then shows the QNX desktop. The image announces itself as
   `qnxpi.local`.
4. Change the default passwords. From the laptop, `ssh qnxuser@qnxpi.local`
   logs in to the Pi (the first time with the image's default password). Then,
   on the Pi:
   ```sh
   passwd    # new password for qnxuser
   su        # become root (asks for root's current password)
   passwd    # new password for root
   exit
   ```
   The VNC server has a default password too. This sets a new one without
   showing it on screen or putting it in the command history:
   ```sh
   printf 'VNC password: '; stty -echo; read P; stty echo; echo; sudo vncserv -password="$P"; unset P
   ```
   Type `exit` to log out of the Pi.
5. Add your SSH key, on the laptop. If `~/.ssh/id_ed25519.pub` doesn't exist,
   create a key first with `ssh-keygen -t ed25519` and give it a passphrase.
   Then:
   ```sh
   ssh-copy-id -i ~/.ssh/id_ed25519.pub qnxuser@qnxpi.local
   ```
   It asks once for the new `qnxuser` password and copies only the public key
   (`.pub`). The `-i` makes it copy that one key, not every key it finds. The
   private key stays on the laptop.
6. `ssh qnxuser@qnxpi.local` now logs in with the key. When Ubuntu shows a
   pop-up to unlock the key, it wants the key's passphrase, not the Ubuntu
   password. If the Pi has a different name or address on your network, use
   that below.
7. The Pi has no battery-backed clock, so after each start its date is wrong
   (it read 2 September). That breaks `apk update`, but nothing in the steps
   below. To set the Pi's clock from the laptop's:
   `ssh qnxuser@qnxpi.local "sudo date -s @$(date +%s); date"`.

## 4. Copy to the Pi (from the laptop)

```sh
cd ~/qnxwork
ssh qnxuser@qnxpi.local "mkdir -p cluster"
scp pi4-instrument-cluster/build-qnx/cluster-core pi4-instrument-cluster/build-qnx/ecu-sim pi4-instrument-cluster/build-qnx/cluster-dump pi4-instrument-cluster/build-qnx/cluster-diag pi4-instrument-cluster/build-qnx/cluster-unit-tests pi4-instrument-cluster/build-qnx/cluster-display-lite pi4-instrument-cluster/scripts/qnx/can-stack.sh pi4-instrument-cluster/scripts/qnx/run-bench.sh pi4-instrument-cluster/tests/integration/vcan_check_posix.sh socketcan/lib/can/nto/aarch64/dll.le/mods-can.so socketcan/boards/can-vcan/nto/aarch64/dll.le/devs-can-vcan.so qnxuser@qnxpi.local:cluster/
ssh qnxuser@qnxpi.local "chmod +x cluster/*"
```

`mkdir -p cluster` creates `~/cluster` on the Pi. `scp` copies the eleven files
into it over SSH, and `chmod +x` marks them as programs.

### After a change to the project

You don't need to start over. The SDK, the card, the passwords and the keys
stay as they are. Unpack the new project file over the old folder (it replaces
the source files and leaves `build-qnx` alone), rebuild, and copy the programs
and scripts again:

```sh
tar -xzf ~/Downloads/pi4-instrument-cluster-src.tar.gz -C ~/qnxwork
source ~/qnx800/qnxsdp-env.sh
cd ~/qnxwork/pi4-instrument-cluster
cmake --build build-qnx
scp build-qnx/cluster-core build-qnx/ecu-sim build-qnx/cluster-dump build-qnx/cluster-diag build-qnx/cluster-unit-tests build-qnx/cluster-display-lite scripts/qnx/run-bench.sh tests/integration/vcan_check_posix.sh qnxuser@qnxpi.local:cluster/
```

The scripts need Unix (LF) line endings. The project file and Git keep them
(see `.gitattributes`). If you edit a script on Windows, save it with LF.

## 5. Run on the Pi

In the laptop terminal, `ssh qnxuser@qnxpi.local` logs in to the Pi. The
commands below then run on the Pi:

```sh
cd ~/cluster

# Unit tests: expect "[  PASSED  ] 106 tests." (81 before the display tests,
# 71 before the UDP bus)
./cluster-unit-tests

# Multi-process check on the simulated CAN bus over loopback UDP: core, ECU
# simulator, bus decoder, diagnostics socket, and the display without a window.
# No root and no CAN stack needed. 18 checks (12 if cluster-display-lite is not
# in the folder); the interface down/up check is skipped (the bus has no
# interface).
sh vcan_check_posix.sh . udp

# Watch it run on the simulated bus. With cluster-display-lite in the folder,
# the cluster also appears on the Pi's own screen (HDMI). Ctrl-C stops everything.
CAN_IF=udp sh run-bench.sh
```

### Working the stalks while the bench runs

`run-bench.sh` starts the core, the simulated ECU (sweeping speed and rpm) and
the display, switches the ignition on after 1 second, and then keeps its SSH
window busy: it prints every frame it decodes, many each second. Leave that
window alone, because Ctrl-C there stops the whole bench and the TV goes blank.
Open a second laptop terminal for the stalk instead.

In the second laptop terminal, log in to the Pi (the SSH key logs you in, no
password is asked):

```sh
ssh qnxuser@qnxpi.local
```

Check that the prompt reads `[qnxuser@qnxpi ~]$` before typing the commands
below. A command typed at the laptop prompt (`som@…$`) runs on the laptop, and
the Pi never sees it.

Each command writes one line into `~/cluster-run/mock-input`, a named pipe
(FIFO) that `cluster-core` reads. The core takes each line as a move of the
stalk or a switch, works out the lamps and sends them on the bus, and the
display shows what the core sent. For example:

```sh
echo turn_left=1 > ~/cluster-run/mock-input
```

One command at a time, watching the TV after each:

| Line | What it does | What the TV shows |
|---|---|---|
| `turn_left=1`, `turn_left=0` | Left indicator on, off. Needs the ignition on. | The left arrow blinks, timed by the core, or stops |
| `turn_right=1`, `turn_right=0` | Right indicator on, off. Needs the ignition on. | The right arrow blinks or stops |
| `press hazard` | One press of the hazard button. The core remembers it, so a second press switches it off. Works with the ignition off. | Both arrows blink |
| `lights=1`, `lights=0` | Headlight switch (dipped beam) | Green LOW |
| `high_beam=1`, `high_beam=0` | Main beam. Lights only with the ignition and the lights both on, as in a car. | Blue HIGH |
| `flash_pass=1`, `flash_pass=0` | Flash to pass. Works with the lights off. | Blue HIGH |
| `ignition=1`, `ignition=0` | Ignition. `run-bench.sh` switches it on after 1 second. | IGNITION ON or OFF |
| `reset` | Every stalk and switch off, the ignition too. Not the hazard: it is a remembered press, so press it again. | Those lamps dark |

Left and right on together would be a stalk pointing both ways, which a real
stalk cannot do. The core reports an input fault (amber INPUT), goes to
DEGRADED, and stops both arrows until one side is off. Switch one side off
before switching the other on.

The other two lamps come from the ECU, not from a switch:

```sh
# ECU DATA: stop the simulated ECU, as if it lost power. ECU DATA turns red,
# speed and rpm show "--" (never the last value) and the core goes to DEGRADED.
slay ecu-sim

# CHECK ENGINE: start an ECU that asks for the lamp. ECU DATA goes off, the
# needles sweep again, the core is back in RUN and the amber CHECK ENGINE lamp
# lights. It keeps this window busy until Ctrl-C.
~/cluster/ecu-sim --can udp --sweep --mil
```

`slay` stops a program by its name (QNX's counterpart of Linux's `pkill`).
`~/cluster/ecu-sim --can udp --sweep` starts a normal ECU again, without
CHECK ENGINE.

When the bench runs on `vcan0` (`sh run-bench.sh` without `CAN_IF`), start
the ECU in the second window with `SOCK=/can` and the bus name `vcan0`:
`SOCK=/can ~/cluster/ecu-sim --can vcan0 --sweep --mil`. The same goes for
diagnostics: `SOCK=/can ~/cluster/cluster-diag --socket ~/cluster-run/core.sock STATUS`.
The stalk lines (`echo … > ~/cluster-run/mock-input`) and `slay ecu-sim` are
the same on both buses.

To stop: Ctrl-C in the second window first, which stops an ECU started there
(ECU DATA turns red for a moment, which is right: the core notices the ECU has
gone). Then Ctrl-C in the first window, which stops the core, the display and
the decoder, and the TV goes blank. `exit` in each window goes back to the
laptop.

If the TV still shows the cluster after a Ctrl-C, the display was started from
another window. `pidin ar | grep cluster` lists the cluster programs that are
running, and `slay cluster-display-lite` stops the display. Ctrl-C at an empty
prompt does nothing: it only stops a program running in that same window.

### The display on the Pi's screen

The display draws on the screen attached to the Pi (the TV on HDMI), not in
your SSH window. You start it from SSH, and the picture appears on the TV.

If the TV says "no signal" although the Pi is running, move the cable to the
Pi's other micro-HDMI port and restart the Pi (`sudo shutdown`, which restarts
on QNX). The Pi only sets up HDMI while it starts (2026-11-17).

```sh
# A first look without CAN: needles sweep up and down. Ctrl-C stops it.
./cluster-display-lite --demo sweep

# The same, scaled to the width of the screen
./cluster-display-lite --demo sweep --fullscreen

# A picture without any screen: draws for half a second, saves shot.ppm, stops
./cluster-display-lite --demo static --headless --exit-after 500 --snapshot shot.ppm
```

`--demo sweep` feeds the display made-up CAN frames, so no other program is
needed. `--headless` skips the window; `--snapshot shot.ppm` saves the picture
as a PPM image file. To look at it, copy it to the laptop. On the laptop:

```sh
scp qnxuser@qnxpi.local:cluster/shot.ppm ~/Pictures/
```

Ubuntu's image viewer opens PPM files. When the display stops, it prints how
many frames it drew and how long one took, for example
`drew 88 frames, 3.51 ms average, 9.74 ms slowest`. Please keep that line from
the Pi: it shows how much of the Pi's processor the display needs.

If red and blue look swapped (blue telltales showing orange, for example), add
`--swap-rb`. If it says `no window: screen_create_context failed`, the QNX
Screen service isn't running. The display can still run with `--headless`.

### Over QNX SocketCAN and `vcan0`

This works since 2026-11-17, with socketcan commit `14933748` and the
`poll()` fix in the cluster (see
[The CAN module's non-blocking read](#the-can-modules-non-blocking-read)).
`vcan0` is the default bus, so nothing needs `CAN_IF`.

QNX's own `mods-can.so` stops every frame after about 6½ minutes of the bench
(see [The CAN module's loopback leak](#the-can-modules-loopback-leak)). For
anything longer than a short check, start the CAN stack from the folder with
the patched module, `~/cluster/leakfix` (set up as described in that section):

```sh
# A separate io-sock stack under /can, so the Pi's network and your SSH session
# are untouched. Needs root once per boot (sudo on the quick start image).
# It ends with "vcan0: flags=41<UP,RUNNING>" and "ready".
sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix

# The same with QNX's original module, from this folder
sudo sh can-stack.sh start

# 18 checks as qnxuser (12 if cluster-display-lite is not in the folder).
# As root (sudo) it adds the interface down/up checks.
sh vcan_check_posix.sh ~/cluster

# The whole bench on the TV over vcan0. Ctrl-C stops everything.
sh run-bench.sh
```

Any program you start by hand on `vcan0` needs `SOCK=/can` in front, so that
its sockets go to the CAN stack, for example
`SOCK=/can ./cluster-dump --can vcan0 --count 5`. The two scripts set it
themselves. The first argument of `vcan_check_posix.sh` is the folder with the
programs: `.` (this folder) or `~/cluster` (the same folder, spelled out).

`sh can-stack.sh status` shows the CAN stack. `sudo sh can-stack.sh stop` stops
only the CAN stack. A reboot also removes it. `stop` may first print
`ifconfig: SIOCIFDESTROY: Invalid argument`: QNX's driver won't delete
`vcan0` by itself, but stopping the stack removes it anyway.

`SOCK=/can netstat -m` shows how much packet memory the CAN stack holds. With
the patched module the "current" numbers stay small (a few dozen) however long
the bench runs.

## What the port changed

- `core/src/can_socketcan.c`: on QNX it includes `<hw/socketcan.h>` instead of
  `<linux/can*.h>`, and reads the interface index from `ifr_ifru.ifru_index`
  (QNX's `struct ifreq` has no `ifr_ifindex`). QNX's `struct sockaddr_can` starts
  with an extra `sa_len` field, which stays 0, as in QNX's own samples.
  Since 2026-11-17 it also asks with `poll()` before each read, because QNX's
  CAN module waits inside a read that should return at once (see
  [The CAN module's non-blocking read](#the-can-modules-non-blocking-read)),
  and it checks every 100 ms that the interface is still up, because QNX's
  module doesn't report that to open sockets (see
  [The CAN module and a downed interface](#the-can-module-and-a-downed-interface)).
- `core/include/cluster/sock_compat.h`: `cl_socket()` and `cl_accept()` replace
  `SOCK_NONBLOCK`/`SOCK_CLOEXEC` in `socket()` and `accept4()`, falling back to
  `fcntl()` where a C library lacks them. The diagnostics server no longer
  passes `MSG_TRUNC` to `recv()`; oversize requests are still rejected, because
  the buffer is one byte larger than the limit.
- `CMakeLists.txt`: on QNX it defines `_QNX_SOURCE`, links `libsocket`, finds
  `<hw/socketcan.h>` through `CLUSTER_QNX_SOCKETCAN_DIR`, and leaves out the
  Qt display, the SOME/IP service and the Linux-only integration tests. It
  builds `cluster-display-lite` with QNX's Screen library instead.
- `cmake/qnx-aarch64le.cmake`: toolchain file for QNX SDP 8.0, aarch64.
- `scripts/qnx/`: `can-stack.sh` (CAN stack and `vcan0`; an optional folder
  argument picks where `mods-can.so` comes from), `socketcan-leakfix/` (the fix
  for QNX's leaking CAN module, see
  [The CAN module's loopback leak](#the-can-modules-loopback-leak)) and `run-bench.sh`
  (which also starts `cluster-display-lite` when it is in the folder).
- `litedisplay/`: `cluster-display-lite`, the display for QNX, in plain C
  (see [The display on QNX](#the-display-on-qnx-cluster-display-lite)).
- `tests/integration/vcan_check_posix.sh`: the vcan integration checks in plain
  POSIX `sh`, since the QNX image may not have bash. On Linux, ctest and CI run it
  with `dash` next to the bash version, so it stays in step.

## Fixes found in the real QNX build

The first build with the QNX SDK (QNX SDP 8.0, QCC 12.2.0) ran on 2026-11-13 on
an Ubuntu 24.04 laptop. These are the problems it found and what was changed.

### 1. `TIMER_ABSTIME` in `core/src/platform.c`

- **What the code does:** the cluster's main loop wakes up at a fixed rhythm.
  To avoid drift, `cl_sleep_period()` asks the OS to sleep *until* an exact
  time rather than *for* a duration. The flag that means "until this exact
  time" is `TIMER_ABSTIME`, and `clock_nanosleep()` takes its flags as a
  signed `int`.
- **Why QNX complained:** on Linux, `TIMER_ABSTIME` is the number 1. On QNX it
  is the top bit, `0x80000000`, written as an unsigned number. Stored in a
  signed `int`, that bit pattern reads as a negative number, so gcc's
  `-Wsign-conversion` warns that the value changes. The build treats warnings
  as errors (`-Werror`), so it stopped.
- **The fix:** `(int)TIMER_ABSTIME`. The cast tells the compiler the conversion
  is intended.
- **Effect:** none at run time. QNX's `clock_nanosleep()` receives exactly the
  bits its own headers define, and on Linux 1 stays 1. The Linux unit tests
  still pass with gcc and clang.
- **How it was applied on the build machine:**
  `sed -i 's/CLOCK_MONOTONIC, TIMER_ABSTIME,/CLOCK_MONOTONIC, (int)TIMER_ABSTIME,/' core/src/platform.c`
  edits that one line, and `grep -n TIMER_ABSTIME core/src/platform.c` shows it
  for checking. The rebuild used `cmake --build build-qnx -- -k 0 2>&1 | tee
  ~/qnxwork/build-qnx.log`. Here `-k 0` keeps going past errors, so every
  remaining one shows up in one run, and `tee` saves the output to a log file
  as well as showing it.

### 2. GoogleTest's regular expressions: `cmake/qnx-aarch64le.cmake`

- **What happened:** with fix 1, the second build compiled everything. All four
  cluster programs (`cluster-core`, `ecu-sim`, `cluster-dump`, `cluster-diag`)
  linked. Only the unit-test program failed to link, with "undefined reference
  to `regcomp`, `regexec`, `regfree`".
- **Why:** GoogleTest uses the POSIX regular-expression functions for test
  filters and matchers. On Linux they are part of the C library. QNX keeps them
  in a separate library, `libregex`. GoogleTest's own build already adds
  `regex` on QNX, but only when CMake knows the target is QNX 7.1 or newer
  (`CMAKE_SYSTEM_VERSION`). Our toolchain file didn't set a version, so the
  check failed silently.
- **The fix:** the toolchain file now says `set(CMAKE_SYSTEM_VERSION 8.0.0)`.
  GoogleTest then links `-lregex`, right after `libgtest.a` on the link line
  (checked with a stand-in compiler: the link line now ends in
  `lib/libgtest.a -lregex`).
- **Effect:** only the unit-test program changes, which now links `libregex`.
  The cluster programs don't use regular expressions.
- **How it was applied on the build machine:**
  `sed -i 's/^set(CMAKE_SYSTEM_NAME QNX)$/set(CMAKE_SYSTEM_NAME QNX)\nset(CMAKE_SYSTEM_VERSION 8.0.0)/' cmake/qnx-aarch64le.cmake`
  adds the line, and `grep -n CMAKE_SYSTEM_ cmake/qnx-aarch64le.cmake` shows it.
  CMake reads a toolchain file only when it first configures a build folder,
  so `rm -rf build-qnx` removes the generated build folder (nothing else), and
  CMake configures it afresh.

### Harmless messages in the QNX build

- `cc: warning - lang-c++ is deprecated`: CMake 3.28's built-in QNX support
  passes the old `-lang-c++` option to `q++`. The SDP 8.0 compiler still
  accepts it and only warns, so the result is the same.
- The flags `-O2 -g -DNDEBUG` appear twice on each command line. Doubled flags
  have no extra effect.

## Open questions for the first run on QNX

These depend on QNX behaviour that could not be checked without the SDK:

- ~~whether the second io-sock stack appears under `/can` as `can-stack.sh` expects~~
  Answered on the Pi: it does, and `SOCK=/can ifconfig -a` lists its own lo0.
- ~~whether the `/can` stack also serves the cluster's Unix-domain diagnostics
  socket (all cluster programs run with `SOCK=/can`)~~ Answered on the Pi
  (2026-11-17): it does. With `SOCK=/can` on `vcan0`, the diagnostics STATUS
  and COUNTERS checks pass.
- ~~whether `qnxuser` may open CAN sockets and the mock-input FIFO, or root is
  needed~~ Answered on the Pi: as `qnxuser`, without root, the cluster opens
  CAN sockets on `vcan0` (2026-11-17), the mock-input FIFO, the diagnostics
  socket and the UDP sockets of the simulated bus. Only starting the CAN stack
  needs root.
- ~~how the QNX `vcan` driver reports an interface going down (check 5)~~
  Answered on the Pi (2026-11-17): it doesn't, to sockets already open on it.
  See [The CAN module and a downed interface](#the-can-module-and-a-downed-interface).
- ~~whether `qnxuser`, logged in over SSH, may open a Screen window on the Pi's
  HDMI screen, and whether Screen's `RGBX8888` format puts red and blue where
  the display expects~~ Answered on the Pi: it may, and the colours are right
  (`--swap-rb` is not needed).
- ~~whether upstream GoogleTest 1.18.0 builds for QNX 8.0 unchanged~~ Answered:
  it builds and runs unchanged. Only our toolchain file needed fix 2 (linking
  `libregex`).

## The CAN module and the image's io-sock

Found on the first run on the Pi (2026-11-14).

- **What the parts do:** QNX's SocketCAN comes in two pieces that load into the
  network program, io-sock. `mods-can.so` adds CAN sockets. `devs-can-vcan.so`
  adds the virtual CAN interface type, `vcan`, and uses functions from
  `mods-can.so`.
- **What went wrong:** QNX publishes `mods-can.so` only as a ready-built file,
  because part of it depends on io-sock internals. That file expects io-sock to
  provide `sockcan_protosw`, the table describing CAN sockets. The io-sock in
  the quick start image (QNX 8.0.0, kernel dated 2026-06-05) has no such
  symbol, so io-sock refuses the module ("Unresolved symbols"). The image's
  io-sock package is `qnx-io-sock-8.0.5-r0`, the version the module was
  published for, so the module must have been built against a later io-sock
  build than the one in this image. QNX's online package server
  (repo.oss.qnx.com, checked 2026-11-14) offers the same `8.0.5-r0` and no newer one.
  The published SocketCAN source has the CAN domain and device code
  (`sockcan_domain.c`, `sockcan.c`) but not `sockcan_usrreq.c`, the CAN socket
  layer that defines `sockcan_protosw`. QNX keeps that inside io-sock, and the
  released io-sock does not contain it yet, so it cannot sensibly be supplied
  from this project. Without `mods-can.so`, the vcan driver can't load either,
  and the interface type `vcan` never exists. This is how
  `ifconfig vcan0 create` ends up saying "Invalid argument".
- **On the way, a clock fix:** `apk update` first failed with "TLS: server
  certificate not trusted", because the Pi's clock (no battery-backed clock, no
  network time) read 2 September. `ssh qnxuser@qnxpi.local "sudo date -s @$(date +%s); date"`
  run on the laptop sets the Pi's clock from the laptop's; the laptop fills in
  `$(date +%s)` (seconds since 1970) before the command is sent. A restart
  forgets it.
- **How it was found:** `sudo slog2info` (the system log) shows io-sock's
  messages for each file it tried to load. `sudo pidin -p io-sock mem` confirms
  that neither file stayed loaded.
- **The SDK's io-sock lacks it too (checked 2026-11-15):** on the laptop,
  after `source ~/qnx800/qnxsdp-env.sh`, this lists every io-sock file in the
  SDK and counts how often `sockcan_protosw` appears among the names each one
  makes available to modules:
  `for f in $(find $QNX_TARGET/aarch64le -name 'io-sock*' -type f); do echo "$f $(ntoaarch64-nm -D "$f" 2>/dev/null | grep -c sockcan_protosw)"; done`.
  All four files (`sbin/io-sock`, `io-sock.sym`, `io-sock-diag`,
  `io-sock-diag.sym`) show 0. So no io-sock at hand, on the Pi or in SDP 8.0
  Build 141, can load QNX's CAN module.
- **What it meant at the time:** the cluster code was not involved. As far as
  could be seen, the QNX SocketCAN module needed a newer io-sock than both the
  image and the SDK had, so the cluster ran on QNX over the simulated bus below.
- **How it was solved (2026-11-16):** QNX's SocketCAN developer confirmed that
  one source file had not been published, and pushed it: commit `14933748`,
  "Add missing source for sockcan_usrreq.c". That file is the CAN socket
  layer, and it defines `sockcan_protosw` inside the module itself. So the
  guess above, that QNX keeps it inside io-sock, was wrong: it belongs in the
  module and simply hadn't been pushed yet. The commit also brings a new
  prebuilt `mods-can.so` (sha256 `f6fa7c03…5257d6`) that contains it. The
  headers and the `vcan` driver did not change.
- **Result on the Pi (2026-11-17):** the new `mods-can.so` loads into the
  image's own io-sock (`8.0.5-r0`), so no newer io-sock was needed after all.
  `sudo sh can-stack.sh start` printed `vcan0: flags=41<UP,RUNNING>`, the first
  time `vcan0` existed on QNX. Frames then crossed it: with
  `SOCK=/can ./ecu-sim --can vcan0 --sweep &` running,
  `SOCK=/can ./cluster-dump --can vcan0 --count 5` printed 5 ECU frames 20 ms
  apart, each with a valid checksum and the counter going 9, 10, 11, 12, 13.
  One problem remained, in the next section.

## The CAN module's non-blocking read

Found on the Pi on 2026-11-17, with socketcan commit `14933748`.

- **What the cluster expects:** every cluster program opens its CAN socket as
  *non-blocking*. That is an instruction to the system: "if no frame is
  waiting, don't wait for one; return at once and say so". The programs rely
  on it to empty the socket. They read until nothing is left and then go back
  to their main loop, which also has timers to look after: the ECU timeout,
  the indicator blink, the display's frame rate, or `cluster-dump`'s
  `--duration-ms`.
- **What QNX's module did:** a read on an empty non-blocking CAN socket did not
  return. It waited inside the module until the next frame arrived. On the
  Pi, `SOCK=/can ./cluster-dump --can vcan0 --duration-ms 1000` with nothing
  sending never stopped after its one second, and `vcan_check_posix.sh` hung
  at its first step. Ctrl-C ended the wait with
  `receive error: Interrupted function call`. With a sender running, frames
  did arrive (the 5 frames above), which showed that the bus itself worked and
  only the "don't wait" part was missing.
- **Why it happens:** in the module's receive function, `sockcan_soreceive()`
  in `lib/can/sockcan_usrreq.c`, the code waits for data (`sbwait()`)
  whenever the receive queue is empty. It does not first check whether the
  socket is non-blocking (`SS_NBIO`) or the read asked not to wait
  (`MSG_DONTWAIT`). io-sock's general receive code, which the function calls
  afterwards, would have answered "would block", but the wait comes first.
- **The fix in the cluster:** `sc_recv()` in `core/src/can_socketcan.c` now
  asks before it reads. `poll()` with a timeout of 0 returns at once and says
  whether a frame, or an error, is waiting. The cluster reads only when one
  is. When nothing is waiting, it returns "no frame", exactly as the read
  would have. When the socket reports an error without data (for example the
  interface went down), it fetches that error the same way a read would have
  (`SO_ERROR`), so link-down and bus-off handling don't change.
- **Effect:** on Linux the behaviour is the same as before, because there the
  read already returned "nothing waiting" (`EAGAIN`). The Linux builds still
  pass all their tests (gcc, clang, ASan + UBSan; the two vcan tests skip on
  the cloud build machine, which has no vcan). On QNX the cluster no longer
  stalls, and all 18 checks pass on `vcan0`. The cost is one extra system
  call per read. The display's frame time barely changed: 9.14 ms on average
  on `vcan0`, against 8.96 ms on the simulated bus.
- **How it was applied on the build machine:** the updated project file was
  unpacked over `~/qnxwork/pi4-instrument-cluster`, `cmake --build build-qnx`
  rebuilt the programs that use the CAN code (8 steps), and `scp` copied the
  six programs to the Pi. The CAN module itself was not changed.
- **For QNX:** returning "would block" (`EWOULDBLOCK`) before `sbwait()` when
  the socket is non-blocking would fix it in the module. The cluster's
  `poll()` does no harm then and can stay.

## The CAN module and a downed interface

Found on the Pi on 2026-11-17, in the root run of `vcan_check_posix.sh`.

- **What the check does:** as root, the check takes `vcan0` down for half a
  second (`ifconfig vcan0 down`, then `up`), as a stand-in for a CAN interface
  that drops out. The core must notice ("link down"), show it, and come back by
  itself ("link up"). The display must show the link loss and reconnect too.
- **What happened on QNX:** 19 of the 21 checks passed. The two link checks
  failed: neither the core nor the display noticed anything. The core's
  statistics showed `link_losses=0` and `tx_fail=0`, so even its sends kept
  succeeding while `vcan0` was down, and frames kept arriving.
- **Why:** QNX's CAN module (commit `14933748`) looks at whether an interface
  is up only when a program first connects to it (`bind()`), and when a
  program that isn't tied to one interface sends. A program already connected
  to `vcan0`, as every cluster program is, is never told that it went down,
  and the `vcan` driver passes frames on whatever its state. Linux does tell
  it: the program's next read or write fails with "Network is down"
  (`ENETDOWN`), and that error is what the cluster has always listened for.
- **The fix in the cluster:** `core/src/can_socketcan.c` now also asks the
  system for the interface's flags (`SIOCGIFFLAGS`), at most every 100 ms
  while reading and once when connecting. If the "up" flag is gone, it reports
  "Network is down", exactly the error Linux would have given, so the rest of
  the cluster handles it the way it already did: link down, a new connection
  attempt every second, link up again once the interface is back. If a system
  can't answer that question at all, the check switches itself off and the
  cluster relies on the socket's own errors, as before.
- **Effect:** on Linux, nothing changes in practice: Linux already reported
  the error, and now two paths report the same thing. Tested on the Linux VM
  on your PC with a real `vcan0` (user and network namespace, `dash`): 21 of
  21 checks pass, 3 runs in a row, and the core logs one "link down: Network
  is down" and one "link up". The Linux builds still pass all their tests
  (gcc, clang, ASan + UBSan), and cppcheck and clang-tidy find nothing.
- **Result on the Pi:** with the interface check, the root run passes 21 of
  21 (2026-11-17). When `vcan0` goes down, the core logs "link down: Network
  is down", goes to FAULT, connects again by itself once `vcan0` is back
  ("link up") and returns through DEGRADED to RUN; the display shows the link
  loss and reconnects. The core counted one link loss and held back 61 frames
  while the link was down.
- **For QNX:** checking `IFF_UP` in the module's send path for connected
  sockets, and setting "Network is down" on those sockets when their
  interface goes down, as Linux does, would fix it in the module.

## The CAN module's loopback leak

Found on the Pi on 2026-11-17, in the first long bench run over `vcan0`
(`sh ~/cluster/run-bench.sh` with the cluster on the TV).

- **What happened:** after about 6 to 7 minutes the TV showed "CLUSTER DATA
  LOST", the decoder in the first window stopped printing, and the core no
  longer answered `cluster-diag` ("no reply within 2 s"). Every program was
  still running (`pidin ar`); none of them was getting anything done. The
  short test runs before this (18/18 and 21/21) never ran long enough to see
  it.
- **What the CAN stack showed:** `SOCK=/can netstat -m` reported 86,338 packet
  buffers (mbufs) in use, 43,407 of the stack's 43,349 16 KB buffers in use
  (it was over its own limit), and 717 MB of the Pi's memory held by the CAN
  stack. The system log (`sudo slog2info`) had the line "ERR Unable to copy
  loopback frame frame for vcan0. Loopback frame dropped." over and over, many
  times a second, up to the moment everything stopped.
- **Why:** when a program sends a frame, QNX's CAN module (commit `14933748`,
  `lib/can/sockcan.c`, `sockcan_input()`) makes a copy of it, the "loopback"
  copy, so that the other programs on the same interface receive it. On
  `vcan0` that copy is the only way a frame reaches anyone. The module gives
  each receiving program its own copy of it (`sockcan_deliver()`), but never
  frees the loopback copy itself. Freeing it was clearly intended: the same
  function frees the copy when the driver refuses the frame, and the path for
  frames from CAN hardware (`sockcan_output()`) frees its frame after
  delivering it. So one copy is lost for every
  frame sent, and on QNX each one holds a 16 KB buffer. The bench sends about
  110 frames a second (the ECU's powertrain frame and the core's gauges every
  20 ms, the lamps every 100 ms), so the 43,349 buffers ran out after about
  six and a half minutes. From then on every send waits for memory that never
  comes back. The prebuilt `mods-can.so` does the same: its machine code calls
  `sockcan_deliver()` and returns without freeing the copy.
- **The log line is a second bug:** the test before it is the wrong way round
  (`if (loopback_frame != NULL)`), so the module reports a failed copy, and
  adds one to the interface's output-error count, every time the copy works.
- **Why the cluster can't work around it:** a program could switch loopback
  off for its own frames (`CAN_RAW_LOOPBACK`), but on `vcan0` nobody would
  then receive them. Restarting the CAN stack gives the memory back, but only
  for another six and a half minutes.
- **The fix:** two changes in `sockcan_input()`: free the loopback copy after
  delivering it, and turn the test round so the message only appears when the
  copy really fails. The source patch is
  `scripts/qnx/socketcan-leakfix/sockcan-loopback-leak.patch`.
- **Until QNX publishes a fixed module:** QNX's repository says the module
  can't yet be built from source, so the same fix was made directly in the
  prebuilt file: `mods-can-leakfix.so` (sha256 `4459172a…9c1f`), made from
  the original by `scripts/qnx/socketcan-leakfix/patch_modscan.py` (it refuses
  any other file). Six instruction words change: the false message is skipped,
  and after `sockcan_deliver()` the copy goes to `m_freem()`, which frees it.
  It sits in its own folder on the Pi, so QNX's original stays untouched. On
  the laptop, from `~/qnxwork`:

  ```sh
  python3 pi4-instrument-cluster/scripts/qnx/socketcan-leakfix/patch_modscan.py socketcan/lib/can/nto/aarch64/dll.le/mods-can.so mods-can-leakfix.so
  ssh qnxuser@qnxpi.local mkdir -p cluster/leakfix
  scp mods-can-leakfix.so qnxuser@qnxpi.local:cluster/leakfix/mods-can.so
  ```

  Then on the Pi:

  ```sh
  cp ~/cluster/devs-can-vcan.so ~/cluster/leakfix/
  sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix
  ```

  `sudo sh ~/cluster/can-stack.sh stop` and then `start` with no folder goes
  back to QNX's original.
- **Result on the Pi (2026-11-17):** with the patched module, the whole bench
  (`sh ~/cluster/run-bench.sh`: core, ECU simulator, display on the TV and
  decoder) ran for about 15¾ minutes over `vcan0`, more than twice as long as
  before. The stalk commands sent from the other window during the run all
  worked. The decoder's clock reached 941,760 ms, and the core's gauge frames
  were still arriving every 20 ms, and its lamp frames every 100 ms, when the
  bench was stopped with Ctrl-C. Afterwards `SOCK=/can netstat -in` counted
  97,990 frames sent on `vcan0` (`Opkts`), more than twice the 43,349 that
  filled the stack before, and 0 output errors (`Oerrs`; with QNX's original
  module the false message added one for every frame). `SOCK=/can netstat -m`
  showed 38 packet buffers and 15 of the 16 KB buffers in use shortly after
  the start, and 5 and 4 at the end; with QNX's original module every one of
  those frames would have kept a buffer. `Idrop` (49,661) counts frames the
  stack offered to the ECU simulator, which only sends and never reads, so its
  small receive queue stays full and further frames for it are dropped; the
  decoder's message counters show no gaps.
  The display drew 21,157 frames, 12.73 ms on average and 18.96 ms at worst,
  well inside the 33 ms it has per frame. This is still virtual CAN only, and
  the longest run so far is about 16 minutes.
- **For QNX:** the two-line source change above, in the next published
  `mods-can.so`. Once that exists, the patched copy is no longer needed.

## The simulated CAN bus over UDP

Added on 2026-11-14 so that the cluster could run on QNX while QNX's CAN
module couldn't load (see above). Source: `core/src/can_udp.c` and
`core/src/can_open.c`; tests: `tests/unit/test_udpcan.cpp`.

- **What it does:** it carries the cluster's CAN frames between the cluster
  programs on one machine, the way `vcan0` does: every frame one program sends
  reaches every other program on the same bus, and the sender doesn't get its
  own frame back. The programs choose it with `--can udp` (or `udp:PORT` for a
  second, separate bus) instead of `--can vcan0`. Nothing else in the cluster
  changes: the same frame encoding, checks, timeouts and diagnostics run on top.
- **How it works:** a bus is 8 neighbouring UDP ports on 127.0.0.1, the
  machine's internal loopback address (29500 to 29507 for `udp`). Each program
  takes the first free port and sends every frame as a small 16-byte message to
  the other 7 ports. A message is "CB", a version number, the data length, the
  11-bit CAN identifier and the 8 data bytes. Messages that don't have exactly
  this form, or that come from outside the bus's ports, are ignored. A 9th
  program finds no free port and gets "address in use"; it can join once
  another one leaves.
- **Why UDP on 127.0.0.1:** every QNX image has it in its normal network stack,
  with no extra module and no root. 127.0.0.1 never leaves the machine, so no
  frame can reach the local network, let alone a vehicle.
- **What it is not:** it is not CAN and not SocketCAN. There is no bus
  arbitration, no error frames, no bus-off and no interface to take down, so the
  interface down/up check is skipped on it. Results on it are recorded as
  "simulated CAN bus", separately from SocketCAN results.
- **Why the scripts unset `SOCK` for it:** on QNX, `SOCK=/can` sends a program's
  sockets to the separate CAN stack. The UDP bus lives in the normal stack, so
  `vcan_check_posix.sh` and `run-bench.sh` clear `SOCK` when the bus is `udp`.
- **Now that QNX's CAN module works (2026-11-17):** `vcan0` is the bus again
  by default. The simulated bus stays available and nothing has to be removed:
  `CAN_IF=udp sh run-bench.sh` and `sh vcan_check_posix.sh . udp` still run on
  it, and so does any program given `--can udp`.

## The display on QNX (cluster-display-lite)

**Why it exists.** The Qt display can't run on QNX here: Qt for QNX is a
commercial product, and the free community build needs a Linux computer with
about 32 GB of memory to compile. So the display was written a second time,
in plain C, using only what every QNX system has: the C library, the maths
library and QNX Screen, QNX's own window system. No Qt, no OpenGL.

**What it shows.** The same screen as the Qt display, at the same 1280 x 480
size: the telltale strip on top (turn arrows, low and high beam, hazard, check
engine, ECU data, input), the speed gauge (0 to 240 km/h) on the left, the
rpm gauge (0 to 8000, red from 6500) on the right, and in the middle the
core's mode, the ignition, the coolant temperature with its bar, "CAN LINK
DOWN" when the bus is lost and the "CLUSTER DATA LOST" banner when nothing
arrives. Colours and positions are taken from `display/qml/Main.qml`. The
differences are the lettering: a built-in dot font (capital letters only) and
7-segment digits for the two big readouts. A side-by-side picture with the Qt
display is in the project files (`qnx-display/lite-display-preview.png`).

**Same rules as the Qt display** (`litedisplay/src/lite_model.c`, a C copy of
`display/src/ClusterModel.cpp`): it reads only CLUSTER_GAUGES (0x310) and
CLUSTER_TELLTALES (0x311) and never sends a CAN frame. A frame with a bad CRC,
a wrong length or an out-of-range value is ignored, and so is a frame whose
alive counter repeats (a frozen sender). Gauges count as lost after 100 ms
without a frame, telltales after 300 ms. A missing value shows "--" and no
needle, never a made-up zero, and the telltales go dark when their message is
lost. It makes no cluster decisions of its own: blinking, debouncing and fault
handling stay in `cluster-core`. `--state-log` prints the same line as the Qt
display (`speed=88.50 rpm=2500 ... link=up`), so the same checks apply to
both.

**How it draws** (`litedisplay/src/lite_render.c`). Every frame is drawn into
a plain block of memory, one 32-bit number per pixel. For each pixel near a
shape the program works out how far the pixel's centre is from the shape's
edge; a pixel the edge cuts through gets a share of the colour, which gives
smooth edges without a graphics library. The parts that never move (dial
rings, ticks and scale numbers) are drawn once at start; each frame copies
them and draws only the needles, arcs, digits, telltales and text on top. It
draws only when something visible has changed, and at most 30 times a second
(`--max-fps`). On the Pi a frame takes about 9 ms (11.6 ms at worst). So
while the needles move, the display uses about a quarter of one of the Pi's
four cores, and while the values hold still it uses almost nothing.

**The window** (`litedisplay/src/lite_screen_qnx.c`). On QNX the display asks
Screen for a window with two picture buffers: it draws the next frame into one
while Screen shows the other, then swaps them ("posts" the window). The window
sits in the middle of the screen at 1280 x 480; `--fullscreen` lets Screen
scale it to the screen's width (1920 x 720 on a 1920 x 1080 TV), and
`--pos X,Y` places it. Which byte of a pixel Screen reads as red comes from
the QNX documentation; on the Pi the colours come out right (checked
2026-11-15). `--swap-rb` swaps red and blue, for a screen where they come out
the wrong way round. On Linux there is no
window (the Qt display is the Linux display), so there it runs headless.

**Why one file may warn without stopping the build.** The window file can
only be compiled with QNX's real `<screen/screen.h>`, which is not available
here. It was checked against a stand-in header with the same function
declarations, and run against a stand-in Screen library that keeps the
"window" in memory. So that one file is built with `-Wno-error`: a warning
from it shows in the build output but does not stop the build. Please keep
any such warning text for review. Every other file still treats warnings as
errors.

**Options**

| Option | What it does |
|---|---|
| `--can BUS` | The bus to listen on: `vcan0` (default), `can0`, or the simulated bus `udp` / `udp:PORT` |
| `--demo sweep\|static\|stale` | No CAN: made-up frames (moving needles, fixed values with telltales on, or nothing at all) |
| `--headless` | No window (the only choice on Linux) |
| `--fullscreen`, `--pos X,Y` | Window size and place (QNX) |
| `--swap-rb` | Swap red and blue |
| `--state-log` | Print the state line whenever it changes |
| `--snapshot FILE`, `--snapshot-every MS` | Save the picture as a PPM file at exit, or every MS milliseconds |
| `--exit-after MS` | Stop after MS milliseconds (for tests) |
| `--max-fps N` | Draw at most N frames per second (default 30) |

**How it was tested so far** (see [Results](#results)): 25 unit tests check
the display's rules and single pixels of the drawn picture (needle position,
arc colour, red zone, telltale colours, coolant bar length, "--" when invalid,
link-down text, data-lost banner, nothing drawn outside the picture, the PPM
file). `vcan_check_posix.sh` now also runs the display without a window next
to the core and checks 6 more things on its state log and its snapshot. The
window code ran against the in-memory stand-in for Screen. On the Pi under QNX the
same 25 unit tests and 6 display checks pass too (without a window,
2026-11-15), and its window shows the moving cluster on the Pi's HDMI screen.

## Results

| Test | Where | Result |
|---|---|---|
| QNX branch of `can_socketcan.c` against QNX's `<hw/socketcan.h>` | Cloud host, gcc syntax check with stand-in Linux headers | Compiles. This only checks names and types, not QNX behaviour. |
| Linux builds and tests after the port (gcc, clang, ASan + UBSan) | Cloud host | All pass, see the README's verified results |
| CMake path for QNX (toolchain file, header search, `_QNX_SOURCE`, `libsocket`) | Cloud host, stand-in for `qcc` and an empty sysroot | Configures and builds as intended. Not a QNX build. |
| Core and tools with gcc 11.4, all warnings as errors | Your PC's Linux VM | Pass |
| `vcan_check_posix.sh` on Linux under `dash`, 14 checks | Your PC's Linux VM, user + network namespace | 14/14 pass, 3 runs (one with a whole-seconds-only `sleep`) |
| `devs-can-vcan.so` (QNX SocketCAN vcan driver) with the SDK | Ubuntu 24.04 laptop, QNX SDP 8.0 | Builds |
| Cluster build with the SDK, run 1 | Ubuntu 24.04 laptop, QNX SDP 8.0 | CMake configures (QCC 12.2.0). Compile stopped in `platform.c` (fix 1 above). |
| Cluster build with the SDK, run 2 | Ubuntu 24.04 laptop, QNX SDP 8.0 | All sources compile with `-Werror`. `cluster-core`, `ecu-sim`, `cluster-dump` and `cluster-diag` link. `cluster-unit-tests` failed to link (fix 2 above). |
| Cluster build with the SDK, run 3, fresh build folder | Ubuntu 24.04 laptop, QNX SDP 8.0 | **Pass**: 42/42, warnings as errors. `file` reports ELF 64-bit ARM aarch64 executables with QNX's loader `/usr/lib/ldqnx-64.so.2` for `cluster-core` and `cluster-unit-tests`. Built only, not run. |
| QNX quick start image (RPi4, 8.0 Build 50) written to the spare card and booted | Pi 4, real hardware, HDMI to a TV, Ethernet | Boots. The first start runs a package setup, then shows the QNX Everywhere desktop and a DHCP address. The many "time stamp … in the future" lines during that setup are harmless: the Pi has no battery-backed clock and no network time, so its clock starts behind the files' dates (it read 2 Sep 2026 on 14 Nov 2026). |
| Login secured, Pi details | Pi 4, real hardware, SSH from the Ubuntu laptop | Default passwords for `qnxuser`, `root` and VNC changed; key login with `ssh-copy-id` works. `uname -a`: QNX 8.0.0 (kernel 2026/06/05), RaspberryPi4B aarch64le. `pidin info`: 4 × Cortex-A72 at 1500 MHz, 8128 MB RAM. On this image `sudo` gives `qnxuser` root without a password, and a normal user sees only its own processes in `pidin`. |
| `cluster-unit-tests` on QNX | Pi 4 (8 GB), QNX 8.0.0, real hardware, run over SSH from the laptop | **Pass**: 71 tests from 8 suites, 9 ms. No changes were needed to run them. |
| `can-stack.sh start` on QNX, socketcan commit `9db62b47` | Pi 4, QNX 8.0.0 quick start image, run with `sudo` (2026-11-14) | **Fails, not our code.** The second io-sock starts under `/can` and the Pi's normal network is untouched, but QNX's prebuilt `mods-can.so` (socketcan commit `9db62b47`, "for 8.0.5") does not load: `unknown symbol: sockcan_protosw`. The image's io-sock does not provide that symbol. `devs-can-vcan.so` then fails too (its `sockcan_*` symbols come from `mods-can.so`), so `ifconfig vcan0 create` reports "Invalid argument": no `vcan` interface type exists. See [The CAN module and the image's io-sock](#the-can-module-and-the-images-io-sock). |
| `vcan_check_posix.sh` on QNX, socketcan commit `9db62b47` | Pi 4, QNX 8.0 | **Not run**: blocked by the CAN module not loading (row above). Run with commit `14933748` on 2026-11-17, see the last rows. |
| Simulated CAN bus over UDP: 10 new unit tests (`UdpCan.*`), whole unit suite | Cloud host, Ubuntu 24.04; gcc 13.3, clang 18.1, gcc ASan + UBSan; `ctest` in each build | **Pass**: 81/81 GoogleTest cases in each build. Real UDP sockets on 127.0.0.1. |
| `vcan_check_posix.sh` on the simulated UDP bus | Cloud host, `dash tests/integration/vcan_check_posix.sh build udp:29700`, also `ctest` (`integration.udpbus_posix`) | **Pass**: 12/12, 3 runs; interface down/up skipped (no interface). Simulated bus, not SocketCAN. |
| Build with the simulated bus through the QNX CMake path | Cloud host, stand-in for `qcc` | Compiles and links. Not a QNX build: the real one runs on the laptop. |
| Cluster build with the SDK after adding the simulated bus | Ubuntu 24.04 laptop, QNX SDP 8.0; the new project file unpacked over the old one, then `cmake --build build-qnx` | **Pass**: 23/23 steps, warnings as errors. CMake set the build up again by itself because `CMakeLists.txt` had changed. Only the harmless `lang-c++` warning. |
| `cluster-unit-tests` on QNX, with the simulated-bus tests | Pi 4 (8 GB), QNX 8.0.0, real hardware, run over SSH from the laptop (2026-11-15) | **Pass**: 81 tests from 9 suites, 487 ms. It takes longer than the 9 ms of the first run because some `UdpCan` tests wait 100 to 200 ms on purpose, to show that a frame does *not* arrive. |
| `sh vcan_check_posix.sh . udp` on QNX | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root; simulated CAN bus over loopback UDP (2026-11-15) | **Pass**: 12/12. Gauges carry the ECU data; core in RUN; diagnostics STATUS matches the bus; turn_left stalk gives a blinking left telltale (lamp on 8 and off 7 frames in 1.2 s); hazard; ECU loss gives invalid gauges, timeout, ecu_fault telltale and DEGRADED; frames with bad CRC, bad DLC and bad value rejected and counted by diagnostics COUNTERS; ECU recovery back to RUN. Interface down/up skipped: the simulated bus has no interface. **Simulated CAN bus on real Pi hardware, not SocketCAN**; no CAN hardware involved. |
| `cluster-display-lite`: 25 new unit tests (`LiteModel.*`, `LiteGauge.*`, `LiteLayout.*`, `LiteRender.*`), whole unit suite | Cloud host, Ubuntu 24.04; gcc 13.3, clang 18.1, gcc ASan + UBSan; `ctest` in each build; clang-tidy on the new C files | **Pass**: 106/106 GoogleTest cases in each build; no clang-tidy findings (after two fixes: an integer loop counter for the dial ticks, a `size_t` index in the PPM writer). |
| `vcan_check_posix.sh` on the simulated UDP bus, with `cluster-display-lite` running headless | Cloud host, `dash`, also `ctest` (`integration.udpbus_posix`), gcc and ASan + UBSan builds | **Pass**: 18/18 (the 12 bus checks and 6 display checks: ECU values, blinking left indicator, hazard, "--" and ECU fault on ECU loss, recovery, a whole 1280 x 480 snapshot); interface down/up skipped. The display drew 13 frames, 3.6 ms each on average. Simulated bus, not SocketCAN. |
| Window code (`lite_screen_qnx.c`) | Cloud host: compiled against a stand-in `screen/screen.h` with gcc and clang, all warnings as errors, and run against an in-memory stand-in for the Screen library | The frame posted to the "window" is byte for byte the same as the headless snapshot; `--fullscreen` gives 1920 x 720 at 0,180 on a 1920 x 1080 display; `--swap-rb` swaps red and blue. **Not QNX Screen**: this checks our own logic only. |
| Cluster build with the SDK, with `cluster-display-lite` | Ubuntu 24.04 laptop, QNX SDP 8.0; the new project file unpacked over the old folder, then `cmake --build build-qnx` | **Builds**: `cluster-display-lite` (167 KB) and the 106-test `cluster-unit-tests` were built and copied to the Pi. The build output itself was not recorded here, so whether `lite_screen_qnx.c` printed any warning is still to be confirmed. |
| `cluster-unit-tests` on QNX, with the display tests | Pi 4 (8 GB), QNX 8.0.0, real hardware, over SSH from the laptop (2026-11-15) | **Pass**: 106 tests from 13 suites, 761 ms. |
| `sh vcan_check_posix.sh . udp` on QNX, with `cluster-display-lite` running headless | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root; simulated CAN bus over loopback UDP (2026-11-15) | **Pass**: 18/18. The 12 bus checks as before (lamp on 7 and off 7 frames in 1.2 s), plus the 6 display checks: ECU speed/rpm/coolant shown, left indicator follows the core's blink, hazard, "--" and ECU fault on ECU loss, recovery, a whole 1280 x 480 snapshot. The display drew 13 frames, 8.96 ms average, 11.57 ms slowest, without a window. Interface down/up skipped. **Simulated CAN bus on real Pi hardware, not SocketCAN.** |
| `cluster-display-lite` window on the Pi's screen (QNX Screen) | Pi 4, QNX 8.0.0, real hardware, HDMI TV; started as `qnxuser` over SSH with `./cluster-display-lite --demo sweep` (2026-11-15) | **Works**: the TV shows the cluster with speed, rpm, RUN, IGNITION ON and coolant changing as if the vehicle were moving (seen by you, with a photo). In the photo the speed arc is blue, the LOW telltale green and the rpm red zone red, so Screen's colour order matches and `--swap-rb` is not needed. Demo frames, no CAN bus. The frame-time line for the window run was not recorded. |
| Whole bench on the Pi's screen: `cluster-core`, `ecu-sim --sweep`, `cluster-display-lite` and `cluster-dump` together | Pi 4, QNX 8.0.0, real hardware, HDMI TV; `CAN_IF=udp sh run-bench.sh` as `qnxuser` over SSH, stalk lines sent from a second SSH session (2026-11-15) | **Works**, seen by you on the TV and filmed. The needles follow the simulated ECU's sweep and the centre shows RUN and IGNITION ON. From the second session: left and right indicators blinking (timed by the core), hazard on and off, LOW with `lights=1`, HIGH with `high_beam=1`; `slay ecu-sim` gave red ECU DATA, `--` on both gauges and DEGRADED; `ecu-sim --mil` brought the gauges back and lit CHECK ENGINE; `reset` and a second hazard press turned every lamp off. The mock inputs are typed lines in a named pipe, not real switches. **Simulated CAN bus on real Pi hardware, not SocketCAN**; no GPIO and no CAN hardware involved. |
| `can-stack.sh start` on QNX, socketcan commit `14933748` | Pi 4, QNX 8.0.0 quick start image (io-sock `8.0.5-r0`), real hardware, run with `sudo` (2026-11-17) | **Works**: the new prebuilt `mods-can.so` (sha256 `f6fa7c03…5257d6`) and `devs-can-vcan.so` load into the second io-sock under `/can`, and `ifconfig` reports `vcan0: flags=41<UP,RUNNING>`. The image's io-sock was enough. |
| Frames over `vcan0`: `ecu-sim --sweep` with `cluster-dump --count 5` | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` with `SOCK=/can` (2026-11-17) | **Works**: 5 ECU frames (`0x0C0`) 20 ms apart, each with a valid checksum, counter 9 to 13. **Real QNX SocketCAN on the virtual `vcan0`**; no CAN hardware. |
| `cluster-dump --duration-ms 1000` and `vcan_check_posix.sh` on `vcan0`, before the `poll()` fix | same (2026-11-17) | **Hangs**: with nothing sending, a read on the non-blocking CAN socket waits for the next frame; Ctrl-C gives `receive error: Interrupted function call`. Cause: QNX's CAN module, see [The CAN module's non-blocking read](#the-can-modules-non-blocking-read). |
| Linux builds and tests after the `poll()` fix | Cloud host: gcc, clang, gcc ASan + UBSan | **Pass**: gcc and ASan 113 registered, clang 109; all pass except the 2 vcan tests, which skip there (no vcan in the cloud kernel). The SocketCAN path itself can't run there. |
| `sh vcan_check_posix.sh ~/cluster` on QNX over `vcan0`, with the `poll()` fix and `cluster-display-lite` running headless | Pi 4, QNX 8.0.0, real hardware, as `qnxuser` without root; programs rebuilt on the Ubuntu laptop with the SDK (2026-11-17) | **Pass**: 18/18. The core's log shows `can=vcan0`. The 12 bus checks: gauges carry the ECU data; core in RUN; diagnostics STATUS matches the bus; the turn_left stalk gives a blinking left telltale (lamp on 8 and off 7 frames in 1.2 s); hazard; ECU loss gives invalid gauges, timeout, the ecu_fault telltale and DEGRADED; frames with bad CRC, bad DLC and bad value rejected and counted by diagnostics COUNTERS; ECU recovery back to RUN. The 6 display checks: ECU speed/rpm/coolant shown, left indicator follows the core's blink, hazard, "--" and ECU fault on ECU loss, recovery, a whole 1280 x 480 snapshot. The display drew 13 frames, 9.14 ms average, 11.32 ms slowest, without a window. Interface down/up skipped (needs root). **Real QNX SocketCAN on the virtual `vcan0`**: no CAN controller, transceiver or wire involved. |
| `sudo sh vcan_check_posix.sh ~/cluster` on QNX over `vcan0` (root run, adds interface down/up), before the interface check | Pi 4, QNX 8.0.0, real hardware, as root through `sudo` (2026-11-17) | **19/21**. All 18 checks of the run above pass again (display 9.01 ms average), and traffic resumes after the interface comes back. **Fail:** "link down/up not logged" and "display: link down/up not handled": `ifconfig vcan0 down` never reached the cluster's open sockets (core statistics `link_losses=0`, `tx_fail=0`). Cause: QNX's CAN module, see [The CAN module and a downed interface](#the-can-module-and-a-downed-interface). |
| `vcan_check_posix.sh` with the interface check, on a real Linux `vcan0` | The Linux VM on your PC (Ubuntu 22.04, kernel 6.8, gcc 11.4 with `-Werror`, built by hand), user + network namespace as its root, `dash` (2026-11-17) | **Pass**: 21/21, 3 runs in a row. The core logs one "link down: Network is down" and one "link up". Linux SocketCAN, virtual `vcan0`. |
| `sudo sh vcan_check_posix.sh ~/cluster` on QNX over `vcan0`, with the interface check | Pi 4, QNX 8.0.0, real hardware, as root through `sudo`; programs rebuilt on the Ubuntu laptop with the SDK (2026-11-17) | **Pass**: 21/21. The 18 checks above, plus: interface down/up gives "link down: Network is down" and "link up" in the core's log (mode RUN to FAULT, then DEGRADED and back to RUN); traffic resumes after the interface comes back; the display shows the CAN link loss and reconnects. Core statistics: `link_losses=1`, `tx_fail=61` (frames held back while the link was down). The display drew 18 frames, 8.60 ms average, 12.40 ms slowest, without a window. **Real QNX SocketCAN on the virtual `vcan0`**: no CAN controller, transceiver or wire involved. |
| Whole bench on the TV over `vcan0` with QNX's original `mods-can.so`: `cluster-core`, `ecu-sim --sweep`, `cluster-display-lite` and `cluster-dump`, stalk lines from a second SSH session | Pi 4, QNX 8.0.0, real hardware, HDMI TV; `sh ~/cluster/run-bench.sh` as `qnxuser` over SSH (2026-11-17) | **Stops after about 6½ minutes, not our code.** The TV shows "CLUSTER DATA LOST", the decoder stops printing and the core no longer answers `cluster-diag`, while every program is still running. `SOCK=/can netstat -m`: 86,338 mbufs and 43,407 of 43,349 16 KB buffers in use, 717 MB held by the CAN stack. Cause: QNX's module never frees the loopback copy of each frame sent. See [The CAN module's loopback leak](#the-can-modules-loopback-leak). |
| The same bench with the patched module (`mods-can-leakfix.so`, sha256 `4459172a…9c1f`) | Pi 4, QNX 8.0.0, real hardware, HDMI TV; CAN stack started with `sudo sh ~/cluster/can-stack.sh start ~/cluster/leakfix` (2026-11-17) | **Works**: about 15¾ minutes until stopped with Ctrl-C (decoder clock 941,760 ms), stalk commands worked, gauge frames every 20 ms and lamp frames every 100 ms to the end; `netstat -in`: 97,990 frames sent on `vcan0` (more than twice the 43,349 that filled the stack before), 0 output errors. `netstat -m`: 38 mbufs and 15 16 KB buffers in use shortly after the start, 5 and 4 at the end. The display drew 21,157 frames in its window, 12.73 ms average, 18.96 ms slowest. **Real QNX SocketCAN on the virtual `vcan0`**, with a patched copy of QNX's module; no CAN hardware. |
