/* can_link.c - link supervision on top of a cl_can_transport_t */
#include <errno.h>

#include "cluster/can_transport.h"

void cl_link_init(cl_link_t *l, cl_can_transport_t *t, bool initially_up, uint32_t now_ms)
{
    l->t = t;
    l->state = initially_up ? CL_LINK_UP : CL_LINK_DOWN;
    l->next_retry_ms = now_ms; /* if down, retry immediately */
    l->last_error = 0;
    l->stats = (cl_link_stats_t){0};
}

bool cl_link_is_transient_error(int err)
{
    return err == -EAGAIN || err == -EWOULDBLOCK || err == -ENOBUFS || err == -EINTR;
}

static void go_down(cl_link_t *l, int err, uint32_t now_ms)
{
    if (l->state == CL_LINK_UP) {
        l->stats.link_losses++;
    }
    l->state = CL_LINK_DOWN;
    l->last_error = err;
    l->next_retry_ms = now_ms + CL_LINK_RETRY_MS;
}

int cl_link_send(cl_link_t *l, const cl_can_frame_t *f, uint32_t now_ms)
{
    if (l->state != CL_LINK_UP) {
        l->stats.tx_failed++;
        return -ENETDOWN;
    }
    const int r = l->t->send(l->t, f);
    if (r == 0) {
        l->stats.tx_ok++;
        return 0;
    }
    l->last_error = r;
    if (cl_link_is_transient_error(r)) {
        l->stats.tx_dropped++;
        return r;
    }
    l->stats.tx_failed++;
    go_down(l, r, now_ms);
    return r;
}

int cl_link_recv(cl_link_t *l, cl_can_frame_t *f, uint32_t now_ms)
{
    if (l->state != CL_LINK_UP) {
        return 0;
    }
    const int r = l->t->recv(l->t, f);
    if (r > 0) {
        l->stats.rx_frames++;
        return 1;
    }
    if (r == 0 || cl_link_is_transient_error(r)) {
        return 0;
    }
    l->stats.rx_errors++;
    go_down(l, r, now_ms);
    return r;
}

cl_link_state_t cl_link_service(cl_link_t *l, uint32_t now_ms)
{
    if (l->state == CL_LINK_DOWN && (int32_t)(now_ms - l->next_retry_ms) >= 0) {
        l->stats.reopen_attempts++;
        const int r = l->t->reopen(l->t);
        if (r == 0) {
            l->state = CL_LINK_UP;
            l->last_error = 0;
            l->stats.reopen_ok++;
        } else {
            l->last_error = r;
            l->next_retry_ms = now_ms + CL_LINK_RETRY_MS;
        }
    }
    return l->state;
}
