/* lite_render.c - see lite_render.h
 *
 * Every shape is drawn by asking, for each pixel near it, how far the pixel's
 * centre is from the shape's edge (a "signed distance": negative inside).
 * A pixel fully inside gets the colour, one fully outside keeps the
 * background, and a pixel the edge cuts through is mixed in proportion. That
 * gives smooth edges without a graphics library. Text uses a 5x7 dot font
 * for labels and 7-segment digits for the large speed and rpm readouts.
 */
#include "litedisplay/lite_render.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define DEG2RAD(d) ((d) * M_PI / 180.0)

#define GAUGE_SIZE   360
#define GAUGE_TOP    90 /* (480 - 360) / 2 + 30, as in Main.qml */
#define DIAL_HALF_W  5.0
#define VALUE_DIGIT_H 52.0

/* ---- Pixels -------------------------------------------------------------- */

/* dst + (src - dst) * a per colour channel, a in 0..1 */
static uint32_t mix(uint32_t dst, uint32_t src, double a)
{
    if (a <= 0.0) {
        return dst;
    }
    if (a >= 1.0) {
        return src;
    }
    uint32_t out = 0;
    for (unsigned sh = 0; sh <= 16u; sh += 8u) {
        const double d = (double)((dst >> sh) & 0xFFu);
        const double s = (double)((src >> sh) & 0xFFu);
        const uint32_t v = (uint32_t)(d + (s - d) * a + 0.5);
        out |= (v & 0xFFu) << sh;
    }
    return out;
}

static void plot(lite_canvas_t *c, int x, int y, uint32_t col, double a)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) {
        return;
    }
    uint32_t *p = &c->px[(size_t)y * (size_t)c->stride + (size_t)x];
    *p = mix(*p, col, a);
}

/* Share of a pixel covered by a shape whose edge is d pixels away from the
 * pixel centre (d < 0: centre inside). */
static double cover(double d)
{
    const double a = 0.5 - d;
    return a < 0.0 ? 0.0 : (a > 1.0 ? 1.0 : a);
}

static void fill_rect(lite_canvas_t *c, int x, int y, int w, int h, uint32_t col)
{
    const int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    const int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = &c->px[(size_t)yy * (size_t)c->stride];
        for (int xx = x0; xx < x1; xx++) {
            row[xx] = col;
        }
    }
}

/* ---- Shapes -------------------------------------------------------------- */

static double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Distance from (px,py) to the segment (x0,y0)-(x1,y1). */
static double seg_dist(double px, double py, double x0, double y0, double x1, double y1)
{
    const double vx = x1 - x0, vy = y1 - y0, wx = px - x0, wy = py - y0;
    const double l2 = vx * vx + vy * vy;
    const double t = l2 > 0.0 ? clampd((wx * vx + wy * vy) / l2, 0.0, 1.0) : 0.0;
    const double dx = px - (x0 + t * vx), dy = py - (y0 + t * vy);
    return sqrt(dx * dx + dy * dy);
}

/* A line with round ends, rad = half its width. */
static void draw_capsule(lite_canvas_t *c, double x0, double y0, double x1, double y1, double rad, uint32_t col)
{
    const int bx0 = (int)floor(fmin(x0, x1) - rad - 1.0), bx1 = (int)ceil(fmax(x0, x1) + rad + 1.0);
    const int by0 = (int)floor(fmin(y0, y1) - rad - 1.0), by1 = (int)ceil(fmax(y0, y1) + rad + 1.0);
    for (int y = by0; y <= by1; y++) {
        for (int x = bx0; x <= bx1; x++) {
            const double d = seg_dist(x + 0.5, y + 0.5, x0, y0, x1, y1) - rad;
            if (d < 0.5) {
                plot(c, x, y, col, cover(d));
            }
        }
    }
}

static void fill_circle(lite_canvas_t *c, double cx, double cy, double r, uint32_t col)
{
    draw_capsule(c, cx, cy, cx, cy, r, col);
}

/* One pixel of an arc (see draw_arc). */
static void draw_arc_px(lite_canvas_t *c, int x, int y, double cx, double cy, double R, double hw, double a0,
                        double span, double e0x, double e0y, double e1x, double e1y, uint32_t col)
{
    const double px = x + 0.5, py = y + 0.5, dx = px - cx, dy = py - cy;
    const double rr = sqrt(dx * dx + dy * dy);
    if (fabs(rr - R) > hw + 1.0) {
        return;
    }
    double t = fmod(atan2(dy, dx) * 180.0 / M_PI - a0, 360.0);
    if (t < 0.0) {
        t += 360.0;
    }
    double d;
    if (t <= span) {
        d = fabs(rr - R) - hw;
    } else {
        d = fmin(hypot(px - e0x, py - e0y), hypot(px - e1x, py - e1y)) - hw;
    }
    if (d < 0.5) {
        plot(c, x, y, col, cover(d));
    }
}

/* Arc of radius R around (cx,cy), half width hw, round ends, from screen
 * angle a0 to a1 degrees (clockwise, a1 > a0). */
static void draw_arc(lite_canvas_t *c, double cx, double cy, double R, double hw, double a0, double a1,
                     uint32_t col)
{
    if (a1 <= a0) {
        return;
    }
    const double span = a1 - a0;
    const double e0x = cx + R * cos(DEG2RAD(a0)), e0y = cy + R * sin(DEG2RAD(a0));
    const double e1x = cx + R * cos(DEG2RAD(a1)), e1y = cy + R * sin(DEG2RAD(a1));
    const double ro = R + hw + 1.0, ri = R - hw - 1.0 > 0.0 ? R - hw - 1.0 : 0.0;
    const int by0 = (int)floor(cy - ro), by1 = (int)ceil(cy + ro);
    for (int y = by0; y <= by1; y++) {
        /* Only the pixels of this row that lie on the ring: two short runs,
         * left and right of the centre, between the inner and outer circle. */
        const double py = y + 0.5, dy = py - cy;
        const double xo = sqrt(fmax(ro * ro - dy * dy, 0.0)), xi = sqrt(fmax(ri * ri - dy * dy, 0.0));
        const int runs[2][2] = {{(int)floor(cx - xo - 1.0), (int)ceil(cx - xi + 1.0)},
                                {(int)floor(cx + xi - 1.0), (int)ceil(cx + xo + 1.0)}};
        for (int k = 0; k < 2; k++) {
            const int xs = k == 1 && runs[1][0] <= runs[0][1] ? runs[0][1] + 1 : runs[k][0];
            for (int x = xs; x <= runs[k][1]; x++) {
                draw_arc_px(c, x, y, cx, cy, R, hw, a0, span, e0x, e0y, e1x, e1y, col);
            }
        }
    }
}

static double rrect_dist(double px, double py, const lite_rect_t *b, double r)
{
    const double hw = b->w / 2.0, hh = b->h / 2.0;
    const double qx = fabs(px - (b->x + hw)) - (hw - r), qy = fabs(py - (b->y + hh)) - (hh - r);
    return hypot(fmax(qx, 0.0), fmax(qy, 0.0)) + fmin(fmax(qx, qy), 0.0) - r;
}

/* Rounded rectangle: optional fill, and a border of width bw drawn inside
 * the edge (as QML does). */
static void draw_rrect(lite_canvas_t *c, const lite_rect_t *b, double r, bool fill, uint32_t fill_col, double bw,
                       uint32_t border_col)
{
    for (int y = b->y - 1; y <= b->y + b->h; y++) {
        for (int x = b->x - 1; x <= b->x + b->w; x++) {
            const double d = rrect_dist(x + 0.5, y + 0.5, b, r);
            if (fill && d < 0.5) {
                plot(c, x, y, fill_col, cover(d));
            }
            if (bw > 0.0) {
                const double db = fmax(d, -d - bw);
                if (db < 0.5) {
                    plot(c, x, y, border_col, cover(db));
                }
            }
        }
    }
}

static bool in_poly(const double *xs, const double *ys, int n, double px, double py)
{
    bool in = false;
    for (int i = 0, j = n - 1; i < n; j = i++) {
        if ((ys[i] > py) != (ys[j] > py) && px < (xs[j] - xs[i]) * (py - ys[i]) / (ys[j] - ys[i]) + xs[i]) {
            in = !in;
        }
    }
    return in;
}

/* Filled polygon, smoothed by sampling 4 x 4 points per pixel. */
static void fill_poly(lite_canvas_t *c, const double *xs, const double *ys, int n, uint32_t col)
{
    double minx = xs[0], maxx = xs[0], miny = ys[0], maxy = ys[0];
    for (int i = 1; i < n; i++) {
        minx = fmin(minx, xs[i]);
        maxx = fmax(maxx, xs[i]);
        miny = fmin(miny, ys[i]);
        maxy = fmax(maxy, ys[i]);
    }
    for (int y = (int)floor(miny); y <= (int)ceil(maxy); y++) {
        for (int x = (int)floor(minx); x <= (int)ceil(maxx); x++) {
            int hits = 0;
            for (int j = 0; j < 4; j++) {
                for (int i = 0; i < 4; i++) {
                    hits += in_poly(xs, ys, n, x + (i + 0.5) / 4.0, y + (j + 0.5) / 4.0) ? 1 : 0;
                }
            }
            if (hits > 0) {
                plot(c, x, y, col, hits / 16.0);
            }
        }
    }
}

/* ---- 5x7 dot font (upper case, digits, a few signs; '^' is the degree
 * sign) ------------------------------------------------------------------- */

typedef struct {
    char ch;
    uint8_t rows[7]; /* top to bottom, bit 4 = leftmost dot */
} glyph_t;

static const glyph_t FONT[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}}, {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}}, {'/', {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00}},
    {'^', {0x0C, 0x12, 0x12, 0x0C, 0x00, 0x00, 0x00}}, {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}}, {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}}, {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}}, {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}}, {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}}, {'A', {0x0E, 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}}, {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C}}, {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}}, {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}}, {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}}, {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}}, {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11}}, {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}}, {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}}, {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}}, {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}}, {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}}, {'Y', {0x11, 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
};

static const uint8_t *glyph(char ch)
{
    for (size_t i = 0; i < sizeof FONT / sizeof FONT[0]; i++) {
        if (FONT[i].ch == ch) {
            return FONT[i].rows;
        }
    }
    return FONT[0].rows; /* unknown: blank */
}

static int text_w(const char *s, int scale)
{
    const int n = (int)strlen(s);
    return n > 0 ? n * 6 * scale - scale : 0;
}

/* Top-left at (x,y). bold widens every dot by one pixel. */
static void draw_text(lite_canvas_t *c, int x, int y, const char *s, int scale, uint32_t col, bool bold)
{
    for (int i = 0; s[i] != '\0'; i++) {
        const uint8_t *g = glyph(s[i]);
        const int gx = x + i * 6 * scale;
        for (int row = 0; row < 7; row++) {
            for (int dot = 0; dot < 5; dot++) {
                if ((g[row] >> (4 - dot)) & 1u) {
                    fill_rect(c, gx + dot * scale, y + row * scale, scale + (bold ? 1 : 0), scale, col);
                }
            }
        }
    }
}

static void draw_text_centered(lite_canvas_t *c, int cx, int y, const char *s, int scale, uint32_t col, bool bold)
{
    draw_text(c, cx - text_w(s, scale) / 2, y, s, scale, col, bold);
}

/* ---- 7-segment digits for the big readouts ------------------------------- */

/* Segment bits: a=1 (top), b=2, c=4, d=8 (bottom), e=16, f=32, g=64 (middle). */
static const uint8_t SEG_DIGITS[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

static double seg_char_w(double h) { return h * 0.52; }
static double seg_gap(double h) { return h * 0.16; }

static double seg_text_w(const char *s, double h)
{
    const double n = (double)strlen(s);
    return n > 0.0 ? n * (seg_char_w(h) + seg_gap(h)) - seg_gap(h) : 0.0;
}

static void draw_seg_char(lite_canvas_t *c, double x, double y, double h, uint8_t mask, uint32_t col)
{
    const double t = h * 0.12, r = t / 2.0, g = t * 0.75;
    const double x0 = x + r, x1 = x + seg_char_w(h) - r, y0 = y + r, ym = y + h / 2.0, y1 = y + h - r;
    if (mask & 0x01u) draw_capsule(c, x0 + g, y0, x1 - g, y0, r, col);
    if (mask & 0x02u) draw_capsule(c, x1, y0 + g, x1, ym - g, r, col);
    if (mask & 0x04u) draw_capsule(c, x1, ym + g, x1, y1 - g, r, col);
    if (mask & 0x08u) draw_capsule(c, x0 + g, y1, x1 - g, y1, r, col);
    if (mask & 0x10u) draw_capsule(c, x0, ym + g, x0, y1 - g, r, col);
    if (mask & 0x20u) draw_capsule(c, x0, y0 + g, x0, ym - g, r, col);
    if (mask & 0x40u) draw_capsule(c, x0 + g, ym, x1 - g, ym, r, col);
}

/* Digits and '-' only; centred on cx, top at y. */
static void draw_seg_text_centered(lite_canvas_t *c, double cx, double y, const char *s, double h, uint32_t col)
{
    double x = cx - seg_text_w(s, h) / 2.0;
    for (int i = 0; s[i] != '\0'; i++) {
        uint8_t mask = 0;
        if (s[i] >= '0' && s[i] <= '9') {
            mask = SEG_DIGITS[s[i] - '0'];
        } else if (s[i] == '-') {
            mask = 0x40u;
        }
        draw_seg_char(c, x, y, h, mask, col);
        x += seg_char_w(h) + seg_gap(h);
    }
}

/* ---- Layout ---------------------------------------------------------------- */

static const char *const TT_LABEL[LITE_TT_COUNT] = {NULL,  "LOW",      "HIGH",  "HAZARD", "CHECK ENGINE",
                                                     "ECU DATA", "INPUT", NULL};
static const uint32_t TT_COLOR[LITE_TT_COUNT] = {LITE_COL_GREEN, LITE_COL_GREEN, LITE_COL_BLUE, LITE_COL_RED,
                                                 LITE_COL_AMBER, LITE_COL_RED,   LITE_COL_AMBER, LITE_COL_GREEN};

#define TT_SCALE 2

void lite_layout(lite_layout_t *l)
{
    memset(l, 0, sizeof *l);
    l->dial_r = GAUGE_SIZE / 2 - 14;
    l->needle_len = GAUGE_SIZE / 2 - 40;
    l->speed_cx = 70 + GAUGE_SIZE / 2;
    l->rpm_cx = LITE_W - 70 - GAUGE_SIZE / 2;
    l->speed_cy = l->rpm_cy = GAUGE_TOP + GAUGE_SIZE / 2;

    /* Telltale strip: centred row, 14 px apart, 18 px from the top. */
    int total = 0;
    for (int i = 0; i < LITE_TT_COUNT; i++) {
        const int w = TT_LABEL[i] == NULL ? 56 : (text_w(TT_LABEL[i], TT_SCALE) + 24 > 74
                                                     ? text_w(TT_LABEL[i], TT_SCALE) + 24 : 74);
        l->telltale[i].w = w;
        l->telltale[i].h = 40;
        total += w + (i > 0 ? 14 : 0);
    }
    int x = (LITE_W - total) / 2;
    for (int i = 0; i < LITE_TT_COUNT; i++) {
        l->telltale[i].x = x;
        l->telltale[i].y = 18;
        x += l->telltale[i].w + 14;
    }

    const int vy = l->speed_cy + 30;
    l->speed_value = (lite_rect_t){l->speed_cx - 90, vy, 180, (int)VALUE_DIGIT_H};
    l->rpm_value = (lite_rect_t){l->rpm_cx - 90, vy, 180, (int)VALUE_DIGIT_H};

    /* Centre column, centred 40 px below the middle as in Main.qml. */
    l->mode_text = (lite_rect_t){LITE_W / 2 - 150, 225, 300, 21};
    l->ignition_text = (lite_rect_t){LITE_W / 2 - 150, 271, 300, 14};
    l->coolant_text = (lite_rect_t){LITE_W / 2 - 150, 307, 300, 14};
    l->coolant_bar = (lite_rect_t){LITE_W / 2 - 110, 330, 220, 10};
    l->link_text = (lite_rect_t){LITE_W / 2 - 150, 356, 300, 14};
    l->banner = (lite_rect_t){(LITE_W - 420) / 2, LITE_H - 24 - 44, 420, 44};
}

double lite_gauge_angle_deg(double value, double max)
{
    return LITE_GAUGE_START_DEG + LITE_GAUGE_SWEEP_DEG * clampd(value, 0.0, max) / max;
}

/* ---- Static parts ---------------------------------------------------------- */

static void draw_dial(lite_canvas_t *c, double cx, double cy, double R, double max, double step, double divisor,
                      double red_from)
{
    draw_arc(c, cx, cy, R, DIAL_HALF_W, LITE_GAUGE_START_DEG, LITE_GAUGE_START_DEG + LITE_GAUGE_SWEEP_DEG,
             LITE_COL_TRACK);
    if (red_from < max) {
        draw_arc(c, cx, cy, R, DIAL_HALF_W, lite_gauge_angle_deg(red_from, max),
                 LITE_GAUGE_START_DEG + LITE_GAUGE_SWEEP_DEG, LITE_COL_REDZONE);
    }
    const int ticks = (int)lround(max / step);
    for (int i = 0; i <= ticks; i++) {
        const double v = i * step;
        const double a = DEG2RAD(lite_gauge_angle_deg(v, max));
        const uint32_t col = v >= red_from ? LITE_COL_RED : LITE_COL_TICK;
        draw_capsule(c, cx + cos(a) * (R - 18.0), cy + sin(a) * (R - 18.0), cx + cos(a) * (R - 4.0),
                     cy + sin(a) * (R - 4.0), 1.5, col);
        char label[8];
        snprintf(label, sizeof label, "%ld", lround(v / divisor));
        const int lx = (int)lround(cx + cos(a) * (R - 42.0)), ly = (int)lround(cy + sin(a) * (R - 42.0));
        draw_text_centered(c, lx, ly - 7, label, 2, LITE_COL_TICK, true);
    }
}

int lite_renderer_init(lite_renderer_t *r)
{
    lite_layout(&r->layout);
    r->background = malloc((size_t)LITE_W * LITE_H * sizeof(uint32_t));
    if (r->background == NULL) {
        return -ENOMEM;
    }
    lite_canvas_t c = {r->background, LITE_W, LITE_H, LITE_W};
    fill_rect(&c, 0, 0, LITE_W, LITE_H, LITE_COL_BG);
    const lite_layout_t *l = &r->layout;
    draw_dial(&c, l->speed_cx, l->speed_cy, l->dial_r, LITE_SPEED_MAX, 20.0, 1.0, 1e9);
    draw_dial(&c, l->rpm_cx, l->rpm_cy, l->dial_r, LITE_RPM_MAX, 1000.0, 1000.0, LITE_RPM_RED_FROM);
    return 0;
}

void lite_renderer_free(lite_renderer_t *r)
{
    free(r->background);
    r->background = NULL;
}

/* ---- Moving parts ---------------------------------------------------------- */

static void draw_turn_arrow(lite_canvas_t *c, const lite_rect_t *b, bool points_left, bool lit)
{
    static const double PX[7] = {4, 24, 24, 52, 52, 24, 24};
    static const double PY[7] = {20, 4, 13, 13, 27, 27, 36};
    double xs[7], ys[7];
    for (int i = 0; i < 7; i++) {
        xs[i] = b->x + (points_left ? PX[i] : b->w - PX[i]);
        ys[i] = b->y + PY[i];
    }
    fill_poly(c, xs, ys, 7, lit ? LITE_COL_GREEN : LITE_COL_TRACK);
}

static void draw_telltale(lite_canvas_t *c, const lite_rect_t *b, const char *label, uint32_t lit_col, bool lit)
{
    if (lit) {
        draw_rrect(c, b, 8.0, true, mix(LITE_COL_BG, lit_col, 0.18), 2.0, lit_col);
    } else {
        draw_rrect(c, b, 8.0, false, 0, 2.0, LITE_COL_DIM);
    }
    draw_text_centered(c, b->x + b->w / 2, b->y + (b->h - 7 * TT_SCALE) / 2, label, TT_SCALE,
                       lit ? lit_col : LITE_COL_UNLIT_TEXT, true);
}

static void draw_gauge(lite_canvas_t *c, const lite_layout_t *l, double cx, double cy, double max, double red_from,
                       bool valid, double value, const char *text, const char *unit)
{
    const double shown = clampd(value, 0.0, max);
    if (valid && shown > 0.0) {
        draw_arc(c, cx, cy, l->dial_r, DIAL_HALF_W, LITE_GAUGE_START_DEG, lite_gauge_angle_deg(shown, max),
                 shown >= red_from ? LITE_COL_RED : LITE_COL_ARC);
    }
    if (valid) { /* no needle without valid data: never a fake zero */
        const double a = DEG2RAD(lite_gauge_angle_deg(shown, max));
        draw_capsule(c, cx, cy, cx + cos(a) * l->needle_len, cy + sin(a) * l->needle_len, 2.0, LITE_COL_NEEDLE);
    }
    fill_circle(c, cx, cy, 9.0, LITE_COL_HUB);
    draw_seg_text_centered(c, cx, cy + 30.0, text, VALUE_DIGIT_H, valid ? LITE_COL_VALUE : LITE_COL_VALUE_DIM);
    draw_text_centered(c, (int)cx, (int)(cy + 30.0 + VALUE_DIGIT_H + 12.0), unit, 2, LITE_COL_LABEL, false);
}

void lite_render(const lite_renderer_t *r, lite_canvas_t *c, const lite_model_t *m)
{
    const lite_layout_t *l = &r->layout;
    for (int y = 0; y < LITE_H && y < c->h; y++) {
        memcpy(&c->px[(size_t)y * (size_t)c->stride], &r->background[(size_t)y * LITE_W],
               (size_t)(c->w < LITE_W ? c->w : LITE_W) * sizeof(uint32_t));
    }

    /* Telltales */
    const bool lit[LITE_TT_COUNT] = {lite_turn_left(m), lite_low_beam(m),  lite_high_beam(m),  lite_hazard(m),
                                     lite_mil(m),       lite_ecu_fault(m), lite_input_fault(m), lite_turn_right(m)};
    for (int i = 0; i < LITE_TT_COUNT; i++) {
        if (TT_LABEL[i] == NULL) {
            draw_turn_arrow(c, &l->telltale[i], i == LITE_TT_LEFT, lit[i]);
        } else {
            draw_telltale(c, &l->telltale[i], TT_LABEL[i], TT_COLOR[i], lit[i]);
        }
    }

    /* Gauges */
    char text[16];
    if (lite_speed_valid(m)) {
        snprintf(text, sizeof text, "%ld", lround(lite_speed_kph(m)));
    } else {
        snprintf(text, sizeof text, "--");
    }
    draw_gauge(c, l, l->speed_cx, l->speed_cy, LITE_SPEED_MAX, 1e9, lite_speed_valid(m), lite_speed_kph(m), text,
               "KM/H");
    if (lite_rpm_valid(m)) {
        snprintf(text, sizeof text, "%d", lite_rpm(m));
    } else {
        snprintf(text, sizeof text, "--");
    }
    draw_gauge(c, l, l->rpm_cx, l->rpm_cy, LITE_RPM_MAX, LITE_RPM_RED_FROM, lite_rpm_valid(m), lite_rpm(m), text,
               "RPM");

    /* Centre column */
    const int mode = lite_core_mode(m);
    const uint32_t mode_col = mode == CL_MODE_RUN ? LITE_COL_LABEL
                              : (mode == CL_MODE_DEGRADED ? LITE_COL_AMBER : LITE_COL_RED);
    draw_text_centered(c, LITE_W / 2, l->mode_text.y, lite_core_mode_name(m), 3, mode_col, true);
    draw_text_centered(c, LITE_W / 2, l->ignition_text.y,
                       m->telltales_stale ? "IGNITION --" : (lite_ignition(m) ? "IGNITION ON" : "IGNITION OFF"), 2,
                       LITE_COL_LABEL, false);

    const bool cv = lite_coolant_valid(m);
    const int cc = lite_coolant_c(m);
    if (cv) {
        snprintf(text, sizeof text, "COOLANT %d ^C", cc);
    } else {
        snprintf(text, sizeof text, "COOLANT --");
    }
    draw_text_centered(c, LITE_W / 2, l->coolant_text.y, text, 2, cv && cc >= 115 ? LITE_COL_RED : LITE_COL_TEXT,
                       false);
    draw_rrect(c, &l->coolant_bar, 5.0, true, LITE_COL_DIM, 0.0, 0);
    if (cv) {
        lite_rect_t fill = l->coolant_bar;
        fill.w = (int)lround(l->coolant_bar.w * clampd((cc - 40) / 90.0, 0.0, 1.0));
        if (fill.w > 0) {
            draw_rrect(c, &fill, fill.w < 10 ? fill.w / 2.0 : 5.0, true, cc >= 115 ? LITE_COL_RED : LITE_COL_GREEN,
                       0.0, 0);
        }
    }
    if (!m->can_link_up) {
        draw_text_centered(c, LITE_W / 2, l->link_text.y, "CAN LINK DOWN", 2, LITE_COL_RED, true);
    }

    /* Data-lost banner */
    if (lite_no_data(m)) {
        draw_rrect(c, &l->banner, 8.0, true, LITE_COL_BANNER_BG, 1.0, LITE_COL_RED);
        draw_text_centered(c, LITE_W / 2, l->banner.y + (l->banner.h - 21) / 2, "CLUSTER DATA LOST", 3,
                           LITE_COL_BANNER_TEXT, true);
    }
}

/* ---- Snapshot file --------------------------------------------------------- */

int lite_write_ppm(const lite_canvas_t *c, const char *path)
{
    char tmp[4096];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        return -ENAMETOOLONG;
    }
    FILE *f = fopen(tmp, "wb");
    if (f == NULL) {
        return -errno;
    }
    unsigned char *row = malloc((size_t)c->w * 3u);
    if (row == NULL) {
        fclose(f);
        remove(tmp);
        return -ENOMEM;
    }
    int rc = fprintf(f, "P6\n%d %d\n255\n", c->w, c->h) < 0 ? -EIO : 0;
    for (int y = 0; rc == 0 && y < c->h; y++) {
        const uint32_t *p = &c->px[(size_t)y * (size_t)c->stride];
        for (size_t x = 0; x < (size_t)c->w; x++) {
            row[3u * x] = (unsigned char)((p[x] >> 16) & 0xFFu);
            row[3u * x + 1u] = (unsigned char)((p[x] >> 8) & 0xFFu);
            row[3u * x + 2u] = (unsigned char)(p[x] & 0xFFu);
        }
        if (fwrite(row, 3, (size_t)c->w, f) != (size_t)c->w) {
            rc = -EIO;
        }
    }
    free(row);
    if (fclose(f) != 0 && rc == 0) {
        rc = -errno;
    }
    if (rc == 0 && rename(tmp, path) != 0) {
        rc = -errno;
    }
    if (rc != 0) {
        remove(tmp);
    }
    return rc;
}
