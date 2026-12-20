// cluster-someip-client - test/bench client for the ClusterDiagnostics service.
//
//   VSOMEIP_CONFIGURATION=... cluster-someip-client [--timeout-ms N] COMMAND
//   COMMAND: version | status | counters | reset | get-config
//          | set (debounce_ms|ignition_debounce_ms|log_level) VALUE
//          | set-raw HEXBYTES          (sends an arbitrary SetConfig payload)
//          | subscribe DURATION_MS     (prints StatusChanged events)
//
// Output: one "key=value" line per response/event. Exit 0 on E_OK, 1 on a
// SOME/IP error return code, 2 on usage error or timeout.
#include <vsomeip/vsomeip.hpp>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

#include "payload.hpp"
#include "service_ids.hpp"

using namespace cluster::someip;

namespace {

const char* rc_name(vsomeip::return_code_e rc)
{
    switch (rc) {
    case vsomeip::return_code_e::E_OK: return "E_OK";
    case vsomeip::return_code_e::E_NOT_OK: return "E_NOT_OK";
    case vsomeip::return_code_e::E_UNKNOWN_SERVICE: return "E_UNKNOWN_SERVICE";
    case vsomeip::return_code_e::E_UNKNOWN_METHOD: return "E_UNKNOWN_METHOD";
    case vsomeip::return_code_e::E_NOT_READY: return "E_NOT_READY";
    case vsomeip::return_code_e::E_NOT_REACHABLE: return "E_NOT_REACHABLE";
    case vsomeip::return_code_e::E_TIMEOUT: return "E_TIMEOUT";
    case vsomeip::return_code_e::E_MALFORMED_MESSAGE: return "E_MALFORMED_MESSAGE";
    default: return "E_OTHER";
    }
}

std::string decode(std::uint16_t method, const Bytes& b)
{
    std::ostringstream o;
    switch (method) {
    case kMethodGetVersion:
        if (b.size() == 4) {
            o << "version=" << int(b[0]) << "." << int(b[1]) << "." << int(b[2]) << " diag_protocol=" << int(b[3]);
        }
        break;
    case kMethodGetStatus:
    case kEventStatusChanged:
        if (const auto s = decode_status(b)) {
            o << status_to_text(*s);
        } else {
            o << "malformed_status";
        }
        break;
    case kMethodGetCounters:
        if (b.size() == kCountersCount * 4) {
            for (std::size_t i = 0; i < kCountersCount; ++i) {
                o << (i ? " " : "") << kCounterNames[i] << "=" << get_u32(b, i * 4);
            }
        } else {
            o << "malformed_counters";
        }
        break;
    case kMethodGetConfig:
        if (const auto c = decode_config(b)) {
            o << "debounce_ms=" << c->debounce_ms << " ignition_debounce_ms=" << c->ignition_debounce_ms
              << " log_level=" << int(c->log_level);
        }
        break;
    case kMethodSetConfig:
        if (b.size() == 1) {
            o << "result=" << (b[0] == 0 ? "ok" : b[0] == 1 ? "bad_key" : b[0] == 2 ? "bad_value" : "unknown");
        }
        break;
    default: break;
    }
    return o.str();
}

std::optional<Bytes> parse_hex(const std::string& s)
{
    if (s.size() % 2 != 0) return std::nullopt;
    Bytes b;
    for (std::size_t i = 0; i < s.size(); i += 2) {
        char* end = nullptr;
        const std::string byte = s.substr(i, 2);
        const long v = std::strtol(byte.c_str(), &end, 16);
        if (*end != '\0') return std::nullopt;
        b.push_back(static_cast<std::uint8_t>(v));
    }
    return b;
}

int usage(const char* a0)
{
    std::cerr << "usage: " << a0
              << " [--timeout-ms N] version|status|counters|reset|get-config|set KEY VALUE|set-raw HEX|subscribe MS\n";
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    int timeout_ms = 3000;
    int i = 1;
    if (i + 1 < argc && std::strcmp(argv[i], "--timeout-ms") == 0) {
        timeout_ms = std::atoi(argv[i + 1]);
        i += 2;
    }
    if (i >= argc) return usage(argv[0]);
    const std::string cmd = argv[i];

    std::uint16_t method = 0;
    Bytes payload;
    int subscribe_ms = -1;
    if (cmd == "version") method = kMethodGetVersion;
    else if (cmd == "status") method = kMethodGetStatus;
    else if (cmd == "counters") method = kMethodGetCounters;
    else if (cmd == "reset") method = kMethodResetCounters;
    else if (cmd == "get-config") method = kMethodGetConfig;
    else if (cmd == "set" && i + 2 < argc) {
        method = kMethodSetConfig;
        const std::string key = argv[i + 1];
        const long v = std::atol(argv[i + 2]);
        std::uint8_t k = 0;
        if (key == "debounce_ms") k = 1;
        else if (key == "ignition_debounce_ms") k = 2;
        else if (key == "log_level") k = 3;
        else k = 0xEE;  // deliberately unknown; lets tests exercise bad_key
        payload = encode_set_request(k, static_cast<std::uint16_t>(v));
    } else if (cmd == "set-raw" && i + 1 < argc) {
        method = kMethodSetConfig;
        const auto b = parse_hex(argv[i + 1]);
        if (!b) return usage(argv[0]);
        payload = *b;
    } else if (cmd == "subscribe" && i + 1 < argc) {
        subscribe_ms = std::atoi(argv[i + 1]);
    } else {
        return usage(argv[0]);
    }

    auto app = vsomeip::runtime::get()->create_application("cluster-someip-client");
    if (!app->init()) {
        std::cerr << "vsomeip init failed (check VSOMEIP_CONFIGURATION)\n";
        return 2;
    }
    std::mutex m;
    std::condition_variable cv;
    bool available = false, done = false;
    int exit_code = 2;

    app->register_availability_handler(kServiceId, kInstanceId,
                                       [&](vsomeip::service_t, vsomeip::instance_t, bool is_avail) {
                                           std::lock_guard<std::mutex> l(m);
                                           available = is_avail;
                                           cv.notify_all();
                                       });
    app->register_message_handler(
        kServiceId, kInstanceId, vsomeip::ANY_METHOD, [&](const std::shared_ptr<vsomeip::message>& msg) {
            const auto pl = msg->get_payload();
            const Bytes b(pl->get_data(), pl->get_data() + pl->get_length());
            if (msg->get_message_type() == vsomeip::message_type_e::MT_NOTIFICATION) {
                std::cout << "event=StatusChanged " << decode(msg->get_method(), b) << std::endl;
                return;
            }
            std::lock_guard<std::mutex> l(m);
            const auto rc = msg->get_return_code();
            std::cout << "return_code=" << rc_name(rc);
            if (rc == vsomeip::return_code_e::E_OK) {
                const auto text = decode(msg->get_method(), b);
                if (!text.empty()) std::cout << " " << text;
            }
            std::cout << std::endl;
            exit_code = rc == vsomeip::return_code_e::E_OK ? 0 : 1;
            done = true;
            cv.notify_all();
        });

    std::thread worker([&] {
        std::unique_lock<std::mutex> l(m);
        if (!cv.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return available; })) {
            std::cerr << "service 0x6100/0x0001 not available within " << timeout_ms << " ms\n";
            l.unlock();
            app->stop();
            return;
        }
        if (subscribe_ms >= 0) {
            l.unlock();
            app->request_event(kServiceId, kInstanceId, kEventStatusChanged, {kEventGroupStatus},
                               vsomeip::event_type_e::ET_EVENT);
            app->subscribe(kServiceId, kInstanceId, kEventGroupStatus, kMajorVersion);
            std::this_thread::sleep_for(std::chrono::milliseconds(subscribe_ms));
            exit_code = 0;
            app->stop();
            return;
        }
        auto req = vsomeip::runtime::get()->create_request(false);
        req->set_service(kServiceId);
        req->set_instance(kInstanceId);
        req->set_method(method);
        req->set_interface_version(kMajorVersion);
        auto pl = vsomeip::runtime::get()->create_payload();
        pl->set_data(payload);
        req->set_payload(pl);
        l.unlock();
        app->send(req);
        l.lock();
        if (!cv.wait_for(l, std::chrono::milliseconds(timeout_ms), [&] { return done; })) {
            std::cerr << "no response within " << timeout_ms << " ms\n";
            exit_code = 2;
        }
        l.unlock();
        app->stop();
    });

    app->request_service(kServiceId, kInstanceId, kMajorVersion);
    app->start();
    worker.join();
    return exit_code;
}
