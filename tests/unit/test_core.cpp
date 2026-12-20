/* Core integration (logic level): mock inputs + ECU frames -> TX frames */
#include <gtest/gtest.h>

#include <cerrno>
#include <cstring>

#include "cluster/cluster_core.h"
#include "cluster/input_hal.h"

namespace {

typedef struct {
    cl_core_t core;
    cl_input_hal_t hal;
    cl_mock_input_t mock;
    uint32_t now;
    uint8_t ecu_ctr;
    int ecu_enabled;
    uint16_t ecu_speed;
    uint16_t ecu_qrpm;
    /* last decoded outputs */
    cl_cluster_gauges_t g;
    cl_cluster_telltales_t t;
    int n_gauges, n_tt;
    int decode_errors;
    uint32_t tt_times[512];
} rig_t;

void rig_init(rig_t *r)
{
    memset(r, 0, sizeof *r);
    cl_mock_input_init(&r->hal, &r->mock);
    cl_core_init(&r->core, 0);
    r->ecu_enabled = 1;
    r->ecu_speed = 5000;
    r->ecu_qrpm = 8002; /* 2000.5 rpm -> rounds to 2001 */
}

/* Advances simulated time in 5 ms ticks, feeding ECU frames every 20 ms. */
void rig_run(rig_t *r, uint32_t ms)
{
    const uint32_t end = r->now + ms;
    while (r->now < end) {
        r->now += CL_INPUT_SAMPLE_MS;
        uint32_t raw = 0;
        const int hr = cl_input_read(&r->hal, r->now, &raw);
        cl_core_on_input_sample(&r->core, hr, raw, r->now);
        if (r->ecu_enabled && (r->now % CL_ECU_POWERTRAIN_CYCLE_MS) == 0) {
            cl_ecu_powertrain_t m = {.engine_speed_qrpm = r->ecu_qrpm, .vehicle_speed_ckph = r->ecu_speed,
                                     .coolant_raw = 125, .mil_request = false, .engine_running = true,
                                     .alive_counter = r->ecu_ctr};
            r->ecu_ctr = (uint8_t)((r->ecu_ctr + 1u) & 15u);
            cl_can_frame_t f;
            cl_encode_ecu_powertrain(&m, &f);
            cl_core_on_rx(&r->core, &f, r->now);
        }
        cl_can_frame_t out[4];
        const size_t n = cl_core_collect_tx(&r->core, r->now, out, 4);
        for (size_t i = 0; i < n; i++) {
            if (out[i].id == CL_CAN_ID_CLUSTER_GAUGES) {
                if (cl_decode_cluster_gauges(&out[i], &r->g) != CL_DEC_OK) r->decode_errors++;
                r->n_gauges++;
            } else if (out[i].id == CL_CAN_ID_CLUSTER_TELLTALES) {
                if (cl_decode_cluster_telltales(&out[i], &r->t) != CL_DEC_OK) r->decode_errors++;
                if (r->n_tt < 512) r->tt_times[r->n_tt] = r->now;
                r->n_tt++;
            }
        }
    }
}

/* Each test starts with a fresh rig: core at t=0, ECU sending 50 km/h, 2000.5 rpm. */
class CoreTest : public ::testing::Test {
protected:
    void SetUp() override { rig_init(&r); }
    rig_t r;
};

} // namespace

TEST_F(CoreTest, TxSchedule)
{
    rig_run(&r, 1000);
    EXPECT_EQ(r.decode_errors, 0);
    EXPECT_EQ(r.n_gauges, 1000 / CL_GAUGES_CYCLE_MS);
    /* no input change: telltales only periodic (+1 for the INIT->RUN change) */
    EXPECT_GE(r.n_tt, 10);
    EXPECT_LE(r.n_tt, 11);
}

TEST_F(CoreTest, GaugesFollowEcuAndScale)
{
    rig_run(&r, 600);
    EXPECT_EQ(r.g.vehicle_speed_ckph, 5000);
    EXPECT_EQ(r.g.engine_speed_rpm, 2001);
    EXPECT_EQ(r.g.coolant_raw, 125);
    EXPECT_EQ(r.g.status, 0u);
    EXPECT_EQ(r.t.core_mode, CL_MODE_RUN);
}

TEST_F(CoreTest, EcuLossInvalidatesGauges)
{
    rig_run(&r, 600);
    r.ecu_enabled = 0;
    rig_run(&r, CL_ECU_POWERTRAIN_TIMEOUT_MS + 40);
    EXPECT_EQ(r.g.vehicle_speed_ckph, CL_U16_INVALID);
    EXPECT_EQ(r.g.engine_speed_rpm, CL_U16_INVALID);
    EXPECT_EQ(r.g.coolant_raw, CL_U8_INVALID);
    EXPECT_NE(r.g.status & CL_GAUGES_STATUS_ECU_TIMEOUT, 0u);
    EXPECT_TRUE(r.t.ecu_comm_fault);
    EXPECT_EQ(r.t.core_mode, CL_MODE_DEGRADED);
    /* recovery */
    r.ecu_enabled = 1;
    rig_run(&r, 100);
    EXPECT_EQ(r.g.vehicle_speed_ckph, 5000);
    EXPECT_FALSE(r.t.ecu_comm_fault);
    EXPECT_EQ(r.t.core_mode, CL_MODE_RUN);
}

TEST_F(CoreTest, NoEcuAtStartup)
{
    r.ecu_enabled = 0;
    rig_run(&r, 100);
    EXPECT_EQ(r.t.core_mode, CL_MODE_INIT);
    EXPECT_FALSE(r.t.ecu_comm_fault);
    EXPECT_EQ(r.g.vehicle_speed_ckph, CL_U16_INVALID);
    rig_run(&r, CL_STARTUP_GRACE_MS);
    EXPECT_TRUE(r.t.ecu_comm_fault);
    EXPECT_EQ(r.t.core_mode, CL_MODE_DEGRADED);
}

TEST_F(CoreTest, StalkToTelltaleLatencyAndBlink)
{
    cl_mock_input_set(&r.mock, CL_IN_IGNITION, true);
    rig_run(&r, 600);
    EXPECT_TRUE(r.t.ignition_on);
    const int before = r.n_tt;
    const uint32_t t_press = r.now;
    cl_mock_input_set(&r.mock, CL_IN_TURN_LEFT, true);
    rig_run(&r, 40);
    /* debounce 20 ms + on-change TX: lamp visible within 40 ms */
    EXPECT_GT(r.n_tt, before);
    EXPECT_TRUE(r.t.turn_left_lamp);
    EXPECT_EQ(r.t.turn_request, CL_TURN_REQ_LEFT);
    EXPECT_LE(r.tt_times[before] - t_press, 30u);
    /* over 2 s the lamp toggles ~6 times; each toggle produces a frame */
    int toggles = 0;
    bool last = r.t.turn_left_lamp;
    for (int i = 0; i < 400; i++) {
        rig_run(&r, 5);
        if (r.t.turn_left_lamp != last) {
            toggles++;
            last = r.t.turn_left_lamp;
        }
    }
    EXPECT_GE(toggles, 5);
    EXPECT_LE(toggles, 7);
}

TEST_F(CoreTest, BouncingStalkDoesNotReachDisplay)
{
    cl_mock_input_set(&r.mock, CL_IN_IGNITION, true);
    rig_run(&r, 600);
    for (int i = 0; i < 20; i++) { /* 10 ms on / 5 ms off chatter */
        cl_mock_input_set(&r.mock, CL_IN_TURN_RIGHT, true);
        rig_run(&r, 10);
        cl_mock_input_set(&r.mock, CL_IN_TURN_RIGHT, false);
        rig_run(&r, 5);
    }
    EXPECT_EQ(r.t.turn_request, CL_TURN_REQ_OFF);
    EXPECT_FALSE(r.t.turn_right_lamp);
}

TEST_F(CoreTest, HazardPressViaMockCommand)
{
    EXPECT_EQ(cl_mock_input_command(&r.mock, "press hazard"), 0);
    rig_run(&r, 200);
    EXPECT_TRUE(r.t.hazard_active);
    EXPECT_EQ(r.t.turn_request, CL_TURN_REQ_HAZARD);
    EXPECT_EQ(cl_mock_input_command(&r.mock, "press hazard"), 0);
    rig_run(&r, 200);
    EXPECT_FALSE(r.t.hazard_active);
}

TEST_F(CoreTest, InputHalFailureHoldsState)
{
    cl_mock_input_set(&r.mock, CL_IN_IGNITION, true);
    cl_mock_input_set(&r.mock, CL_IN_LIGHTS, true);
    rig_run(&r, 600);
    EXPECT_TRUE(r.t.low_beam);
    r.mock.fail_errno = EIO;
    cl_mock_input_set(&r.mock, CL_IN_LIGHTS, false);
    rig_run(&r, 200);
    EXPECT_TRUE(r.t.low_beam); /* last known state held */
    EXPECT_TRUE(r.t.input_fault);
    EXPECT_EQ(r.t.core_mode, CL_MODE_DEGRADED);
    EXPECT_GT(r.core.stats.input_read_errors, 0u);
    r.mock.fail_errno = 0;
    rig_run(&r, 100);
    EXPECT_FALSE(r.t.low_beam);
    EXPECT_FALSE(r.t.input_fault);
}

TEST_F(CoreTest, LinkFaultMode)
{
    rig_run(&r, 600);
    cl_core_set_link_fault(&r.core, true);
    rig_run(&r, 120);
    EXPECT_EQ(r.t.core_mode, CL_MODE_FAULT);
    cl_core_set_link_fault(&r.core, false);
    rig_run(&r, 120);
    EXPECT_EQ(r.t.core_mode, CL_MODE_RUN);
}

TEST_F(CoreTest, ForeignAndMalformedRx)
{
    rig_run(&r, 600);
    cl_can_frame_t f = {.id = 0x123, .dlc = 2, .data = {1, 2}};
    cl_core_on_rx(&r.core, &f, r.now);
    EXPECT_EQ(r.core.stats.foreign_frames, 1u);
    cl_can_frame_t bad = {.id = CL_CAN_ID_ECU_POWERTRAIN, .dlc = 3, .data = {0xFF, 0xFF, 0xFF}};
    cl_core_on_rx(&r.core, &bad, r.now);
    EXPECT_EQ(r.core.ecu.stats.bad_dlc, 1u);
    rig_run(&r, 40);
    EXPECT_NE(r.g.status & CL_GAUGES_STATUS_ECU_ERRORS, 0u);
    EXPECT_EQ(r.g.vehicle_speed_ckph, 5000); /* good stream continues */
}

TEST_F(CoreTest, CountersIncrement)
{
    rig_run(&r, 20);
    const uint8_t c0 = r.g.alive_counter;
    rig_run(&r, 20);
    EXPECT_EQ(r.g.alive_counter, (uint8_t)((c0 + 1u) & 15u));
}

