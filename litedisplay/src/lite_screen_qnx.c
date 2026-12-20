/*
 * lite_screen_qnx.c - a QNX Screen window for the lite display.
 *
 * Screen is QNX's windowing system. The display asks it for a window with two
 * buffers in ordinary memory (SCREEN_USAGE_WRITE): it draws a frame into one
 * buffer with the CPU while Screen shows the other, then "posts" the new one.
 * No OpenGL, no Qt. Screen scales the window when --fullscreen asks for a
 * size other than 1280 x 480.
 */
#include "litedisplay/lite_screen.h"

#include <errno.h>
#include <screen/screen.h>
#include <stdint.h>
#include <stdlib.h>

struct lite_screen {
    screen_context_t ctx;
    screen_window_t win;
    screen_event_t ev;
    screen_buffer_t cur;
    lite_canvas_t canvas;
    bool swap_rb;
    bool closed;
};

bool lite_screen_available(void) { return true; }

static int err_or(int fallback) { return errno != 0 ? errno : fallback; }

static void destroy(lite_screen_t *s)
{
    if (s->ev != NULL) {
        screen_destroy_event(s->ev);
    }
    if (s->win != NULL) {
        screen_destroy_window(s->win);
    }
    if (s->ctx != NULL) {
        screen_destroy_context(s->ctx);
    }
    free(s);
}

static int fail(lite_screen_t *s, const char **msg, const char *what)
{
    const int e = err_or(EIO);
    *msg = what;
    destroy(s);
    return -e;
}

int lite_screen_open(lite_screen_t **out, const lite_screen_opts_t *o, const char **msg)
{
    *out = NULL;
    lite_screen_t *s = calloc(1, sizeof *s);
    if (s == NULL) {
        *msg = "out of memory";
        return -ENOMEM;
    }
    s->swap_rb = o->swap_rb;
    errno = 0;
    if (screen_create_context(&s->ctx, SCREEN_APPLICATION_CONTEXT) != 0) {
        s->ctx = NULL;
        return fail(s, msg, "screen_create_context failed: is the Screen service running?");
    }
    if (screen_create_window(&s->win, s->ctx) != 0) {
        s->win = NULL;
        return fail(s, msg, "screen_create_window failed");
    }
    if (screen_create_event(&s->ev) != 0) {
        s->ev = NULL;
        return fail(s, msg, "screen_create_event failed");
    }

    const int usage = SCREEN_USAGE_WRITE | SCREEN_USAGE_NATIVE;
    const int format = SCREEN_FORMAT_RGBX8888;
    const int buf_size[2] = {LITE_W, LITE_H};
    if (screen_set_window_property_iv(s->win, SCREEN_PROPERTY_USAGE, &usage) != 0 ||
        screen_set_window_property_iv(s->win, SCREEN_PROPERTY_FORMAT, &format) != 0 ||
        screen_set_window_property_iv(s->win, SCREEN_PROPERTY_BUFFER_SIZE, buf_size) != 0) {
        return fail(s, msg, "setting the window format failed");
    }

    /* Window size and place on the display. */
    int disp_size[2] = {0, 0};
    screen_display_t disp = NULL;
    if (screen_get_window_property_pv(s->win, SCREEN_PROPERTY_DISPLAY, (void **)&disp) == 0 && disp != NULL) {
        screen_get_display_property_iv(disp, SCREEN_PROPERTY_SIZE, disp_size);
    }
    int size[2] = {LITE_W, LITE_H};
    if (o->fullscreen && disp_size[0] > 0 && disp_size[1] > 0) {
        size[0] = disp_size[0];
        size[1] = disp_size[0] * LITE_H / LITE_W;
        if (size[1] > disp_size[1]) {
            size[1] = disp_size[1];
            size[0] = disp_size[1] * LITE_W / LITE_H;
        }
    }
    int pos[2] = {0, 0};
    if (o->have_pos) {
        pos[0] = o->x;
        pos[1] = o->y;
    } else if (disp_size[0] > 0 && disp_size[1] > 0) {
        pos[0] = (disp_size[0] - size[0]) / 2 > 0 ? (disp_size[0] - size[0]) / 2 : 0;
        pos[1] = (disp_size[1] - size[1]) / 2 > 0 ? (disp_size[1] - size[1]) / 2 : 0;
    }
    if (screen_set_window_property_iv(s->win, SCREEN_PROPERTY_SIZE, size) != 0 ||
        screen_set_window_property_iv(s->win, SCREEN_PROPERTY_POSITION, pos) != 0) {
        return fail(s, msg, "setting the window size or position failed");
    }
    screen_set_window_property_iv(s->win, SCREEN_PROPERTY_ZORDER, &o->zorder);

    if (screen_create_window_buffers(s->win, 2) != 0) {
        return fail(s, msg, "screen_create_window_buffers failed");
    }
    *out = s;
    return 0;
}

/* Reads pending Screen events without waiting; notes a close request. */
static void drain_events(lite_screen_t *s)
{
    for (int i = 0; i < 64; i++) {
        if (screen_get_event(s->ctx, s->ev, 0) != 0) {
            return;
        }
        int type = SCREEN_EVENT_NONE;
        screen_get_event_property_iv(s->ev, SCREEN_PROPERTY_TYPE, &type);
        if (type == SCREEN_EVENT_NONE) {
            return;
        }
        if (type == SCREEN_EVENT_CLOSE) {
            s->closed = true;
        }
    }
}

int lite_screen_begin(lite_screen_t *s, lite_canvas_t *c)
{
    drain_events(s);
    if (s->closed) {
        return -ECANCELED; /* the window was closed */
    }
    screen_buffer_t bufs[2] = {NULL, NULL};
    errno = 0;
    if (screen_get_window_property_pv(s->win, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)bufs) != 0 ||
        bufs[0] == NULL) {
        return -err_or(EIO);
    }
    void *ptr = NULL;
    int stride = 0;
    if (screen_get_buffer_property_pv(bufs[0], SCREEN_PROPERTY_POINTER, &ptr) != 0 ||
        screen_get_buffer_property_iv(bufs[0], SCREEN_PROPERTY_STRIDE, &stride) != 0 || ptr == NULL ||
        stride < LITE_W * 4) {
        return -err_or(EIO);
    }
    s->cur = bufs[0];
    s->canvas = (lite_canvas_t){(uint32_t *)ptr, LITE_W, LITE_H, stride / 4};
    *c = s->canvas;
    return 0;
}

/* 0x00RRGGBB -> 0x00BBGGRR, for a screen that reads the bytes the other way. */
static void swap_red_blue(const lite_canvas_t *c)
{
    for (size_t y = 0; y < (size_t)c->h; y++) {
        uint32_t *row = c->px + y * (size_t)c->stride;
        for (size_t x = 0; x < (size_t)c->w; x++) {
            const uint32_t p = row[x];
            row[x] = ((p & 0xFFu) << 16) | (p & 0xFF00u) | ((p >> 16) & 0xFFu);
        }
    }
}

int lite_screen_post(lite_screen_t *s)
{
    if (s->cur == NULL) {
        return -EINVAL;
    }
    if (s->swap_rb) {
        swap_red_blue(&s->canvas);
    }
    const int dirty[4] = {0, 0, LITE_W, LITE_H};
    errno = 0;
    const int rc = screen_post_window(s->win, s->cur, 1, dirty, 0);
    s->cur = NULL;
    return rc == 0 ? 0 : -err_or(EIO);
}

void lite_screen_close(lite_screen_t *s)
{
    if (s != NULL) {
        destroy(s);
    }
}
