/*
 * cluster-display-lite - the cluster screen without Qt, for QNX (and Linux).
 *
 *   cluster-display-lite [--can BUS] [--demo sweep|static|stale]
 *                        [--headless] [--fullscreen] [--pos X,Y] [--swap-rb]
 *                        [--state-log] [--snapshot FILE] [--snapshot-every MS]
 *                        [--exit-after MS] [--max-fps N]
 *
 *  --can BUS          bus carrying 0x310/0x311: vcan0, can0, or the simulated
 *                     bus "udp" / "udp:PORT" (default vcan0)
 *  --demo MODE        no CAN: feed locally encoded frames (sweep = animated,
 *                     static = fixed values with telltales on, stale = nothing,
 *                     shows the data-lost state), as cluster-display --demo
 *  --headless         no window; the default where there is no QNX Screen
 *  --fullscreen       scale the window to the display width (QNX Screen)
 *  --pos X,Y          window position (default: centred on the display)
 *  --swap-rb          swap red and blue, if the screen shows them swapped
 *  --state-log        print the state (key=value, the same format as
 *                     cluster-display --state-log) whenever it changes
 *  --snapshot FILE    write the screen to FILE (binary PPM) at exit, or every
 *                     --snapshot-every MS milliseconds
 *  --exit-after MS    stop after MS milliseconds (for tests)
 *  --max-fps N        draw at most N frames per second (default 30)
 *
 * It reads the same CAN frames as the Qt display, applies the same rules
 * (lite_model.c) and draws the same layout (lite_render.c). It only listens:
 * it never sends a CAN frame. At exit it logs how many frames it drew and how
 * long drawing took.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster/can_codec.h"
#include "cluster/can_transport.h"
#include "cluster/platform.h"
#include "litedisplay/lite_model.h"
#include "litedisplay/lite_render.h"
#include "litedisplay/lite_screen.h"

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int s)
{
    (void)s;
    g_stop = 1;
}

typedef enum { DEMO_NONE = 0, DEMO_SWEEP, DEMO_STATIC, DEMO_STALE } demo_t;

/* Locally encoded frames for --demo, so the demo uses the same decode path. */
static void demo_step(lite_model_t *m, demo_t mode, uint32_t elapsed, uint32_t now, uint8_t *ctr)
{
    cl_cluster_gauges_t g;
    cl_cluster_telltales_t t;
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    t.ignition_on = true;
    t.core_mode = CL_MODE_RUN;
    if (mode == DEMO_STATIC) {
        g.vehicle_speed_ckph = 8850;
        g.engine_speed_rpm = 2500;
        g.coolant_raw = (uint8_t)(90 + CL_COOLANT_OFFSET_C);
        t.turn_left_lamp = true;
        t.turn_request = CL_TURN_REQ_LEFT;
        t.low_beam = true;
        t.high_beam = true;
        t.mil = true;
    } else { /* sweep: 10 s triangle, blinking left indicator */
        const double ph = fmod(elapsed / 10000.0, 1.0);
        const double tri = ph < 0.5 ? ph * 2.0 : (1.0 - ph) * 2.0;
        g.vehicle_speed_ckph = (uint16_t)lround(tri * 20000.0);
        g.engine_speed_rpm = (uint16_t)lround(800.0 + tri * 6000.0);
        g.coolant_raw = (uint8_t)lround(60.0 + tri * 40.0 + CL_COOLANT_OFFSET_C);
        t.turn_request = CL_TURN_REQ_LEFT;
        t.turn_left_lamp = (elapsed % 666u) < 333u; /* demo only: the real blink comes from the core */
        t.low_beam = true;
    }
    g.alive_counter = *ctr;
    t.alive_counter = *ctr;
    *ctr = (uint8_t)((*ctr + 1u) & 0x0Fu);
    cl_can_frame_t f;
    cl_encode_cluster_gauges(&g, &f);
    lite_model_handle_frame(m, &f, now);
    cl_encode_cluster_telltales(&t, &f);
    lite_model_handle_frame(m, &f, now);
}

static int parse_pos(const char *s, int *x, int *y)
{
    char a[16];
    const char *comma = strchr(s, ',');
    if (comma == NULL || (size_t)(comma - s) >= sizeof a) {
        return -EINVAL;
    }
    memcpy(a, s, (size_t)(comma - s));
    a[comma - s] = '\0';
    long lx, ly;
    if (cl_parse_long(a, -10000, 10000, &lx) < 0 || cl_parse_long(comma + 1, -10000, 10000, &ly) < 0) {
        return -EINVAL;
    }
    *x = (int)lx;
    *y = (int)ly;
    return 0;
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--can BUS] [--demo sweep|static|stale] [--headless] [--fullscreen]\n"
            "          [--pos X,Y] [--swap-rb] [--state-log] [--snapshot FILE] [--snapshot-every MS]\n"
            "          [--exit-after MS] [--max-fps N]\n",
            argv0);
}

typedef struct {
    uint32_t frames;
    uint64_t total_ns;
    uint64_t max_ns;
} render_stats_t;

static void timed_render(const lite_renderer_t *r, lite_canvas_t *c, const lite_model_t *m, render_stats_t *st)
{
    const uint64_t t0 = cl_now_ns();
    lite_render(r, c, m);
    const uint64_t dt = cl_now_ns() - t0;
    st->frames++;
    st->total_ns += dt;
    if (dt > st->max_ns) {
        st->max_ns = dt;
    }
}

int main(int argc, char **argv)
{
    const char *bus = "vcan0";
    const char *snapshot = NULL;
    demo_t demo = DEMO_NONE;
    bool headless = !lite_screen_available(), state_log = false;
    long snapshot_every = 0, exit_after = -1, max_fps = 30;
    lite_screen_opts_t so;
    memset(&so, 0, sizeof so);
    so.zorder = 10;

    static const struct option opts[] = {
        {"can", required_argument, NULL, 'c'},       {"demo", required_argument, NULL, 'd'},
        {"headless", no_argument, NULL, 'H'},        {"fullscreen", no_argument, NULL, 'f'},
        {"pos", required_argument, NULL, 'p'},       {"swap-rb", no_argument, NULL, 'b'},
        {"state-log", no_argument, NULL, 'l'},       {"snapshot", required_argument, NULL, 's'},
        {"snapshot-every", required_argument, NULL, 'S'}, {"exit-after", required_argument, NULL, 'x'},
        {"max-fps", required_argument, NULL, 'F'},   {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    int o;
    while ((o = getopt_long(argc, argv, "c:d:Hfp:bls:S:x:F:h", opts, NULL)) != -1) {
        switch (o) {
        case 'c': bus = optarg; break;
        case 'd':
            if (strcmp(optarg, "sweep") == 0) {
                demo = DEMO_SWEEP;
            } else if (strcmp(optarg, "static") == 0) {
                demo = DEMO_STATIC;
            } else if (strcmp(optarg, "stale") == 0) {
                demo = DEMO_STALE;
            } else {
                fprintf(stderr, "bad --demo (sweep, static or stale)\n");
                return 2;
            }
            break;
        case 'H': headless = true; break;
        case 'f': so.fullscreen = true; break;
        case 'p':
            if (parse_pos(optarg, &so.x, &so.y) < 0) {
                fprintf(stderr, "bad --pos (X,Y)\n");
                return 2;
            }
            so.have_pos = true;
            break;
        case 'b': so.swap_rb = true; break;
        case 'l': state_log = true; break;
        case 's': snapshot = optarg; break;
        case 'S':
            if (cl_parse_long(optarg, 10, 3600000L, &snapshot_every) < 0) {
                fprintf(stderr, "bad --snapshot-every\n");
                return 2;
            }
            break;
        case 'x':
            if (cl_parse_long(optarg, 0, 86400000L, &exit_after) < 0) {
                fprintf(stderr, "bad --exit-after\n");
                return 2;
            }
            break;
        case 'F':
            if (cl_parse_long(optarg, 1, 120, &max_fps) < 0) {
                fprintf(stderr, "bad --max-fps\n");
                return 2;
            }
            break;
        default: usage(argv[0]); return o == 'h' ? 0 : 2;
        }
    }
    if (snapshot_every > 0 && snapshot == NULL) {
        fprintf(stderr, "--snapshot-every needs --snapshot FILE\n");
        return 2;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    lite_renderer_t rend;
    if (lite_renderer_init(&rend) < 0) {
        fprintf(stderr, "cluster-display-lite: out of memory\n");
        return 1;
    }
    /* Own buffer: the picture when headless, and the source of snapshots. */
    lite_canvas_t mem = {calloc((size_t)LITE_W * LITE_H, sizeof(uint32_t)), LITE_W, LITE_H, LITE_W};
    if (mem.px == NULL) {
        fprintf(stderr, "cluster-display-lite: out of memory\n");
        lite_renderer_free(&rend);
        return 1;
    }
    lite_screen_t *scr = NULL;
    if (!headless) {
        const char *msg = "";
        const int rc = lite_screen_open(&scr, &so, &msg);
        if (rc < 0) {
            fprintf(stderr, "cluster-display-lite: no window: %s (%s); use --headless to run without one\n", msg,
                    strerror(-rc));
            free(mem.px);
            lite_renderer_free(&rend);
            return 1;
        }
    }

    lite_model_t model;
    lite_model_init(&model);
    cl_can_transport_t can;
    memset(&can, 0, sizeof can);
    bool have_can = false, warned = false;
    uint8_t demo_ctr = 0;
    if (demo != DEMO_NONE) {
        lite_model_set_link_up(&model, true);
    }

    char line[320] = "", last_line[320] = "";
    uint32_t seen_version = model.version - 1u; /* first pass prints and draws */
    bool dirty = true;
    render_stats_t st = {0, 0, 0};
    const uint32_t frame_ms = (uint32_t)(1000 / max_fps);
    const uint32_t t0 = cl_now_ms();
    uint32_t last_draw = t0 - frame_ms, last_snap = t0;
    /* Due times start at t0: the clock counts from boot, so 0 can look
     * "in the future" once it is more than 2^31 ms (24.8 days) away. */
    uint32_t next_retry = t0, next_demo = t0;
    int exit_code = 0;

    while (!g_stop) {
        uint32_t now = cl_now_ms();
        if (exit_after >= 0 && (uint32_t)(now - t0) >= (uint32_t)exit_after) {
            break;
        }

        /* CAN: open, or retry every CL_LINK_RETRY_MS while it is down. */
        if (demo == DEMO_NONE && !model.can_link_up && (int32_t)(now - next_retry) >= 0) {
            static const uint32_t ids[] = {CL_CAN_ID_CLUSTER_GAUGES, CL_CAN_ID_CLUSTER_TELLTALES};
            int rc;
            if (!have_can) {
                rc = cl_can_open(&can, bus, ids, 2);
                if (rc == -EINVAL || rc == -ENOMEM) {
                    fprintf(stderr, "cluster-display-lite: invalid CAN bus '%s'\n", bus);
                    exit_code = 2;
                    break;
                }
                have_can = true;
            } else {
                rc = can.reopen(&can);
            }
            if (rc < 0) {
                if (!warned) {
                    cl_log(CL_LOG_WARN, "cluster-display-lite: CAN %s not available (%s); retrying every %u ms",
                           bus, strerror(-rc), CL_LINK_RETRY_MS);
                    warned = true;
                }
                next_retry = now + CL_LINK_RETRY_MS;
            } else {
                cl_log(CL_LOG_INFO, "cluster-display-lite: CAN %s up%s", bus,
                       cl_can_name_is_udp(bus) ? " (simulated bus over loopback UDP)" : "");
                lite_model_set_link_up(&model, true);
            }
        }

        struct pollfd p = {.fd = model.can_link_up && demo == DEMO_NONE ? cl_can_fd(&can) : -1, .events = POLLIN};
        (void)poll(&p, 1, 10);
        now = cl_now_ms();

        if (demo == DEMO_NONE && model.can_link_up) {
            cl_can_frame_t f;
            for (int i = 0; i < 64; i++) {
                const int r = can.recv(&can, &f);
                if (r == 0) {
                    break;
                }
                if (r < 0) {
                    cl_log(CL_LOG_WARN, "cluster-display-lite: CAN %s receive error: %s", bus, strerror(-r));
                    lite_model_set_link_up(&model, false);
                    next_retry = now + CL_LINK_RETRY_MS;
                    break;
                }
                lite_model_handle_frame(&model, &f, now);
            }
        } else if ((demo == DEMO_SWEEP || demo == DEMO_STATIC) && (int32_t)(now - next_demo) >= 0) {
            demo_step(&model, demo, now - t0, now, &demo_ctr);
            next_demo = now + CL_GAUGES_CYCLE_MS;
        }
        lite_model_tick(&model, now);

        if (model.version != seen_version) {
            seen_version = model.version;
            lite_state_line(&model, line, sizeof line);
            if (strcmp(line, last_line) != 0) {
                memcpy(last_line, line, sizeof line);
                dirty = true;
                if (state_log) {
                    printf("%s\n", line);
                    fflush(stdout);
                }
            }
        }

        if (dirty && (uint32_t)(now - last_draw) >= frame_ms) {
            if (scr != NULL) {
                lite_canvas_t c;
                int rc = lite_screen_begin(scr, &c);
                if (rc == 0) {
                    timed_render(&rend, &c, &model, &st);
                    rc = lite_screen_post(scr);
                }
                if (rc == -ECANCELED) {
                    cl_log(CL_LOG_INFO, "cluster-display-lite: window closed");
                    break;
                }
                if (rc < 0) {
                    fprintf(stderr, "cluster-display-lite: drawing to the window failed: %s\n", strerror(-rc));
                    exit_code = 1;
                    break;
                }
            } else {
                timed_render(&rend, &mem, &model, &st);
            }
            dirty = false;
            last_draw = now;
        }

        if (snapshot_every > 0 && (uint32_t)(now - last_snap) >= (uint32_t)snapshot_every) {
            last_snap = now;
            if (scr != NULL) {
                lite_render(&rend, &mem, &model);
            }
            const int rc = lite_write_ppm(&mem, snapshot);
            if (rc < 0) {
                cl_log(CL_LOG_WARN, "cluster-display-lite: snapshot %s: %s", snapshot, strerror(-rc));
            }
        }
    }

    if (snapshot != NULL && exit_code == 0) {
        lite_render(&rend, &mem, &model);
        const int rc = lite_write_ppm(&mem, snapshot);
        if (rc < 0) {
            fprintf(stderr, "cluster-display-lite: snapshot %s: %s\n", snapshot, strerror(-rc));
            exit_code = 1;
        }
    }
    cl_log(CL_LOG_INFO, "cluster-display-lite: drew %u frames, %.2f ms average, %.2f ms slowest (%s)", st.frames,
           st.frames > 0 ? (double)st.total_ns / st.frames / 1e6 : 0.0, (double)st.max_ns / 1e6,
           scr != NULL ? "window" : "headless");
    if (have_can) {
        can.close(&can);
    }
    lite_screen_close(scr);
    free(mem.px);
    lite_renderer_free(&rend);
    return exit_code;
}
