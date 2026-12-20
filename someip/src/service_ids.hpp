// service_ids.hpp - SOME/IP identifiers for the ClusterDiagnostics service.
// Authoritative description: docs/someip-service.md. Keep both in sync.
#pragma once

#include <cstdint>

namespace cluster::someip {

constexpr std::uint16_t kServiceId = 0x6100;   // ClusterDiagnostics
constexpr std::uint16_t kInstanceId = 0x0001;
constexpr std::uint8_t kMajorVersion = 1;
constexpr std::uint32_t kMinorVersion = 0;

// Methods (request/response)
constexpr std::uint16_t kMethodGetVersion = 0x0001;
constexpr std::uint16_t kMethodGetStatus = 0x0002;
constexpr std::uint16_t kMethodGetCounters = 0x0003;
constexpr std::uint16_t kMethodResetCounters = 0x0004;
constexpr std::uint16_t kMethodGetConfig = 0x0010;
constexpr std::uint16_t kMethodSetConfig = 0x0011;

// Events
constexpr std::uint16_t kEventGroupStatus = 0x0001;
constexpr std::uint16_t kEventStatusChanged = 0x8001;

// Timing
constexpr int kCorePollMs = 100;       // service polls the core this often
constexpr int kStatusCycleMs = 1000;   // StatusChanged also sent cyclically
constexpr int kCoreRequestTimeoutMs = 500;

// SetConfig keys
enum class ConfigKey : std::uint8_t { DebounceMs = 1, IgnitionDebounceMs = 2, LogLevel = 3 };
// SetConfig result codes (application level, in the response payload)
enum class SetResult : std::uint8_t { Ok = 0, BadKey = 1, BadValue = 2 };

}  // namespace cluster::someip
