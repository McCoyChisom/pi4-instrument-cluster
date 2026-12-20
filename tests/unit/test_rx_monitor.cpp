/* RX supervision: missing, repeated, out-of-sequence and malformed frames */
#include <gtest/gtest.h>

#include "cluster/rx_monitor.h"

namespace {

cl_can_frame_t ecu_frame(uint8_t ctr, uint16_t speed)
{
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = 3200, .vehicle_speed_ckph = speed, .coolant_raw = 120,
                             .engine_running = true, .alive_counter = ctr};
    cl_can_frame_t f;
    cl_encode_ecu_powertrain(&m, &f);
    return f;
}

} // namespace

TEST(RxMonitor, WaitingThenStartupTimeout)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 1000);
    EXPECT_EQ(cl_rx_monitor_tick(&m, 1000 + CL_STARTUP_GRACE_MS - 1), CL_RX_WAITING);
    EXPECT_EQ(cl_rx_monitor_tick(&m, 1000 + CL_STARTUP_GRACE_MS), CL_RX_TIMEOUT);
    EXPECT_EQ(m.stats.timeouts, 1u);
}

TEST(RxMonitor, FirstFrameValidImmediately)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(5, 1000);
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 10), CL_DEC_OK);
    EXPECT_EQ(m.status, CL_RX_VALID);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 1000);
}

TEST(RxMonitor, TimeoutAfterMissingFrames)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(0, 1);
    cl_rx_monitor_on_frame(&m, &f, 100);
    EXPECT_EQ(cl_rx_monitor_tick(&m, 100 + CL_ECU_POWERTRAIN_TIMEOUT_MS - 1), CL_RX_VALID);
    EXPECT_EQ(cl_rx_monitor_tick(&m, 100 + CL_ECU_POWERTRAIN_TIMEOUT_MS), CL_RX_TIMEOUT);
}

TEST(RxMonitor, RecoveryNeedsTwoFrames)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(0, 1);
    cl_rx_monitor_on_frame(&m, &f, 0);
    cl_rx_monitor_tick(&m, 200);
    EXPECT_EQ(m.status, CL_RX_TIMEOUT);
    /* sender restarted with an arbitrary counter: accepted as fresh */
    f = ecu_frame(9, 2);
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 300), CL_DEC_OK);
    EXPECT_EQ(m.status, CL_RX_TIMEOUT);
    f = ecu_frame(10, 3);
    cl_rx_monitor_on_frame(&m, &f, 320);
    EXPECT_EQ(m.status, CL_RX_VALID);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 3);
}

TEST(RxMonitor, RecoveryInterruptedByBadFrame)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_rx_monitor_tick(&m, CL_STARTUP_GRACE_MS);
    EXPECT_EQ(m.status, CL_RX_TIMEOUT);
    cl_can_frame_t f = ecu_frame(1, 1);
    cl_rx_monitor_on_frame(&m, &f, 600);
    f = ecu_frame(2, 1);
    f.data[7] ^= 1u;
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 620), CL_DEC_BAD_CRC);
    f = ecu_frame(3, 1);
    cl_rx_monitor_on_frame(&m, &f, 640);
    EXPECT_EQ(m.status, CL_RX_TIMEOUT); /* counter reset by the bad frame */
    f = ecu_frame(4, 1);
    cl_rx_monitor_on_frame(&m, &f, 660);
    EXPECT_EQ(m.status, CL_RX_VALID);
}

TEST(RxMonitor, RepeatedCounterDropped)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(3, 100);
    cl_rx_monitor_on_frame(&m, &f, 0);
    f = ecu_frame(3, 999);
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 20), CL_DEC_BAD_VALUE);
    EXPECT_EQ(m.stats.repeated, 1u);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 100); /* stale data not used */
    /* repeats do not refresh the timeout */
    EXPECT_EQ(cl_rx_monitor_tick(&m, CL_ECU_POWERTRAIN_TIMEOUT_MS), CL_RX_TIMEOUT);
}

TEST(RxMonitor, LostFramesTolerated)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(14, 1);
    cl_rx_monitor_on_frame(&m, &f, 0);
    f = ecu_frame(1, 2); /* 14 -> 1 = delta 3 across wrap */
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 60), CL_DEC_OK);
    EXPECT_EQ(m.stats.lost_frames, 2u);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 2);
}

TEST(RxMonitor, SequenceJumpDroppedAndResynced)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(0, 1);
    cl_rx_monitor_on_frame(&m, &f, 0);
    f = ecu_frame(8, 2);
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 20), CL_DEC_BAD_VALUE);
    EXPECT_EQ(m.stats.sequence_errors, 1u);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 1);
    f = ecu_frame(9, 3);
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 40), CL_DEC_OK);
    EXPECT_EQ(m.data.vehicle_speed_ckph, 3);
}

TEST(RxMonitor, MalformedCountedAndErrorFlagHeld)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    cl_can_frame_t f = ecu_frame(0, 1);
    f.dlc = 4;
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 100), CL_DEC_BAD_DLC);
    f = ecu_frame(0, 1);
    f.data[0] ^= 0xFFu;
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, 100), CL_DEC_BAD_CRC);
    EXPECT_EQ(m.stats.bad_dlc, 1u);
    EXPECT_EQ(m.stats.bad_crc, 1u);
    EXPECT_EQ(m.stats.accepted, 0u);
    EXPECT_EQ(m.status, CL_RX_WAITING);
    EXPECT_TRUE(cl_rx_monitor_recent_errors(&m, 100 + CL_RX_ERROR_HOLD_MS - 1));
    EXPECT_FALSE(cl_rx_monitor_recent_errors(&m, 100 + CL_RX_ERROR_HOLD_MS));
    /* foreign ids are ignored, not errors */
    cl_can_frame_t other = ecu_frame(0, 1);
    other.id = 0x123;
    EXPECT_EQ(cl_rx_monitor_on_frame(&m, &other, 2000), CL_DEC_WRONG_ID);
    EXPECT_FALSE(cl_rx_monitor_recent_errors(&m, 2000));
}

TEST(RxMonitor, ContinuousStreamStaysValid)
{
    cl_rx_monitor_t m;
    cl_rx_monitor_init(&m, 0);
    for (uint32_t i = 0; i < 1000; i++) {
        SCOPED_TRACE(testing::Message() << "frame " << i);
        cl_can_frame_t f = ecu_frame((uint8_t)(i & 15u), (uint16_t)i);
        EXPECT_EQ(cl_rx_monitor_on_frame(&m, &f, i * 20u), CL_DEC_OK);
        EXPECT_EQ(cl_rx_monitor_tick(&m, i * 20u + 19u), CL_RX_VALID);
    }
    EXPECT_EQ(m.stats.lost_frames, 0u);
    EXPECT_EQ(m.stats.timeouts, 0u);
}

