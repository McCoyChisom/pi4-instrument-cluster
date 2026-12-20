/* input_mock.c - in-memory input backend for development and tests */
#include "cluster/input_hal.h"

#include <ctype.h>
#include <errno.h>
#include <string.h>

static const char *const k_names[CL_IN_COUNT] = {
    [CL_IN_TURN_LEFT] = "turn_left",   [CL_IN_TURN_RIGHT] = "turn_right",
    [CL_IN_HIGH_BEAM] = "high_beam",   [CL_IN_FLASH_PASS] = "flash_pass",
    [CL_IN_HAZARD_BTN] = "hazard",     [CL_IN_LIGHTS] = "lights",
    [CL_IN_IGNITION] = "ignition",
};

const char *cl_input_name(cl_input_id_t id)
{
    if ((unsigned)id >= (unsigned)CL_IN_COUNT) {
        return "?";
    }
    return k_names[id];
}

int cl_input_from_name(const char *name)
{
    for (int i = 0; i < (int)CL_IN_COUNT; i++) {
        if (strcmp(name, k_names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static int mock_read(cl_input_hal_t *hal, uint32_t now_ms, uint32_t *raw_bits)
{
    cl_mock_input_t *m = (cl_mock_input_t *)hal->ctx;
    if (m->fail_errno > 0) {
        return -m->fail_errno;
    }
    for (unsigned i = 0; i < (unsigned)CL_IN_COUNT; i++) {
        const uint32_t bit = 1u << i;
        if (m->pending_press & bit) {
            m->pending_press &= ~bit;
            m->raw |= bit;
            m->release_at[i] = now_ms + CL_MOCK_PRESS_MS;
            m->timed |= bit;
        } else if ((m->timed & bit) && (int32_t)(now_ms - m->release_at[i]) >= 0) {
            m->raw &= ~bit;
            m->timed &= ~bit;
        }
    }
    *raw_bits = m->raw & CL_IN_ALL_MASK;
    return 0;
}

static void mock_close(cl_input_hal_t *hal)
{
    (void)hal;
}

void cl_mock_input_init(cl_input_hal_t *hal, cl_mock_input_t *mock)
{
    memset(mock, 0, sizeof *mock);
    hal->name = "mock";
    hal->read_raw = mock_read;
    hal->close = mock_close;
    hal->ctx = mock;
}

void cl_mock_input_set(cl_mock_input_t *mock, cl_input_id_t id, bool asserted)
{
    const uint32_t bit = CL_IN_BIT(id);
    mock->timed &= ~bit;
    mock->pending_press &= ~bit;
    if (asserted) {
        mock->raw |= bit;
    } else {
        mock->raw &= ~bit;
    }
}

void cl_mock_input_press(cl_mock_input_t *mock, cl_input_id_t id)
{
    mock->pending_press |= CL_IN_BIT(id);
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
    size_t i = 0;
    while (s[i] != '\0' && isspace((unsigned char)s[i])) {
        i++;
    }
    if (i > 0) {
        memmove(s, s + i, n - i + 1);
    }
}

int cl_mock_input_command(cl_mock_input_t *mock, const char *line)
{
    char buf[64];
    if (line == NULL) {
        return -EINVAL;
    }
    const size_t len = strlen(line);
    if (len >= sizeof buf) {
        return -EINVAL;
    }
    memcpy(buf, line, len + 1u);
    trim(buf);

    if (strcmp(buf, "reset") == 0) {
        for (int i = 0; i < (int)CL_IN_COUNT; i++) {
            cl_mock_input_set(mock, (cl_input_id_t)i, false);
        }
        return 0;
    }
    if (strncmp(buf, "press ", 6) == 0) {
        char *name = buf + 6;
        trim(name);
        const int id = cl_input_from_name(name);
        if (id < 0) {
            return -EINVAL;
        }
        cl_mock_input_press(mock, (cl_input_id_t)id);
        return 0;
    }
    char *eq = strchr(buf, '=');
    if (eq == NULL) {
        return -EINVAL;
    }
    *eq = '\0';
    char *name = buf;
    char *val = eq + 1;
    trim(name);
    trim(val);
    const int id = cl_input_from_name(name);
    if (id < 0 || (strcmp(val, "0") != 0 && strcmp(val, "1") != 0)) {
        return -EINVAL;
    }
    cl_mock_input_set(mock, (cl_input_id_t)id, val[0] == '1');
    return 0;
}
