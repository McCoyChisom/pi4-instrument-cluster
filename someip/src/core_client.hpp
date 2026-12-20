// core_client.hpp - client for cluster-core's diagnostics socket
// (UNIX SOCK_SEQPACKET, text request/reply; see core/include/cluster/diag.h).
#pragma once

#include <mutex>
#include <optional>
#include <string>

namespace cluster::someip {

class CoreClient {
public:
    explicit CoreClient(std::string path, int timeout_ms);
    ~CoreClient();
    CoreClient(const CoreClient&) = delete;
    CoreClient& operator=(const CoreClient&) = delete;

    // Sends one request and waits for the reply. Reconnects on demand.
    // Returns nullopt if the core is unreachable or does not answer in time.
    std::optional<std::string> request(const std::string& req);
    bool connected() const;

private:
    bool connect_locked();
    void close_locked();

    std::string path_;
    int timeout_ms_;
    int fd_ = -1;
    mutable std::mutex mutex_;
};

}  // namespace cluster::someip
