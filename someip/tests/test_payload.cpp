// Unit tests for SOME/IP payload layouts and core-reply conversion (no vsomeip).
#include <cstdio>
#include <cstdlib>
#include <string>

#include "payload.hpp"

using namespace cluster::someip;

static int g_fail = 0, g_run = 0;
#define CHECK(c)                                                                \
    do {                                                                        \
        ++g_run;                                                                \
        if (!(c)) {                                                             \
            std::fprintf(stderr, "  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++g_fail;                                                           \
        }                                                                       \
    } while (0)

static const char* kStatusReply =
    "OK mode=RUN ecu=valid link=up ignition=1 turn=1 hazard=0 high_beam=1 low_beam=1 mil=0 ecu_fault=0 "
    "input_fault=0 speed_ckph=8850 rpm=2500 uptime_ms=123456";

static void test_parse_ok_reply()
{
    const auto kv = parse_ok_reply("OK a=1 b=xyz");
    CHECK(kv && kv->at("a") == "1" && kv->at("b") == "xyz");
    CHECK(parse_ok_reply("OK") && parse_ok_reply("OK")->empty());
    CHECK(!parse_ok_reply("ERR bad_value x"));
    CHECK(!parse_ok_reply("OKAY a=1"));
    CHECK(!parse_ok_reply("OK novalue"));
    CHECK(!parse_ok_reply("OK =1"));
    CHECK(error_code("ERR bad_key unknown key") == "bad_key");
    CHECK(error_code("OK").empty());
}

static void test_status_roundtrip_and_layout()
{
    const auto st = status_from_reply(*parse_ok_reply(kStatusReply));
    CHECK(st.has_value());
    const Bytes b = encode_status(*st);
    CHECK(b.size() == kStatusSize);
    // mode RUN, ecu valid, link up, flags ignition|high_beam|low_beam, turn left
    CHECK(b[0] == 1 && b[1] == 1 && b[2] == 1 && b[3] == 0x0D && b[4] == 1 && b[5] == 0);
    CHECK(b[6] == 0x22 && b[7] == 0x92);  // 8850 big-endian
    CHECK(b[8] == 0x09 && b[9] == 0xC4);  // 2500
    CHECK(b[10] == 0x00 && b[11] == 0x01 && b[12] == 0xE2 && b[13] == 0x40);  // 123456
    const auto d = decode_status(b);
    CHECK(d && d->same_state(*st) && d->speed_ckph == 8850 && d->rpm == 2500 && d->uptime_ms == 123456);
    CHECK(status_to_text(*d) ==
          "mode=RUN ecu=valid link=up ignition=1 turn=1 hazard=0 high_beam=1 low_beam=1 mil=0 ecu_fault=0 "
          "input_fault=0 speed_ckph=8850 rpm=2500 uptime_ms=123456");
}

static void test_status_rejects_bad_input()
{
    auto kv = *parse_ok_reply(kStatusReply);
    auto k2 = kv;
    k2["mode"] = "SLEEP";
    CHECK(!status_from_reply(k2));
    k2 = kv;
    k2.erase("rpm");
    CHECK(!status_from_reply(k2));
    k2 = kv;
    k2["turn"] = "4";
    CHECK(!status_from_reply(k2));
    k2 = kv;
    k2["hazard"] = "2";
    CHECK(!status_from_reply(k2));
    k2 = kv;
    k2["speed_ckph"] = "-1";
    CHECK(!status_from_reply(k2));
    k2 = kv;
    k2["speed_ckph"] = "70000";
    CHECK(!status_from_reply(k2));

    Bytes b = encode_status(*status_from_reply(kv));
    CHECK(!decode_status(Bytes(b.begin(), b.end() - 1)));
    Bytes c = b;
    c[0] = 4;
    CHECK(!decode_status(c));
    c = b;
    c[3] |= 0x80;
    CHECK(!decode_status(c));
    c = b;
    c[5] = 1;
    CHECK(!decode_status(c));
}

static void test_same_state_ignores_analog_values()
{
    auto a = *status_from_reply(*parse_ok_reply(kStatusReply));
    auto b = a;
    b.speed_ckph = 1;
    b.rpm = 2;
    b.uptime_ms = 3;
    CHECK(a.same_state(b));
    b.hazard = true;
    CHECK(!a.same_state(b));
}

static void test_counters()
{
    std::string r = "OK";
    for (std::size_t i = 0; i < kCountersCount; ++i) {
        r += " " + std::string(kCounterNames[i]) + "=" + std::to_string(i * 1000 + 1);
    }
    const auto b = counters_from_reply(*parse_ok_reply(r));
    CHECK(b && b->size() == kCountersCount * 4);
    CHECK(get_u32(*b, 0) == 1 && get_u32(*b, 14 * 4) == 14001);
    // core without a link reports no tx_* counters -> conversion fails
    CHECK(!counters_from_reply(*parse_ok_reply("OK rx_ok=1")));
}

static void test_config_and_set()
{
    const auto c = config_from_reply(*parse_ok_reply("OK debounce_ms=20 ignition_debounce_ms=50 log_level=6"));
    CHECK(c && c->debounce_ms == 20 && c->ignition_debounce_ms == 50 && c->log_level == 6);
    const Bytes b = encode_config(*c);
    CHECK(b == (Bytes{0x00, 0x14, 0x00, 0x32, 0x06}));
    const auto d = decode_config(b);
    CHECK(d && d->debounce_ms == 20 && d->log_level == 6);
    CHECK(!decode_config(Bytes{1, 2}));

    bool bad_key = true;
    auto r = set_request_from_payload(encode_set_request(1, 30), &bad_key);
    CHECK(r && *r == "SET debounce_ms=30" && !bad_key);
    r = set_request_from_payload(encode_set_request(2, 100), &bad_key);
    CHECK(r && *r == "SET ignition_debounce_ms=100");
    r = set_request_from_payload(encode_set_request(3, 7), &bad_key);
    CHECK(r && *r == "SET log_level=7");
    r = set_request_from_payload(encode_set_request(9, 1), &bad_key);
    CHECK(!r && bad_key);
    r = set_request_from_payload(Bytes{1, 0}, &bad_key);
    CHECK(!r && !bad_key);
    r = set_request_from_payload(Bytes{}, &bad_key);
    CHECK(!r && !bad_key);
    CHECK(encode_set_request(1, 0x1234) == (Bytes{1, 0x12, 0x34}));
}

static void test_version()
{
    const auto v = version_from_reply(*parse_ok_reply("OK version=0.2.0 diag_protocol=1 can_protocol=0.1"));
    CHECK(v && *v == (Bytes{0, 2, 0, 1}));
    CHECK(!version_from_reply(*parse_ok_reply("OK version=0.2 diag_protocol=1")));
    CHECK(!version_from_reply(*parse_ok_reply("OK version=1.2.3x diag_protocol=1")));
}

int main()
{
    test_parse_ok_reply();
    test_status_roundtrip_and_layout();
    test_status_rejects_bad_input();
    test_same_state_ignores_analog_values();
    test_counters();
    test_config_and_set();
    test_version();
    std::fprintf(stderr, "%d/%d checks passed\n", g_run - g_fail, g_run);
    return g_fail == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
