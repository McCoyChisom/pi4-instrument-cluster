// core_client.cpp - see core_client.hpp
#include "core_client.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <cstring>

namespace cluster::someip {

CoreClient::CoreClient(std::string path, int timeout_ms) : path_(std::move(path)), timeout_ms_(timeout_ms) {}

CoreClient::~CoreClient()
{
    std::lock_guard<std::mutex> lock(mutex_);
    close_locked();
}

bool CoreClient::connected() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return fd_ >= 0;
}

void CoreClient::close_locked()
{
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

bool CoreClient::connect_locked()
{
    if (fd_ >= 0) {
        return true;
    }
    sockaddr_un sa{};
    sa.sun_family = AF_UNIX;
    if (path_.size() >= sizeof sa.sun_path) {
        return false;
    }
    std::memcpy(sa.sun_path, path_.c_str(), path_.size() + 1);
    const int fd = ::socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return false;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), sizeof sa) < 0) {
        ::close(fd);
        return false;
    }
    fd_ = fd;
    return true;
}

std::optional<std::string> CoreClient::request(const std::string& req)
{
    std::lock_guard<std::mutex> lock(mutex_);
    for (int attempt = 0; attempt < 2; ++attempt) {  // one reconnect if a stale connection fails
        if (!connect_locked()) {
            return std::nullopt;
        }
        if (::send(fd_, req.data(), req.size(), MSG_NOSIGNAL) < 0) {
            close_locked();
            continue;
        }
        pollfd p{fd_, POLLIN, 0};
        if (::poll(&p, 1, timeout_ms_) <= 0) {
            close_locked();  // no answer in time: drop the connection
            return std::nullopt;
        }
        char buf[1024];
        const ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n <= 0) {
            close_locked();
            continue;
        }
        return std::string(buf, static_cast<std::size_t>(n));
    }
    return std::nullopt;
}

}  // namespace cluster::someip
