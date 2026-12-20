/* Debouncer regression tests */
#include <gtest/gtest.h>

#include "cluster/debounce.h"

#define L CL_IN_BIT(CL_IN_TURN_LEFT)

namespace {

uint32_t feed(cl_debouncer_t *d, uint32_t raw, int n)
{
    uint32_t s = 0;
    for (int i = 0; i < n; i++) {
        s = cl_debounce_update(d, raw);
    }
    return s;
}

} // namespace

TEST(Debounce, Defaults)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0);
    EXPECT_EQ(d.threshold[CL_IN_TURN_LEFT], CL_DEBOUNCE_DEFAULT_SAMPLES);
    EXPECT_EQ(d.threshold[CL_IN_IGNITION], CL_DEBOUNCE_IGNITION_SAMPLES);
    EXPECT_EQ(d.stable, 0u);
}

TEST(Debounce, PressAfterThreshold)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0);
    EXPECT_EQ(feed(&d, L, 3) & L, 0u);  /* 15 ms: not yet */
    EXPECT_EQ(feed(&d, L, 1) & L, L);  /* 20 ms: accepted */
}

TEST(Debounce, ReleaseAfterThreshold)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, L);
    EXPECT_EQ(feed(&d, 0, 3) & L, L);
    EXPECT_EQ(feed(&d, 0, 1) & L, 0u);
}

TEST(Debounce, GlitchRejected)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0);
    /* 3-sample spikes separated by a released sample never reach threshold */
    for (int k = 0; k < 10; k++) {
        SCOPED_TRACE(testing::Message() << "spike " << k);
        EXPECT_EQ(feed(&d, L, 3) & L, 0u);
        EXPECT_EQ(feed(&d, 0, 1) & L, 0u);
    }
}

TEST(Debounce, ContactBounceThenStable)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0);
    const uint32_t bounce[] = {L, 0, L, L, 0, L, 0, 0, L};
    for (unsigned i = 0; i < sizeof bounce / sizeof bounce[0]; i++) {
        EXPECT_EQ(cl_debounce_update(&d, bounce[i]) & L, 0u);
    }
    EXPECT_EQ(feed(&d, L, 4) & L, L);
}

TEST(Debounce, ReleaseGlitchRejected)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, L);
    EXPECT_EQ(feed(&d, 0, 2) & L, L);
    EXPECT_EQ(feed(&d, L, 1) & L, L);
    EXPECT_EQ(feed(&d, 0, 3) & L, L);
}

TEST(Debounce, ChannelsIndependent)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0);
    const uint32_t ign = CL_IN_BIT(CL_IN_IGNITION);
    uint32_t s = feed(&d, L | ign, 4);
    EXPECT_EQ(s & L, L);
    EXPECT_EQ(s & ign, 0u); /* ignition needs 10 samples */
    s = feed(&d, L | ign, 6);
    EXPECT_EQ(s & ign, ign);
}

TEST(Debounce, CustomAndZeroThreshold)
{
    uint16_t th[CL_IN_COUNT] = {};
    th[CL_IN_TURN_LEFT] = 0; /* treated as 1 */
    cl_debouncer_t d;
    cl_debounce_init(&d, th, 0);
    EXPECT_EQ(cl_debounce_update(&d, L) & L, L);
}

TEST(Debounce, IgnoresUnknownBits)
{
    cl_debouncer_t d;
    cl_debounce_init(&d, NULL, 0xFFFFFFFFu);
    EXPECT_EQ(d.stable, CL_IN_ALL_MASK);
    EXPECT_EQ(feed(&d, 0xFFFFFFFFu, 20), CL_IN_ALL_MASK);
}

