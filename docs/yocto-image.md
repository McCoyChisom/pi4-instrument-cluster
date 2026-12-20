# Yocto image for the Raspberry Pi 4

This is step 3 of the roadmap: a Yocto layer (`yocto/meta-pi4-cluster`) and a
kas configuration that build a bootable SD-card image for a Raspberry Pi 4
with the cluster core, the Qt/QML display, the SOME/IP service, systemd units
and persistent journald logging.

> **Nothing has been flashed.** The flash and first-boot sections below are
> instructions for you to follow when you choose to. Writing an image erases
> the target card completely, so use a spare SD card and keep the card with
> your current Pi OS out of the reader while you flash.

## Build status

Built successfully on 2026-11-12 on the cloud build machine (x86-64, 4 cores,
15 GB RAM, Ubuntu 24.04) with the `restricted-network.yml` overlay. Not yet
built on your PC.

| File | Size | SHA-256 |
|---|---|---|
| `pi4-cluster-image-raspberrypi4-64.rootfs.wic.xz` | 70,436,144 bytes (67 MiB); 1.23 GiB once written | `33f213fb2364129113ca797b9b708e2c69d5b6f765f9b4592c95799768018ea8` |
| `pi4-cluster-image-raspberrypi4-64.rootfs.wic.bmap` | 3,512 bytes | `8e9193c1bba7f82481061023a4f6a222b65241c7f6e199400859eeb60dbabe73` |

- Partitions: `boot` FAT32, 130 MiB, starting 4 MiB into the card; `root`
  ext4, 1123 MiB (269 MB used). The root partition is not grown to fill a
  larger card; the rest of the card stays unused.
- 149 packages. The cluster recipe compiled with no warnings. The two build
  warnings left are expected: no SSH key was given (see below), and the
  sstate mirror rarely matches without the upstream hash server (only 7% of
  tasks came from it, so most of the build was compiled locally).

> **The cloud-built image has no SSH key and root's password is locked, so
> nobody can log in to it.** It is fine for a boot and display check. For a
> login, build with your public key in `local.yml` (see
> [Build the image](#build-the-image)); only the root file system is redone,
> which takes minutes once everything else is built.

## Contents

1. [Build status](#build-status)
2. [What is in the image](#what-is-in-the-image)
3. [Selected revisions](#selected-revisions)
4. [Build the image](#build-the-image)
5. [Flash an SD card (you do this, not the build)](#flash-an-sd-card-you-do-this-not-the-build)
6. [First boot](#first-boot)
7. [Logs](#logs)
8. [Display troubleshooting](#display-troubleshooting)
9. [Going back to your current OS](#going-back-to-your-current-os)
10. [What is verified and what is not](#what-is-verified-and-what-is-not)

## What is in the image

| Area | Choice |
|---|---|
| Machine | `raspberrypi4-64` (64-bit, Cortex-A72) |
| Distro | `pi4-cluster` (Poky based, `yocto/meta-pi4-cluster/conf/distro/pi4-cluster.conf`) |
| Init | systemd |
| Graphics | Mesa with the VC4/V3D KMS driver, Qt 6.12 on EGLFS/KMS (no X11, no Wayland) |
| Kernel | `linux-raspberrypi` from meta-raspberrypi, plus `pi4-cluster-can.cfg`: SocketCAN core, `can-raw` and `vcan` as modules. No physical CAN controller driver yet. |
| Network | Ethernet with DHCP (systemd-networkd). No Wi-Fi setup, no mDNS. |
| Remote access | OpenSSH, public-key login only |
| Bench bus | `vcan0`, created at boot by systemd-networkd (`80-vcan0.netdev`) |
| Image file | `pi4-cluster-image-raspberrypi4-64.rootfs.wic.xz` plus `.wic.bmap` |

### Services

| Unit | Runs as | Starts at boot | What it does |
|---|---|---|---|
| `cluster-core.service` | `cluster` | yes | Core state machine on `${CLUSTER_CAN_IF}` (default `vcan0`), mock inputs from `/run/cluster/mock-input`, diagnostics socket `/run/cluster/core.sock`. `Type=notify` with a 2 s systemd watchdog. |
| `cluster-display.service` | `cluster-display` (groups `video`, `render`, `input`) | yes | Full-screen Qt/QML cluster on EGLFS/KMS, reading the same CAN interface. It takes over the HDMI console, so there is no login prompt on the screen. |
| `cluster-someip.service` | `cluster` | yes | vsomeip diagnostics/configuration service (0x6100/0x0001). The shipped config binds to `127.0.0.1` only. |
| `cluster-ecu-sim.service` | dynamic user | **no**, start by hand | ECU simulator sweeping speed/RPM. Hard-wired to `vcan0` so it can never transmit on a physical bus. |

All four restart on failure and run with systemd sandboxing (no capabilities,
read-only system directories, restricted socket families). The CAN interface
for the core and the display is set in `/etc/default/pi4-cluster`:

```sh
CLUSTER_CAN_IF=vcan0
```

Leave it on `vcan0`. Changing it to a physical interface belongs to step 4
and only happens after the CAN adapter, its driver and the bitrate are
confirmed and you have authorised a bench test on that bus. Never connect
this prototype to a live vehicle bus.

### Logging

journald keeps logs **persistently** in `/var/log/journal`, so they survive a
reboot or a crash (`/etc/systemd/journald.conf.d/10-pi4-cluster.conf`):

| Setting | Value | Why |
|---|---|---|
| `Storage` | `persistent` | Keep logs across boots for bench analysis |
| `SystemMaxUse` / `SystemKeepFree` | 64 MB / 256 MB | Cap the journal on a small SD card |
| `SystemMaxFileSize` | 8 MB | Rotate in small steps |
| `MaxRetentionSec` | 1 month | Old bench sessions age out |
| `SyncIntervalSec` | 1 min | Fewer SD-card writes; `crit` and higher are still synced at once |
| `RateLimitIntervalSec` / `RateLimitBurst` | 30 s / 2000 | Room for a verbose (`-v`) core without losing messages |
| `ForwardToSyslog` / `ForwardToConsole` | no | Only the journal |

Each service logs to the journal under its own identifier (`cluster-core`,
`cluster-display`, `cluster-someip`, `cluster-ecu-sim`). There is no syslog
daemon and no `/var/log/messages`: the journal is the only copy.

### Accounts and SSH

- No password is built into the image. Root's password is locked unless you
  set `CLUSTER_ROOT_PASSWORD_HASH` (a SHA-512 crypt hash, never the password
  itself), which only matters for the serial console.
- SSH accepts public keys only (`/etc/ssh/sshd_config.d/10-pi4-cluster.conf`:
  `PasswordAuthentication no`, `KbdInteractiveAuthentication no`,
  `PermitRootLogin prohibit-password`).
- Your public key is copied to `/root/.ssh/authorized_keys` at build time from
  `CLUSTER_SSH_AUTHORIZED_KEYS_FILE`. The build refuses a file that contains a
  private key. **An image built without a key has no SSH login at all**, and
  the build prints a warning.

## Selected revisions

Every layer is pinned to an exact commit in `yocto/kas/pi4-cluster.yml`.

| Component | Version | Commit | Why this one |
|---|---|---|---|
| Yocto Project (bitbake, openembedded-core, meta-yocto) | 6.0.4 "wrynose" | bitbake `51fd94a6`, oe-core `0f03c732`, meta-yocto `7c25b111` | 6.0 is the current Yocto LTS; 6.0.4 is its latest point release. 6.1 is newer but not LTS. |
| meta-openembedded (meta-oe, meta-python) | wrynose branch | `c0fcd7cc` | Needed by meta-qt6 (and for `can-utils`) |
| meta-raspberrypi | wrynose branch | `91958839` | BSP for the Pi 4 |
| meta-qt6 | v6.12.0 | `30756ca3` | Qt 6.12 is the current Qt LTS series and its layer supports wrynose. The Qt 6.8 LTS layer branch now pins commercial-only Qt releases that are not in the public repositories. |
| vsomeip | 3.7.6 | `4187431d` | Same revision as the development build and CI (own recipe in this layer; meta-networking ships 3.5.11) |
| kas | 4.8 | — | Build tool that checks out and configures the layers |

## Build the image

### Build host

- Linux on x86-64. Ubuntu 22.04/24.04 or Debian 12 are supported by Yocto 6.0.
  On Windows, use WSL2 with Ubuntu and keep the build **inside** the WSL file
  system (for example `~/yocto`), never under `/mnt/c`.
- At least 4 cores and 16 GB of RAM; more cores make it much faster.
- Plan for 100 GB of free disk. The layer already keeps the build small:
  `rm_work` deletes each recipe's work files once it is packaged, git
  sources are shallow, and the target Qt modules are built without
  precompiled headers (with them, Qt Declarative alone needs over 10 GB).
  The cloud build fitted in about 40 GB only by deleting downloads and
  intermediate files while it ran, which you shouldn't have to do.
- The first build takes several hours (7 hours on the 4-core cloud machine,
  including restarts). Rebuilds after a code change take minutes.
- Packages (Ubuntu/Debian), from the Yocto 6.0 host requirements:

```sh
sudo apt install build-essential chrpath cpio debianutils diffstat file gawk \
    gcc git iputils-ping libacl1 liblz4-tool locales python3 python3-git \
    python3-jinja2 python3-pexpect python3-pip python3-subunit python3-venv \
    socat texinfo unzip wget xz-utils zstd
sudo locale-gen en_US.UTF-8
```

### Steps

The repository must be a git checkout: kas finds the layer relative to the
repository root. Run kas from a separate work directory; it clones the other
layers and creates `build/` there, not inside the repository.

```sh
mkdir -p ~/yocto && cd ~/yocto
git clone https://github.com/<your-account>/pi4-instrument-cluster.git
python3 -m venv kasenv && . kasenv/bin/activate && pip install kas==4.8

# Your SSH public key (and optionally a console password hash):
cp pi4-instrument-cluster/yocto/kas/local.yml.example pi4-instrument-cluster/yocto/kas/local.yml
nano pi4-instrument-cluster/yocto/kas/local.yml     # set the path to your .pub key

kas build pi4-instrument-cluster/yocto/kas/pi4-cluster.yml:pi4-instrument-cluster/yocto/kas/local.yml
```

`local.yml` is in `.gitignore`. It only holds the *path* to your public key,
never a private key or a password.

The image ends up in `build/tmp/deploy/images/raspberrypi4-64/`:

```
pi4-cluster-image-raspberrypi4-64.rootfs.wic.xz     # the SD-card image
pi4-cluster-image-raspberrypi4-64.rootfs.wic.bmap   # block map for bmaptool
```

Rebuilding after a code change: `kas build ...` again. The application recipe
uses the repository itself as its source (`externalsrc`), so edited sources
are picked up automatically.

Opening a shell with the build environment, for example to rebuild one recipe:

```sh
kas shell pi4-instrument-cluster/yocto/kas/pi4-cluster.yml:pi4-instrument-cluster/yocto/kas/local.yml
bitbake instrument-cluster
```

### Restricted networks

`yocto/kas/restricted-network.yml` is an optional overlay for build machines
that can't reach the usual source servers (it was used for the cloud build):
layers and Qt come from their official GitHub mirrors (same commits),
sources come from the Yocto Project source mirror first, plain HTTP
downloads are switched to HTTPS, and prebuilt native tools are taken from the
Yocto Project sstate mirror when they match.

```sh
kas build pi4-instrument-cluster/yocto/kas/pi4-cluster.yml:pi4-instrument-cluster/yocto/kas/restricted-network.yml:pi4-instrument-cluster/yocto/kas/local.yml
```

## Flash an SD card (you do this, not the build)

Before you start:

- Use a **spare** microSD card (8 GB or larger). Everything on it is erased.
- Take the card with your current Pi OS out of the Pi and keep it away from
  the card reader, so it can't be picked by mistake. This image does not
  touch the Pi's bootloader EEPROM, so your current card boots exactly as
  before when you put it back.
- Unplug other USB drives from the computer while flashing.

### Windows: Raspberry Pi Imager

1. Install Raspberry Pi Imager from raspberrypi.com and start it.
2. **Device:** Raspberry Pi 4.
3. **Operating system:** scroll down to **Use custom** and select
   `pi4-cluster-image-raspberrypi4-64.rootfs.wic.xz` (if the file doesn't show,
   switch the file-type filter to all files).
4. **Storage:** pick the spare card. Check that the size shown matches the
   card. If more than one device is listed, stop and remove the others.
5. When Imager asks whether to apply OS customisation settings, choose
   **No**. Those settings are for Raspberry Pi OS; this image has its own
   users, SSH keys and network setup, and the customisation script would
   change its boot files.
6. Confirm, let it write and verify, then eject the card.

### Linux: bmaptool

`bmaptool` writes only the blocks that hold data, so it's faster than `dd`.

```sh
sudo apt install bmap-tools

# 1. List disks WITHOUT the card, then again WITH it. The new entry is the card.
lsblk -d -o NAME,SIZE,MODEL,TRAN,RM
#    ...insert the card...
lsblk -d -o NAME,SIZE,MODEL,TRAN,RM

# 2. Unmount anything the desktop mounted from it (replace sdX with the card).
sudo umount /dev/sdX?* 2>/dev/null

# 3. Write. Double-check sdX first: it must be the card, never your system disk.
cd ~/yocto/build/tmp/deploy/images/raspberrypi4-64
sudo bmaptool copy --bmap pi4-cluster-image-raspberrypi4-64.rootfs.wic.bmap \
    pi4-cluster-image-raspberrypi4-64.rootfs.wic.xz /dev/sdX
sync
```

The card then has two partitions: `boot` (FAT, firmware, kernel,
`config.txt`, `cmdline.txt`) and `root` (ext4).

## First boot

### Connect

1. Pi powered off. Insert the newly written card.
2. Ethernet cable to a router or switch with DHCP on your bench network.
3. Optional display on **HDMI0**, the micro-HDMI port next to the USB-C power
   socket. It shows the boot messages and then the cluster, not a login
   prompt.
4. Optional serial console with a **3.3 V** USB-to-TTL adapter (never 5 V or
   RS-232 levels): adapter GND to header pin 6, adapter RX to pin 8
   (GPIO14, TXD), adapter TX to pin 10 (GPIO15, RXD). Leave the adapter's
   VCC/5 V pin unconnected. Settings: 115200 baud, 8N1.
5. Nothing else on the GPIO header, and no CAN adapter yet.
6. Power with a 5 V / 3 A USB-C supply.

The first boot takes longer than later ones: systemd generates the SSH host
keys and creates the persistent journal.

### Log in

1. Find the Pi's address in your router's DHCP client list (the hostname is
   `raspberrypi4-64`), or on the serial console with `ip -4 addr show eth0`
   (console login needs `CLUSTER_ROOT_PASSWORD_HASH`).
2. Connect with the key you built in:

   ```sh
   ssh root@<address-of-the-pi>
   ```

   On the first connection SSH shows the host key fingerprint. If you have the
   serial console, compare it with
   `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub` before you answer yes.

### Check the system

| Command | Expected |
|---|---|
| `systemctl is-system-running` | `running`. `degraded` means a unit failed: see `systemctl --failed`. Without a screen attached, `cluster-display` may be the one. |
| `systemctl status cluster-core cluster-someip cluster-display` | `active (running)` for each |
| `ip -details link show vcan0` | `vcan` link, state `UNKNOWN` with `UP` in the flags (normal for vcan) |
| `journalctl -b -u cluster-core` | Startup lines, no repeated restarts |
| `cluster-diag --socket /run/cluster/core.sock STATUS` | Core status: CAN link up on vcan0, no ECU frames yet |
| `journalctl --disk-usage` and `ls /var/log/journal` | A journal directory exists (persistent logging) |

### Bench demo on vcan0

Everything here stays on the virtual bus inside the Pi.

```sh
systemctl start cluster-ecu-sim        # fake ECU: speed 0-200 km/h, 800-6800 rpm
cluster-dump --can vcan0               # decoded frames; Ctrl-C to stop
candump vcan0                          # raw frames; Ctrl-C to stop

# Mock stalks (one command per line)
echo "ignition=1"   > /run/cluster/mock-input
echo "lights=1"     > /run/cluster/mock-input
echo "turn_left=1"  > /run/cluster/mock-input
echo "press hazard" > /run/cluster/mock-input
echo "reset"        > /run/cluster/mock-input

cluster-diag --socket /run/cluster/core.sock STATUS
cluster-diag --socket /run/cluster/core.sock COUNTERS

systemctl stop cluster-ecu-sim         # the display shows "--" and the ECU fault
```

SOME/IP from the Pi itself:

```sh
su -s /bin/sh cluster -c 'VSOMEIP_CONFIGURATION=/etc/cluster/vsomeip-client.json cluster-someip-client status'
```

Run the client as the `cluster` user, as above, not as root. vsomeip keeps a
lock file, `/tmp/cluster.lck`, that belongs to whoever created it first. If
root runs the client while `cluster-someip` is stopped, the lock becomes
root's and the service then fails to start with `Could not open
/tmp/cluster.lck: errno 13` (seen in emulation). To recover:

```sh
systemctl stop cluster-someip
rm -f /tmp/cluster.lck /tmp/cluster-*
systemctl start cluster-someip
```

## Logs

```sh
journalctl -b                          # everything from this boot
journalctl -b -1                       # the previous boot (kept on the card)
journalctl -u cluster-core -f          # follow one service
journalctl -b -p warning               # warnings and errors only
journalctl --list-boots
journalctl --disk-usage

# Save a boot's log and copy it to your computer
journalctl -b -o short-iso-precise > /tmp/boot.log
scp root@<address-of-the-pi>:/tmp/boot.log .
```

More detail from the core: `systemctl edit cluster-core`, then add

```ini
[Service]
ExecStart=
ExecStart=/usr/bin/cluster-core --can ${CLUSTER_CAN_IF} --input mock --mock-fifo /run/cluster/mock-input --diag-socket /run/cluster/core.sock -v
```

and `systemctl restart cluster-core`.

## Display troubleshooting

The display has only been rendered offscreen so far, never on a real screen
(see [What is verified](#what-is-verified-and-what-is-not)). If the screen
stays black:

1. `journalctl -b -u cluster-display` shows Qt's error.
2. No screen attached: the service keeps restarting. Stop it with
   `systemctl stop cluster-display` (or `systemctl disable --now cluster-display`).
3. Check that the KMS driver is loaded and a connector is connected:

   ```sh
   ls -l /dev/dri/ /dev/dri/by-path/
   grep . /sys/class/drm/card*-*/status
   ```

4. The Pi 4 has two DRM devices: V3D (rendering only) and VC4 (the one with
   HDMI connectors). If Qt opens the wrong one ("no connectors" or "Could not
   find DRM device"), point it at the card whose connector shows `connected`:

   ```sh
   mkdir -p /etc/cluster
   echo '{ "device": "/dev/dri/cardN" }' > /etc/cluster/eglfs-kms.json   # N from step 3
   systemctl edit cluster-display     # add the two lines below
   #   [Service]
   #   Environment=QT_QPA_EGLFS_KMS_CONFIG=/etc/cluster/eglfs-kms.json
   systemctl restart cluster-display
   ```

5. The layout is designed for 1280×480. Other resolutions are shown full
   screen at the monitor's native mode.

## Going back to your current OS

Power off, swap the cards back. The image changes nothing outside the card
it was written to: it doesn't include `rpi-eeprom` or EEPROM update files, so
the Pi's bootloader and boot order stay as they are.

## What is verified and what is not

**No test has run on real hardware yet.** Nothing has been flashed, and the
image has never booted on a Raspberry Pi. Everything below was checked on the
cloud build machine (x86-64).

### Checked by inspecting the built image (no execution)

The `.wic` file was unpacked and both partitions were read directly.

| Check | Result |
|---|---|
| Partition table | FAT32 `boot` and ext4 `root` as listed under [Build status](#build-status) |
| Boot files | `kernel8.img`, the BCM2711 device trees and the firmware are present; no `recovery.bin` or EEPROM update files |
| `config.txt` / `cmdline.txt` | `enable_uart=1`, `dtoverlay=vc4-kms-v3d`; `console=serial0,115200 root=/dev/mmcblk0p2 rootfstype=ext4 rootwait` |
| Enabled units | `cluster-core`, `cluster-display`, `cluster-someip`, `systemd-networkd`, `sshd.socket`, `serial-getty@ttyS0`; `cluster-ecu-sim` not enabled; `getty@tty1` is overridden by the display |
| Logging | journald drop-in in place, `/var/log/journal` exists (group `systemd-journal`), `/var/log` is a real directory on the card, no syslog daemon |
| Network | `80-vcan0.netdev`/`.network`, `vcan` in `modules-load.d`, DHCP on wired Ethernet |
| SSH | Key-only drop-in present and included by `sshd_config` |
| Accounts | Root password locked; users `cluster` and `cluster-display` (`video`, `render`, `input`) |
| Contents | All cluster binaries, Qt EGLFS/KMS platform plugins, fonts, `can-utils`, `iproute2` |
| CAN interface | `/etc/default/pi4-cluster` sets `CLUSTER_CAN_IF=vcan0` |

### Run under emulation (the Pi's ARM64 binaries on x86 with qemu user mode)

This runs the programs from the image, with the image's own libraries, but
not its kernel, systemd or drivers.

| Test | Result |
|---|---|
| `cluster-core` start-up | Starts, enters `FAULT` (no ECU), and keeps retrying because the emulated system has no CAN support |
| `cluster-display --demo static` | Rendered offscreen with software rendering at 1280×480; the picture shows the static demo values (89 km/h, 2500 rpm, RUN, lamps) with the fonts from the image |
| SOME/IP service and client (vsomeip 3.7.6, Boost 1.90 from the image) | `status` returned `E_OK`; `set debounce_ms 30` was applied by the core |
| Client run as the service user, and as root, while the service runs | Both returned `E_OK` |
| Service started after root had created `/tmp/cluster.lck` | Failed with `errno 13`, hence the note under [Bench demo](#bench-demo-on-vcan0) |

The same code was tested natively in step 2 (container ctest, plus 71/71 unit
tests and 20/20 vcan integration tests in the Linux VM on your PC); see the
README.

### Not verified yet

- Booting on a Raspberry Pi 4: firmware, kernel, device tree, systemd start-up
  order, the watchdog.
- The display on a real screen through EGLFS/KMS and the GPU, and its frame
  rate.
- `vcan0` created at boot and CAN traffic on the target.
- DHCP, SSH login with a key, the serial console.
- Journal persistence across a reboot on the SD card.
- Flashing with Raspberry Pi Imager or bmaptool.
- Any physical CAN adapter, stalk input or GPIO wiring (step 4, after you've
  confirmed the hardware).
