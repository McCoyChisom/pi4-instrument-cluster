/* rx_monitor.c - see rx_monitor.h */
#include "cluster/rx_monitor.h"

#include <string.h>

void cl_rx_monitor_init(cl_rx_monitor_t *m, uint32_t now_ms)
{
    memset(m, 0, sizeof *m);
    m->status = CL_RX_WAITING;
    m->start_ms = now_ms;
}

static void note_error(cl_rx_monitor_t *m, uint32_t now_ms)
{
    m->any_error = true;
    m->last_error_ms = now_ms;
    m->recovery_count = 0;
}

cl_decode_result_t cl_rx_monitor_on_frame(cl_rx_monitor_t *m, const cl_can_frame_t *f, uint32_t now_ms)
{
    cl_ecu_powertrain_t d;
    const cl_decode_result_t r = cl_decode_ecu_powertrain(f, &d);
    switch (r) {
    case CL_DEC_OK: break;
    case CL_DEC_WRONG_ID: return r; /* not ours; not an error */
    case CL_DEC_BAD_DLC: m->stats.bad_dlc++; note_error(m, now_ms); return r;
    case CL_DEC_BAD_CRC: m->stats.bad_crc++; note_error(m, now_ms); return r;
    case CL_DEC_BAD_VALUE: m->stats.bad_value++; note_error(m, now_ms); return r;
    }

    if (m->have_counter) {
        const uint8_t delta = cl_counter_delta(m->last_counter, d.alive_counter);
        if (delta == 0u) {
            m->stats.repeated++;
            note_error(m, now_ms);
            return CL_DEC_BAD_VALUE;
        }
        if (delta > CL_RX_MAX_COUNTER_DELTA) {
            m->stats.sequence_errors++;
            m->last_counter = d.alive_counter; /* resync */
            note_error(m, now_ms);
            return CL_DEC_BAD_VALUE;
        }
        m->stats.lost_frames += (uint32_t)(delta - 1u);
    }
    m->have_counter = true;
    m->last_counter = d.alive_counter;
    m->data = d;
    m->last_ok_ms = now_ms;
    m->stats.accepted++;

    if (m->status == CL_RX_VALID) {
        return CL_DEC_OK;
    }
    if (m->status == CL_RX_WAITING) {
        m->status = CL_RX_VALID; /* first frame ever: accept immediately */
        return CL_DEC_OK;
    }
    /* TIMEOUT: require consecutive good frames before trusting data again */
    m->recovery_count++;
    if (m->recovery_count >= CL_RX_RECOVERY_FRAMES) {
        m->status = CL_RX_VALID;
        m->recovery_count = 0;
    }
    return CL_DEC_OK;
}

cl_rx_status_t cl_rx_monitor_tick(cl_rx_monitor_t *m, uint32_t now_ms)
{
    switch (m->status) {
    case CL_RX_WAITING:
        if ((uint32_t)(now_ms - m->start_ms) >= CL_STARTUP_GRACE_MS) {
            m->status = CL_RX_TIMEOUT;
            m->stats.timeouts++;
        }
        break;
    case CL_RX_VALID:
        if ((uint32_t)(now_ms - m->last_ok_ms) >= CL_ECU_POWERTRAIN_TIMEOUT_MS) {
            m->status = CL_RX_TIMEOUT;
            m->recovery_count = 0;
            m->have_counter = false; /* sender may restart its counter */
            m->stats.timeouts++;
        }
        break;
    case CL_RX_TIMEOUT:
        /* A recovering stream that stalls again restarts recovery. */
        if (m->recovery_count > 0 &&
            (uint32_t)(now_ms - m->last_ok_ms) >= CL_ECU_POWERTRAIN_TIMEOUT_MS) {
            m->recovery_count = 0;
            m->have_counter = false;
        }
        break;
    }
    return m->status;
}

bool cl_rx_monitor_recent_errors(const cl_rx_monitor_t *m, uint32_t now_ms)
{
    return m->any_error && (uint32_t)(now_ms - m->last_error_ms) < CL_RX_ERROR_HOLD_MS;
}
