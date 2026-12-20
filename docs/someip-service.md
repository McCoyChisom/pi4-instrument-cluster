# SOME/IP ClusterDiagnostics service (v1.0)

The SOME/IP interface is for **diagnostics and configuration only**. Cluster
data (speed, RPM, telltales) never goes through it: that data travels from
`cluster-core` to the display over SocketCAN (see `can-protocol.md`).

```
  SOME/IP client ──(UDP 30510 / SD 30490, or vsomeip local IPC)──► cluster-someip (C++, vsomeip 3.7.6)
                                                                        │ UNIX SOCK_SEQPACKET
                                                                        │ /run/cluster/core.sock
                                                                        ▼ text request / reply
                                                                   cluster-core (C)
```

vsomeip is C++, so it runs in its own process (`someip/src/service_main.cpp`).
That process talks to the C core over the core's local diagnostics socket
(`core/src/diag.c`, `core/src/diag_server.c`). The core has no C++ or vsomeip
dependency. If `cluster-someip` crashes or is stopped, the core and the
display carry on unaffected.

## Service identification

| Item | Value |
|---|---|
| Service ID | `0x6100` (ClusterDiagnostics) |
| Instance ID | `0x0001` |
| Interface version | major 1, minor 0 |
| vsomeip application (service) | `cluster-someip`, client ID `0x6101`, routing manager |
| vsomeip application (test client) | `cluster-someip-client`, client ID `0x6102` |
| Unreliable (UDP) port | 30510 |
| Service discovery | enabled; multicast `224.244.224.245`, port 30490 (vsomeip defaults) |
| Unicast address | `127.0.0.1` in the shipped config. **On the Pi, set it to the Pi's own IP address** so other machines can reach the service. |

The service ID is chosen from a range with no special meaning, for this
prototype. Change it here, in `someip/src/service_ids.hpp` and in the JSON
configs together.

## Byte order

SOME/IP payloads use **big-endian** (network byte order), as the SOME/IP
serialization rules require. This differs from the CAN messages, which are
little-endian.

## Methods

All methods are request/response (`MT_REQUEST` → `MT_RESPONSE`). The requests
for methods 0x0001–0x0010 carry an empty payload; a request with a payload
gets `E_MALFORMED_MESSAGE`.

| ID | Name | Request payload | Response payload |
|---|---|---|---|
| `0x0001` | GetVersion | — | 4 bytes: u8 major, u8 minor, u8 patch, u8 diag_protocol |
| `0x0002` | GetStatus | — | `Status` (14 bytes, see below) |
| `0x0003` | GetCounters | — | 15 × u32 (60 bytes), in the order given below |
| `0x0004` | ResetCounters | — | empty |
| `0x0010` | GetConfig | — | 5 bytes: u16 debounce_ms, u16 ignition_debounce_ms, u8 log_level |
| `0x0011` | SetConfig | 3 bytes: u8 key, u16 value | 1 byte result: 0 = ok, 1 = bad_key, 2 = bad_value |

SetConfig keys:

| Key | Name | Allowed values | Effect |
|---|---|---|---|
| 1 | `debounce_ms` | 5–200, multiple of 5 | Stable time for every stalk and switch except ignition |
| 2 | `ignition_debounce_ms` | 5–500, multiple of 5 | Stable time for the ignition input |
| 3 | `log_level` | 3 (err), 4 (warning), 6 (info), 7 (debug) | Core log verbosity |

Configuration changes apply immediately. They are **not persisted**: the
core starts with its defaults (20 / 50 ms, level 6) after every restart.

### `Status` structure (14 bytes)

| Offset | Size | Field | Values |
|---|---|---|---|
| 0 | u8 | mode | 0 INIT, 1 RUN, 2 DEGRADED, 3 FAULT |
| 1 | u8 | ecu | 0 waiting, 1 valid, 2 timeout |
| 2 | u8 | can_link | 0 down, 1 up |
| 3 | u8 | flags | bit0 ignition, bit1 hazard, bit2 high_beam, bit3 low_beam, bit4 mil, bit5 ecu_fault, bit6 input_fault, bit7 reserved (0) |
| 4 | u8 | turn | 0 off, 1 left, 2 right, 3 hazard |
| 5 | u8 | reserved | 0 |
| 6 | u16 | speed | 0.01 km/h, `0xFFFF` = invalid |
| 8 | u16 | rpm | 1 rpm, `0xFFFF` = invalid |
| 10 | u32 | uptime_ms | Core uptime |

### Counter order (GetCounters)

`rx_ok, bad_dlc, bad_crc, bad_value, repeated, sequence_errors, lost_frames,
timeouts, input_read_errors, foreign_frames, tx_ok, tx_dropped, tx_failed,
link_losses, reopen_ok`. Their meanings are in `can-protocol.md`, "Error
handling".

## Events

| Event ID | Eventgroup | Name | Payload | When |
|---|---|---|---|---|
| `0x8001` | `0x0001` | StatusChanged | `Status` (14 bytes) | When any discrete field changes (mode, ecu, link, flags, turn) and every 1000 ms. Speed, rpm and uptime alone do not trigger an event. |

The service reads the core's status every 100 ms, so an event follows a
state change within about 100 ms. While the core is unreachable, no events
are sent.

## Return codes

| Situation | Message type | Return code |
|---|---|---|
| Success | `MT_RESPONSE` | `E_OK` (SetConfig also reports its own result byte) |
| Request has a wrong payload length | `MT_ERROR` | `E_MALFORMED_MESSAGE` |
| `cluster-core` not running, or no answer within 500 ms | `MT_ERROR` | `E_NOT_REACHABLE` |
| Core answered something the adapter can't parse | `MT_ERROR` | `E_NOT_OK` |

## Configuration files

| File | Installed at | Purpose |
|---|---|---|
| `someip/config/vsomeip-cluster.json` | `/etc/cluster/vsomeip-cluster.json` | Service process; also the vsomeip routing manager on the device |
| `someip/config/vsomeip-client.json` | `/etc/cluster/vsomeip-client.json` | Local test client on the same device |

Run each process with `VSOMEIP_CONFIGURATION=<file>`. Clients on the same
device communicate through vsomeip's local IPC (UNIX sockets, named after the
`"network"` key). A client on another machine needs its own vsomeip
configuration with its own unicast address. It finds the service through SD
on the multicast group above, so UDP 30490 and 30510 must be allowed through
any firewall in between.

## Core diagnostics socket (internal interface)

`cluster-someip` maps each method to a single text request on
`/run/cluster/core.sock` (`AF_UNIX`, `SOCK_SEQPACKET`, mode 0660):

| SOME/IP method | Core request | Example reply |
|---|---|---|
| GetVersion | `VERSION` | `OK version=0.2.0 diag_protocol=1 can_protocol=0.1` |
| GetStatus / StatusChanged | `STATUS` | `OK mode=RUN ecu=valid link=up ignition=1 turn=1 hazard=0 … uptime_ms=1234` |
| GetCounters | `COUNTERS` | `OK rx_ok=… tx_ok=…` |
| ResetCounters | `RESET_COUNTERS` | `OK` |
| GetConfig | `GET_CONFIG` | `OK debounce_ms=20 ignition_debounce_ms=50 log_level=6` |
| SetConfig | `SET debounce_ms=30` | `OK` or `ERR bad_value …` |

Errors take the form `ERR <code> <text>`, where `<code>` is one of
`unknown_request`, `bad_key`, `bad_value`, `too_long` or `busy`. The core
serves up to 4 clients and answers from its 5 ms main loop, with a bounded
amount of work per tick so diagnostics cannot delay the CAN schedule. For
bench use, `cluster-diag STATUS` sends the same requests without SOME/IP.

## Trying it out

```sh
# terminal 1: core (CAN optional; without it the mode is FAULT)
./build/cluster-core --can vcan0 --mock-fifo /tmp/in --diag-socket /tmp/core.sock
# terminal 2: SOME/IP service
VSOMEIP_CONFIGURATION=someip/config/vsomeip-cluster.json ./build/someip/cluster-someip --core-socket /tmp/core.sock
# terminal 3: client
export VSOMEIP_CONFIGURATION=someip/config/vsomeip-client.json
./build/someip/cluster-someip-client status
./build/someip/cluster-someip-client set debounce_ms 30
./build/someip/cluster-someip-client subscribe 5000      # then: echo "press hazard" > /tmp/in
```
