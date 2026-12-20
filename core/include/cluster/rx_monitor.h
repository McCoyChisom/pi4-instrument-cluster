/*
 * rx_monitor.h - Reception supervision for ECU_POWERTRAIN (0x0C0).
 *
 * Per received frame: DLC, CRC, reserved bits and range are checked by the
 * codec; this monitor adds alive-counter and timeout supervision.
 *
 *  - counter delta 0          -> repeated frame, dropped (stats.repeated)
 *  - counter delta 1..MAX     -> accepted (delta > 1 counts lost frames)
 *  - counter delta > MAX      -> sequence error, dropped, counter resynced
 *  - no accepted frame for CL_ECU_POWERTRAIN_TIMEOUT_MS -> TIMEOUT
 *  - before the first frame: TIMEOUT is raised after CL_STARTUP_GRACE_MS
 *  - leaving TIMEOUT needs CL_RX_RECOVERY_FRAMES consecutive accepted frames
 */
#ifndef CLUSTER_RX_MONITOR_H
#define CLUSTER_RX_MONITOR_H

#include <stdbool.h>
#include <stdint.h>

#include "cluster/can_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CL_RX_MAX_COUNTER_DELTA 3u
#define CL_RX_RECOVERY_FRAMES   2u
#define CL_RX_ERROR_HOLD_MS     1000u /* ECU_ERRORS status bit hold time */

typedef enum {
    CL_RX_WAITING = 0, /* nothing received yet, within startup grace */
    CL_RX_VALID,
    CL_RX_TIMEOUT
} cl_rx_status_t;

typedef struct {
    uint32_t accepted;
    uint32_t bad_dlc;
    uint32_t bad_crc;
    uint32_t bad_value;
    uint32_t repeated;
    uint32_t sequence_errors;
    uint32_t lost_frames;
    uint32_t timeouts;
} cl_rx_stats_t;

typedef struct {
    cl_rx_status_t status;
    bool have_counter;
    uint8_t last_counter;
    uint32_t start_ms;
    uint32_t last_ok_ms;
    uint32_t last_error_ms;
    bool any_error;
    uint8_t recovery_count;
    cl_ecu_powertrain_t data; /* last accepted data */
    cl_rx_stats_t stats;
} cl_rx_monitor_t;

void cl_rx_monitor_init(cl_rx_monitor_t *m, uint32_t now_ms);
/* Returns the decode result; CL_DEC_OK only if the frame was accepted. */
cl_decode_result_t cl_rx_monitor_on_frame(cl_rx_monitor_t *m, const cl_can_frame_t *f, uint32_t now_ms);
/* Advances timeout supervision. Returns current status. */
cl_rx_status_t cl_rx_monitor_tick(cl_rx_monitor_t *m, uint32_t now_ms);
bool cl_rx_monitor_recent_errors(const cl_rx_monitor_t *m, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_RX_MONITOR_H */
