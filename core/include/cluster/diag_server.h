/*
 * diag_server.h - UNIX SOCK_SEQPACKET server for diag.h requests.
 * Non-blocking; call cl_diag_server_poll() from the core's main loop.
 */
#ifndef CLUSTER_DIAG_SERVER_H
#define CLUSTER_DIAG_SERVER_H

#include <stdint.h>

#include "cluster/diag.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CL_DIAG_MAX_CLIENTS 4

typedef struct {
    int listen_fd;
    int clients[CL_DIAG_MAX_CLIENTS];
    char path[108];
} cl_diag_server_t;

/* Creates the socket at path (an existing stale socket file is replaced).
 * Returns 0 or -errno. */
int cl_diag_server_open(cl_diag_server_t *s, const char *path);
/* Accepts new clients and answers all pending requests. */
void cl_diag_server_poll(cl_diag_server_t *s, cl_diag_t *d, uint32_t now_ms);
void cl_diag_server_close(cl_diag_server_t *s);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_DIAG_SERVER_H */
