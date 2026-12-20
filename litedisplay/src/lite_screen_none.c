/* lite_screen_none.c - no window on this system (Linux build): the display
 * runs headless. The Qt display (display/) is the windowed one on Linux. */
#include "litedisplay/lite_screen.h"

#include <errno.h>

bool lite_screen_available(void) { return false; }

int lite_screen_open(lite_screen_t **out, const lite_screen_opts_t *o, const char **msg)
{
    (void)o;
    *out = NULL;
    *msg = "this build has no window support (QNX Screen only); use --headless";
    return -ENOTSUP;
}

int lite_screen_begin(lite_screen_t *s, lite_canvas_t *c)
{
    (void)s;
    (void)c;
    return -ENOTSUP;
}

int lite_screen_post(lite_screen_t *s)
{
    (void)s;
    return -ENOTSUP;
}

void lite_screen_close(lite_screen_t *s) { (void)s; }
