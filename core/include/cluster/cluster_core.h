/*
 * cluster_core.h - Instrument-cluster core: inputs + ECU data -> cluster
 * state messages. Pure logic, no OS calls: time is passed in, frames are
 * passed in and out, so every behaviour is unit-testable.
 *
 * Call sequence per CL_INPUT_SAMPLE_MS tick (see core/app/cluster_core_main.c):
 *   cl_core_on_input_sample()      once
 *   cl_core_on_rx()                for every received frame
 *   cl_core_collect_tx()           send the returned frames
 */
#ifndef CLUSTER_CORE_H
#define CLUSTER_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cluster/can_codec.h"
#include "cluster/cluster_state.h"
#include "cluster/debounce.h"
#include "cluster/rx_monitor.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t input_read_errors;
    uint32_t foreign_frames; /* frames with ids the core does not consume */
} cl_core_stats_t;

typedef struct {
    cl_debouncer_t deb;
    cl_state_t st;
    cl_rx_monitor_t ecu;
    uint32_t start_ms;
    uint32_t debounced;
    bool input_hal_fault;
    bool link_fault;  /* set by the application from link supervision */
    bool have_tx_gauges;
    bool have_tx_tt;
    uint32_t last_gauges_ms;
    uint32_t last_tt_ms;
    uint8_t gauges_counter;
    uint8_t tt_counter;
    cl_cluster_telltales_t last_tt;
    cl_core_stats_t stats;
} cl_core_t;

void cl_core_init(cl_core_t *c, uint32_t now_ms);

/* read_result: return value of the HAL read (0 ok, <0 error; raw ignored). */
void cl_core_on_input_sample(cl_core_t *c, int read_result, uint32_t raw, uint32_t now_ms);
void cl_core_on_rx(cl_core_t *c, const cl_can_frame_t *f, uint32_t now_ms);
void cl_core_set_link_fault(cl_core_t *c, bool fault);

/* Writes up to max frames due at now_ms into out[]; returns the count. */
size_t cl_core_collect_tx(cl_core_t *c, uint32_t now_ms, cl_can_frame_t *out, size_t max);

/* Current derived signals (as they would be sent now; counter not advanced). */
void cl_core_build_gauges(const cl_core_t *c, uint32_t now_ms, cl_cluster_gauges_t *g);
void cl_core_build_telltales(const cl_core_t *c, uint32_t now_ms, cl_cluster_telltales_t *t);
cl_core_mode_t cl_core_mode(const cl_core_t *c, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_CORE_H */
