/* cluster_core.c - see cluster_core.h */
#include "cluster/cluster_core.h"

#include <string.h>

void cl_core_init(cl_core_t *c, uint32_t now_ms)
{
    memset(c, 0, sizeof *c);
    cl_debounce_init(&c->deb, NULL, 0u);
    cl_state_init(&c->st);
    cl_rx_monitor_init(&c->ecu, now_ms);
    c->start_ms = now_ms;
}

void cl_core_on_input_sample(cl_core_t *c, int read_result, uint32_t raw, uint32_t now_ms)
{
    if (read_result < 0) {
        /* Hold the last debounced state; flag the fault. */
        c->stats.input_read_errors++;
        c->input_hal_fault = true;
    } else {
        c->input_hal_fault = false;
        c->debounced = cl_debounce_update(&c->deb, raw);
    }
    cl_state_update(&c->st, c->debounced, now_ms);
    (void)cl_rx_monitor_tick(&c->ecu, now_ms);
}

void cl_core_on_rx(cl_core_t *c, const cl_can_frame_t *f, uint32_t now_ms)
{
    if (f->id != CL_CAN_ID_ECU_POWERTRAIN) {
        c->stats.foreign_frames++;
        return;
    }
    (void)cl_rx_monitor_on_frame(&c->ecu, f, now_ms);
}

void cl_core_set_link_fault(cl_core_t *c, bool fault)
{
    c->link_fault = fault;
}

cl_core_mode_t cl_core_mode(const cl_core_t *c, uint32_t now_ms)
{
    if (c->link_fault) {
        return CL_MODE_FAULT;
    }
    if ((uint32_t)(now_ms - c->start_ms) < CL_STARTUP_GRACE_MS && c->ecu.status == CL_RX_WAITING) {
        return CL_MODE_INIT;
    }
    if (c->ecu.status != CL_RX_VALID || c->st.input_fault || c->input_hal_fault) {
        return CL_MODE_DEGRADED;
    }
    return CL_MODE_RUN;
}

void cl_core_build_gauges(const cl_core_t *c, uint32_t now_ms, cl_cluster_gauges_t *g)
{
    memset(g, 0, sizeof *g);
    if (c->ecu.status == CL_RX_VALID) {
        const cl_ecu_powertrain_t *d = &c->ecu.data;
        g->vehicle_speed_ckph = d->vehicle_speed_ckph;
        g->engine_speed_rpm = (d->engine_speed_qrpm == CL_U16_INVALID)
                                  ? CL_U16_INVALID
                                  : (uint16_t)((d->engine_speed_qrpm + 2u) / 4u);
        g->coolant_raw = d->coolant_raw;
    } else {
        g->vehicle_speed_ckph = CL_U16_INVALID;
        g->engine_speed_rpm = CL_U16_INVALID;
        g->coolant_raw = CL_U8_INVALID;
        if (c->ecu.status == CL_RX_TIMEOUT) {
            g->status |= CL_GAUGES_STATUS_ECU_TIMEOUT;
        }
    }
    if (cl_rx_monitor_recent_errors(&c->ecu, now_ms)) {
        g->status |= CL_GAUGES_STATUS_ECU_ERRORS;
    }
    g->alive_counter = c->gauges_counter;
}

void cl_core_build_telltales(const cl_core_t *c, uint32_t now_ms, cl_cluster_telltales_t *t)
{
    memset(t, 0, sizeof *t);
    const cl_turn_lamps_t lamps = cl_state_turn_lamps(&c->st, now_ms);
    t->turn_left_lamp = lamps.turn_left;
    t->turn_right_lamp = lamps.turn_right;
    t->high_beam = c->st.high_beam;
    t->low_beam = c->st.low_beam;
    t->hazard_active = c->st.hazard_active;
    t->mil = (c->ecu.status == CL_RX_VALID) && c->ecu.data.mil_request;
    t->ecu_comm_fault = (c->ecu.status == CL_RX_TIMEOUT);
    t->input_fault = c->st.input_fault || c->input_hal_fault;
    t->turn_request = (uint8_t)c->st.turn;
    t->flash_to_pass = c->st.flash_to_pass;
    t->ignition_on = c->st.ignition;
    t->core_mode = (uint8_t)cl_core_mode(c, now_ms);
    t->alive_counter = c->tt_counter;
}

static bool due(bool have, uint32_t last, uint32_t now, uint32_t period)
{
    return !have || (uint32_t)(now - last) >= period;
}

size_t cl_core_collect_tx(cl_core_t *c, uint32_t now_ms, cl_can_frame_t *out, size_t max)
{
    size_t n = 0;

    if (n < max && due(c->have_tx_gauges, c->last_gauges_ms, now_ms, CL_GAUGES_CYCLE_MS)) {
        cl_cluster_gauges_t g;
        cl_core_build_gauges(c, now_ms, &g);
        cl_encode_cluster_gauges(&g, &out[n++]);
        c->gauges_counter = (uint8_t)((c->gauges_counter + 1u) & 0x0Fu);
        c->last_gauges_ms = now_ms;
        c->have_tx_gauges = true;
    }

    if (n < max) {
        cl_cluster_telltales_t t;
        cl_core_build_telltales(c, now_ms, &t);
        const bool periodic = due(c->have_tx_tt, c->last_tt_ms, now_ms, CL_TELLTALES_CYCLE_MS);
        const bool changed = c->have_tx_tt && cl_telltales_differ(&t, &c->last_tt) &&
                             (uint32_t)(now_ms - c->last_tt_ms) >= CL_TELLTALES_MIN_GAP_MS;
        if (periodic || changed) {
            cl_encode_cluster_telltales(&t, &out[n++]);
            c->tt_counter = (uint8_t)((c->tt_counter + 1u) & 0x0Fu);
            c->last_tt = t;
            c->last_tt_ms = now_ms;
            c->have_tx_tt = true;
        }
    }
    return n;
}
