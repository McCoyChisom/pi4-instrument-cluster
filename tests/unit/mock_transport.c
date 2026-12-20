#include "mock_transport.h"

#include <errno.h>
#include <string.h>

static int m_send(cl_can_transport_t *t, const cl_can_frame_t *f)
{
    mock_transport_t *m = (mock_transport_t *)t->ctx;
    if (m->send_error != 0) {
        const int e = m->send_error;
        if (m->send_error_count > 0 && --m->send_error_count == 0) {
            m->send_error = 0;
        }
        return e;
    }
    if (m->n_tx >= MOCK_Q) {
        return -ENOBUFS;
    }
    m->tx[m->n_tx++] = *f;
    return 0;
}

static int m_recv(cl_can_transport_t *t, cl_can_frame_t *f)
{
    mock_transport_t *m = (mock_transport_t *)t->ctx;
    if (m->recv_error != 0) {
        return m->recv_error;
    }
    if (m->rx_head == m->rx_tail) {
        return 0;
    }
    *f = m->rx[m->rx_head];
    m->rx_head = (m->rx_head + 1) % MOCK_Q;
    return 1;
}

static int m_reopen(cl_can_transport_t *t)
{
    mock_transport_t *m = (mock_transport_t *)t->ctx;
    m->reopen_calls++;
    return m->reopen_error;
}

static void m_close(cl_can_transport_t *t)
{
    ((mock_transport_t *)t->ctx)->closed = 1;
}

void mock_transport_init(cl_can_transport_t *t, mock_transport_t *m)
{
    memset(m, 0, sizeof *m);
    t->name = "mock";
    t->send = m_send;
    t->recv = m_recv;
    t->reopen = m_reopen;
    t->close = m_close;
    t->ctx = m;
}

void mock_transport_push_rx(mock_transport_t *m, const cl_can_frame_t *f)
{
    m->rx[m->rx_tail] = *f;
    m->rx_tail = (m->rx_tail + 1) % MOCK_Q;
}
