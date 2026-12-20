/*
 * can_socketcan.c - SocketCAN (CAN_RAW) transport backend.
 *
 * Linux: the kernel's SocketCAN. QNX: the io-sock SocketCAN module from
 * github.com/qnx/socketcan, which keeps the Linux API apart from the header
 * (<hw/socketcan.h>) and the interface index field of struct ifreq.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#if defined(__QNX__)
#include <hw/socketcan.h>
#define CL_IFR_INDEX(ifr) ((ifr).ifr_ifru.ifru_index) /* QNX struct ifreq has no ifr_ifindex */
#else
#include <linux/can.h>
#include <linux/can/error.h>
#include <linux/can/raw.h>
#define CL_IFR_INDEX(ifr) ((ifr).ifr_ifindex)
#endif

#include "cluster/can_transport.h"
#include "cluster/sock_compat.h"

#define MAX_FILTERS 16
#define IF_CHECK_MS 100u /* how often recv() looks at the interface state */

typedef struct {
    int fd;
    char ifname[IFNAMSIZ];
    struct can_filter filters[MAX_FILTERS];
    size_t n_filters;
    bool if_check;             /* false once the stack can't report the interface flags */
    uint32_t next_if_check_ms; /* when recv() next looks at the interface state */
} sc_ctx_t;

static uint32_t sc_now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

/*
 * Is the interface still up? On Linux a bound CAN socket finds out by itself:
 * once its interface goes down, reads and writes fail with ENETDOWN. QNX's CAN
 * module (github.com/qnx/socketcan, commit 14933748) checks the interface only
 * when a socket binds, so frames keep flowing through a vcan0 that was taken
 * down, and the cluster would never notice. Asking for the interface flags
 * gives the same answer on both. Returns 0 when up (or when the stack can't
 * say), -ENETDOWN when down, -ENODEV when the interface is gone.
 */
static int sc_if_state(sc_ctx_t *c, int fd)
{
    if (!c->if_check) {
        return 0;
    }
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    memcpy(ifr.ifr_name, c->ifname, sizeof ifr.ifr_name);
    if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
        if (errno == ENXIO || errno == ENODEV) {
            return -ENODEV;
        }
        c->if_check = false; /* can't tell here; rely on the socket's own errors */
        return 0;
    }
    return ((ifr.ifr_flags & IFF_UP) != 0) ? 0 : -ENETDOWN;
}

static int sc_do_open(sc_ctx_t *c)
{
    const int fd = cl_socket(PF_CAN, SOCK_RAW, CAN_RAW, CL_SOCK_NONBLOCK | CL_SOCK_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    memcpy(ifr.ifr_name, c->ifname, sizeof ifr.ifr_name); /* ifname is NUL-terminated, < IFNAMSIZ */
    if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
        const int e = -errno;
        close(fd);
        return e;
    }
    const int st = sc_if_state(c, fd); /* a down interface counts as not there yet */
    if (st < 0) {
        close(fd);
        return st;
    }
    if (c->n_filters > 0) {
        if (setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, c->filters,
                       (socklen_t)(c->n_filters * sizeof(struct can_filter))) < 0) {
            const int e = -errno;
            close(fd);
            return e;
        }
    }
    const can_err_mask_t err_mask = CAN_ERR_BUSOFF | CAN_ERR_CRTL | CAN_ERR_RESTARTED;
    (void)setsockopt(fd, SOL_CAN_RAW, CAN_RAW_ERR_FILTER, &err_mask, sizeof err_mask);

    struct sockaddr_can addr;
    memset(&addr, 0, sizeof addr);
    addr.can_family = AF_CAN; /* QNX: the leading sa_len field stays 0, as in the QNX samples */
    addr.can_ifindex = (int)CL_IFR_INDEX(ifr);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        const int e = -errno;
        close(fd);
        return e;
    }
    c->fd = fd;
    c->next_if_check_ms = sc_now_ms() + IF_CHECK_MS;
    return 0;
}

static int sc_send(cl_can_transport_t *t, const cl_can_frame_t *f)
{
    sc_ctx_t *c = (sc_ctx_t *)t->ctx;
    if (c->fd < 0) {
        return -EBADF;
    }
    if (f->dlc > 8u || f->id > CAN_SFF_MASK) {
        return -EINVAL;
    }
    struct can_frame cf;
    memset(&cf, 0, sizeof cf);
    cf.can_id = f->id & CAN_SFF_MASK;
    cf.len = f->dlc;
    memcpy(cf.data, f->data, f->dlc);
    const ssize_t n = write(c->fd, &cf, sizeof cf);
    if (n < 0) {
        return -errno;
    }
    return (n == (ssize_t)sizeof cf) ? 0 : -EIO;
}

static int sc_recv(cl_can_transport_t *t, cl_can_frame_t *f)
{
    sc_ctx_t *c = (sc_ctx_t *)t->ctx;
    if (c->fd < 0) {
        return -EBADF;
    }
    const uint32_t now = sc_now_ms();
    if ((int32_t)(now - c->next_if_check_ms) >= 0) {
        c->next_if_check_ms = now + IF_CHECK_MS;
        const int st = sc_if_state(c, c->fd);
        if (st < 0) {
            return st;
        }
    }
    for (;;) {
        /*
         * Ask first, read only when a frame (or an error) is waiting. On Linux
         * a read on this non-blocking socket would return EAGAIN anyway. QNX's
         * CAN module (github.com/qnx/socketcan, commit 14933748) waits for the
         * next frame inside read() even on a non-blocking socket, which would
         * stall every caller that drains the socket until it is empty.
         */
        struct pollfd p = {.fd = c->fd, .events = POLLIN, .revents = 0};
        const int pr = poll(&p, 1, 0);
        if (pr < 0) {
            return (errno == EINTR) ? 0 : -errno;
        }
        if (pr == 0) {
            return 0; /* nothing waiting */
        }
        if ((p.revents & POLLNVAL) != 0) {
            return -EBADF;
        }
        if ((p.revents & POLLIN) == 0) {
            /* POLLERR/POLLHUP without data: fetch the error the way read() would. */
            int err = 0;
            socklen_t len = sizeof err;
            if (getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0) {
                return -errno;
            }
            if (err != 0) {
                return -err;
            }
            return ((p.revents & POLLHUP) != 0) ? -EIO : 0;
        }
        struct can_frame cf;
        const ssize_t n = read(c->fd, &cf, sizeof cf);
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return 0;
            }
            return -errno;
        }
        if (n != (ssize_t)sizeof cf) {
            continue; /* not a classic CAN frame; ignore */
        }
        if (cf.can_id & CAN_ERR_FLAG) {
            if (cf.can_id & CAN_ERR_BUSOFF) {
                return -CL_ERR_BUS_OFF;
            }
            continue; /* other controller errors: ignore here */
        }
        if (cf.can_id & (CAN_EFF_FLAG | CAN_RTR_FLAG)) {
            continue; /* only 11-bit data frames are part of the protocol */
        }
        f->id = cf.can_id & CAN_SFF_MASK;
        f->dlc = (cf.len > 8u) ? 8u : cf.len;
        memset(f->data, 0, sizeof f->data);
        memcpy(f->data, cf.data, f->dlc);
        return 1;
    }
}

static void sc_close_fd(sc_ctx_t *c)
{
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
}

static int sc_reopen(cl_can_transport_t *t)
{
    sc_ctx_t *c = (sc_ctx_t *)t->ctx;
    sc_close_fd(c);
    return sc_do_open(c);
}

static void sc_close(cl_can_transport_t *t)
{
    sc_ctx_t *c = (sc_ctx_t *)t->ctx;
    if (c != NULL) {
        sc_close_fd(c);
        free(c);
        t->ctx = NULL;
    }
}

int cl_socketcan_open(cl_can_transport_t *t, const char *ifname, const uint32_t *rx_ids, size_t n_rx_ids)
{
    if (ifname == NULL || strlen(ifname) >= IFNAMSIZ || n_rx_ids > MAX_FILTERS) {
        return -EINVAL;
    }
    sc_ctx_t *c = calloc(1, sizeof *c);
    if (c == NULL) {
        return -ENOMEM;
    }
    c->fd = -1;
    c->if_check = true;
    memcpy(c->ifname, ifname, strlen(ifname) + 1u);
    for (size_t i = 0; rx_ids != NULL && i < n_rx_ids; i++) {
        c->filters[i].can_id = rx_ids[i] & CAN_SFF_MASK;
        c->filters[i].can_mask = CAN_SFF_MASK | CAN_EFF_FLAG | CAN_RTR_FLAG;
    }
    c->n_filters = (rx_ids != NULL) ? n_rx_ids : 0;

    t->name = "socketcan";
    t->send = sc_send;
    t->recv = sc_recv;
    t->reopen = sc_reopen;
    t->close = sc_close;
    t->ctx = c;
    return sc_do_open(c);
}

int cl_socketcan_fd(const cl_can_transport_t *t)
{
    const sc_ctx_t *c = (const sc_ctx_t *)t->ctx;
    return (c != NULL) ? c->fd : -1;
}
