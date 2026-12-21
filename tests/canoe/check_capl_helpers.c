/*
 * check_capl_helpers.c - checks the CAPL test module's helper functions
 * against the cluster's own C code. Built and run by check_capl_helpers.sh,
 * which extracts the PURE-HELPERS block (and the constants and the table of
 * test case 2.2) from ClusterTests.can into capl_extract.h.
 *
 * What it checks:
 *  1. Crc8J1850 gives the J1850 check value, and EncodeEcu gives the
 *     reference frame from docs/can-protocol.md.
 *  2. EncodeEcu matches cl_encode_ecu_powertrain() for random inputs.
 *  3. ExpectedRpm matches the real core for every engine speed, and the
 *     table of test case 2.2 is right.
 *  4. CheckGauges / CheckTelltales accept and reject exactly what the codec
 *     accepts and rejects, and DecodeGauges / DecodeTelltales agree with it.
 *  5. Every faulty frame BuildInjected makes is rejected by the codec for the
 *     intended reason.
 *  6. A 1 ms time-step simulation of the ECU stand-in and the real core
 *     (rx monitor, mode logic, gauges and telltales scheduling) gives the
 *     results the test cases expect: groups 3, 4 and 5 and their time limits.
 *     There is no CANoe, SIL Kit or vcan here: frames arrive 2 ms after they
 *     are sent and are read at the core's next 5 ms tick.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cluster/can_codec.h"
#include "cluster/cluster_core.h"

typedef unsigned char byte;
typedef unsigned short word;
typedef unsigned int dword;

#include "capl_extract.h"

static int fails;
static int checks;

#define CHECK(cond, ...)                                                    \
    do {                                                                    \
        checks++;                                                           \
        if (!(cond)) {                                                      \
            fails++;                                                        \
            if (fails <= 25) {                                              \
                printf("FAIL line %d: ", __LINE__);                         \
                printf(__VA_ARGS__);                                        \
                printf("\n");                                               \
            }                                                               \
        }                                                                   \
    } while (0)

static unsigned rnd(void)
{
    static unsigned long long s = 0x9E3779B97F4A7C15ull;
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (unsigned)(s >> 21);
}

static int map_result(cl_decode_result_t r)
{
    switch (r) {
    case CL_DEC_OK: return 0;
    case CL_DEC_BAD_DLC: return 1;
    case CL_DEC_BAD_CRC: return 2;
    case CL_DEC_BAD_VALUE: return 3;
    case CL_DEC_WRONG_ID: return -1;
    }
    return -1;
}

/* ---- 1 to 3: CRC, ECU encoding, rpm rounding ------------------------------ */

static void check_crc_and_encoding(void)
{
    byte s[9] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(Crc8J1850(s, 9) == 0x4B, "J1850 check value 0x%02X", Crc8J1850(s, 9));

    const byte ref[8] = {0x10, 0x27, 0x92, 0x22, 0x82, 0x02, 0x01, 0x67};
    byte buf[8];
    EncodeEcu(buf, 10000, 8850, 130, kFlagRunning, 1);
    CHECK(memcmp(buf, ref, 8) == 0, "reference frame 0C0#1027922282020167");

    for (int i = 0; i < 200000; i++) {
        cl_ecu_powertrain_t m;
        m.engine_speed_qrpm = (uint16_t)((rnd() % 8 == 0) ? 0xFFFF : rnd() % 60001);
        m.vehicle_speed_ckph = (uint16_t)((rnd() % 8 == 0) ? 0xFFFF : rnd() % 40001);
        m.coolant_raw = (uint8_t)((rnd() % 8 == 0) ? 0xFF : rnd() % 216);
        m.mil_request = rnd() & 1;
        m.engine_running = rnd() & 1;
        m.alive_counter = (uint8_t)(rnd() & 0x0F);
        cl_can_frame_t f;
        cl_encode_ecu_powertrain(&m, &f);
        dword flags = (m.mil_request ? kFlagMil : 0) | (m.engine_running ? kFlagRunning : 0);
        EncodeEcu(buf, m.engine_speed_qrpm, m.vehicle_speed_ckph, m.coolant_raw, flags, m.alive_counter);
        CHECK(memcmp(buf, f.data, 8) == 0, "EncodeEcu differs from the codec (case %d)", i);
    }
}

static uint16_t core_rpm_for(dword qrpm)
{
    cl_ecu_powertrain_t m = {(uint16_t)qrpm, 5000, 120, false, true, 0};
    cl_can_frame_t f;
    cl_core_t c;
    cl_cluster_gauges_t g;
    cl_encode_ecu_powertrain(&m, &f);
    cl_core_init(&c, 0);
    cl_core_on_rx(&c, &f, 1);
    cl_core_build_gauges(&c, 1, &g);
    return g.engine_speed_rpm;
}

static void check_rpm_rounding(void)
{
    for (dword q = 0; q <= 60000; q++) {
        CHECK(core_rpm_for(q) == ExpectedRpm(q), "ExpectedRpm(%u) = %u, core says %u", q, ExpectedRpm(q),
              core_rpm_for(q));
    }
    CHECK(core_rpm_for(0xFFFF) == ExpectedRpm(0xFFFF), "invalid rpm");
    const int n = (int)(sizeof gScaleQrpm / sizeof gScaleQrpm[0]);
    for (int i = 0; i < n; i++) {
        CHECK(ExpectedRpm(gScaleQrpm[i]) == gScaleRpm[i], "table 2.2 row %d: rpm %u, expected %u", i,
              ExpectedRpm(gScaleQrpm[i]), gScaleRpm[i]);
        byte buf[8];
        cl_can_frame_t f = {kIdEcu, 8, {0}};
        cl_ecu_powertrain_t m;
        EncodeEcu(buf, gScaleQrpm[i], gScaleSpeed[i], gScaleCool[i], kFlagRunning, 3);
        memcpy(f.data, buf, 8);
        CHECK(cl_decode_ecu_powertrain(&f, &m) == CL_DEC_OK, "table 2.2 row %d is not a valid ECU frame", i);
    }
}

/* ---- 4: output frame checks and decoding -------------------------------- */

static void mutate(cl_can_frame_t *f, uint32_t id)
{
    if (rnd() % 3 == 0) {
        f->data[rnd() % 8] = (uint8_t)rnd();
    }
    if (rnd() % 4 == 0) {
        f->data[rnd() % 8] ^= (uint8_t)(1u << (rnd() % 8));
    }
    if (rnd() % 2 == 0) {
        f->data[7] = cl_msg_crc(id, f->data); /* make the CRC fit again */
    }
    if (rnd() % 10 == 0) {
        f->dlc = 7;
    }
}

static void check_gauges(void)
{
    /* range limits, one above each, and the invalid values */
    static const uint16_t spd[] = {0, 39999, 40000, 40001, 0xFFFE, 0xFFFF};
    static const uint16_t rpm[] = {0, 14999, 15000, 15001, 0xFFFE, 0xFFFF};
    static const uint8_t cool[] = {0, 214, 215, 216, 0xFE, 0xFF};
    for (int a = 0; a < 6; a++) {
        for (int b = 0; b < 6; b++) {
            for (int c = 0; c < 6; c++) {
                cl_cluster_gauges_t m = {spd[a], rpm[b], cool[c], 0, 1};
                cl_cluster_gauges_t ref;
                cl_can_frame_t f;
                cl_encode_cluster_gauges(&m, &f);
                const int want = map_result(cl_decode_cluster_gauges(&f, &ref));
                CHECK(CheckGauges(f.data, f.dlc) == want, "CheckGauges at limits %u/%u/%u", spd[a], rpm[b],
                      cool[c]);
            }
        }
    }
    for (int i = 0; i < 200000; i++) {
        cl_cluster_gauges_t m = {(uint16_t)rnd(), (uint16_t)rnd(), (uint8_t)rnd(), (uint8_t)(rnd() & 3),
                                 (uint8_t)(rnd() & 15)};
        if (rnd() % 2) {
            m.vehicle_speed_ckph = (uint16_t)(rnd() % 40001);
            m.engine_speed_rpm = (uint16_t)(rnd() % 15001);
            m.coolant_raw = (uint8_t)(rnd() % 216);
        }
        cl_can_frame_t f;
        cl_encode_cluster_gauges(&m, &f);
        if (rnd() % 2) {
            mutate(&f, CL_CAN_ID_CLUSTER_GAUGES);
        }
        cl_cluster_gauges_t ref;
        const int want = map_result(cl_decode_cluster_gauges(&f, &ref));
        const int got = CheckGauges(f.data, f.dlc);
        CHECK(got == want, "CheckGauges %d, codec %d (case %d)", got, want, i);
        if (want == 0) {
            dword v[5];
            DecodeGauges(f.data, v);
            CHECK(v[0] == ref.vehicle_speed_ckph && v[1] == ref.engine_speed_rpm && v[2] == ref.coolant_raw &&
                      v[3] == ref.status && v[4] == ref.alive_counter,
                  "DecodeGauges differs (case %d)", i);
        }
    }
}

static void check_telltales(void)
{
    for (int i = 0; i < 200000; i++) {
        const unsigned b = rnd();
        cl_cluster_telltales_t m = {(b & 1) != 0, (b & 2) != 0, (b & 4) != 0, (b & 8) != 0,
                                    (b & 16) != 0, (b & 32) != 0, (b & 64) != 0, (b & 128) != 0,
                                    (uint8_t)((b >> 8) & 3), (b & 1024) != 0, (b & 2048) != 0,
                                    (uint8_t)((b >> 12) & 3), (uint8_t)((b >> 14) & 15)};
        cl_can_frame_t f;
        cl_encode_cluster_telltales(&m, &f);
        if (rnd() % 2) {
            mutate(&f, CL_CAN_ID_CLUSTER_TELLTALES);
        }
        cl_cluster_telltales_t r;
        const int want = map_result(cl_decode_cluster_telltales(&f, &r));
        const int got = CheckTelltales(f.data, f.dlc);
        CHECK(got == want, "CheckTelltales %d, codec %d (case %d)", got, want, i);
        if (want == 0) {
            dword v[13];
            DecodeTelltales(f.data, v);
            CHECK(v[0] == r.turn_left_lamp && v[1] == r.turn_right_lamp && v[2] == r.high_beam &&
                      v[3] == r.low_beam && v[4] == r.hazard_active && v[5] == r.mil &&
                      v[6] == r.ecu_comm_fault && v[7] == r.input_fault && v[8] == r.turn_request &&
                      v[9] == r.flash_to_pass && v[10] == r.ignition_on && v[11] == r.core_mode &&
                      v[12] == r.alive_counter,
                  "DecodeTelltales differs (case %d)", i);
        }
    }
}

/* ---- 5: injected frames are rejected for the intended reason ------------- */

static void check_injected(void)
{
    struct {
        int kind;
        cl_decode_result_t want;
    } cases[] = {
        {kInjBadCrc, CL_DEC_BAD_CRC},       {kInjCrcOtherId, CL_DEC_BAD_CRC}, {kInjDlc7, CL_DEC_BAD_DLC},
        {kInjResByte5, CL_DEC_BAD_VALUE},   {kInjResNibble, CL_DEC_BAD_VALUE},
        {kInjRpmRange, CL_DEC_BAD_VALUE},   {kInjSpeedRange, CL_DEC_BAD_VALUE},
        {kInjCoolRange, CL_DEC_BAD_VALUE},  {kInjRepeat, CL_DEC_OK},          {kInjJump, CL_DEC_OK},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        for (dword next = 0; next < 16; next++) {
            byte buf[8];
            cl_can_frame_t f = {kIdEcu, 0, {0}};
            cl_ecu_powertrain_t m;
            f.dlc = (uint8_t)BuildInjected(buf, cases[i].kind, 0, 8000, 5000, 120, kFlagRunning, next, 19999);
            memcpy(f.data, buf, 8);
            const cl_decode_result_t r = cl_decode_ecu_powertrain(&f, &m);
            CHECK(r == cases[i].want, "injected kind %d: codec says %s", cases[i].kind, cl_decode_result_str(r));
        }
    }
}

/* ---- 6: time-step simulation against the real core ---------------------- */

#define LAT_MS 2u /* one-way transport delay in the simulation */

typedef struct {
    cl_core_t core;
    dword t;
    /* ECU stand-in, as in SendEcuFrame() */
    dword qrpm, speed, cool, flags, next, skip;
    int on;
    dword next_tx, last_tx;
    int inj_kind, inj_left, inj_index;
    dword inj_last_tx;
    /* frames on their way to the core */
    cl_can_frame_t q[32];
    dword q_due[32];
    int nq;
    /* what the tester sees, LAT_MS after the core sent it */
    dword g[5];
    int g_frames;
    dword tt[13];
    /* expectations while watching */
    int watch;
    dword exp_speed, exp_rpm, exp_cool;
    int mismatch, timeouts, errors_seen;
    long first_invalid, first_clear, first_valid;
} sim_t;

static void sim_set(sim_t *s, dword qrpm, dword speed, dword cool, dword flags)
{
    s->qrpm = qrpm;
    s->speed = speed;
    s->cool = cool;
    s->flags = flags;
    s->exp_speed = speed;
    s->exp_rpm = ExpectedRpm(qrpm);
    s->exp_cool = cool;
}

static void sim_init(sim_t *s)
{
    memset(s, 0, sizeof *s);
    cl_core_init(&s->core, 0);
    sim_set(s, 8000, 5000, 120, kFlagRunning);
}

static void sim_send(sim_t *s)
{
    byte buf[8];
    int dlc;
    if (s->skip > 0) {
        s->next = (s->next + s->skip) & 0x0F;
        s->skip = 0;
    }
    if (s->inj_left > 0) {
        dlc = BuildInjected(buf, s->inj_kind, s->inj_index, s->qrpm, s->speed, s->cool, s->flags, s->next, 19999);
        s->inj_left--;
        s->inj_index++;
        s->inj_last_tx = s->t;
    } else {
        EncodeEcu(buf, s->qrpm, s->speed, s->cool, s->flags, s->next);
        dlc = 8;
        s->next = (s->next + 1) & 0x0F;
    }
    if (s->nq < 32) {
        s->q[s->nq].id = kIdEcu;
        s->q[s->nq].dlc = (uint8_t)dlc;
        memcpy(s->q[s->nq].data, buf, 8);
        s->q_due[s->nq] = s->t + LAT_MS;
        s->nq++;
    }
    s->last_tx = s->t;
}

static void sim_start(sim_t *s)
{
    if (!s->on) {
        s->on = 1;
        s->next_tx = s->t + kEcuCycleMs;
    }
}

static void sim_seen_gauges(sim_t *s, const byte d[8])
{
    DecodeGauges((byte *)d, s->g);
    s->g_frames++;
    const int invalid = (s->g[3] & kStatusEcuTimeout) && s->g[0] == kInvalid16 && s->g[1] == kInvalid16 &&
                        s->g[2] == kInvalid8;
    const int valid_eq = !(s->g[3] & kStatusEcuTimeout) && s->g[0] == s->exp_speed && s->g[1] == s->exp_rpm &&
                         s->g[2] == s->exp_cool;
    if (s->watch) {
        if (s->g[3] & kStatusEcuTimeout) {
            s->timeouts++;
        }
        if (s->g[0] != s->exp_speed || s->g[1] != s->exp_rpm || s->g[2] != s->exp_cool) {
            s->mismatch++;
        }
        if (s->g[3] & kStatusEcuErrors) {
            s->errors_seen = 1;
        }
    }
    if (invalid && s->first_invalid < 0) {
        s->first_invalid = (long)s->t;
    }
    if (valid_eq && s->first_valid < 0) {
        s->first_valid = (long)s->t;
    }
    if (!(s->g[3] & kStatusEcuErrors) && s->first_clear < 0) {
        s->first_clear = (long)s->t;
    }
}

static void sim_reset_marks(sim_t *s)
{
    s->first_invalid = -1;
    s->first_valid = -1;
    s->first_clear = -1;
    s->mismatch = 0;
    s->timeouts = 0;
    s->errors_seen = 0;
}

/* Advance to time t_end in 1 ms steps. */
static void sim_run(sim_t *s, dword t_end)
{
    while (s->t < t_end) {
        s->t++;
        if (s->on && s->t >= s->next_tx) {
            sim_send(s);
            s->next_tx += kEcuCycleMs;
        }
        if (s->t % 5 == 0) {
            /* core main loop: read the socket, sample inputs, send */
            int k = 0;
            for (int i = 0; i < s->nq; i++) {
                if (s->q_due[i] <= s->t) {
                    cl_core_on_rx(&s->core, &s->q[i], s->t);
                } else {
                    s->q[k] = s->q[i];
                    s->q_due[k] = s->q_due[i];
                    k++;
                }
            }
            s->nq = k;
            cl_core_on_input_sample(&s->core, 0, 0, s->t);
            cl_can_frame_t out[4];
            const size_t n = cl_core_collect_tx(&s->core, s->t, out, 4);
            for (size_t i = 0; i < n; i++) {
                if (out[i].id == CL_CAN_ID_CLUSTER_GAUGES) {
                    s->t += LAT_MS; /* the tester sees it LAT_MS later */
                    sim_seen_gauges(s, out[i].data);
                    s->t -= LAT_MS;
                } else {
                    DecodeTelltales(out[i].data, s->tt);
                }
            }
        }
    }
}

static void sim_baseline(sim_t *s)
{
    sim_init(s);
    sim_start(s);
    sim_run(s, 1500); /* past the startup grace, values steady */
}

static void check_simulation(void)
{
    sim_t s;
    static const int kinds[] = {kInjBadCrc,   kInjCrcOtherId, kInjDlc7,      kInjResByte5, kInjResNibble,
                                kInjRpmRange, kInjSpeedRange, kInjCoolRange, kInjRepeat,   kInjJump};

    /* Groups 4 and 5: two faulty frames replace two good ones (RunMalformed). */
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        for (dword offset = 0; offset < 20; offset += 3) {
            sim_baseline(&s);
            sim_run(&s, s.t + offset);
            sim_reset_marks(&s);
            CHECK(s.g[0] == 5000 && !(s.g[3] & kStatusEcuErrors), "kind %d: baseline not reached", kinds[i]);
            s.watch = 1;
            s.inj_kind = kinds[i];
            s.inj_index = 0;
            s.inj_left = 2;
            sim_run(&s, s.t + kReactMs + 200);
            s.watch = 0;
            CHECK(s.errors_seen, "kind %d: ecu_errors never set", kinds[i]);
            CHECK(s.mismatch == 0, "kind %d: gauges showed other values %d times", kinds[i], s.mismatch);
            CHECK(s.timeouts == 0, "kind %d: ecu_timeout seen %d times", kinds[i], s.timeouts);
        }
    }

    /* 4.9: ecu_errors held for about 1 s after one bad frame. */
    sim_baseline(&s);
    sim_reset_marks(&s);
    s.inj_kind = kInjBadCrc;
    s.inj_index = 0;
    s.inj_left = 1;
    sim_run(&s, s.t + 40);
    CHECK(s.g[3] & kStatusEcuErrors, "4.9: ecu_errors not set");
    s.first_clear = -1;
    sim_run(&s, s.t + 2000);
    {
        const long held = s.first_clear - (long)s.inj_last_tx;
        CHECK(s.first_clear >= 0 && held >= (long)kErrHoldMinMs && held <= (long)kErrHoldMaxMs,
              "4.9: held %ld ms (limits %u..%u)", held, kErrHoldMinMs, kErrHoldMaxMs);
        printf("  sim 4.9: ecu_errors cleared %ld ms after the bad frame\n", held);
    }

    /* 3.1: ECU stops. */
    for (dword offset = 0; offset < 20; offset += 3) {
        sim_baseline(&s);
        sim_run(&s, s.t + offset);
        sim_reset_marks(&s);
        s.on = 0;
        sim_run(&s, s.t + 1000);
        const long after = s.first_invalid - (long)s.last_tx;
        CHECK(s.first_invalid >= 0 && after >= (long)kTimeoutMinMs && after <= (long)kTimeoutMaxMs,
              "3.1: gauges invalid %ld ms after the last frame (limits %u..%u)", after, kTimeoutMinMs,
              kTimeoutMaxMs);
        CHECK(s.tt[6] == 1 && s.tt[11] == kModeDegraded, "3.1: ecu_comm_fault %u, mode %u", s.tt[6], s.tt[11]);
        if (offset == 0) {
            printf("  sim 3.1: gauges invalid %ld ms after the last ECU frame\n", after);
        }

        /* 3.2: one frame is not enough, then the stream recovers. */
        sim_reset_marks(&s);
        sim_send(&s);
        sim_run(&s, s.t + 60);
        CHECK(s.first_valid < 0 && (s.g[3] & kStatusEcuTimeout), "3.2: recovered after a single frame");
        sim_start(&s);
        const dword t_start = s.t;
        sim_run(&s, s.t + kReactMs);
        CHECK(s.first_valid >= 0, "3.2: no recovery within %u ms", kReactMs);
        CHECK(s.tt[6] == 0 && s.tt[11] == kModeRun, "3.2: ecu_comm_fault %u, mode %u", s.tt[6], s.tt[11]);
        if (offset == 0) {
            printf("  sim 3.2: gauges valid again %ld ms after the stream restarted\n",
                   s.first_valid - (long)t_start);
        }
    }

    /* 5.2: counter step of 3 with new values: accepted, no error. */
    sim_baseline(&s);
    sim_reset_marks(&s);
    sim_set(&s, 12000, 7000, 110, kFlagRunning);
    s.skip = 2;
    s.watch = 0;
    sim_run(&s, s.t + kReactMs);
    CHECK(s.first_valid >= 0, "5.2: new values not shown");
    CHECK(!(s.g[3] & kStatusEcuErrors), "5.2: ecu_errors set");

    /* 2.3: ECU sends invalid values: shown as invalid, mode stays RUN. */
    sim_baseline(&s);
    sim_reset_marks(&s);
    sim_set(&s, kInvalid16, kInvalid16, kInvalid8, kFlagRunning);
    sim_run(&s, s.t + kReactMs);
    CHECK(s.first_valid >= 0 && s.tt[11] == kModeRun && s.tt[6] == 0, "2.3: invalid values or mode wrong");

    /* 2.4 and 3.1: MIL lamp follows the request, and goes off with the ECU. */
    sim_baseline(&s);
    sim_set(&s, 8000, 5000, 120, kFlagRunning | kFlagMil);
    sim_run(&s, s.t + kReactMs);
    CHECK(s.tt[5] == 1, "2.4: MIL lamp not on");
    s.on = 0;
    sim_run(&s, s.t + 500);
    CHECK(s.tt[5] == 0, "3.1: MIL lamp still on after the ECU loss");
}

int main(void)
{
    check_crc_and_encoding();
    check_rpm_rounding();
    check_gauges();
    check_telltales();
    check_injected();
    check_simulation();
    printf("%d checks, %d failed\n", checks, fails);
    return fails == 0 ? 0 : 1;
}
