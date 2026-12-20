/*
 * cluster_state.h - Lamp/telltale state machine driven by debounced inputs.
 *
 * Rules (also in README "State machine"):
 *  - Turn signals need ignition on. Left and right asserted together is
 *    implausible: input_fault is raised and no turn signal is shown.
 *  - Hazard toggles on each debounced press (rising edge) and works with
 *    ignition off. Hazard overrides turn signals (both lamps, in phase).
 *  - Blinker: 1.5 Hz, 50 % duty; the lamp is lit immediately when a blink
 *    source starts or changes.
 *  - High beam: lights on AND high-beam stalk AND ignition on, or flash-to-pass
 *    held (flash works regardless of ignition / lights).
 *  - Low beam telltale follows the light switch.
 */
#ifndef CLUSTER_STATE_H
#define CLUSTER_STATE_H

#include <stdbool.h>
#include <stdint.h>

#include "cluster/can_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CL_BLINK_PERIOD_MS 666u
#define CL_BLINK_ON_MS     333u

typedef struct {
    uint32_t prev_inputs;
    bool hazard_active;
    bool ignition;
    bool input_fault;
    bool high_beam;
    bool low_beam;
    bool flash_to_pass;
    cl_turn_request_t turn;      /* effective blink source               */
    uint32_t blink_start_ms;
} cl_state_t;

typedef struct {
    bool turn_left;
    bool turn_right;
} cl_turn_lamps_t;

void cl_state_init(cl_state_t *s);
void cl_state_update(cl_state_t *s, uint32_t debounced, uint32_t now_ms);
cl_turn_lamps_t cl_state_turn_lamps(const cl_state_t *s, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_STATE_H */
