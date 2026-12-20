/*
 * ecu-sim - bench ECU simulator: transmits ECU_POWERTRAIN (0x0C0) every 20 ms.
 *
 *   ecu-sim [--can IFACE] [--speed KMH] [--rpm RPM] [--sweep] [--mil]
 *           [--coolant C] [--duration-ms N]
 *           [--fault none|bad-crc|bad-dlc|repeat-counter|skip-counter|bad-value]
 *           [--fault-every N]
 *
 * For vcan / bench use only. Do not run against a vehicle bus.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <getopt.h>
#include <math.h>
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

typedef enum { F_NONE, F_BAD_CRC, F_BAD_DLC, F_REPEAT, F_SKIP, F_BAD_VALUE } fault_t;

static fault_t parse_fault(const char *s)
{
    if (strcmp(s, "bad-crc") == 0) return F_BAD_CRC;
    if (strcmp(s, "bad-dlc") == 0) return F_BAD_DLC;
    if (strcmp(s, "repeat-counter") == 0) return F_REPEAT;
    if (strcmp(s, "skip-counter") == 0) return F_SKIP;
    if (strcmp(s, "bad-value") == 0) return F_BAD_VALUE;
    if (strcmp(s, "none") == 0) return F_NONE;
    fprintf(stderr, "unknown fault '%s'\n", s);
    exit(2);
}

int main(int argc, char **argv)
{
    const char *ifname = "vcan0";
    double speed = 0.0, rpm = 800.0, coolant = 90.0;
    int sweep = 0, mil = 0;
    long duration_ms = -1, fault_every = 1;
    fault_t fault = F_NONE;
    const char *bad = NULL;

    static const struct option opts[] = {
        {"can", required_argument, NULL, 'c'},      {"speed", required_argument, NULL, 's'},
        {"rpm", required_argument, NULL, 'r'},      {"coolant", required_argument, NULL, 't'},
        {"sweep", no_argument, NULL, 'w'},          {"mil", no_argument, NULL, 'm'},
        {"duration-ms", required_argument, NULL, 'd'}, {"fault", required_argument, NULL, 'f'},
        {"fault-every", required_argument, NULL, 'e'}, {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    int o;
    while ((o = getopt_long(argc, argv, "c:s:r:t:wmd:f:e:h", opts, NULL)) != -1) {
        switch (o) {
        case 'c': ifname = optarg; break;
        case 's': if (cl_parse_double(optarg, 0.0, 400.0, &speed) < 0) { bad = "--speed (0..400)"; } break;
        case 'r': if (cl_parse_double(optarg, 0.0, 15000.0, &rpm) < 0) { bad = "--rpm (0..15000)"; } break;
        case 't': if (cl_parse_double(optarg, -40.0, 175.0, &coolant) < 0) { bad = "--coolant (-40..175)"; } break;
        case 'w': sweep = 1; break;
        case 'm': mil = 1; break;
        case 'd': if (cl_parse_long(optarg, 0, 86400000L, &duration_ms) < 0) { bad = "--duration-ms"; } break;
        case 'f': fault = parse_fault(optarg); break;
        case 'e': if (cl_parse_long(optarg, 1, 1000000L, &fault_every) < 0) { bad = "--fault-every (>=1)"; } break;
        default:
            fprintf(stderr, "usage: %s [--can IF] [--speed KMH] [--rpm RPM] [--sweep] [--mil] "
                            "[--coolant C] [--duration-ms N] [--fault KIND] [--fault-every N]\n", argv[0]);
            return o == 'h' ? 0 : 2;
        }
    }

    if (bad != NULL) {
        fprintf(stderr, "ecu-sim: invalid value for %s\n", bad);
        return 2;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    cl_can_transport_t can;
    int rc = cl_can_open(&can, ifname, NULL, 0);
    if (rc < 0) {
        fprintf(stderr, "ecu-sim: cannot open %s: %s\n", ifname, strerror(-rc));
        return 1;
    }
    fprintf(stderr, "ecu-sim: sending 0x%03X on %s every %u ms\n", CL_CAN_ID_ECU_POWERTRAIN, ifname,
            CL_ECU_POWERTRAIN_CYCLE_MS);

    const uint32_t t0 = cl_now_ms();
    uint64_t next = cl_now_ns();
    uint8_t counter = 0;
    unsigned long frame_no = 0;
    while (!g_stop) {
        const uint32_t el = cl_now_ms() - t0;
        if (duration_ms >= 0 && el >= (uint32_t)duration_ms) {
            break;
        }
        double v = speed, n = rpm;
        if (sweep) { /* 10 s triangle: 0..200 km/h, 800..6800 rpm */
            const double ph = fmod((double)el / 10000.0, 1.0);
            const double tri = ph < 0.5 ? ph * 2.0 : (1.0 - ph) * 2.0;
            v = 200.0 * tri;
            n = 800.0 + 6000.0 * tri;
        }
        cl_ecu_powertrain_t m = {
            .engine_speed_qrpm = (uint16_t)lround(n * 4.0),
            .vehicle_speed_ckph = (uint16_t)lround(v * 100.0),
            .coolant_raw = (uint8_t)lround(coolant + CL_COOLANT_OFFSET_C),
            .mil_request = mil != 0,
            .engine_running = n > 0.0,
            .alive_counter = counter,
        };
        frame_no++;
        const int inject = fault != F_NONE && (frame_no % (unsigned long)fault_every) == 0;
        if (inject && fault == F_BAD_VALUE) {
            m.vehicle_speed_ckph = CL_VEHICLE_SPEED_MAX_CKPH + 1u;
        }
        cl_can_frame_t f;
        cl_encode_ecu_powertrain(&m, &f);
        if (inject) {
            switch (fault) {
            case F_BAD_CRC: f.data[7] ^= 0x5Au; break;
            case F_BAD_DLC: f.dlc = 5; break;
            default: break;
            }
        }
        rc = can.send(&can, &f);
        if (rc < 0 && rc != -ENOBUFS && rc != -EAGAIN) {
            fprintf(stderr, "ecu-sim: send failed: %s\n", strerror(-rc));
            if (can.reopen(&can) < 0) {
                /* keep trying at the normal cycle */
            }
        }
        if (!(inject && fault == F_REPEAT)) {
            counter = (uint8_t)((counter + ((inject && fault == F_SKIP) ? 5u : 1u)) & 0x0Fu);
        }
        cl_sleep_period(&next, (uint64_t)CL_ECU_POWERTRAIN_CYCLE_MS * 1000000ull);
    }
    can.close(&can);
    return 0;
}
