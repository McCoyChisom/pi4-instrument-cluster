/* diag.c - see diag.h */
#include "cluster/diag.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster/input_hal.h"

const char *cl_core_mode_name(cl_core_mode_t m)
{
    switch (m) {
    case CL_MODE_INIT: return "INIT";
    case CL_MODE_RUN: return "RUN";
    case CL_MODE_DEGRADED: return "DEGRADED";
    case CL_MODE_FAULT: return "FAULT";
    }
    return "?";
}

void cl_diag_init(cl_diag_t *d, cl_core_t *core, cl_link_t *link)
{
    memset(d, 0, sizeof *d);
    d->core = core;
    d->link = link;
    d->config.debounce_ms = (uint16_t)(CL_DEBOUNCE_DEFAULT_SAMPLES * CL_INPUT_SAMPLE_MS);
    d->config.ignition_debounce_ms = (uint16_t)(CL_DEBOUNCE_IGNITION_SAMPLES * CL_INPUT_SAMPLE_MS);
    d->config.log_level = 6;
}

void cl_diag_apply_debounce(cl_diag_t *d)
{
    for (unsigned i = 0; i < (unsigned)CL_IN_COUNT; i++) {
        const uint16_t ms = (i == (unsigned)CL_IN_IGNITION) ? d->config.ignition_debounce_ms : d->config.debounce_ms;
        d->core->deb.threshold[i] = (uint16_t)(ms / CL_INPUT_SAMPLE_MS);
        d->core->deb.count[i] = 0u;
    }
}

typedef struct {
    char *buf;
    size_t size;
    size_t len;
} out_t;

static void out(out_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void out(out_t *o, const char *fmt, ...)
{
    if (o->len >= o->size) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(o->buf + o->len, o->size - o->len, fmt, ap); /* NOLINT(clang-analyzer-valist.Uninitialized) */
    va_end(ap);
    if (n > 0) {
        o->len += (size_t)n;
        if (o->len >= o->size) {
            o->len = o->size - 1u;
        }
    }
}

static const char *ecu_name(cl_rx_status_t s)
{
    switch (s) {
    case CL_RX_WAITING: return "waiting";
    case CL_RX_VALID: return "valid";
    case CL_RX_TIMEOUT: return "timeout";
    }
    return "?";
}

static void do_status(cl_diag_t *d, uint32_t now_ms, out_t *o)
{
    cl_cluster_telltales_t t;
    cl_cluster_gauges_t g;
    cl_core_build_telltales(d->core, now_ms, &t);
    cl_core_build_gauges(d->core, now_ms, &g);
    const bool link_up = (d->link == NULL) || d->link->state == CL_LINK_UP;
    out(o, "OK mode=%s ecu=%s link=%s ignition=%d turn=%u hazard=%d high_beam=%d low_beam=%d mil=%d "
           "ecu_fault=%d input_fault=%d speed_ckph=%u rpm=%u uptime_ms=%u",
        cl_core_mode_name(cl_core_mode(d->core, now_ms)), ecu_name(d->core->ecu.status), link_up ? "up" : "down",
        (int)t.ignition_on, t.turn_request, (int)t.hazard_active, (int)t.high_beam, (int)t.low_beam, (int)t.mil,
        (int)t.ecu_comm_fault, (int)t.input_fault, g.vehicle_speed_ckph, g.engine_speed_rpm,
        (uint32_t)(now_ms - d->core->start_ms));
}

static void do_counters(cl_diag_t *d, out_t *o)
{
    const cl_rx_stats_t *s = &d->core->ecu.stats;
    out(o, "OK rx_ok=%u bad_dlc=%u bad_crc=%u bad_value=%u repeated=%u sequence_errors=%u lost_frames=%u "
           "timeouts=%u input_read_errors=%u foreign_frames=%u",
        s->accepted, s->bad_dlc, s->bad_crc, s->bad_value, s->repeated, s->sequence_errors, s->lost_frames,
        s->timeouts, d->core->stats.input_read_errors, d->core->stats.foreign_frames);
    if (d->link != NULL) {
        const cl_link_stats_t *l = &d->link->stats;
        out(o, " tx_ok=%u tx_dropped=%u tx_failed=%u link_losses=%u reopen_ok=%u", l->tx_ok, l->tx_dropped,
            l->tx_failed, l->link_losses, l->reopen_ok);
    }
}

static int parse_u16(const char *s, uint16_t lo, uint16_t hi, uint16_t *v)
{
    if (*s == '\0') {
        return -1;
    }
    char *end = NULL;
    const unsigned long x = strtoul(s, &end, 10);
    if (*end != '\0' || x < lo || x > hi) {
        return -1;
    }
    *v = (uint16_t)x;
    return 0;
}

static void do_set(cl_diag_t *d, char *arg, out_t *o)
{
    char *eq = strchr(arg, '=');
    if (eq == NULL) {
        out(o, "ERR bad_key expected SET key=value");
        return;
    }
    *eq = '\0';
    const char *key = arg;
    const char *val = eq + 1;
    uint16_t v = 0;
    cl_core_config_t cfg = d->config;
    if (strcmp(key, "debounce_ms") == 0) {
        if (parse_u16(val, 5, 200, &v) < 0 || (v % CL_INPUT_SAMPLE_MS) != 0u) {
            out(o, "ERR bad_value debounce_ms must be 5..200 in steps of 5");
            return;
        }
        cfg.debounce_ms = v;
    } else if (strcmp(key, "ignition_debounce_ms") == 0) {
        if (parse_u16(val, 5, 500, &v) < 0 || (v % CL_INPUT_SAMPLE_MS) != 0u) {
            out(o, "ERR bad_value ignition_debounce_ms must be 5..500 in steps of 5");
            return;
        }
        cfg.ignition_debounce_ms = v;
    } else if (strcmp(key, "log_level") == 0) {
        if (parse_u16(val, 3, 7, &v) < 0 || v == 5u) {
            out(o, "ERR bad_value log_level must be 3, 4, 6 or 7");
            return;
        }
        cfg.log_level = (int)v;
    } else {
        out(o, "ERR bad_key unknown key");
        return;
    }
    d->config = cfg;
    cl_diag_apply_debounce(d);
    if (d->on_config != NULL) {
        d->on_config(&d->config, d->user);
    }
    out(o, "OK");
}

size_t cl_diag_handle(cl_diag_t *d, const char *req, size_t req_len, uint32_t now_ms, char *resp,
                      size_t resp_size)
{
    out_t o = {resp, resp_size, 0};
    if (resp_size == 0u) {
        return 0;
    }
    resp[0] = '\0';
    if (req_len >= CL_DIAG_MAX_REQUEST) {
        out(&o, "ERR too_long request exceeds %u bytes", CL_DIAG_MAX_REQUEST - 1u);
        return o.len;
    }
    char r[CL_DIAG_MAX_REQUEST];
    memcpy(r, req, req_len);
    r[req_len] = '\0';
    /* strip trailing CR/LF/space */
    size_t n = strlen(r);
    while (n > 0 && (r[n - 1] == '\n' || r[n - 1] == '\r' || r[n - 1] == ' ')) {
        r[--n] = '\0';
    }

    if (strcmp(r, "VERSION") == 0) {
        out(&o, "OK version=%s diag_protocol=%s can_protocol=0.1", CL_VERSION_STRING, CL_DIAG_PROTOCOL_VERSION);
    } else if (strcmp(r, "STATUS") == 0) {
        do_status(d, now_ms, &o);
    } else if (strcmp(r, "COUNTERS") == 0) {
        do_counters(d, &o);
    } else if (strcmp(r, "RESET_COUNTERS") == 0) {
        memset(&d->core->ecu.stats, 0, sizeof d->core->ecu.stats);
        memset(&d->core->stats, 0, sizeof d->core->stats);
        if (d->link != NULL) {
            memset(&d->link->stats, 0, sizeof d->link->stats);
        }
        out(&o, "OK");
    } else if (strcmp(r, "GET_CONFIG") == 0) {
        out(&o, "OK debounce_ms=%u ignition_debounce_ms=%u log_level=%d", d->config.debounce_ms,
            d->config.ignition_debounce_ms, d->config.log_level);
    } else if (strncmp(r, "SET ", 4) == 0) {
        do_set(d, r + 4, &o);
    } else {
        out(&o, "ERR unknown_request");
    }
    return o.len;
}
