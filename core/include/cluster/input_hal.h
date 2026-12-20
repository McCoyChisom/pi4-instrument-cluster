/*
 * input_hal.h - Hardware abstraction for stalk and switch inputs.
 *
 * A backend delivers one *raw, undebounced* sample of all logical inputs as a
 * bit mask (bit n = cl_input_id_t n, 1 = asserted / active). Electrical
 * polarity, pull-ups and pin mapping are the backend's concern; the core only
 * sees logical levels.
 *
 * Backends:
 *   - mock  (input_mock.c): in-memory, scriptable; used by tests and benches.
 *   - gpio  : NOT IMPLEMENTED. Added only once the stalk/switch hardware and a
 *             protected 3.3 V interface are confirmed. See README "Wiring".
 */
#ifndef CLUSTER_INPUT_HAL_H
#define CLUSTER_INPUT_HAL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CL_IN_TURN_LEFT = 0, /* stalk down, latching                 */
    CL_IN_TURN_RIGHT,    /* stalk up, latching                   */
    CL_IN_HIGH_BEAM,     /* stalk pushed forward, latching        */
    CL_IN_FLASH_PASS,    /* stalk pulled back, momentary          */
    CL_IN_HAZARD_BTN,    /* hazard push button, momentary (toggle) */
    CL_IN_LIGHTS,        /* headlight switch, latching            */
    CL_IN_IGNITION,      /* ignition / KL15, latching             */
    CL_IN_COUNT
} cl_input_id_t;

#define CL_IN_BIT(id) (1u << (unsigned)(id))
#define CL_IN_ALL_MASK ((1u << (unsigned)CL_IN_COUNT) - 1u)

/* Input sampling period for the debouncer. */
#define CL_INPUT_SAMPLE_MS 5u

const char *cl_input_name(cl_input_id_t id);
/* Returns the id for a name such as "turn_left", or -1. */
int cl_input_from_name(const char *name);

typedef struct cl_input_hal {
    const char *name;
    /* Fill *raw_bits with the current raw sample. Returns 0 or -errno. */
    int (*read_raw)(struct cl_input_hal *hal, uint32_t now_ms, uint32_t *raw_bits);
    void (*close)(struct cl_input_hal *hal);
    void *ctx;
} cl_input_hal_t;

static inline int cl_input_read(cl_input_hal_t *hal, uint32_t now_ms, uint32_t *raw)
{
    return hal->read_raw(hal, now_ms, raw);
}

/* ---- Mock backend ---------------------------------------------------------- */
#define CL_MOCK_PRESS_MS 100u /* duration of a "press" command */

typedef struct {
    uint32_t raw;                      /* current raw level per input       */
    uint32_t release_at[CL_IN_COUNT];  /* release time of a timed press     */
    uint32_t timed;                    /* inputs with a running press timer */
    uint32_t pending_press;            /* presses waiting for a timestamp  */
    int fail_errno;                    /* >0: read_raw fails with -fail_errno */
} cl_mock_input_t;

void cl_mock_input_init(cl_input_hal_t *hal, cl_mock_input_t *mock);
void cl_mock_input_set(cl_mock_input_t *mock, cl_input_id_t id, bool asserted);
/* Asserts an input for CL_MOCK_PRESS_MS from the next read. */
void cl_mock_input_press(cl_mock_input_t *mock, cl_input_id_t id);

/*
 * Applies a text command (one line) to the mock:
 *   "<name>=0" | "<name>=1"   set a latching level
 *   "press <name>"            momentary press (CL_MOCK_PRESS_MS)
 *   "reset"                   all inputs released
 * Returns 0 on success, -EINVAL on a malformed command.
 */
int cl_mock_input_command(cl_mock_input_t *mock, const char *line);

#ifdef __cplusplus
}
#endif

#endif /* CLUSTER_INPUT_HAL_H */
