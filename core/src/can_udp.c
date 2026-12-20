/*
 * can_udp.c - simulated CAN bus over UDP on the loopback interface.
 *
 * For hosts where no virtual CAN driver works, such as the QNX quick start
 * image for the Raspberry Pi 4 (see docs/qnx.md). It behaves like vcan for the
 * cluster programs: every frame one program sends reaches every other program
 * on the same bus, and the sender does not get its own frame back.
 *
 * How: a bus is CL_UDPCAN_SLOTS consecutive UDP ports on 127.0.0.1, starting at
 * a base port. Each program binds the first free port of the bus and sends
 * every frame to all the other ports of the bus. Everything stays on
 * 127.0.0.1, so no frame ever leaves the machine, and no CAN hardware is used.
 *
 * It is a stand-in, not CAN: there is no arbitration, no bus error, no bus-off
 * and no interface to take down. Results with it are recorded as "simulated
 * CAN bus", never as SocketCAN.
 *
 * Bus names: "udp" (base port CL_UDPCAN_DEFAULT_PORT) or "udp:PORT".
 * Datagram: 16 bytes, "CB" + version 1 + DLC + 11-bit ID (big endian, 4 bytes)
 * + 8 data bytes. Anything else, or from outside the bus's ports, is ignored.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cluster/can_transport.h"
#include "cluster/sock_compat.h"

#define UDPCAN_MAX_FILTERS 16
#define UDPCAN_DGRAM_LEN 16
#define UDPCAN_VERSION 1u
#define UDPCAN_SFF_MASK 0x7FFu

typedef struct {
    int fd;
    uint16_t base_port;
    uint16_t own_port; /* 0 while not bound */
    uint32_t filters[UDPCAN_MAX_FILTERS];
    size_t n_filters;
} udp_ctx_t;

bool cl_can_name_is_udp(const char *name)
{
    return name != NULL && strncmp(name, "udp", 3) == 0 && (name[3] == '\0' || name[3] == ':');
}

/* "udp" or "udp:PORT" -> base port, or 0 if the name is not valid. */
static uint16_t udp_parse(const char *name)
{
    if (!cl_can_name_is_udp(name)) {
        return 0;
    }
    if (name[3] == '\0') {
        return (uint16_t)CL_UDPCAN_DEFAULT_PORT;
    }
    const char *p = name + 4;
    if (*p == '\0') {
        return 0;
    }
    unsigned long v = 0;
    for (; *p != '\0'; p++) {
        if (*p < '0' || *p > '9' || v > 65535ul) {
            return 0;
        }
        v = v * 10ul + (unsigned long)(*p - '0');
    }
    if (v < 1024ul || v + CL_UDPCAN_SLOTS - 1ul > 65535ul) {
        return 0;
    }
    return (uint16_t)v;
}

static struct sockaddr_in loopback(uint16_t port)
{
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return a;
}

static int udp_do_open(udp_ctx_t *c)
{
    const int fd = cl_socket(AF_INET, SOCK_DGRAM, 0, CL_SOCK_NONBLOCK | CL_SOCK_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    for (unsigned i = 0; i < CL_UDPCAN_SLOTS; i++) {
        const uint16_t port = (uint16_t)(c->base_port + i);
        struct sockaddr_in a = loopback(port);
        if (bind(fd, (struct sockaddr *)&a, sizeof a) == 0) {
            c->fd = fd;
            c->own_port = port;
            return 0;
        }
        if (errno != EADDRINUSE) {
            const int e = -errno;
            close(fd);
            return e;
        }
    }
    close(fd);
    return -EADDRINUSE; /* all ports of the bus are taken */
}

static int udp_send(cl_can_transport_t *t, const cl_can_frame_t *f)
{
    udp_ctx_t *c = (udp_ctx_t *)t->ctx;
    if (c->fd < 0) {
        return -EBADF;
    }
    if (f->dlc > 8u || f->id > UDPCAN_SFF_MASK) {
        return -EINVAL;
    }
    unsigned char d[UDPCAN_DGRAM_LEN];
    memset(d, 0, sizeof d);
    d[0] = 'C';
    d[1] = 'B';
    d[2] = UDPCAN_VERSION;
    d[3] = f->dlc;
    const uint32_t id = htonl(f->id);
    memcpy(&d[4], &id, sizeof id);
    memcpy(&d[8], f->data, f->dlc);

    int result = 0;
    for (unsigned i = 0; i < CL_UDPCAN_SLOTS; i++) {
        const uint16_t port = (uint16_t)(c->base_port + i);
        if (port == c->own_port) {
            continue;
        }
        struct sockaddr_in a = loopback(port);
        if (sendto(c->fd, d, sizeof d, MSG_NOSIGNAL, (struct sockaddr *)&a, sizeof a) < 0) {
            /* A port nobody listens on is normal, like a CAN bus without that node. */
            if (errno == ECONNREFUSED || errno == EHOSTUNREACH) {
                continue;
            }
            result = -errno; /* EAGAIN/ENOBUFS are transient for the link layer */
        }
    }
    return result;
}

static bool udp_accepts(const udp_ctx_t *c, uint32_t id)
{
    if (c->n_filters == 0) {
        return true;
    }
    for (size_t i = 0; i < c->n_filters; i++) {
        if (c->filters[i] == id) {
            return true;
        }
    }
    return false;
}

static int udp_recv(cl_can_transport_t *t, cl_can_frame_t *f)
{
    udp_ctx_t *c = (udp_ctx_t *)t->ctx;
    if (c->fd < 0) {
        return -EBADF;
    }
    for (;;) {
        unsigned char d[UDPCAN_DGRAM_LEN + 1]; /* one spare byte detects longer datagrams */
        struct sockaddr_in from;
        socklen_t from_len = sizeof from;
        const ssize_t n = recvfrom(c->fd, d, sizeof d, 0, (struct sockaddr *)&from, &from_len);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0;
            }
            if (errno == ECONNREFUSED || errno == EINTR) {
                continue;
            }
            return -errno;
        }
        const uint16_t src_port = ntohs(from.sin_port);
        if (n != UDPCAN_DGRAM_LEN || from_len < (socklen_t)sizeof from || from.sin_family != AF_INET ||
            from.sin_addr.s_addr != htonl(INADDR_LOOPBACK) || src_port < c->base_port ||
            src_port >= c->base_port + CL_UDPCAN_SLOTS || src_port == c->own_port) {
            continue; /* not from this bus */
        }
        if (d[0] != 'C' || d[1] != 'B' || d[2] != UDPCAN_VERSION || d[3] > 8u) {
            continue;
        }
        uint32_t id;
        memcpy(&id, &d[4], sizeof id);
        id = ntohl(id);
        if (id > UDPCAN_SFF_MASK || !udp_accepts(c, id)) {
            continue;
        }
        f->id = id;
        f->dlc = d[3];
        memset(f->data, 0, sizeof f->data);
        memcpy(f->data, &d[8], f->dlc);
        return 1;
    }
}

static void udp_close_fd(udp_ctx_t *c)
{
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
        c->own_port = 0;
    }
}

static int udp_reopen(cl_can_transport_t *t)
{
    udp_ctx_t *c = (udp_ctx_t *)t->ctx;
    udp_close_fd(c);
    return udp_do_open(c);
}

static void udp_close(cl_can_transport_t *t)
{
    udp_ctx_t *c = (udp_ctx_t *)t->ctx;
    if (c != NULL) {
        udp_close_fd(c);
        free(c);
        t->ctx = NULL;
    }
}

int cl_udpcan_open(cl_can_transport_t *t, const char *name, const uint32_t *rx_ids, size_t n_rx_ids)
{
    const uint16_t base = udp_parse(name);
    if (base == 0 || n_rx_ids > UDPCAN_MAX_FILTERS) {
        return -EINVAL;
    }
    udp_ctx_t *c = calloc(1, sizeof *c);
    if (c == NULL) {
        return -ENOMEM;
    }
    c->fd = -1;
    c->base_port = base;
    for (size_t i = 0; rx_ids != NULL && i < n_rx_ids; i++) {
        c->filters[i] = rx_ids[i] & UDPCAN_SFF_MASK;
    }
    c->n_filters = (rx_ids != NULL) ? n_rx_ids : 0;

    t->name = "udp";
    t->send = udp_send;
    t->recv = udp_recv;
    t->reopen = udp_reopen;
    t->close = udp_close;
    t->ctx = c;
    return udp_do_open(c);
}

int cl_udpcan_fd(const cl_can_transport_t *t)
{
    const udp_ctx_t *c = (const udp_ctx_t *)t->ctx;
    return (c != NULL) ? c->fd : -1;
}

int cl_udpcan_port(const cl_can_transport_t *t)
{
    const udp_ctx_t *c = (const udp_ctx_t *)t->ctx;
    return (c != NULL) ? (int)c->own_port : 0;
}
