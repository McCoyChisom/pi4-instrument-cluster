// cluster-someip - SOME/IP ClusterDiagnostics service (vsomeip).
//
// Offers service 0x6100/0x0001 (docs/someip-service.md) and forwards each
// method call to cluster-core over its local diagnostics socket. Polls the
// core's STATUS every 100 ms and publishes StatusChanged (0x8001) on change
// and every 1 s. This process never touches CAN; cluster data stays on the
// SocketCAN path.
//
//   VSOMEIP_CONFIGURATION=/etc/cluster/vsomeip-cluster.json
//   cluster-someip [--core-socket /run/cluster/core.sock]
#include <vsomeip/vsomeip.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>

#include "core_client.hpp"
#include "payload.hpp"
#include "service_ids.hpp"

using namespace cluster::someip;

namespace {

std::atomic<bool> g_stop{false};
void on_signal(int) { g_stop = true; }

class Service {
public:
    explicit Service(const std::string& core_socket)
        : core_(core_socket, kCoreRequestTimeoutMs), app_(vsomeip::runtime::get()->create_application("cluster-someip"))
    {
    }

    bool init()
    {
        if (!app_->init()) {
            std::cerr << "<3>cluster-someip: vsomeip init failed (check VSOMEIP_CONFIGURATION)\n";
            return false;
        }
        app_->register_state_handler([this](vsomeip::state_type_e s) {
            if (s == vsomeip::state_type_e::ST_REGISTERED) {
                app_->offer_event(kServiceId, kInstanceId, kEventStatusChanged, {kEventGroupStatus},
                                  vsomeip::event_type_e::ET_EVENT, std::chrono::milliseconds::zero(), false, true,
                                  nullptr, vsomeip::reliability_type_e::RT_UNRELIABLE);
                app_->offer_service(kServiceId, kInstanceId, kMajorVersion, kMinorVersion);
                std::cerr << "<6>cluster-someip: offering service 0x" << std::hex << kServiceId << "/0x" << kInstanceId
                          << std::dec << "\n";
            }
        });
        auto reg = [this](std::uint16_t method, auto fn) {
            app_->register_message_handler(kServiceId, kInstanceId, method,
                                           [this, fn](const std::shared_ptr<vsomeip::message>& req) { fn(req); });
        };
        reg(kMethodGetVersion, [this](const auto& r) { simple(r, "VERSION", version_from_reply); });
        reg(kMethodGetStatus, [this](const auto& r) {
            simple(r, "STATUS", [](const KeyValues& kv) -> std::optional<Bytes> {
                const auto s = status_from_reply(kv);
                return s ? std::optional<Bytes>(encode_status(*s)) : std::nullopt;
            });
        });
        reg(kMethodGetCounters, [this](const auto& r) { simple(r, "COUNTERS", counters_from_reply); });
        reg(kMethodResetCounters,
            [this](const auto& r) { simple(r, "RESET_COUNTERS", [](const KeyValues&) { return std::optional<Bytes>(Bytes{}); }); });
        reg(kMethodGetConfig, [this](const auto& r) {
            simple(r, "GET_CONFIG", [](const KeyValues& kv) -> std::optional<Bytes> {
                const auto c = config_from_reply(kv);
                return c ? std::optional<Bytes>(encode_config(*c)) : std::nullopt;
            });
        });
        reg(kMethodSetConfig, [this](const auto& r) { set_config(r); });
        return true;
    }

    void run()
    {
        std::thread poller([this] { poll_loop(); });
        app_->start();  // blocks until stop()
        g_stop = true;
        poller.join();
    }

    void stop()
    {
        app_->stop_offer_service(kServiceId, kInstanceId, kMajorVersion, kMinorVersion);
        app_->clear_all_handler();
        app_->stop();
    }

private:
    static Bytes payload_bytes(const std::shared_ptr<vsomeip::message>& m)
    {
        const auto p = m->get_payload();
        return Bytes(p->get_data(), p->get_data() + p->get_length());
    }

    void reply(const std::shared_ptr<vsomeip::message>& req, vsomeip::return_code_e rc, const Bytes& data = {})
    {
        auto resp = vsomeip::runtime::get()->create_response(req);
        if (rc != vsomeip::return_code_e::E_OK) {
            resp->set_message_type(vsomeip::message_type_e::MT_ERROR);
        }
        resp->set_return_code(rc);
        auto pl = vsomeip::runtime::get()->create_payload();
        pl->set_data(data);
        resp->set_payload(pl);
        app_->send(resp);
    }

    template <typename Conv>
    void simple(const std::shared_ptr<vsomeip::message>& req, const char* core_req, Conv conv)
    {
        if (!payload_bytes(req).empty()) {
            reply(req, vsomeip::return_code_e::E_MALFORMED_MESSAGE);
            return;
        }
        const auto text = core_.request(core_req);
        if (!text) {
            reply(req, vsomeip::return_code_e::E_NOT_REACHABLE);
            return;
        }
        const auto kv = parse_ok_reply(*text);
        const auto data = kv ? conv(*kv) : std::nullopt;
        if (!data) {
            std::cerr << "<4>cluster-someip: unexpected core reply to " << core_req << ": " << *text << "\n";
            reply(req, vsomeip::return_code_e::E_NOT_OK);
            return;
        }
        reply(req, vsomeip::return_code_e::E_OK, *data);
    }

    void set_config(const std::shared_ptr<vsomeip::message>& req)
    {
        bool bad_key = false;
        const auto core_req = set_request_from_payload(payload_bytes(req), &bad_key);
        if (!core_req) {
            if (bad_key) {
                reply(req, vsomeip::return_code_e::E_OK, Bytes{static_cast<std::uint8_t>(SetResult::BadKey)});
            } else {
                reply(req, vsomeip::return_code_e::E_MALFORMED_MESSAGE);
            }
            return;
        }
        const auto text = core_.request(*core_req);
        if (!text) {
            reply(req, vsomeip::return_code_e::E_NOT_REACHABLE);
            return;
        }
        SetResult res = SetResult::Ok;
        if (text->rfind("OK", 0) != 0) {
            res = error_code(*text) == "bad_key" ? SetResult::BadKey : SetResult::BadValue;
        }
        std::cerr << "<6>cluster-someip: " << *core_req << " -> " << *text << "\n";
        reply(req, vsomeip::return_code_e::E_OK, Bytes{static_cast<std::uint8_t>(res)});
    }

    void poll_loop()
    {
        using clock = std::chrono::steady_clock;
        std::optional<Status> last;
        auto last_sent = clock::now();
        bool core_reported_down = false;
        while (!g_stop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(kCorePollMs));
            const auto text = core_.request("STATUS");
            const auto kv = text ? parse_ok_reply(*text) : std::nullopt;
            const auto st = kv ? status_from_reply(*kv) : std::nullopt;
            if (!st) {
                if (!core_reported_down) {
                    std::cerr << "<4>cluster-someip: cluster-core not reachable; StatusChanged paused\n";
                    core_reported_down = true;
                }
                last.reset();
                continue;
            }
            if (core_reported_down) {
                std::cerr << "<6>cluster-someip: cluster-core reachable again\n";
                core_reported_down = false;
            }
            const auto now = clock::now();
            const bool changed = !last || !last->same_state(*st);
            if (changed || now - last_sent >= std::chrono::milliseconds(kStatusCycleMs)) {
                auto pl = vsomeip::runtime::get()->create_payload();
                pl->set_data(encode_status(*st));
                app_->notify(kServiceId, kInstanceId, kEventStatusChanged, pl, true);
                last_sent = now;
            }
            last = st;
        }
    }

    CoreClient core_;
    std::shared_ptr<vsomeip::application> app_;
};

std::unique_ptr<Service> g_service;

}  // namespace

int main(int argc, char** argv)
{
    std::string core_socket = "/run/cluster/core.sock";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--core-socket") == 0 && i + 1 < argc) {
            core_socket = argv[++i];
        } else {
            std::cerr << "usage: " << argv[0] << " [--core-socket PATH]\n"
                      << "  set VSOMEIP_CONFIGURATION to the vsomeip JSON configuration\n";
            return 2;
        }
    }
    g_service = std::make_unique<Service>(core_socket);
    if (!g_service->init()) {
        return 1;
    }
    std::thread stopper([] {
        while (!g_stop) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        g_service->stop();
    });
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);
    g_service->run();
    g_stop = true;
    stopper.join();
    return 0;
}
