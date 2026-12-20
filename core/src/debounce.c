/* debounce.c - see debounce.h */
#include "cluster/debounce.h"

#include <string.h>

void cl_debounce_init(cl_debouncer_t *d, const uint16_t *thresholds, uint32_t initial_stable)
{
    memset(d, 0, sizeof *d);
    for (unsigned i = 0; i < (unsigned)CL_IN_COUNT; i++) {
        uint16_t t = CL_DEBOUNCE_DEFAULT_SAMPLES;
        if (thresholds != NULL) {
            t = thresholds[i];
        } else if (i == (unsigned)CL_IN_IGNITION) {
            t = CL_DEBOUNCE_IGNITION_SAMPLES;
        }
        d->threshold[i] = (t == 0u) ? 1u : t;
    }
    d->stable = initial_stable & CL_IN_ALL_MASK;
}

uint32_t cl_debounce_update(cl_debouncer_t *d, uint32_t raw)
{
    raw &= CL_IN_ALL_MASK;
    for (unsigned i = 0; i < (unsigned)CL_IN_COUNT; i++) {
        const uint32_t bit = 1u << i;
        if ((raw & bit) == (d->stable & bit)) {
            d->count[i] = 0u;
            continue;
        }
        if (d->count[i] < UINT16_MAX) {
            d->count[i]++;
        }
        if (d->count[i] >= d->threshold[i]) {
            d->stable ^= bit;
            d->count[i] = 0u;
        }
    }
    return d->stable;
}
