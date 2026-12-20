# Bench cluster CAN protocol (v0.1)

This is a **bench protocol** defined for this prototype. It is not taken from
any vehicle manufacturer's DBC file and must not be put on a vehicle bus. If a
real vehicle or ECU is used later, its own message definitions replace the
`ECU_POWERTRAIN` frame below, after the exact definitions are confirmed.

The source of truth in code is `core/include/cluster/can_codec.h`. Keep the
two in sync. The unit tests in `tests/unit/test_can_codec.cpp` check the byte
layouts given here.

## Bus parameters

| Parameter | Value |
|---|---|
| Frame format | Classic CAN 2.0A, 11-bit identifiers, data frames only (no RTR, no CAN FD) |
| DLC | 8 for every message. Any other DLC is rejected. |
| Bitrate | Development uses `vcan`, which has no bitrate. **Physical bitrate: not set yet** (needs your adapter and any other nodes on the bench). 500 kbit/s is the planned default. |
| Byte order | Little-endian (Intel) for all multi-byte signals. Byte 0 is the first data byte on the wire. |
| Bit numbering | Bit 0 is the least significant bit of a byte. |
| Interfaces | `vcan0` for development and CI. A physical `can0` is used only after the adapter, driver and bitrate are confirmed and a bench test is authorised. |

## Identifier overview

| ID | Name | Sender → Receiver | Cycle | Timeout at receiver |
|---|---|---|---|---|
| `0x0C0` | `ECU_POWERTRAIN` | ECU (on the bench: `ecu-sim`) → `cluster-core` | 20 ms | 100 ms (5 cycles) |
| `0x310` | `CLUSTER_GAUGES` | `cluster-core` → display | 20 ms | 100 ms |
| `0x311` | `CLUSTER_TELLTALES` | `cluster-core` → display | 100 ms, plus on change (at least 10 ms apart) | 300 ms |

Lower IDs win arbitration, so the ECU input outranks the cluster's own outputs.

## Common end-to-end protection (bytes 6 and 7 of every message)

| Byte | Bits | Signal | Description |
|---|---|---|---|
| 6 | 0–3 | `alive_counter` | Increments by 1 per transmission, modulo 16 |
| 6 | 4–7 | reserved | Must be 0. Otherwise the frame is rejected as `bad_value`. |
| 7 | 0–7 | `crc` | CRC-8 SAE J1850 over **[low byte of CAN ID, data[0..6]]** |

CRC-8 SAE J1850 parameters: polynomial `0x1D`, initial value `0xFF`, final XOR
`0xFF`, no reflection. The check value for ASCII `"123456789"` is `0x4B`.
Including the low byte of the ID means a payload received under the wrong
identifier fails the CRC.

## `0x0C0` ECU_POWERTRAIN

| Byte | Bits | Signal | Type | Scale / unit | Range | Invalid |
|---|---|---|---|---|---|---|
| 0–1 | 16 | `engine_speed` | u16 LE | 0.25 rpm/bit | 0 … 60000 raw (0 … 15000 rpm) | `0xFFFF` |
| 2–3 | 16 | `vehicle_speed` | u16 LE | 0.01 km/h/bit | 0 … 40000 raw (0 … 400.00 km/h) | `0xFFFF` |
| 4 | 8 | `coolant_temp` | u8 | 1 °C/bit, offset −40 | 0 … 215 raw (−40 … 175 °C) | `0xFF` |
| 5 | 0 | `mil_request` | bool | 1 = malfunction lamp requested | | |
| 5 | 1 | `engine_running` | bool | | | |
| 5 | 2–7 | reserved | | must be 0 | | |
| 6 | | `alive_counter` + reserved | | see above | | |
| 7 | | `crc` | | see above | | |

Reference frame (also a unit test): 2500 rpm, 88.50 km/h, 90 °C, engine running,
MIL off, counter 1:

```
0C0#1027922282020167
```

You can send it by hand on `vcan0` with `cansend vcan0 0C0#1027922282020167`.
`can-utils` is required for this.

## `0x310` CLUSTER_GAUGES

| Byte | Bits | Signal | Type | Scale / unit | Range | Invalid |
|---|---|---|---|---|---|---|
| 0–1 | 16 | `vehicle_speed` | u16 LE | 0.01 km/h/bit | 0 … 40000 raw | `0xFFFF` |
| 2–3 | 16 | `engine_speed` | u16 LE | 1 rpm/bit (rounded from 0.25 rpm input) | 0 … 15000 | `0xFFFF` |
| 4 | 8 | `coolant_temp` | u8 | 1 °C/bit, offset −40 | 0 … 215 | `0xFF` |
| 5 | 0 | `ecu_timeout` | bool | ECU data missing (timeout or never received after startup grace) | | |
| 5 | 1 | `ecu_errors` | bool | A malformed or out-of-sequence ECU frame was seen in the last 1 s | | |
| 5 | 2–7 | reserved | | 0 | | |
| 6–7 | | counter / CRC | | see above | | |

While ECU data is not valid, all three gauge signals carry their invalid
value. The display must show "--" for invalid values and must never show
zero in their place.

## `0x311` CLUSTER_TELLTALES

| Byte | Bit | Signal | Description |
|---|---|---|---|
| 0 | 0 | `turn_left_lamp` | Left indicator lamp lit (the current blink phase, computed by the core) |
| 0 | 1 | `turn_right_lamp` | Right indicator lamp lit |
| 0 | 2 | `high_beam` | High beam telltale |
| 0 | 3 | `low_beam` | Low beam / lights-on telltale |
| 0 | 4 | `hazard_active` | Hazard mode latched |
| 0 | 5 | `mil` | Malfunction indicator (from ECU, only while ECU data is valid) |
| 0 | 6 | `ecu_comm_fault` | ECU_POWERTRAIN timed out |
| 0 | 7 | `input_fault` | Implausible stalk combination (left and right together) or input HAL read failure |
| 1 | 0–1 | `turn_request` | 0 = off, 1 = left, 2 = right, 3 = hazard |
| 1 | 2 | `flash_to_pass` | Flash-to-pass held |
| 1 | 3 | `ignition_on` | Ignition (KL15) input on |
| 1 | 4–7 | reserved | 0 |
| 2 | 0–7 | `core_mode` | 0 = INIT, 1 = RUN, 2 = DEGRADED, 3 = FAULT. Values above 3 are rejected. |
| 3–5 | | reserved | 0 |
| 6–7 | | counter / CRC | see above |

The core sends this message on change, for example on every blink-lamp edge,
so the display's indicator follows the core's 1.5 Hz blink without running a
timer of its own.

## Timing summary

| Item | Value |
|---|---|
| Input sampling | 5 ms |
| Debounce | 4 consecutive samples (20 ms) for stalks and switches, 10 (50 ms) for ignition |
| Core main loop | 5 ms, absolute-deadline schedule on `CLOCK_MONOTONIC` |
| Blinker | 666 ms period, 333 ms on (about 90 flashes per minute). The lamp is lit as soon as a blink source starts. |
| Stalk-to-telltale latency | ≤ 30 ms in the unit test (20 ms debounce plus one tick), excluding display rendering |
| Startup grace | 500 ms before a missing ECU counts as `ecu_comm_fault` |

## Error handling

Receiving `ECU_POWERTRAIN` (in `core/src/rx_monitor.c`):

| Condition | Action |
|---|---|
| Wrong DLC | Drop. Counts as `bad_dlc` and sets `ecu_errors` for 1 s. |
| CRC mismatch | Drop. Counts as `bad_crc` and sets `ecu_errors`. |
| Reserved bit set or value out of range | Drop. Counts as `bad_value` and sets `ecu_errors`. |
| Counter delta 0 (repeated frame) | Drop. Counts as `repeated`. Does not refresh the timeout. |
| Counter delta 2–3 | Accept. Counts the missing frames as `lost_frames`. |
| Counter delta > 3 | Drop and resync to the new counter. Counts as `sequence_errors`. |
| No accepted frame for 100 ms | TIMEOUT: gauges become invalid, `ecu_timeout`/`ecu_comm_fault` are set and the mode is DEGRADED. |
| Recovery from TIMEOUT | Needs 2 consecutive accepted frames. Any bad frame restarts the count. |
| Frames with other IDs | Filtered by the socket. Any that get through are ignored (counted as `foreign_frames`). |

Transport (in `core/src/can_link.c`):

| Error | Classification | Action |
|---|---|---|
| `EAGAIN`, `ENOBUFS`, `EINTR` | Transient (TX queue full) | Drop that frame (`tx_dropped`). The link stays up and the next cycle sends fresh data. |
| `ENETDOWN`, `ENODEV`, `ENXIO`, `EBADF`, `EIO`, bus-off error frame | Link lost | The link goes DOWN, `core_mode` becomes FAULT, the socket is reopened every 1 s, and an `ERR` is logged. |
| Interface missing at startup | Link lost | The core keeps running and retries every 1 s, so the service starts even before `can0`/`vcan0` exists. |

Input HAL: a read failure keeps the last debounced state, sets
`input_fault` and puts the core in DEGRADED until reads succeed again.

## Display-side expectations (step 2)

The display decodes these frames with the same `cluster_proto` C library. It
applies the timeouts above: gauges are shown as "--" after 100 ms without a
valid `CLUSTER_GAUGES` frame, and a "cluster data lost" state is shown after
300 ms without `CLUSTER_TELLTALES`.
