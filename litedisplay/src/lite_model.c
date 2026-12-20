/* lite_model.c - see lite_model.h */
#include "litedisplay/lite_model.h"

#include <stdio.h>
#include <string.h>

void lite_model_init(lite_model_t *m)
{
    memset(m, 0, sizeof *m);
    m->gauges_stale = true;
    m->telltales_stale = true;
}

cl_decode_result_t lite_model_handle_frame(lite_model_t *m, const cl_can_frame_t *f, uint32_t now_ms)
{
    cl_decode_result_t r;
    if (f->id == CL_CAN_ID_CLUSTER_GAUGES) {
        cl_cluster_gauges_t g;
        r = cl_decode_cluster_gauges(f, &g);
        if (r == CL_DEC_OK) {
            /* A repeated alive counter means a frozen sender: do not refresh. */
            if (m->have_gauges_ctr && g.alive_counter == m->g.alive_counter) {
                m->frames_bad++;
                m->version++;
                return CL_DEC_BAD_VALUE;
            }
            m->g = g;
            m->have_gauges_ctr = true;
            m->gauges_stale = false;
            m->last_gauges_ms = now_ms;
        }
    } else if (f->id == CL_CAN_ID_CLUSTER_TELLTALES) {
        cl_cluster_telltales_t t;
        r = cl_decode_cluster_telltales(f, &t);
        if (r == CL_DEC_OK) {
            if (m->have_tt_ctr && t.alive_counter == m->t.alive_counter) {
                m->frames_bad++;
                m->version++;
                return CL_DEC_BAD_VALUE;
            }
            m->t = t;
            m->have_tt_ctr = true;
            m->telltales_stale = false;
            m->last_tt_ms = now_ms;
        }
    } else {
        return CL_DEC_WRONG_ID; /* not ours: ignored (the receive filter drops these) */
    }
    if (r == CL_DEC_OK) {
        m->frames_ok++;
    } else {
        m->frames_bad++;
    }
    m->version++;
    return r;
}

void lite_model_tick(lite_model_t *m, uint32_t now_ms)
{
    bool changed = false;
    if (!m->gauges_stale && (uint32_t)(now_ms - m->last_gauges_ms) >= CL_GAUGES_TIMEOUT_MS) {
        m->gauges_stale = true;
        m->have_gauges_ctr = false;
        changed = true;
    }
    if (!m->telltales_stale && (uint32_t)(now_ms - m->last_tt_ms) >= CL_TELLTALES_TIMEOUT_MS) {
        m->telltales_stale = true;
        m->have_tt_ctr = false;
        changed = true;
    }
    if (changed) {
        m->version++;
    }
}

void lite_model_set_link_up(lite_model_t *m, bool up)
{
    if (up != m->can_link_up) {
        m->can_link_up = up;
        m->version++;
    }
}

bool lite_speed_valid(const lite_model_t *m)
{
    return !m->gauges_stale && m->g.vehicle_speed_ckph != CL_U16_INVALID;
}
double lite_speed_kph(const lite_model_t *m)
{
    return lite_speed_valid(m) ? m->g.vehicle_speed_ckph / 100.0 : 0.0;
}
bool lite_rpm_valid(const lite_model_t *m) { return !m->gauges_stale && m->g.engine_speed_rpm != CL_U16_INVALID; }
int lite_rpm(const lite_model_t *m) { return lite_rpm_valid(m) ? (int)m->g.engine_speed_rpm : 0; }
bool lite_coolant_valid(const lite_model_t *m) { return !m->gauges_stale && m->g.coolant_raw != CL_U8_INVALID; }
int lite_coolant_c(const lite_model_t *m)
{
    return lite_coolant_valid(m) ? (int)m->g.coolant_raw - CL_COOLANT_OFFSET_C : 0;
}
bool lite_turn_left(const lite_model_t *m) { return !m->telltales_stale && m->t.turn_left_lamp; }
bool lite_turn_right(const lite_model_t *m) { return !m->telltales_stale && m->t.turn_right_lamp; }
bool lite_high_beam(const lite_model_t *m) { return !m->telltales_stale && m->t.high_beam; }
bool lite_low_beam(const lite_model_t *m) { return !m->telltales_stale && m->t.low_beam; }
bool lite_hazard(const lite_model_t *m) { return !m->telltales_stale && m->t.hazard_active; }
bool lite_mil(const lite_model_t *m) { return !m->telltales_stale && m->t.mil; }
bool lite_ecu_fault(const lite_model_t *m) { return !m->telltales_stale && m->t.ecu_comm_fault; }
bool lite_input_fault(const lite_model_t *m) { return !m->telltales_stale && m->t.input_fault; }
bool lite_ignition(const lite_model_t *m) { return !m->telltales_stale && m->t.ignition_on; }
int lite_core_mode(const lite_model_t *m) { return m->telltales_stale ? -1 : (int)m->t.core_mode; }

const char *lite_core_mode_name(const lite_model_t *m)
{
    switch (lite_core_mode(m)) {
    case CL_MODE_INIT: return "INIT";
    case CL_MODE_RUN: return "RUN";
    case CL_MODE_DEGRADED: return "DEGRADED";
    case CL_MODE_FAULT: return "FAULT";
    default: return "NO DATA";
    }
}

bool lite_no_data(const lite_model_t *m) { return m->gauges_stale && m->telltales_stale; }

int lite_state_line(const lite_model_t *m, char *buf, size_t len)
{
    char speed[16] = "--", rpm[16] = "--", coolant[16] = "--";
    if (lite_speed_valid(m)) {
        snprintf(speed, sizeof speed, "%.2f", lite_speed_kph(m));
    }
    if (lite_rpm_valid(m)) {
        snprintf(rpm, sizeof rpm, "%d", lite_rpm(m));
    }
    if (lite_coolant_valid(m)) {
        snprintf(coolant, sizeof coolant, "%d", lite_coolant_c(m));
    }
    return snprintf(buf, len,
                    "speed=%s rpm=%s coolant=%s left=%d right=%d high=%d low=%d hazard=%d mil=%d ecu_fault=%d "
                    "input_fault=%d ign=%d mode=%s gauges_stale=%d telltales_stale=%d link=%s",
                    speed, rpm, coolant, lite_turn_left(m), lite_turn_right(m), lite_high_beam(m), lite_low_beam(m),
                    lite_hazard(m), lite_mil(m), lite_ecu_fault(m), lite_input_fault(m), lite_ignition(m),
                    lite_core_mode_name(m), m->gauges_stale, m->telltales_stale, m->can_link_up ? "up" : "down");
}
