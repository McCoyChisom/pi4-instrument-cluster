/* The lite display's model (litedisplay/src/lite_model.c). The same cases as
 * the Qt display's model tests (display/tests/tst_clustermodel.cpp), so both
 * displays follow the same rules. */
#include <gtest/gtest.h>

#include <string>

#include "litedisplay/lite_model.h"

namespace {

cl_can_frame_t gauges(uint16_t speed, uint16_t rpm, uint8_t coolant, uint8_t ctr, uint8_t status = 0)
{
    cl_cluster_gauges_t g{};
    g.vehicle_speed_ckph = speed;
    g.engine_speed_rpm = rpm;
    g.coolant_raw = coolant;
    g.status = status;
    g.alive_counter = ctr;
    cl_can_frame_t f;
    cl_encode_cluster_gauges(&g, &f);
    return f;
}

cl_can_frame_t telltales(uint8_t ctr, bool left, bool hazard, uint8_t mode = CL_MODE_RUN)
{
    cl_cluster_telltales_t t{};
    t.turn_left_lamp = left;
    t.hazard_active = hazard;
    t.ignition_on = true;
    t.low_beam = true;
    t.core_mode = mode;
    t.alive_counter = ctr;
    cl_can_frame_t f;
    cl_encode_cluster_telltales(&t, &f);
    return f;
}

std::string state(const lite_model_t &m)
{
    char buf[320];
    lite_state_line(&m, buf, sizeof buf);
    return buf;
}

lite_model_t fresh()
{
    lite_model_t m;
    lite_model_init(&m);
    return m;
}

}  // namespace

TEST(LiteModel, StartsStaleWithNoData)
{
    const lite_model_t m = fresh();
    EXPECT_TRUE(m.gauges_stale);
    EXPECT_TRUE(m.telltales_stale);
    EXPECT_FALSE(lite_speed_valid(&m));
    EXPECT_TRUE(lite_no_data(&m));
    EXPECT_STREQ(lite_core_mode_name(&m), "NO DATA");
    EXPECT_EQ(lite_core_mode(&m), -1);
    EXPECT_EQ(state(m).rfind("speed=-- rpm=-- coolant=--", 0), 0u);
}

TEST(LiteModel, DecodesGauges)
{
    lite_model_t m = fresh();
    const uint32_t v = m.version;
    const cl_can_frame_t f = gauges(8850, 2500, 130, 0);
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 0), CL_DEC_OK);
    EXPECT_NE(m.version, v);
    EXPECT_TRUE(lite_speed_valid(&m));
    EXPECT_DOUBLE_EQ(lite_speed_kph(&m), 88.5);
    EXPECT_EQ(lite_rpm(&m), 2500);
    EXPECT_EQ(lite_coolant_c(&m), 90);
    EXPECT_FALSE(m.gauges_stale);
    EXPECT_FALSE(lite_no_data(&m));
    EXPECT_EQ(m.frames_ok, 1u);
}

TEST(LiteModel, InvalidSignalsShowAsInvalidNotZero)
{
    lite_model_t m = fresh();
    const cl_can_frame_t f = gauges(CL_U16_INVALID, CL_U16_INVALID, CL_U8_INVALID, 0, CL_GAUGES_STATUS_ECU_TIMEOUT);
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 0), CL_DEC_OK);
    EXPECT_FALSE(m.gauges_stale);
    EXPECT_FALSE(lite_speed_valid(&m));
    EXPECT_FALSE(lite_rpm_valid(&m));
    EXPECT_FALSE(lite_coolant_valid(&m));
    EXPECT_EQ(state(m).rfind("speed=-- rpm=-- coolant=--", 0), 0u);
}

TEST(LiteModel, DecodesTelltales)
{
    lite_model_t m = fresh();
    cl_can_frame_t f = telltales(0, true, false);
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 0), CL_DEC_OK);
    EXPECT_TRUE(lite_turn_left(&m));
    EXPECT_FALSE(lite_turn_right(&m));
    EXPECT_TRUE(lite_low_beam(&m));
    EXPECT_TRUE(lite_ignition(&m));
    EXPECT_STREQ(lite_core_mode_name(&m), "RUN");
    f = telltales(1, false, true, CL_MODE_DEGRADED);
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 100), CL_DEC_OK);
    EXPECT_FALSE(lite_turn_left(&m));
    EXPECT_TRUE(lite_hazard(&m));
    EXPECT_STREQ(lite_core_mode_name(&m), "DEGRADED");
}

TEST(LiteModel, GaugesTimeoutAfter100ms)
{
    lite_model_t m = fresh();
    cl_can_frame_t f = gauges(1000, 900, 100, 0);
    lite_model_handle_frame(&m, &f, 1000);
    lite_model_tick(&m, 1000 + CL_GAUGES_TIMEOUT_MS - 1);
    EXPECT_TRUE(lite_speed_valid(&m));
    const uint32_t v = m.version;
    lite_model_tick(&m, 1000 + CL_GAUGES_TIMEOUT_MS);
    EXPECT_EQ(m.version, v + 1);
    EXPECT_TRUE(m.gauges_stale);
    EXPECT_FALSE(lite_speed_valid(&m));
    EXPECT_DOUBLE_EQ(lite_speed_kph(&m), 0.0); /* never the last value */
    /* fresh data recovers at once (any counter is accepted after a timeout) */
    f = gauges(2000, 900, 100, 0);
    lite_model_handle_frame(&m, &f, 1200);
    EXPECT_TRUE(lite_speed_valid(&m));
    EXPECT_DOUBLE_EQ(lite_speed_kph(&m), 20.0);
}

TEST(LiteModel, TimeoutsWorkAcrossClockWrap)
{
    lite_model_t m = fresh();
    const cl_can_frame_t f = gauges(1000, 900, 100, 0);
    lite_model_handle_frame(&m, &f, 0xFFFFFFF0u);
    lite_model_tick(&m, 0x00000010u); /* 32 ms later, after the wrap */
    EXPECT_TRUE(lite_speed_valid(&m));
    lite_model_tick(&m, 0xFFFFFFF0u + CL_GAUGES_TIMEOUT_MS);
    EXPECT_FALSE(lite_speed_valid(&m));
}

TEST(LiteModel, TelltalesTimeoutAfter300msClearsLamps)
{
    lite_model_t m = fresh();
    const cl_can_frame_t f = telltales(0, true, true);
    lite_model_handle_frame(&m, &f, 0);
    lite_model_tick(&m, CL_TELLTALES_TIMEOUT_MS - 1);
    EXPECT_TRUE(lite_hazard(&m));
    lite_model_tick(&m, CL_TELLTALES_TIMEOUT_MS);
    EXPECT_TRUE(m.telltales_stale);
    EXPECT_FALSE(lite_hazard(&m));
    EXPECT_FALSE(lite_turn_left(&m));
    EXPECT_STREQ(lite_core_mode_name(&m), "NO DATA");
}

TEST(LiteModel, MalformedFramesCountedAndIgnored)
{
    lite_model_t m = fresh();
    cl_can_frame_t f = gauges(5000, 1000, 100, 0);
    lite_model_handle_frame(&m, &f, 0);
    f = gauges(9999, 1, 1, 1);
    f.data[7] ^= 0xFF; /* CRC */
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 10), CL_DEC_BAD_CRC);
    f = gauges(9999, 1, 1, 1);
    f.dlc = 6;
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 10), CL_DEC_BAD_DLC);
    cl_can_frame_t t = telltales(0, false, false);
    t.data[2] = 9; /* invalid mode */
    t.data[7] = cl_msg_crc(t.id, t.data);
    EXPECT_EQ(lite_model_handle_frame(&m, &t, 10), CL_DEC_BAD_VALUE);
    EXPECT_EQ(m.frames_bad, 3u);
    EXPECT_DOUBLE_EQ(lite_speed_kph(&m), 50.0); /* unchanged */
    /* malformed frames do not refresh the timeout */
    lite_model_tick(&m, CL_GAUGES_TIMEOUT_MS);
    EXPECT_TRUE(m.gauges_stale);
}

TEST(LiteModel, RepeatedCounterTreatedAsFrozenSender)
{
    lite_model_t m = fresh();
    cl_can_frame_t f = gauges(100, 1000, 100, 7);
    lite_model_handle_frame(&m, &f, 0);
    f = gauges(200, 1000, 100, 7);
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 50), CL_DEC_BAD_VALUE);
    EXPECT_DOUBLE_EQ(lite_speed_kph(&m), 1.0);
    lite_model_tick(&m, CL_GAUGES_TIMEOUT_MS);
    EXPECT_TRUE(m.gauges_stale);
}

TEST(LiteModel, ForeignIdsIgnored)
{
    lite_model_t m = fresh();
    const uint32_t v = m.version;
    cl_can_frame_t f{};
    f.id = CL_CAN_ID_ECU_POWERTRAIN;
    f.dlc = 8;
    EXPECT_EQ(lite_model_handle_frame(&m, &f, 0), CL_DEC_WRONG_ID);
    EXPECT_EQ(m.version, v);
    EXPECT_EQ(m.frames_bad, 0u);
}

TEST(LiteModel, LinkState)
{
    lite_model_t m = fresh();
    const uint32_t v = m.version;
    lite_model_set_link_up(&m, true);
    lite_model_set_link_up(&m, true);
    EXPECT_EQ(m.version, v + 1);
    const std::string s = state(m);
    EXPECT_EQ(s.substr(s.size() - 7), "link=up");
}

/* The exact line the integration checks grep for, as the Qt display prints it. */
TEST(LiteModel, StateLineMatchesQtDisplayFormat)
{
    lite_model_t m = fresh();
    lite_model_set_link_up(&m, true);
    cl_can_frame_t f = gauges(8850, 2500, 130, 0);
    lite_model_handle_frame(&m, &f, 0);
    f = telltales(0, true, false);
    lite_model_handle_frame(&m, &f, 0);
    EXPECT_EQ(state(m),
              "speed=88.50 rpm=2500 coolant=90 left=1 right=0 high=0 low=1 hazard=0 mil=0 ecu_fault=0 "
              "input_fault=0 ign=1 mode=RUN gauges_stale=0 telltales_stale=0 link=up");
}
