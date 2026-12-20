/*
 * can_transport.h - CAN transport abstraction and link supervision.
 *
 * Backends:
 *   - SocketCAN (can_socketcan.c): Linux PF_CAN/CAN_RAW on vcan0 or can0.
 *   - Simulated bus over loopback UDP (can_udp.c): bus name "udp" or "udp:PORT".
 *   - Mock (tests/unit/mock_transport.c): in-memory queues with fault injection.
 *
 * Error handling contract (see docs/can-protocol.md "Error handling"):
 *   send/recv return 0 / 1 on success and -errno on failure.
 *   -EAGAIN, -ENOBUFS  : transient (TX queue full). Frame dropped, link stays up.
 *   -ENETDOWN, -ENODEV, -ENXIO, -EBADF, -EIO, CL_ERR_BUS_OFF : link lost.
 *     The link goes DOWN and reopen() is attempted every CL_LINK_RETRY_MS.
 */
#ifndef CLUSTER_CAN_TRANSPORT_H
#define CLUSTER_CAN_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cluster/can_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CL_LINK_RETRY_MS 1000u
#define CL_ERR_BUS_OFF   10001 /* positive code returned negated by backends */

typedef struct cl_can_transport {
    const char *name;
    int (*send)(struct cl_can_transport *t, const cl_can_frame_t *f);
    /* 1 = frame received, 0 = nothing pending, <0 = -errno */
    int (*recv)(struct cl_can_transport *t, cl_can_frame_t *f);
    int (*reopen)(struct cl_can_transport *t);
    void (*close)(struct cl_can_transport *t);
    void *ctx;
} cl_can_transport_t;

/* ---- SocketCAN backend ------------------------------------------------------ */
/* Opens a non-blocking CAN_RAW socket on ifname with an RX filter accepting
 * only the given identifiers (rx_ids may be NULL/0 to accept everything).
 * Returns 0 or -errno. The transport may be retried later via reopen(). */
int cl_socketcan_open(cl_can_transport_t *t, const char *ifname, const uint32_t *rx_ids, size_t n_rx_ids);
/* File descriptor for poll(), or -1 when down. */
int cl_socketcan_fd(const cl_can_transport_t *t);

/* ---- Simulated CAN bus over loopback UDP (can_udp.c) ------------------------- */
/* A stand-in for vcan where no virtual CAN driver works (QNX quick start image,
 * docs/qnx.md). Bus names: "udp" or "udp:PORT". A bus is CL_UDPCAN_SLOTS UDP
 * ports on 127.0.0.1 from its base port; each program binds one and sends every
 * frame to the others. Nothing leaves the machine. Not CAN: no arbitration, no
 * bus errors, no interface down/up. */
#define CL_UDPCAN_DEFAULT_PORT 29500u
#define CL_UDPCAN_SLOTS 8u
/* True for "udp" and "udp:..." (whether or not the port is valid). */
bool cl_can_name_is_udp(const char *name);
/* Like cl_socketcan_open(). -EINVAL for a bad name, -EADDRINUSE when all the
 * bus's ports are taken. */
int cl_udpcan_open(cl_can_transport_t *t, const char *name, const uint32_t *rx_ids, size_t n_rx_ids);
int cl_udpcan_fd(const cl_can_transport_t *t);
/* The UDP port this program holds on the bus, or 0 when down. */
int cl_udpcan_port(const cl_can_transport_t *t);

/* ---- Backend by name (can_open.c) ------------------------------------------- */
/* "udp"/"udp:PORT" -> simulated bus, anything else -> SocketCAN interface. */
int cl_can_open(cl_can_transport_t *t, const char *name, const uint32_t *rx_ids, size_t n_rx_ids);
int cl_can_fd(const cl_can_transport_t *t);

/* ---- Link supervision ------------------------------------------------------- */
typedef enum { CL_LINK_UP = 0, CL_LINK_DOWN } cl_link_state_t;

typedef struct {
    uint32_t tx_ok;
    uint32_t tx_dropped;   /* transient errors */
    uint32_t tx_failed;    /* frames lost because the link was down */
    uint32_t rx_frames;
    uint32_t rx_errors;
    uint32_t link_losses;
    uint32_t reopen_attempts;
    uint32_t reopen_ok;
} cl_link_stats_t;

typedef struct {
    cl_can_transport_t *t;
    cl_link_state_t state;
    uint32_t next_retry_ms;
    int last_error;      /* last -errno seen */
    cl_link_stats_t stats;
} cl_link_t;

void cl_link_init(cl_link_t *l, cl_can_transport_t *t, bool initially_up, uint32_t now_ms);
bool cl_link_is_transient_error(int err);
/* Returns 0 if sent, else -errno (frame not sent). */
int cl_link_send(cl_link_t *l, const cl_can_frame_t *f, uint32_t now_ms);
/* Returns 1 with *f filled, 0 if nothing pending or link down, <0 on error. */
int cl_link_recv(cl_link_t *l, cl_can_frame_t *f, uint32_t now_ms);
/* Tries to reopen a DOWN link when its retry time is due. Returns state. */
cl_link_state_t cl_link_service(cl_link_t *l, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_CAN_TRANSPORT_H */
