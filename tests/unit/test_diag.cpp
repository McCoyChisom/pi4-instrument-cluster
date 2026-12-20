/* Diagnostics request handler tests */
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstring>
#include <string>

#include "cluster/diag.h"
#include "cluster/input_hal.h"
#include "mock_transport.h"

using ::testing::HasSubstr;
using ::testing::Not;
using ::testing::StartsWith;

namespace {

int cfg_calls;
void on_cfg(const cl_core_config_t *c, void *u)
{
    (void)c;
    (void)u;
    cfg_calls++;
}

/* A core at t=0 with a diagnostics handler and no CAN link attached. */
class DiagTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        cl_core_init(&core, 0);
        cl_diag_init(&d, &core, nullptr);
    }

    /* Sends one request and returns the response text. */
    std::string req(const char *r, uint32_t now)
    {
        cl_diag_handle(&d, r, std::strlen(r), now, resp, sizeof resp);
        return resp;
    }

    cl_core_t core;
    cl_diag_t d;
    char resp[CL_DIAG_MAX_RESPONSE];
};

const char *const kDefaultConfig = "OK debounce_ms=20 ignition_debounce_ms=50 log_level=6";

} // namespace

TEST_F(DiagTest, Version)
{
    const std::string r = req("VERSION", 0);
    EXPECT_THAT(r, StartsWith("OK version=" CL_VERSION_STRING));
    EXPECT_THAT(r, HasSubstr("diag_protocol=1"));
}

TEST_F(DiagTest, StatusReflectsCore)
{
    cl_can_transport_t t;
    mock_transport_t m;
    mock_transport_init(&t, &m);
    cl_link_t link;
    cl_link_init(&link, &t, true, 0);
    cl_diag_init(&d, &core, &link);

    std::string r = req("STATUS", 10);
    EXPECT_THAT(r, StartsWith("OK mode=INIT "));
    EXPECT_THAT(r, HasSubstr("ecu=waiting"));
    EXPECT_THAT(r, HasSubstr("link=up"));
    EXPECT_THAT(r, HasSubstr("speed_ckph=65535"));

    /* hazard pressed, ignition on */
    for (uint32_t ms = 5; ms <= 100; ms += 5) {
        cl_core_on_input_sample(&core, 0, CL_IN_BIT(CL_IN_HAZARD_BTN) | CL_IN_BIT(CL_IN_IGNITION), ms);
    }
    for (uint32_t ms = 105; ms <= 700; ms += 5) {
        cl_core_on_input_sample(&core, 0, CL_IN_BIT(CL_IN_IGNITION), ms);
    }
    link.state = CL_LINK_DOWN;
    r = req("STATUS\n", 700);
    EXPECT_THAT(r, Not(HasSubstr("mode=FAULT"))); /* link_fault is set by the app, not here */
    EXPECT_THAT(r, HasSubstr("link=down"));
    EXPECT_THAT(r, HasSubstr("hazard=1"));
    EXPECT_THAT(r, HasSubstr("turn=3"));
    EXPECT_THAT(r, HasSubstr("ignition=1"));
    EXPECT_THAT(r, HasSubstr("ecu=timeout"));
    EXPECT_THAT(r, HasSubstr("uptime_ms=700"));
}

TEST_F(DiagTest, CountersAndReset)
{
    cl_can_frame_t f = {.id = CL_CAN_ID_ECU_POWERTRAIN, .dlc = 2, .data = {}};
    cl_core_on_rx(&core, &f, 1);
    cl_core_on_rx(&core, &f, 2);
    const std::string r = req("COUNTERS", 3);
    EXPECT_THAT(r, HasSubstr("bad_dlc=2"));
    EXPECT_THAT(r, Not(HasSubstr("tx_ok"))); /* no link attached */
    EXPECT_EQ(req("RESET_COUNTERS", 4), "OK");
    EXPECT_THAT(req("COUNTERS", 5), HasSubstr("bad_dlc=0"));
}

TEST_F(DiagTest, GetSetConfig)
{
    d.on_config = on_cfg;
    cfg_calls = 0;
    EXPECT_EQ(req("GET_CONFIG", 0), kDefaultConfig);
    EXPECT_EQ(req("SET debounce_ms=40", 0), "OK");
    EXPECT_EQ(core.deb.threshold[CL_IN_TURN_LEFT], 8);
    EXPECT_EQ(core.deb.threshold[CL_IN_IGNITION], 10);
    EXPECT_EQ(req("SET ignition_debounce_ms=100", 0), "OK");
    EXPECT_EQ(core.deb.threshold[CL_IN_IGNITION], 20);
    EXPECT_EQ(req("SET log_level=7", 0), "OK");
    EXPECT_EQ(cfg_calls, 3);
    EXPECT_EQ(req("GET_CONFIG", 0), "OK debounce_ms=40 ignition_debounce_ms=100 log_level=7");
}

TEST_F(DiagTest, SetRejectsBadValues)
{
    const char *bad[] = {"SET debounce_ms=0", "SET debounce_ms=201", "SET debounce_ms=22", "SET debounce_ms=",
                         "SET debounce_ms=abc", "SET debounce_ms=-5", "SET log_level=5", "SET log_level=8",
                         "SET ignition_debounce_ms=505"};
    for (const char *b : bad) {
        EXPECT_THAT(req(b, 0), StartsWith("ERR bad_value")) << "request: " << b;
    }
    EXPECT_THAT(req("SET wipers=1", 0), StartsWith("ERR bad_key"));
    EXPECT_THAT(req("SET debounce_ms", 0), StartsWith("ERR bad_key"));
    /* nothing changed */
    EXPECT_EQ(req("GET_CONFIG", 0), kDefaultConfig);
    EXPECT_EQ(core.deb.threshold[CL_IN_TURN_LEFT], 4);
}

TEST_F(DiagTest, UnknownAndTooLong)
{
    EXPECT_EQ(req("status", 0), "ERR unknown_request");
    EXPECT_EQ(req("", 0), "ERR unknown_request");
    char big[300];
    std::memset(big, 'A', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    EXPECT_THAT(req(big, 0), StartsWith("ERR too_long"));
    /* binary junk with embedded NUL */
    const char junk[] = {'S', 'T', 0, 'X'};
    cl_diag_handle(&d, junk, sizeof junk, 0, resp, sizeof resp);
    EXPECT_STREQ(resp, "ERR unknown_request");
}

TEST_F(DiagTest, SmallResponseBufferTruncatesSafely)
{
    char small[16];
    const size_t n = cl_diag_handle(&d, "STATUS", 6, 0, small, sizeof small);
    EXPECT_LT(n, sizeof small);
    EXPECT_EQ(std::strlen(small), n);
    EXPECT_EQ(cl_diag_handle(&d, "STATUS", 6, 0, small, 0), 0u);
}
