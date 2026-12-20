/* cluster_state.c - see cluster_state.h */
#include "cluster/cluster_state.h"

#include <string.h>

#include "cluster/input_hal.h"

void cl_state_init(cl_state_t *s)
{
    memset(s, 0, sizeof *s);
    s->turn = CL_TURN_REQ_OFF;
}

static bool has(uint32_t bits, cl_input_id_t id)
{
    return (bits & CL_IN_BIT(id)) != 0u;
}

void cl_state_update(cl_state_t *s, uint32_t in, uint32_t now_ms)
{
    const uint32_t rising = in & ~s->prev_inputs;
    s->prev_inputs = in;

    s->ignition = has(in, CL_IN_IGNITION);

    if (rising & CL_IN_BIT(CL_IN_HAZARD_BTN)) {
        s->hazard_active = !s->hazard_active;
    }

    const bool left = has(in, CL_IN_TURN_LEFT);
    const bool right = has(in, CL_IN_TURN_RIGHT);
    s->input_fault = left && right;

    cl_turn_request_t req = CL_TURN_REQ_OFF;
    if (s->hazard_active) {
        req = CL_TURN_REQ_HAZARD;
    } else if (s->ignition && !s->input_fault) {
        if (left) {
            req = CL_TURN_REQ_LEFT;
        } else if (right) {
            req = CL_TURN_REQ_RIGHT;
        }
    }
    if (req != s->turn) {
        s->turn = req;
        s->blink_start_ms = now_ms;
    }

    s->low_beam = has(in, CL_IN_LIGHTS);
    s->flash_to_pass = has(in, CL_IN_FLASH_PASS);
    s->high_beam = (s->ignition && s->low_beam && has(in, CL_IN_HIGH_BEAM)) || s->flash_to_pass;
}

cl_turn_lamps_t cl_state_turn_lamps(const cl_state_t *s, uint32_t now_ms)
{
    cl_turn_lamps_t l = {false, false};
    if (s->turn == CL_TURN_REQ_OFF) {
        return l;
    }
    const uint32_t phase = (uint32_t)(now_ms - s->blink_start_ms) % CL_BLINK_PERIOD_MS;
    const bool lit = phase < CL_BLINK_ON_MS;
    l.turn_left = lit && (s->turn == CL_TURN_REQ_LEFT || s->turn == CL_TURN_REQ_HAZARD);
    l.turn_right = lit && (s->turn == CL_TURN_REQ_RIGHT || s->turn == CL_TURN_REQ_HAZARD);
    return l;
}
