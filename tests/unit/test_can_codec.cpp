/* CAN encode/decode regression tests, including malformed frames */
#include <gtest/gtest.h>

#include <cstdio>

#include "cluster/can_codec.h"

TEST(CanCodec, CrcCheckValue)
{
    const uint8_t s[] = "123456789";
    EXPECT_EQ(cl_crc8_j1850(s, 9), 0x4B);
    EXPECT_EQ(cl_crc8_j1850(s, 0), 0x00); /* 0xFF ^ 0xFF */
}

TEST(CanCodec, EcuRoundtripAndLayout)
{
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = 10000, /* 2500 rpm */
                             .vehicle_speed_ckph = 8850,  /* 88.50 km/h */
                             .coolant_raw = 130,          /* 90 degC */
                             .mil_request = true,
                             .engine_running = true,
                             .alive_counter = 7};
    cl_can_frame_t f;
    cl_encode_ecu_powertrain(&m, &f);
    EXPECT_EQ(f.id, CL_CAN_ID_ECU_POWERTRAIN);
    EXPECT_EQ(f.dlc, 8);
    /* little-endian byte order */
    EXPECT_EQ(f.data[0], 0x10);
    EXPECT_EQ(f.data[1], 0x27);
    EXPECT_EQ(f.data[2], 0x92);
    EXPECT_EQ(f.data[3], 0x22);
    EXPECT_EQ(f.data[4], 130);
    EXPECT_EQ(f.data[5], 0x03);
    EXPECT_EQ(f.data[6], 0x07);
    EXPECT_EQ(f.data[7], cl_msg_crc(CL_CAN_ID_ECU_POWERTRAIN, f.data));

    cl_ecu_powertrain_t d;
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_OK);
    EXPECT_EQ(d.engine_speed_qrpm, 10000);
    EXPECT_EQ(d.vehicle_speed_ckph, 8850);
    EXPECT_EQ(d.coolant_raw, 130);
    EXPECT_TRUE(d.mil_request);
    EXPECT_TRUE(d.engine_running);
    EXPECT_EQ(d.alive_counter, 7);
}

TEST(CanCodec, EcuInvalidSentinelsAccepted)
{
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = CL_U16_INVALID,
                             .vehicle_speed_ckph = CL_U16_INVALID,
                             .coolant_raw = CL_U8_INVALID};
    cl_can_frame_t f;
    cl_encode_ecu_powertrain(&m, &f);
    cl_ecu_powertrain_t d;
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_OK);
    EXPECT_EQ(d.vehicle_speed_ckph, CL_U16_INVALID);
}

TEST(CanCodec, MalformedFramesRejected)
{
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = 4000, .vehicle_speed_ckph = 100, .coolant_raw = 100};
    cl_can_frame_t good, f;
    cl_ecu_powertrain_t d;
    cl_encode_ecu_powertrain(&m, &good);

    f = good;
    f.id = 0x0C1;
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_WRONG_ID);

    for (uint8_t dlc = 0; dlc < 8; dlc++) {
        SCOPED_TRACE(testing::Message() << "dlc=" << int{dlc});
        f = good;
        f.dlc = dlc;
        EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_DLC);
    }

    /* every single-bit flip in bytes 0..7 must be caught by the CRC */
    for (int byte = 0; byte < 8; byte++) {
        for (int bit = 0; bit < 8; bit++) {
            SCOPED_TRACE(testing::Message() << "flipped byte " << byte << " bit " << bit);
            f = good;
            f.data[byte] ^= (uint8_t)(1u << bit);
            EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_CRC);
        }
    }

    /* CRC covers the CAN id: same payload under another id must fail */
    cl_can_frame_t g;
    cl_cluster_gauges_t gm = {};
    cl_encode_cluster_gauges(&gm, &g);
    g.id = CL_CAN_ID_ECU_POWERTRAIN;
    EXPECT_EQ(cl_decode_ecu_powertrain(&g, &d), CL_DEC_BAD_CRC);
}

namespace {

void fix_crc(cl_can_frame_t *f)
{
    f->data[7] = cl_msg_crc(f->id, f->data);
}

} // namespace

TEST(CanCodec, OutOfRangeAndReserved)
{
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = 4000, .vehicle_speed_ckph = 100, .coolant_raw = 100};
    cl_can_frame_t good, f;
    cl_ecu_powertrain_t d;
    cl_encode_ecu_powertrain(&m, &good);

    f = good;
    f.data[2] = (uint8_t)((CL_VEHICLE_SPEED_MAX_CKPH + 1u) & 0xFF);
    f.data[3] = (uint8_t)((CL_VEHICLE_SPEED_MAX_CKPH + 1u) >> 8);
    fix_crc(&f);
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_VALUE);

    f = good;
    f.data[0] = (uint8_t)((CL_ENGINE_SPEED_MAX_QRPM + 1u) & 0xFF);
    f.data[1] = (uint8_t)((CL_ENGINE_SPEED_MAX_QRPM + 1u) >> 8);
    fix_crc(&f);
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_VALUE);

    f = good;
    f.data[4] = CL_COOLANT_MAX_RAW + 1u;
    fix_crc(&f);
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_VALUE);

    f = good;
    f.data[5] |= 0x80u; /* reserved flag */
    fix_crc(&f);
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_VALUE);

    f = good;
    f.data[6] |= 0x10u; /* reserved counter nibble */
    fix_crc(&f);
    EXPECT_EQ(cl_decode_ecu_powertrain(&f, &d), CL_DEC_BAD_VALUE);
}

TEST(CanCodec, GaugesRoundtrip)
{
    cl_cluster_gauges_t m = {.vehicle_speed_ckph = 12345, .engine_speed_rpm = 6543, .coolant_raw = 0,
                             .status = CL_GAUGES_STATUS_ECU_ERRORS, .alive_counter = 15};
    cl_can_frame_t f;
    cl_encode_cluster_gauges(&m, &f);
    EXPECT_EQ(f.id, CL_CAN_ID_CLUSTER_GAUGES);
    EXPECT_EQ(f.data[0], 0x39);
    EXPECT_EQ(f.data[1], 0x30);
    cl_cluster_gauges_t d;
    EXPECT_EQ(cl_decode_cluster_gauges(&f, &d), CL_DEC_OK);
    EXPECT_EQ(d.vehicle_speed_ckph, 12345);
    EXPECT_EQ(d.engine_speed_rpm, 6543);
    EXPECT_EQ(d.coolant_raw, 0);
    EXPECT_EQ(d.status, CL_GAUGES_STATUS_ECU_ERRORS);
    EXPECT_EQ(d.alive_counter, 15);

    /* reserved status bits are never encoded */
    m.status = 0xFF;
    cl_encode_cluster_gauges(&m, &f);
    EXPECT_EQ(f.data[5], 0x03);

    f.data[2] = 0x99; f.data[3] = 0x3A; /* 15001 rpm */
    f.data[7] = cl_msg_crc(f.id, f.data);
    EXPECT_EQ(cl_decode_cluster_gauges(&f, &d), CL_DEC_BAD_VALUE);
}

TEST(CanCodec, TelltalesRoundtripAllBits)
{
    for (unsigned mask = 0; mask < 256; mask++) {
        SCOPED_TRACE(testing::Message() << "mask=" << mask);
        cl_cluster_telltales_t m = {
            .turn_left_lamp = (mask & 1u) != 0,   .turn_right_lamp = (mask & 2u) != 0,
            .high_beam = (mask & 4u) != 0,        .low_beam = (mask & 8u) != 0,
            .hazard_active = (mask & 16u) != 0,   .mil = (mask & 32u) != 0,
            .ecu_comm_fault = (mask & 64u) != 0,  .input_fault = (mask & 128u) != 0,
            .turn_request = (uint8_t)(mask & 3u), .flash_to_pass = (mask & 4u) != 0,
            .ignition_on = (mask & 8u) != 0,      .core_mode = (uint8_t)((mask >> 4) & 3u),
            .alive_counter = (uint8_t)(mask & 15u),
        };
        cl_can_frame_t f;
        cl_encode_cluster_telltales(&m, &f);
        EXPECT_EQ(f.data[0], mask);
        cl_cluster_telltales_t d;
        EXPECT_EQ(cl_decode_cluster_telltales(&f, &d), CL_DEC_OK);
        EXPECT_FALSE(cl_telltales_differ(&m, &d));
        EXPECT_EQ(d.alive_counter, m.alive_counter);
    }
}

TEST(CanCodec, TelltalesReservedRejected)
{
    cl_cluster_telltales_t m = {};
    cl_can_frame_t good, f;
    cl_cluster_telltales_t d;
    cl_encode_cluster_telltales(&m, &good);
    f = good; f.data[1] = 0x10; f.data[7] = cl_msg_crc(f.id, f.data);
    EXPECT_EQ(cl_decode_cluster_telltales(&f, &d), CL_DEC_BAD_VALUE);
    f = good; f.data[2] = 4; f.data[7] = cl_msg_crc(f.id, f.data);
    EXPECT_EQ(cl_decode_cluster_telltales(&f, &d), CL_DEC_BAD_VALUE);
    f = good; f.data[4] = 1; f.data[7] = cl_msg_crc(f.id, f.data);
    EXPECT_EQ(cl_decode_cluster_telltales(&f, &d), CL_DEC_BAD_VALUE);
}

TEST(CanCodec, TelltalesDifferIgnoresCounter)
{
    cl_cluster_telltales_t a = {}, b = {};
    b.alive_counter = 9;
    EXPECT_FALSE(cl_telltales_differ(&a, &b));
    b.turn_left_lamp = true;
    EXPECT_TRUE(cl_telltales_differ(&a, &b));
}

TEST(CanCodec, CounterDelta)
{
    EXPECT_EQ(cl_counter_delta(14, 15), 1);
    EXPECT_EQ(cl_counter_delta(15, 0), 1);
    EXPECT_EQ(cl_counter_delta(15, 2), 3);
    EXPECT_EQ(cl_counter_delta(3, 3), 0);
    EXPECT_EQ(cl_counter_delta(4, 3), 15);
}

TEST(CanCodec, ReferenceVector)
{
    /* Documented example in docs/can-protocol.md */
    cl_ecu_powertrain_t m = {.engine_speed_qrpm = 10000, .vehicle_speed_ckph = 8850, .coolant_raw = 130,
                             .mil_request = false, .engine_running = true, .alive_counter = 1};
    cl_can_frame_t f;
    cl_encode_ecu_powertrain(&m, &f);
    const uint8_t expect[8] = {0x10, 0x27, 0x92, 0x22, 0x82, 0x02, 0x01, 0x00};
    for (int i = 0; i < 7; i++) {
        EXPECT_EQ(f.data[i], expect[i]) << "byte " << i;
    }
    std::fprintf(stderr, "  reference ECU_POWERTRAIN 0C0#%02X%02X%02X%02X%02X%02X%02X%02X\n", f.data[0], f.data[1],
            f.data[2], f.data[3], f.data[4], f.data[5], f.data[6], f.data[7]);
    EXPECT_EQ(f.data[7], 0x67); /* independently computed (Python) */
}

