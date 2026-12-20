/* mock_transport.h - in-memory cl_can_transport_t with fault injection (C, used from the C++ tests) */
#ifndef CLUSTER_MOCK_TRANSPORT_H
#define CLUSTER_MOCK_TRANSPORT_H

#include "cluster/can_transport.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MOCK_Q 64

typedef struct {
    cl_can_frame_t tx[MOCK_Q];
    int n_tx;
    cl_can_frame_t rx[MOCK_Q];
    int rx_head, rx_tail;
    int send_error;    /* returned by send() while non-zero */
    int send_error_count; /* >0: only this many sends fail */
    int recv_error;    /* returned by recv() while non-zero */
    int reopen_error;  /* returned by reopen() while non-zero */
    int reopen_calls;
    int closed;
} mock_transport_t;

void mock_transport_init(cl_can_transport_t *t, mock_transport_t *m);
void mock_transport_push_rx(mock_transport_t *m, const cl_can_frame_t *f);

#ifdef __cplusplus
}
#endif

#endif
