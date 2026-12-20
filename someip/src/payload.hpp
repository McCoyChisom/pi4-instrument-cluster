// payload.hpp - SOME/IP payload layouts and conversion from the core's
// diagnostics replies. Pure C++17, no vsomeip dependency (unit-testable).
//
// SOME/IP payloads are big-endian (network byte order), unlike the CAN
// messages, which are little-endian. See docs/someip-service.md.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cluster::someip {

using Bytes = std::vector<std::uint8_t>;
using KeyValues = std::map<std::string, std::string>;

// Parses "OK k=v k=v". Returns nullopt for "ERR ..." or malformed text.
std::optional<KeyValues> parse_ok_reply(const std::string& reply);
// For "ERR <code> ...", returns <code>; otherwise empty.
std::string error_code(const std::string& reply);

enum class Mode : std::uint8_t { Init = 0, Run = 1, Degraded = 2, Fault = 3 };
enum class EcuState : std::uint8_t { Waiting = 0, Valid = 1, Timeout = 2 };

struct Status {
    Mode mode = Mode::Init;
    EcuState ecu = EcuState::Waiting;
    bool link_up = false;
    bool ignition = false;
    bool hazard = false;
    bool high_beam = false;
    bool low_beam = false;
    bool mil = false;
    bool ecu_fault = false;
    bool input_fault = false;
    std::uint8_t turn = 0;              // 0 off, 1 left, 2 right, 3 hazard
    std::uint16_t speed_ckph = 0xFFFF;  // 0.01 km/h, 0xFFFF invalid
    std::uint16_t rpm = 0xFFFF;         // 1 rpm, 0xFFFF invalid
    std::uint32_t uptime_ms = 0;

    // Equality of the discrete state only (ignores speed, rpm, uptime):
    // used to decide when StatusChanged is sent.
    bool same_state(const Status& o) const;
};

constexpr std::size_t kStatusSize = 14;
constexpr std::size_t kCountersCount = 15;
constexpr std::size_t kConfigSize = 5;

std::optional<Status> status_from_reply(const KeyValues& kv);
Bytes encode_status(const Status& s);
std::optional<Status> decode_status(const Bytes& b);
std::string status_to_text(const Status& s);

// Counter order on the wire (u32 each, big-endian).
extern const char* const kCounterNames[kCountersCount];
std::optional<Bytes> counters_from_reply(const KeyValues& kv);

struct Config {
    std::uint16_t debounce_ms = 0;
    std::uint16_t ignition_debounce_ms = 0;
    std::uint8_t log_level = 0;
};
std::optional<Config> config_from_reply(const KeyValues& kv);
Bytes encode_config(const Config& c);
std::optional<Config> decode_config(const Bytes& b);

// SetConfig request payload: u8 key, u16 value (big-endian) = 3 bytes.
// Returns the core request text ("SET debounce_ms=30") or nullopt when the
// payload is malformed (wrong length) or the key is unknown (*bad_key set).
std::optional<std::string> set_request_from_payload(const Bytes& b, bool* bad_key);
Bytes encode_set_request(std::uint8_t key, std::uint16_t value);

// Version payload: u8 major, u8 minor, u8 patch, u8 diag_protocol.
std::optional<Bytes> version_from_reply(const KeyValues& kv);

// Helpers
void put_u16(Bytes& b, std::uint16_t v);
void put_u32(Bytes& b, std::uint32_t v);
std::uint16_t get_u16(const Bytes& b, std::size_t at);
std::uint32_t get_u32(const Bytes& b, std::size_t at);

}  // namespace cluster::someip
