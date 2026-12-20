/*
 * cluster-core - instrument-cluster core daemon.
 *
 *   cluster-core [--can IFACE] [--input mock] [--mock-fifo PATH]
 *                [--diag-socket PATH] [-v]
 *
 * Samples stalk/switch inputs every 5 ms through the input HAL, consumes
 * ECU_POWERTRAIN from SocketCAN and publishes CLUSTER_GAUGES and
 * CLUSTER_TELLTALES. With the mock backend, input commands (see
 * input_hal.h, e.g. "turn_left=1", "press hazard") are read line by line
 * from a FIFO so a bench operator or a test can drive the stalks.
 * Diagnostics/configuration requests (diag.h) are served on a UNIX socket;
 * the SOME/IP adapter (cluster-someip) is the intended client.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cluster/can_transport.h"
#include "cluster/cluster_core.h"
#include "cluster/diag.h"
#include "cluster/diag_server.h"
#include "cluster/input_hal.h"
#include "cluster/platform.h"

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

typedef struct {
    int fd;
    char path[256];
    char buf[256];
    size_t len;
} fifo_reader_t;

static int fifo_open(fifo_reader_t *r, const char *path)
{
    memset(r, 0, sizeof *r);
    r->fd = -1;
    snprintf(r->path, sizeof r->path, "%s", path);
    if (mkfifo(path, 0660) < 0 && errno != EEXIST) {
        return -errno;
    }
    /* O_RDWR keeps the FIFO open with no writer, so we never see EOF spin. */
    r->fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    return (r->fd < 0) ? -errno : 0;
}

static void fifo_line(cl_mock_input_t *mock, const char *line)
{
    if (line[0] == '\0') {
        return;
    }
    if (cl_mock_input_command(mock, line) == 0) {
        cl_log(CL_LOG_INFO, "mock input: %s", line);
    } else {
        cl_log(CL_LOG_WARN, "mock input: rejected command '%s'", line);
    }
}

static void fifo_poll(fifo_reader_t *r, cl_mock_input_t *mock)
{
    if (r->fd < 0) {
        return;
    }
    char chunk[128];
    ssize_t n;
    while ((n = read(r->fd, chunk, sizeof chunk)) > 0) {
        for (ssize_t i = 0; i < n; i++) {
            const char ch = chunk[i];
            if (ch == '\n') {
                r->buf[r->len] = '\0';
                fifo_line(mock, r->buf);
                r->len = 0;
            } else if (r->len < sizeof r->buf - 1u) {
                r->buf[r->len++] = ch;
            } else {
                cl_log(CL_LOG_WARN, "mock input: line too long, discarded");
                r->len = 0;
            }
        }
    }
}

static void on_config(const cl_core_config_t *cfg, void *user)
{
    (void)user;
    cl_log_set_level((cl_log_level_t)cfg->log_level);
    cl_log(CL_LOG_INFO, "config: debounce_ms=%u ignition_debounce_ms=%u log_level=%d", cfg->debounce_ms,
           cfg->ignition_debounce_ms, cfg->log_level);
}

static void usage(const char *argv0)
{
    fprintf(stderr,
            "usage: %s [--can IFACE] [--input mock] [--mock-fifo PATH] [--diag-socket PATH] [-v]\n"
            "  --can IFACE       SocketCAN interface, or 'udp' / 'udp:PORT' for the\n"
            "                    simulated bus over loopback UDP (default vcan0)\n"
            "  --input BACKEND   input backend; only 'mock' exists until GPIO\n"
            "                    hardware is confirmed (default mock)\n"
            "  --mock-fifo PATH  FIFO for mock input commands\n"
            "                    (default /run/cluster/mock-input)\n"
            "  --diag-socket PATH  diagnostics socket, '' to disable\n"
            "                    (default /run/cluster/core.sock)\n"
            "  -v                debug logging\n",
            argv0);
}

int main(int argc, char **argv)
{
    const char *ifname = "vcan0";
    const char *input = "mock";
    const char *fifo_path = "/run/cluster/mock-input";
    const char *diag_path = "/run/cluster/core.sock";
    int verbose = 0;

    static const struct option opts[] = {
        {"can", required_argument, NULL, 'c'},
        {"input", required_argument, NULL, 'i'},
        {"mock-fifo", required_argument, NULL, 'f'},
        {"diag-socket", required_argument, NULL, 'd'},
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    int o;
    while ((o = getopt_long(argc, argv, "c:i:f:d:vh", opts, NULL)) != -1) {
        switch (o) {
        case 'c': ifname = optarg; break;
        case 'i': input = optarg; break;
        case 'f': fifo_path = optarg; break;
        case 'd': diag_path = optarg; break;
        case 'v': verbose = 1; cl_log_set_level(CL_LOG_DEBUG); break;
        case 'h': usage(argv[0]); return 0;
        default: usage(argv[0]); return 2;
        }
    }
    if (strcmp(input, "mock") != 0) {
        cl_log(CL_LOG_ERR, "input backend '%s' not available (only 'mock'; GPIO needs confirmed hardware)", input);
        return 2;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    cl_input_hal_t hal;
    cl_mock_input_t mock;
    cl_mock_input_init(&hal, &mock);
    fifo_reader_t fifo;
    int rc = fifo_open(&fifo, fifo_path);
    if (rc < 0) {
        cl_log(CL_LOG_WARN, "mock input FIFO %s unavailable: %s (inputs stay released)", fifo_path,
               strerror(-rc));
    }

    uint32_t now = cl_now_ms();
    cl_can_transport_t can;
    const uint32_t rx_ids[] = {CL_CAN_ID_ECU_POWERTRAIN};
    rc = cl_can_open(&can, ifname, rx_ids, 1);
    if (rc == -EINVAL || rc == -ENOMEM) {
        cl_log(CL_LOG_ERR, "cannot set up CAN transport on %s: %s", ifname, strerror(-rc));
        return 1;
    }
    cl_link_t link;
    cl_link_init(&link, &can, rc == 0, now);
    if (rc < 0) {
        cl_log(CL_LOG_WARN, "CAN %s not available yet (%s); retrying every %u ms", ifname, strerror(-rc),
               CL_LINK_RETRY_MS);
    }

    cl_core_t core;
    cl_core_init(&core, now);

    cl_diag_t diag;
    cl_diag_init(&diag, &core, &link);
    diag.config.log_level = verbose ? CL_LOG_DEBUG : CL_LOG_INFO;
    diag.on_config = on_config;
    cl_diag_server_t diag_srv = {.listen_fd = -1, .clients = {-1, -1, -1, -1}, .path = {0}};
    if (diag_path[0] != '\0') {
        rc = cl_diag_server_open(&diag_srv, diag_path);
        if (rc < 0) {
            cl_log(CL_LOG_WARN, "diagnostics socket %s unavailable: %s", diag_path, strerror(-rc));
        }
    }
    cl_log(CL_LOG_INFO, "cluster-core %s started: can=%s input=%s fifo=%s diag=%s", CL_VERSION_STRING, ifname,
           hal.name, fifo_path, diag_srv.listen_fd >= 0 ? diag_path : "off");
    cl_sd_notify("READY=1\nSTATUS=running");

    const uint32_t wd_ms = cl_sd_watchdog_ms();
    uint32_t last_wd = now;
    uint32_t last_status_log = now;
    cl_core_mode_t last_mode = CL_MODE_INIT;
    cl_link_state_t last_link = link.state;
    uint64_t next = cl_now_ns();

    while (!g_stop) {
        now = cl_now_ms();
        fifo_poll(&fifo, &mock);

        uint32_t raw = 0;
        const int hr = cl_input_read(&hal, now, &raw);
        cl_core_on_input_sample(&core, hr, raw, now);

        const cl_link_state_t ls = cl_link_service(&link, now);
        if (ls != last_link) {
            if (ls == CL_LINK_UP) {
                cl_log(CL_LOG_INFO, "CAN %s link up", ifname);
            } else {
                cl_log(CL_LOG_ERR, "CAN %s link down: %s", ifname, strerror(-link.last_error));
            }
            last_link = ls;
        }

        cl_can_frame_t f;
        for (int i = 0; i < 64; i++) {
            const int r = cl_link_recv(&link, &f, now);
            if (r <= 0) {
                break;
            }
            cl_core_on_rx(&core, &f, now);
        }
        cl_core_set_link_fault(&core, link.state != CL_LINK_UP);

        cl_can_frame_t out[4];
        const size_t n = cl_core_collect_tx(&core, now, out, 4);
        for (size_t i = 0; i < n; i++) {
            (void)cl_link_send(&link, &out[i], now);
        }

        cl_diag_server_poll(&diag_srv, &diag, now);

        const cl_core_mode_t mode = cl_core_mode(&core, now);
        if (mode != last_mode) {
            cl_log(mode == CL_MODE_RUN ? CL_LOG_INFO : CL_LOG_WARN, "mode %s -> %s (ecu=%s input_fault=%d)",
                   cl_core_mode_name(last_mode), cl_core_mode_name(mode),
                   core.ecu.status == CL_RX_VALID ? "valid" : (core.ecu.status == CL_RX_TIMEOUT ? "timeout" : "waiting"),
                   (int)(core.st.input_fault || core.input_hal_fault));
            last_mode = mode;
        }
        if ((uint32_t)(now - last_status_log) >= 10000u) {
            const cl_rx_stats_t *s = &core.ecu.stats;
            cl_log(CL_LOG_DEBUG,
                   "stats: rx_ok=%u bad_dlc=%u bad_crc=%u bad_val=%u repeat=%u seq=%u lost=%u timeouts=%u "
                   "tx_ok=%u tx_drop=%u tx_fail=%u link_losses=%u",
                   s->accepted, s->bad_dlc, s->bad_crc, s->bad_value, s->repeated, s->sequence_errors,
                   s->lost_frames, s->timeouts, link.stats.tx_ok, link.stats.tx_dropped, link.stats.tx_failed,
                   link.stats.link_losses);
            last_status_log = now;
        }
        if (wd_ms > 0 && (uint32_t)(now - last_wd) >= wd_ms / 2u) {
            cl_sd_notify("WATCHDOG=1");
            last_wd = now;
        }
        cl_sleep_period(&next, (uint64_t)CL_INPUT_SAMPLE_MS * 1000000ull);
    }

    cl_sd_notify("STOPPING=1");
    cl_log(CL_LOG_INFO, "cluster-core stopping");
    cl_diag_server_close(&diag_srv);
    can.close(&can);
    if (fifo.fd >= 0) {
        close(fifo.fd);
    }
    return 0;
}
