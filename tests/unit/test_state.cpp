/* State-machine regression tests (debounced inputs -> lamps/telltales) */
#include <gtest/gtest.h>

#include "cluster/cluster_state.h"
#include "cluster/input_hal.h"

#define B(id) CL_IN_BIT(CL_IN_##id)

TEST(ClusterState, InitialAllOff)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, 0, 0);
    cl_turn_lamps_t l = cl_state_turn_lamps(&s, 0);
    EXPECT_FALSE(l.turn_left);
    EXPECT_FALSE(l.turn_right);
    EXPECT_FALSE(s.high_beam);
    EXPECT_FALSE(s.low_beam);
    EXPECT_FALSE(s.hazard_active);
    EXPECT_FALSE(s.input_fault);
    EXPECT_EQ(s.turn, CL_TURN_REQ_OFF);
}

TEST(ClusterState, TurnLeftBlinksAt15Hz)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(IGNITION), 0);
    cl_state_update(&s, B(IGNITION) | B(TURN_LEFT), 1000);
    EXPECT_EQ(s.turn, CL_TURN_REQ_LEFT);
    /* lit immediately on activation */
    EXPECT_TRUE(cl_state_turn_lamps(&s, 1000).turn_left);
    EXPECT_FALSE(cl_state_turn_lamps(&s, 1000).turn_right);
    EXPECT_TRUE(cl_state_turn_lamps(&s, 1000 + CL_BLINK_ON_MS - 1).turn_left);
    EXPECT_FALSE(cl_state_turn_lamps(&s, 1000 + CL_BLINK_ON_MS).turn_left);
    EXPECT_FALSE(cl_state_turn_lamps(&s, 1000 + CL_BLINK_PERIOD_MS - 1).turn_left);
    EXPECT_TRUE(cl_state_turn_lamps(&s, 1000 + CL_BLINK_PERIOD_MS).turn_left);
    /* phase stays continuous while the stalk is held */
    cl_state_update(&s, B(IGNITION) | B(TURN_LEFT), 1500);
    EXPECT_TRUE(cl_state_turn_lamps(&s, 1000 + 3 * CL_BLINK_PERIOD_MS + 10).turn_left);
    /* release -> off */
    cl_state_update(&s, B(IGNITION), 3000);
    EXPECT_EQ(s.turn, CL_TURN_REQ_OFF);
    EXPECT_FALSE(cl_state_turn_lamps(&s, 3000).turn_left);
}

TEST(ClusterState, TurnRight)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(IGNITION) | B(TURN_RIGHT), 10);
    EXPECT_EQ(s.turn, CL_TURN_REQ_RIGHT);
    cl_turn_lamps_t l = cl_state_turn_lamps(&s, 10);
    EXPECT_TRUE(l.turn_right);
    EXPECT_FALSE(l.turn_left);
}

TEST(ClusterState, TurnNeedsIgnition)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(TURN_LEFT), 0);
    EXPECT_EQ(s.turn, CL_TURN_REQ_OFF);
    /* ignition on while stalk held -> starts */
    cl_state_update(&s, B(TURN_LEFT) | B(IGNITION), 100);
    EXPECT_EQ(s.turn, CL_TURN_REQ_LEFT);
    /* ignition off -> stops */
    cl_state_update(&s, B(TURN_LEFT), 200);
    EXPECT_EQ(s.turn, CL_TURN_REQ_OFF);
}

TEST(ClusterState, LeftAndRightIsInputFault)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(IGNITION) | B(TURN_LEFT) | B(TURN_RIGHT), 0);
    EXPECT_TRUE(s.input_fault);
    EXPECT_EQ(s.turn, CL_TURN_REQ_OFF);
    cl_state_update(&s, B(IGNITION) | B(TURN_RIGHT), 50);
    EXPECT_FALSE(s.input_fault);
    EXPECT_EQ(s.turn, CL_TURN_REQ_RIGHT);
}

TEST(ClusterState, HazardTogglesOnPressEdges)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(HAZARD_BTN), 0);
    EXPECT_TRUE(s.hazard_active);
    /* holding the button does not toggle again */
    cl_state_update(&s, B(HAZARD_BTN), 100);
    EXPECT_TRUE(s.hazard_active);
    cl_state_update(&s, 0, 200);
    EXPECT_TRUE(s.hazard_active);
    cl_state_update(&s, B(HAZARD_BTN), 300);
    EXPECT_FALSE(s.hazard_active);
    cl_state_update(&s, 0, 400);
    EXPECT_FALSE(s.hazard_active);
}

TEST(ClusterState, HazardWithoutIgnitionAndBothLamps)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(HAZARD_BTN), 0);
    EXPECT_EQ(s.turn, CL_TURN_REQ_HAZARD);
    cl_turn_lamps_t l = cl_state_turn_lamps(&s, 0);
    EXPECT_TRUE(l.turn_left);
    EXPECT_TRUE(l.turn_right);
    l = cl_state_turn_lamps(&s, CL_BLINK_ON_MS);
    EXPECT_FALSE(l.turn_left);
    EXPECT_FALSE(l.turn_right);
}

TEST(ClusterState, HazardOverridesTurnAndRestores)
{
    cl_state_t s;
    cl_state_init(&s);
    const uint32_t base = B(IGNITION) | B(TURN_LEFT);
    cl_state_update(&s, base, 0);
    EXPECT_EQ(s.turn, CL_TURN_REQ_LEFT);
    cl_state_update(&s, base | B(HAZARD_BTN), 500);
    EXPECT_EQ(s.turn, CL_TURN_REQ_HAZARD);
    EXPECT_EQ(s.blink_start_ms, 500u); /* phase restarts on change */
    cl_state_update(&s, base, 600);
    cl_state_update(&s, base | B(HAZARD_BTN), 700);
    EXPECT_FALSE(s.hazard_active);
    EXPECT_EQ(s.turn, CL_TURN_REQ_LEFT);
    EXPECT_EQ(s.blink_start_ms, 700u);
}

TEST(ClusterState, HighBeamRules)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(HIGH_BEAM) | B(IGNITION), 0);
    EXPECT_FALSE(s.high_beam); /* lights off */
    cl_state_update(&s, B(HIGH_BEAM) | B(IGNITION) | B(LIGHTS), 10);
    EXPECT_TRUE(s.high_beam);
    EXPECT_TRUE(s.low_beam);
    cl_state_update(&s, B(HIGH_BEAM) | B(LIGHTS), 20);
    EXPECT_FALSE(s.high_beam); /* ignition off */
    EXPECT_TRUE(s.low_beam);
}

TEST(ClusterState, FlashToPass)
{
    cl_state_t s;
    cl_state_init(&s);
    cl_state_update(&s, B(FLASH_PASS), 0);
    EXPECT_TRUE(s.high_beam);
    EXPECT_TRUE(s.flash_to_pass);
    cl_state_update(&s, 0, 100);
    EXPECT_FALSE(s.high_beam);
    EXPECT_FALSE(s.flash_to_pass);
}

TEST(ClusterState, BlinkPhaseSurvivesTimeWrap)
{
    cl_state_t s;
    cl_state_init(&s);
    const uint32_t t0 = 0xFFFFFF00u;
    cl_state_update(&s, B(IGNITION) | B(TURN_LEFT), t0);
    EXPECT_TRUE(cl_state_turn_lamps(&s, t0 + 100u).turn_left);           /* wraps */
    EXPECT_FALSE(cl_state_turn_lamps(&s, t0 + CL_BLINK_ON_MS + 5u).turn_left);
}

