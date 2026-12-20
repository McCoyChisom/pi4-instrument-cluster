/*
 * lite_model.h - display-side view of the cluster state, in C.
 *
 * The same rules as the Qt display's ClusterModel (display/src/ClusterModel.h):
 * it is fed raw CLUSTER_GAUGES (0x310) and CLUSTER_TELLTALES (0x311) frames,
 * decodes them with the shared protocol library, ignores a frame whose alive
 * counter repeats (a frozen sender), and marks each message stale when it
 * stops arriving. It makes no cluster decisions: blinking, debouncing and
 * fault handling all happen in cluster-core.
 */
#ifndef LITEDISPLAY_LITE_MODEL_H
#define LITEDISPLAY_LITE_MODEL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cluster/can_codec.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    cl_cluster_gauges_t g;
    cl_cluster_telltales_t t;
    bool gauges_stale;
    bool telltales_stale;
    bool can_link_up;
    bool have_gauges_ctr;
    bool have_tt_ctr;
    uint32_t last_gauges_ms;
    uint32_t last_tt_ms;
    uint32_t frames_ok;
    uint32_t frames_bad;
    uint32_t version; /* incremented on every visible change */
} lite_model_t;

void lite_model_init(lite_model_t *m);
/* Returns the decode result (CL_DEC_WRONG_ID for frames that are not ours,
 * CL_DEC_BAD_VALUE for a repeated alive counter). */
cl_decode_result_t lite_model_handle_frame(lite_model_t *m, const cl_can_frame_t *f, uint32_t now_ms);
/* Applies the reception timeouts; call periodically (e.g. every 20 ms). */
void lite_model_tick(lite_model_t *m, uint32_t now_ms);
void lite_model_set_link_up(lite_model_t *m, bool up);

bool lite_speed_valid(const lite_model_t *m);
double lite_speed_kph(const lite_model_t *m); /* 0 when invalid */
bool lite_rpm_valid(const lite_model_t *m);
int lite_rpm(const lite_model_t *m);
bool lite_coolant_valid(const lite_model_t *m);
int lite_coolant_c(const lite_model_t *m);
/* Telltales read as off while the telltale message is stale. */
bool lite_turn_left(const lite_model_t *m);
bool lite_turn_right(const lite_model_t *m);
bool lite_high_beam(const lite_model_t *m);
bool lite_low_beam(const lite_model_t *m);
bool lite_hazard(const lite_model_t *m);
bool lite_mil(const lite_model_t *m);
bool lite_ecu_fault(const lite_model_t *m);
bool lite_input_fault(const lite_model_t *m);
bool lite_ignition(const lite_model_t *m);
int lite_core_mode(const lite_model_t *m); /* -1 while stale */
const char *lite_core_mode_name(const lite_model_t *m);
/* Both messages stale: the "CLUSTER DATA LOST" banner shows. */
bool lite_no_data(const lite_model_t *m);

/* One-line key=value snapshot, the same format as cluster-display's
 * --state-log. Returns the snprintf result. */
int lite_state_line(const lite_model_t *m, char *buf, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* LITEDISPLAY_LITE_MODEL_H */
