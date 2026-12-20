/*
 * debounce.h - Per-channel counter debouncer.
 *
 * A channel's stable state changes only after the raw input has disagreed
 * with it for `threshold` consecutive samples. Any sample that agrees with the
 * stable state resets the counter, so glitches shorter than
 * threshold * sample period are rejected in both directions.
 */
#ifndef CLUSTER_DEBOUNCE_H
#define CLUSTER_DEBOUNCE_H

#include <stdint.h>

#include "cluster/input_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Default stable times (in samples of CL_INPUT_SAMPLE_MS). */
#define CL_DEBOUNCE_DEFAULT_SAMPLES  4u  /* 20 ms */
#define CL_DEBOUNCE_IGNITION_SAMPLES 10u /* 50 ms */

typedef struct {
    uint16_t threshold[CL_IN_COUNT];
    uint16_t count[CL_IN_COUNT];
    uint32_t stable; /* debounced bit mask */
} cl_debouncer_t;

/* thresholds may be NULL to use the defaults. Threshold 0 is treated as 1. */
void cl_debounce_init(cl_debouncer_t *d, const uint16_t *thresholds, uint32_t initial_stable);

/* Feeds one raw sample; returns the debounced mask. */
uint32_t cl_debounce_update(cl_debouncer_t *d, uint32_t raw);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_DEBOUNCE_H */
