/*
 * lite_screen.h - shows the rendered cluster in a window.
 *
 * On QNX this is a QNX Screen window (lite_screen_qnx.c, linked with
 * -lscreen). Elsewhere there is no window (lite_screen_none.c): the display
 * then runs headless and can still write snapshots (lite_write_ppm).
 */
#ifndef LITEDISPLAY_LITE_SCREEN_H
#define LITEDISPLAY_LITE_SCREEN_H

#include <stdbool.h>

#include "litedisplay/lite_render.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool fullscreen;   /* scale to the display width, keeping the shape */
    bool have_pos;     /* place the window at x, y (else centred) */
    int x, y;
    bool swap_rb;      /* swap red and blue before showing (if colours look wrong) */
    int zorder;        /* above other windows */
} lite_screen_opts_t;

typedef struct lite_screen lite_screen_t;

/* True when this build can open a window at all. */
bool lite_screen_available(void);
/* Opens a LITE_W x LITE_H window. Returns 0 or -errno; *msg says which step
 * failed (a static string). */
int lite_screen_open(lite_screen_t **out, const lite_screen_opts_t *o, const char **msg);
/* Gives the canvas for the next frame (a buffer of the window). */
int lite_screen_begin(lite_screen_t *s, lite_canvas_t *c);
/* Shows the frame drawn since lite_screen_begin(). */
int lite_screen_post(lite_screen_t *s);
void lite_screen_close(lite_screen_t *s);

#ifdef __cplusplus
}
#endif

#endif /* LITEDISPLAY_LITE_SCREEN_H */
