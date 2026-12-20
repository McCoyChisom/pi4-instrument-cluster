/*
 * diag.h - Diagnostics and configuration requests for the core.
 *
 * This is the *only* control interface into cluster-core besides its inputs
 * and CAN. The SOME/IP adapter (someip/) is its client; the cluster data
 * path never goes through here. Transport: a local UNIX SOCK_SEQPACKET
 * socket (see diag_server.h), one text request per packet, one text reply.
 *
 * Requests (ASCII, case-sensitive):
 *   VERSION
 *   STATUS
 *   COUNTERS
 *   RESET_COUNTERS
 *   GET_CONFIG
 *   SET <key>=<value>     keys: debounce_ms (5..200, multiple of 5)
 *                               ignition_debounce_ms (5..500, multiple of 5)
 *                               log_level (3, 4, 6, 7)
 * Replies:
 *   "OK" followed by space-separated key=value pairs, or
 *   "ERR <code> <text>" with code one of: unknown_request, bad_key,
 *   bad_value, too_long.
 * Configuration changes are applied at runtime only (not persisted).
 * Full description: docs/someip-service.md, "Core diagnostics socket".
 */
#ifndef CLUSTER_DIAG_H
#define CLUSTER_DIAG_H

#include <stddef.h>
#include <stdint.h>

#include "cluster/can_transport.h"
#include "cluster/cluster_core.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CL_DIAG_MAX_REQUEST  128u
#define CL_DIAG_MAX_RESPONSE 512u
#define CL_DIAG_PROTOCOL_VERSION "1"
#define CL_VERSION_STRING "0.2.0"

typedef struct {
    uint16_t debounce_ms;
    uint16_t ignition_debounce_ms;
    int log_level;
} cl_core_config_t;

typedef struct {
    cl_core_t *core;
    cl_link_t *link; /* may be NULL (tests) */
    cl_core_config_t config;
    /* Called after a successful SET so the application can apply it
     * (e.g. log level). May be NULL. */
    void (*on_config)(const cl_core_config_t *cfg, void *user);
    void *user;
} cl_diag_t;

void cl_diag_init(cl_diag_t *d, cl_core_t *core, cl_link_t *link);

/* Applies the current config's debounce values to the core's debouncer. */
void cl_diag_apply_debounce(cl_diag_t *d);

/* Handles one request. Always writes a NUL-terminated reply. Returns the
 * reply length (excluding NUL). */
size_t cl_diag_handle(cl_diag_t *d, const char *req, size_t req_len, uint32_t now_ms, char *resp,
                      size_t resp_size);

const char *cl_core_mode_name(cl_core_mode_t m);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_DIAG_H */
