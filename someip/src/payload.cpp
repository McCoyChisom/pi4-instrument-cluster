// payload.cpp - see payload.hpp
#include "payload.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace cluster::someip {

std::optional<KeyValues> parse_ok_reply(const std::string& reply)
{
    if (reply.rfind("OK", 0) != 0 || (reply.size() > 2 && reply[2] != ' ')) {
        return std::nullopt;
    }
    KeyValues kv;
    std::istringstream in(reply.substr(2));
    std::string tok;
    while (in >> tok) {
        const auto eq = tok.find('=');
        if (eq == std::string::npos || eq == 0) {
            return std::nullopt;
        }
        kv[tok.substr(0, eq)] = tok.substr(eq + 1);
    }
    return kv;
}

std::string error_code(const std::string& reply)
{
    if (reply.rfind("ERR ", 0) != 0) {
        return {};
    }
    const auto rest = reply.substr(4);
    return rest.substr(0, rest.find(' '));
}

namespace {

std::optional<unsigned long> num(const KeyValues& kv, const char* key, unsigned long max)
{
    const auto it = kv.find(key);
    if (it == kv.end() || it->second.empty()) {
        return std::nullopt;
    }
    char* end = nullptr;
    errno = 0;
    const unsigned long v = std::strtoul(it->second.c_str(), &end, 10);
    if (errno != 0 || *end != '\0' || v > max || it->second[0] == '-') {
        return std::nullopt;
    }
    return v;
}

std::optional<bool> flag(const KeyValues& kv, const char* key)
{
    const auto v = num(kv, key, 1);
    if (!v) {
        return std::nullopt;
    }
    return *v == 1;
}

}  // namespace

void put_u16(Bytes& b, std::uint16_t v)
{
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v & 0xFF));
}

void put_u32(Bytes& b, std::uint32_t v)
{
    put_u16(b, static_cast<std::uint16_t>(v >> 16));
    put_u16(b, static_cast<std::uint16_t>(v & 0xFFFF));
}

std::uint16_t get_u16(const Bytes& b, std::size_t at)
{
    return static_cast<std::uint16_t>((b.at(at) << 8) | b.at(at + 1));
}

std::uint32_t get_u32(const Bytes& b, std::size_t at)
{
    return (static_cast<std::uint32_t>(get_u16(b, at)) << 16) | get_u16(b, at + 2);
}

bool Status::same_state(const Status& o) const
{
    return mode == o.mode && ecu == o.ecu && link_up == o.link_up && ignition == o.ignition &&
           hazard == o.hazard && high_beam == o.high_beam && low_beam == o.low_beam && mil == o.mil &&
           ecu_fault == o.ecu_fault && input_fault == o.input_fault && turn == o.turn;
}

std::optional<Status> status_from_reply(const KeyValues& kv)
{
    Status s;
    const auto m = kv.find("mode");
    const auto e = kv.find("ecu");
    const auto l = kv.find("link");
    if (m == kv.end() || e == kv.end() || l == kv.end()) {
        return std::nullopt;
    }
    if (m->second == "INIT") s.mode = Mode::Init;
    else if (m->second == "RUN") s.mode = Mode::Run;
    else if (m->second == "DEGRADED") s.mode = Mode::Degraded;
    else if (m->second == "FAULT") s.mode = Mode::Fault;
    else return std::nullopt;
    if (e->second == "waiting") s.ecu = EcuState::Waiting;
    else if (e->second == "valid") s.ecu = EcuState::Valid;
    else if (e->second == "timeout") s.ecu = EcuState::Timeout;
    else return std::nullopt;
    if (l->second != "up" && l->second != "down") return std::nullopt;
    s.link_up = l->second == "up";

    const auto ign = flag(kv, "ignition"), haz = flag(kv, "hazard"), hb = flag(kv, "high_beam"),
               lb = flag(kv, "low_beam"), mil = flag(kv, "mil"), ef = flag(kv, "ecu_fault"),
               inf = flag(kv, "input_fault");
    const auto turn = num(kv, "turn", 3), spd = num(kv, "speed_ckph", 0xFFFF), rpm = num(kv, "rpm", 0xFFFF),
               up = num(kv, "uptime_ms", 0xFFFFFFFFul);
    if (!ign || !haz || !hb || !lb || !mil || !ef || !inf || !turn || !spd || !rpm || !up) {
        return std::nullopt;
    }
    s.ignition = *ign;
    s.hazard = *haz;
    s.high_beam = *hb;
    s.low_beam = *lb;
    s.mil = *mil;
    s.ecu_fault = *ef;
    s.input_fault = *inf;
    s.turn = static_cast<std::uint8_t>(*turn);
    s.speed_ckph = static_cast<std::uint16_t>(*spd);
    s.rpm = static_cast<std::uint16_t>(*rpm);
    s.uptime_ms = static_cast<std::uint32_t>(*up);
    return s;
}

Bytes encode_status(const Status& s)
{
    Bytes b;
    b.reserve(kStatusSize);
    b.push_back(static_cast<std::uint8_t>(s.mode));
    b.push_back(static_cast<std::uint8_t>(s.ecu));
    b.push_back(s.link_up ? 1 : 0);
    b.push_back(static_cast<std::uint8_t>((s.ignition ? 0x01 : 0) | (s.hazard ? 0x02 : 0) | (s.high_beam ? 0x04 : 0) |
                                          (s.low_beam ? 0x08 : 0) | (s.mil ? 0x10 : 0) | (s.ecu_fault ? 0x20 : 0) |
                                          (s.input_fault ? 0x40 : 0)));
    b.push_back(s.turn);
    b.push_back(0);  // reserved
    put_u16(b, s.speed_ckph);
    put_u16(b, s.rpm);
    put_u32(b, s.uptime_ms);
    return b;
}

std::optional<Status> decode_status(const Bytes& b)
{
    if (b.size() != kStatusSize || b[0] > 3 || b[1] > 2 || b[2] > 1 || (b[3] & 0x80) || b[4] > 3 || b[5] != 0) {
        return std::nullopt;
    }
    Status s;
    s.mode = static_cast<Mode>(b[0]);
    s.ecu = static_cast<EcuState>(b[1]);
    s.link_up = b[2] == 1;
    s.ignition = b[3] & 0x01;
    s.hazard = b[3] & 0x02;
    s.high_beam = b[3] & 0x04;
    s.low_beam = b[3] & 0x08;
    s.mil = b[3] & 0x10;
    s.ecu_fault = b[3] & 0x20;
    s.input_fault = b[3] & 0x40;
    s.turn = b[4];
    s.speed_ckph = get_u16(b, 6);
    s.rpm = get_u16(b, 8);
    s.uptime_ms = get_u32(b, 10);
    return s;
}

std::string status_to_text(const Status& s)
{
    static const char* const modes[] = {"INIT", "RUN", "DEGRADED", "FAULT"};
    static const char* const ecus[] = {"waiting", "valid", "timeout"};
    std::ostringstream o;
    o << "mode=" << modes[static_cast<int>(s.mode)] << " ecu=" << ecus[static_cast<int>(s.ecu)]
      << " link=" << (s.link_up ? "up" : "down") << " ignition=" << s.ignition << " turn=" << int(s.turn)
      << " hazard=" << s.hazard << " high_beam=" << s.high_beam << " low_beam=" << s.low_beam << " mil=" << s.mil
      << " ecu_fault=" << s.ecu_fault << " input_fault=" << s.input_fault << " speed_ckph=" << s.speed_ckph
      << " rpm=" << s.rpm << " uptime_ms=" << s.uptime_ms;
    return o.str();
}

const char* const kCounterNames[kCountersCount] = {
    "rx_ok",          "bad_dlc",           "bad_crc", "bad_value", "repeated",
    "sequence_errors", "lost_frames",      "timeouts", "input_read_errors", "foreign_frames",
    "tx_ok",          "tx_dropped",        "tx_failed", "link_losses", "reopen_ok",
};

std::optional<Bytes> counters_from_reply(const KeyValues& kv)
{
    Bytes b;
    b.reserve(kCountersCount * 4);
    for (const char* name : kCounterNames) {
        const auto v = num(kv, name, 0xFFFFFFFFul);
        if (!v) {
            return std::nullopt;
        }
        put_u32(b, static_cast<std::uint32_t>(*v));
    }
    return b;
}

std::optional<Config> config_from_reply(const KeyValues& kv)
{
    const auto d = num(kv, "debounce_ms", 0xFFFF), i = num(kv, "ignition_debounce_ms", 0xFFFF),
               l = num(kv, "log_level", 7);
    if (!d || !i || !l) {
        return std::nullopt;
    }
    return Config{static_cast<std::uint16_t>(*d), static_cast<std::uint16_t>(*i), static_cast<std::uint8_t>(*l)};
}

Bytes encode_config(const Config& c)
{
    Bytes b;
    put_u16(b, c.debounce_ms);
    put_u16(b, c.ignition_debounce_ms);
    b.push_back(c.log_level);
    return b;
}

std::optional<Config> decode_config(const Bytes& b)
{
    if (b.size() != kConfigSize) {
        return std::nullopt;
    }
    return Config{get_u16(b, 0), get_u16(b, 2), b[4]};
}

std::optional<std::string> set_request_from_payload(const Bytes& b, bool* bad_key)
{
    if (bad_key != nullptr) {
        *bad_key = false;
    }
    if (b.size() != 3) {
        return std::nullopt;
    }
    const std::uint16_t v = get_u16(b, 1);
    const char* key = nullptr;
    switch (b[0]) {
    case 1: key = "debounce_ms"; break;
    case 2: key = "ignition_debounce_ms"; break;
    case 3: key = "log_level"; break;
    default:
        if (bad_key != nullptr) {
            *bad_key = true;
        }
        return std::nullopt;
    }
    return std::string("SET ") + key + "=" + std::to_string(v);
}

Bytes encode_set_request(std::uint8_t key, std::uint16_t value)
{
    Bytes b{key};
    put_u16(b, value);
    return b;
}

std::optional<Bytes> version_from_reply(const KeyValues& kv)
{
    const auto it = kv.find("version");
    const auto proto = num(kv, "diag_protocol", 255);
    if (it == kv.end() || !proto) {
        return std::nullopt;
    }
    unsigned a = 0, b = 0, c = 0;
    char tail = 0;
    if (std::sscanf(it->second.c_str(), "%u.%u.%u%c", &a, &b, &c, &tail) != 3 || a > 255 || b > 255 || c > 255) {
        return std::nullopt;
    }
    return Bytes{static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(c),
                 static_cast<std::uint8_t>(*proto)};
}

}  // namespace cluster::someip
