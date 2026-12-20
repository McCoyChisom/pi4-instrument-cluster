/* Mock input backend tests */
#include <gtest/gtest.h>

#include <cerrno>

#include "cluster/input_hal.h"

TEST(MockInput, SetAndRead)
{
    cl_input_hal_t hal;
    cl_mock_input_t m;
    cl_mock_input_init(&hal, &m);
    uint32_t raw = 1;
    EXPECT_EQ(cl_input_read(&hal, 0, &raw), 0);
    EXPECT_EQ(raw, 0u);
    cl_mock_input_set(&m, CL_IN_LIGHTS, true);
    EXPECT_EQ(cl_input_read(&hal, 5, &raw), 0);
    EXPECT_EQ(raw, CL_IN_BIT(CL_IN_LIGHTS));
}

TEST(MockInput, Commands)
{
    cl_input_hal_t hal;
    cl_mock_input_t m;
    cl_mock_input_init(&hal, &m);
    uint32_t raw;
    EXPECT_EQ(cl_mock_input_command(&m, "turn_left=1"), 0);
    EXPECT_EQ(cl_mock_input_command(&m, "  ignition = 1 \n"), 0);
    cl_input_read(&hal, 0, &raw);
    EXPECT_EQ(raw, CL_IN_BIT(CL_IN_TURN_LEFT) | CL_IN_BIT(CL_IN_IGNITION));
    EXPECT_EQ(cl_mock_input_command(&m, "turn_left=0"), 0);
    cl_input_read(&hal, 0, &raw);
    EXPECT_EQ(raw, CL_IN_BIT(CL_IN_IGNITION));
    EXPECT_EQ(cl_mock_input_command(&m, "reset"), 0);
    cl_input_read(&hal, 0, &raw);
    EXPECT_EQ(raw, 0u);
}

TEST(MockInput, BadCommands)
{
    cl_mock_input_t m;
    cl_input_hal_t hal;
    cl_mock_input_init(&hal, &m);
    EXPECT_EQ(cl_mock_input_command(&m, "wipers=1"), -EINVAL);
    EXPECT_EQ(cl_mock_input_command(&m, "turn_left=2"), -EINVAL);
    EXPECT_EQ(cl_mock_input_command(&m, "turn_left"), -EINVAL);
    EXPECT_EQ(cl_mock_input_command(&m, "press nothing"), -EINVAL);
    EXPECT_EQ(cl_mock_input_command(&m, ""), -EINVAL);
    EXPECT_EQ(cl_mock_input_command(&m, NULL), -EINVAL);
    char longline[200];
    for (int i = 0; i < 199; i++) {
        longline[i] = 'a';
    }
    longline[199] = '\0';
    EXPECT_EQ(cl_mock_input_command(&m, longline), -EINVAL);
    EXPECT_EQ(m.raw, 0u);
}

TEST(MockInput, PressIsMomentary)
{
    cl_input_hal_t hal;
    cl_mock_input_t m;
    cl_mock_input_init(&hal, &m);
    uint32_t raw;
    EXPECT_EQ(cl_mock_input_command(&m, "press hazard"), 0);
    cl_input_read(&hal, 1000, &raw);
    EXPECT_EQ(raw, CL_IN_BIT(CL_IN_HAZARD_BTN));
    cl_input_read(&hal, 1000 + CL_MOCK_PRESS_MS - 5, &raw);
    EXPECT_EQ(raw, CL_IN_BIT(CL_IN_HAZARD_BTN));
    cl_input_read(&hal, 1000 + CL_MOCK_PRESS_MS, &raw);
    EXPECT_EQ(raw, 0u);
}

TEST(MockInput, ReadFailure)
{
    cl_input_hal_t hal;
    cl_mock_input_t m;
    cl_mock_input_init(&hal, &m);
    m.fail_errno = EIO;
    uint32_t raw;
    EXPECT_EQ(cl_input_read(&hal, 0, &raw), -EIO);
}

TEST(MockInput, NamesRoundtrip)
{
    for (int i = 0; i < (int)CL_IN_COUNT; i++) {
        EXPECT_EQ(cl_input_from_name(cl_input_name((cl_input_id_t)i)), i) << cl_input_name((cl_input_id_t)i);
    }
    EXPECT_EQ(cl_input_from_name("bogus"), -1);
}

