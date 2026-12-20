/*
 * lite_render.h - draws the cluster screen into a plain pixel buffer.
 *
 * The layout and colours follow the Qt display (display/qml/Main.qml):
 * telltale strip on top, speed gauge left, rpm gauge right, mode, ignition,
 * coolant and link status in the middle, and a "CLUSTER DATA LOST" banner when
 * nothing arrives. It needs no graphics library: every shape is computed per
 * pixel with smooth (anti-aliased) edges, so the same code runs on Linux and
 * on QNX, and the tests can check single pixels.
 *
 * Pixels are 32-bit 0x00RRGGBB. Gauge angles are screen angles in degrees,
 * clockwise from the right (+x), as in the QML Canvas code.
 */
#ifndef LITEDISPLAY_LITE_RENDER_H
#define LITEDISPLAY_LITE_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#include "litedisplay/lite_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LITE_W 1280
#define LITE_H 480

/* Colours (0x00RRGGBB), the same as the QML display. */
#define LITE_COL_BG          0x0B0E13u
#define LITE_COL_DIM         0x26303Bu /* unlit telltale border, empty coolant bar */
#define LITE_COL_TRACK       0x1C242Eu /* gauge track, unlit turn arrow */
#define LITE_COL_REDZONE     0x7A1D1Au
#define LITE_COL_TICK        0x9AA7B4u
#define LITE_COL_RED         0xFF3B30u
#define LITE_COL_ARC         0x3FB6FFu
#define LITE_COL_NEEDLE      0xFF6B3Du
#define LITE_COL_HUB         0x2A3440u
#define LITE_COL_VALUE       0xF2F5F8u
#define LITE_COL_VALUE_DIM   0x5D6875u
#define LITE_COL_LABEL       0x7F8C99u
#define LITE_COL_TEXT        0xC9D4DFu
#define LITE_COL_GREEN       0x2FD06Bu
#define LITE_COL_BLUE        0x2F7DFFu
#define LITE_COL_AMBER       0xFFB020u
#define LITE_COL_UNLIT_TEXT  0x3A4552u
#define LITE_COL_BANNER_BG   0x3A1215u
#define LITE_COL_BANNER_TEXT 0xFF6B60u

#define LITE_GAUGE_START_DEG 150.0
#define LITE_GAUGE_SWEEP_DEG 240.0
#define LITE_SPEED_MAX       240.0
#define LITE_RPM_MAX         8000.0
#define LITE_RPM_RED_FROM    6500.0

typedef struct {
    int x, y, w, h;
} lite_rect_t;

typedef enum {
    LITE_TT_LEFT = 0,
    LITE_TT_LOW,
    LITE_TT_HIGH,
    LITE_TT_HAZARD,
    LITE_TT_MIL,
    LITE_TT_ECU,
    LITE_TT_INPUT,
    LITE_TT_RIGHT,
    LITE_TT_COUNT
} lite_telltale_t;

/* Where everything is drawn; the tests use it to find the pixels to check. */
typedef struct {
    int speed_cx, speed_cy; /* gauge centres */
    int rpm_cx, rpm_cy;
    int dial_r;             /* radius of the track and value arc */
    int needle_len;
    lite_rect_t telltale[LITE_TT_COUNT];
    lite_rect_t speed_value, rpm_value; /* digital readouts */
    lite_rect_t mode_text, ignition_text, coolant_text, coolant_bar, link_text;
    lite_rect_t banner;
} lite_layout_t;

void lite_layout(lite_layout_t *l);
/* Screen angle of a gauge value (clamped to 0..max). */
double lite_gauge_angle_deg(double value, double max);

/* A pixel buffer to draw into; stride is in pixels. */
typedef struct {
    uint32_t *px;
    int w, h, stride;
} lite_canvas_t;

/* Holds the parts of the screen that never change (dials, ticks, scale
 * numbers), drawn once, so each frame only draws what moves. */
typedef struct {
    uint32_t *background; /* LITE_W x LITE_H */
    lite_layout_t layout;
} lite_renderer_t;

/* Returns 0 or -ENOMEM. */
int lite_renderer_init(lite_renderer_t *r);
void lite_renderer_free(lite_renderer_t *r);
/* Draws the whole screen for model m. The canvas must be LITE_W x LITE_H. */
void lite_render(const lite_renderer_t *r, lite_canvas_t *c, const lite_model_t *m);

/* Writes the canvas as a binary PPM image (P6). The file is written to
 * PATH.tmp and renamed, so a reader never sees half a picture.
 * Returns 0 or -errno. */
int lite_write_ppm(const lite_canvas_t *c, const char *path);

#ifdef __cplusplus
}
#endif

#endif /* LITEDISPLAY_LITE_RENDER_H */
