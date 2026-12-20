/*
 * cluster-dump - decodes cluster CAN traffic to one key=value line per frame.
 *
 *   cluster-dump [--can IFACE] [--duration-ms N] [--count N]
 *
 * Output (stdout), one line per frame, e.g.
 *   t=1234 id=0x310 GAUGES ok speed_ckph=8850 rpm=2500 coolant_c=90 ecu_timeout=0 ecu_errors=0 ctr=3
 *   t=1240 id=0x311 TELLTALES ok left=1 right=0 high=0 low=1 hazard=0 mil=0 ecu_fault=0 input_fault=0 turn=1 flash=0 ign=1 mode=1 ctr=7
 *   t=1250 id=0x0C0 ECU bad_crc
 */
#define _GNU_SOURCE
#include <getopt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster/can_codec.h"
#include "cluster/can_transport.h"
#include "cluster/platform.h"

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int s)
{
    (void)s;
    g_stop = 1;
}

static void print_frame(uint32_t t, const cl_can_frame_t *f)
{
    printf("t=%u id=0x%03X ", t, f->id);
    if (f->id == CL_CAN_ID_CLUSTER_GAUGES) {
        cl_cluster_gauges_t g;
        const cl_decode_result_t r = cl_decode_cluster_gauges(f, &g);
        printf("GAUGES %s", cl_decode_result_str(r));
        if (r == CL_DEC_OK) {
            printf(" speed_ckph=%s%u rpm=%s%u coolant_c=", g.vehicle_speed_ckph == CL_U16_INVALID ? "invalid:" : "",
                   g.vehicle_speed_ckph, g.engine_speed_rpm == CL_U16_INVALID ? "invalid:" : "", g.engine_speed_rpm);
            if (g.coolant_raw == CL_U8_INVALID) {
                printf("invalid");
            } else {
                printf("%d", (int)g.coolant_raw - CL_COOLANT_OFFSET_C);
            }
            printf(" ecu_timeout=%d ecu_errors=%d ctr=%u", (g.status & CL_GAUGES_STATUS_ECU_TIMEOUT) != 0,
                   (g.status & CL_GAUGES_STATUS_ECU_ERRORS) != 0, g.alive_counter);
        }
    } else if (f->id == CL_CAN_ID_CLUSTER_TELLTALES) {
        cl_cluster_telltales_t m;
        const cl_decode_result_t r = cl_decode_cluster_telltales(f, &m);
        printf("TELLTALES %s", cl_decode_result_str(r));
        if (r == CL_DEC_OK) {
            printf(" left=%d right=%d high=%d low=%d hazard=%d mil=%d ecu_fault=%d input_fault=%d turn=%u "
                   "flash=%d ign=%d mode=%u ctr=%u",
                   m.turn_left_lamp, m.turn_right_lamp, m.high_beam, m.low_beam, m.hazard_active, m.mil,
                   m.ecu_comm_fault, m.input_fault, m.turn_request, m.flash_to_pass, m.ignition_on, m.core_mode,
                   m.alive_counter);
        }
    } else if (f->id == CL_CAN_ID_ECU_POWERTRAIN) {
        cl_ecu_powertrain_t e;
        const cl_decode_result_t r = cl_decode_ecu_powertrain(f, &e);
        printf("ECU %s", cl_decode_result_str(r));
        if (r == CL_DEC_OK) {
            printf(" speed_ckph=%u qrpm=%u coolant_raw=%u mil=%d ctr=%u", e.vehicle_speed_ckph,
                   e.engine_speed_qrpm, e.coolant_raw, e.mil_request, e.alive_counter);
        }
    } else {
        printf("UNKNOWN dlc=%u", f->dlc);
    }
    printf("\n");
    fflush(stdout);
}

int main(int argc, char **argv)
{
    const char *ifname = "vcan0";
    long duration_ms = -1, count = -1;
    static const struct option opts[] = {
        {"can", required_argument, NULL, 'c'},
        {"duration-ms", required_argument, NULL, 'd'},
        {"count", required_argument, NULL, 'n'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    int o;
    while ((o = getopt_long(argc, argv, "c:d:n:h", opts, NULL)) != -1) {
        switch (o) {
        case 'c': ifname = optarg; break;
        case 'd':
            if (cl_parse_long(optarg, 0, 86400000L, &duration_ms) < 0) { fprintf(stderr, "bad --duration-ms\n"); return 2; }
            break;
        case 'n':
            if (cl_parse_long(optarg, 1, 100000000L, &count) < 0) { fprintf(stderr, "bad --count\n"); return 2; }
            break;
        default:
            fprintf(stderr, "usage: %s [--can IF] [--duration-ms N] [--count N]\n", argv[0]);
            return o == 'h' ? 0 : 2;
        }
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    cl_can_transport_t can;
    const int rc = cl_can_open(&can, ifname, NULL, 0);
    if (rc < 0) {
        fprintf(stderr, "cluster-dump: cannot open %s: %s\n", ifname, strerror(-rc));
        return 1;
    }
    const uint32_t t0 = cl_now_ms();
    long seen = 0;
    while (!g_stop) {
        const uint32_t el = cl_now_ms() - t0;
        if (duration_ms >= 0 && el >= (uint32_t)duration_ms) {
            break;
        }
        struct pollfd p = {.fd = cl_can_fd(&can), .events = POLLIN};
        (void)poll(&p, 1, 10);
        cl_can_frame_t f;
        int r;
        while ((r = can.recv(&can, &f)) > 0) {
            print_frame(cl_now_ms() - t0, &f);
            if (count >= 0 && ++seen >= count) {
                g_stop = 1;
                break;
            }
        }
        if (r < 0) {
            fprintf(stderr, "cluster-dump: receive error: %s\n", strerror(-r));
            can.close(&can);
            return 1;
        }
    }
    can.close(&can);
    return 0;
}
