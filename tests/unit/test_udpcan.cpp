/* Simulated CAN bus over loopback UDP (can_udp.c), the vcan stand-in for QNX.
 * Uses real UDP sockets on 127.0.0.1, ports 29600-29679, so it also checks
 * the backend on the target (Linux or QNX). */
#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cluster/can_transport.h"

namespace {

cl_can_frame_t frame(uint32_t id, uint8_t dlc, uint8_t first)
{
    cl_can_frame_t f = {.id = id, .dlc = dlc, .data = {}};
    for (uint8_t i = 0; i < dlc; i++) {
        f.data[i] = static_cast<uint8_t>(first + i);
    }
    return f;
}

/* Waits up to timeout_ms for a frame; returns recv()'s result. */
int recv_wait(cl_can_transport_t *t, cl_can_frame_t *f, int timeout_ms)
{
    for (int waited = 0; waited <= timeout_ms; waited += 10) {
        const int r = t->recv(t, f);
        if (r != 0) {
            return r;
        }
        struct pollfd p = {.fd = cl_can_fd(t), .events = POLLIN, .revents = 0};
        (void)poll(&p, 1, 10);
    }
    return 0;
}

/* Opens a bus member or fails the test. */
class Member {
public:
    explicit Member(const char *bus, const uint32_t *ids = nullptr, size_t n = 0)
    {
        rc_ = cl_can_open(&t_, bus, ids, n);
    }
    ~Member()
    {
        if (t_.ctx != nullptr) {
            t_.close(&t_);
        }
    }
    Member(const Member &) = delete;
    Member &operator=(const Member &) = delete;
    int rc() const { return rc_; }
    cl_can_transport_t *t() { return &t_; }

private:
    cl_can_transport_t t_ = {};
    int rc_;
};

} // namespace

TEST(UdpCan, NamesSelectTheBackend)
{
    EXPECT_TRUE(cl_can_name_is_udp("udp"));
    EXPECT_TRUE(cl_can_name_is_udp("udp:29600"));
    EXPECT_FALSE(cl_can_name_is_udp("vcan0"));
    EXPECT_FALSE(cl_can_name_is_udp("udpx"));
    EXPECT_FALSE(cl_can_name_is_udp(nullptr));
}

TEST(UdpCan, RejectsBadNames)
{
    const char *bad[] = {"udp:", "udp:abc", "udp:80", "udp:65535", "udp:99999999999", "udp:29600x"};
    for (const char *name : bad) {
        SCOPED_TRACE(name);
        cl_can_transport_t t = {};
        EXPECT_EQ(cl_udpcan_open(&t, name, nullptr, 0), -EINVAL);
        EXPECT_EQ(t.ctx, nullptr);
    }
}

TEST(UdpCan, FrameReachesOtherMembersNotTheSender)
{
    Member a("udp:29600"), b("udp:29600"), c("udp:29600");
    ASSERT_EQ(a.rc(), 0);
    ASSERT_EQ(b.rc(), 0);
    ASSERT_EQ(c.rc(), 0);
    EXPECT_STREQ(a.t()->name, "udp");
    EXPECT_EQ(cl_udpcan_port(a.t()), 29600);
    EXPECT_EQ(cl_udpcan_port(b.t()), 29601);

    const cl_can_frame_t sent = frame(0x310, 8, 0xA0);
    ASSERT_EQ(a.t()->send(a.t(), &sent), 0);
    for (Member *m : {&b, &c}) {
        cl_can_frame_t got = {};
        ASSERT_EQ(recv_wait(m->t(), &got, 1000), 1);
        EXPECT_EQ(got.id, 0x310u);
        EXPECT_EQ(got.dlc, 8);
        EXPECT_EQ(std::memcmp(got.data, sent.data, 8), 0);
    }
    cl_can_frame_t own = {};
    EXPECT_EQ(recv_wait(a.t(), &own, 100), 0) << "the sender must not get its own frame";
}

TEST(UdpCan, ShortFrameKeepsItsLength)
{
    Member a("udp:29610"), b("udp:29610");
    ASSERT_EQ(a.rc(), 0);
    ASSERT_EQ(b.rc(), 0);
    const cl_can_frame_t sent = frame(0x123, 3, 1);
    ASSERT_EQ(a.t()->send(a.t(), &sent), 0);
    cl_can_frame_t got = {};
    ASSERT_EQ(recv_wait(b.t(), &got, 1000), 1);
    EXPECT_EQ(got.dlc, 3);
    const uint8_t expect[8] = {1, 2, 3, 0, 0, 0, 0, 0};
    EXPECT_EQ(std::memcmp(got.data, expect, 8), 0);
}

TEST(UdpCan, ReceiveFilterKeepsOnlyListedIds)
{
    const uint32_t ids[] = {0x100};
    Member a("udp:29620"), b("udp:29620", ids, 1);
    ASSERT_EQ(a.rc(), 0);
    ASSERT_EQ(b.rc(), 0);
    const cl_can_frame_t other = frame(0x200, 1, 0), wanted = frame(0x100, 1, 7);
    ASSERT_EQ(a.t()->send(a.t(), &other), 0);
    ASSERT_EQ(a.t()->send(a.t(), &wanted), 0);
    cl_can_frame_t got = {};
    ASSERT_EQ(recv_wait(b.t(), &got, 1000), 1);
    EXPECT_EQ(got.id, 0x100u);
    EXPECT_EQ(recv_wait(b.t(), &got, 100), 0);
}

TEST(UdpCan, RejectsFramesCanCannotCarry)
{
    Member a("udp:29630");
    ASSERT_EQ(a.rc(), 0);
    cl_can_frame_t f = frame(0x100, 8, 0);
    f.dlc = 9;
    EXPECT_EQ(a.t()->send(a.t(), &f), -EINVAL);
    f = frame(0x800, 8, 0); /* beyond 11 bits */
    EXPECT_EQ(a.t()->send(a.t(), &f), -EINVAL);
}

TEST(UdpCan, SendWithNoOtherMemberSucceeds)
{
    Member a("udp:29640");
    ASSERT_EQ(a.rc(), 0);
    const cl_can_frame_t f = frame(0x100, 8, 0);
    EXPECT_EQ(a.t()->send(a.t(), &f), 0); /* like a CAN bus with no other node */
}

TEST(UdpCan, IgnoresDatagramsThatAreNotBusFrames)
{
    Member b("udp:29650");
    ASSERT_EQ(b.rc(), 0);
    const int s = socket(AF_INET, SOCK_DGRAM, 0);
    ASSERT_GE(s, 0);
    struct sockaddr_in to;
    std::memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(29650);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    /* Right length and header, but from a port outside the bus. */
    const unsigned char d[16] = {'C', 'B', 1, 8, 0, 0, 0x01, 0x00};
    ASSERT_EQ(sendto(s, d, sizeof d, 0, reinterpret_cast<struct sockaddr *>(&to), sizeof to), 16);
    close(s);

    Member a("udp:29650");
    ASSERT_EQ(a.rc(), 0);
    const int raw = cl_udpcan_fd(a.t());
    unsigned char bad[16] = {'X', 'X', 1, 8};
    ASSERT_EQ(sendto(raw, bad, sizeof bad, 0, reinterpret_cast<struct sockaddr *>(&to), sizeof to), 16);
    unsigned char too_long[17] = {'C', 'B', 1, 8};
    ASSERT_EQ(sendto(raw, too_long, sizeof too_long, 0, reinterpret_cast<struct sockaddr *>(&to), sizeof to),
              17);
    cl_can_frame_t got = {};
    EXPECT_EQ(recv_wait(b.t(), &got, 200), 0);
}

TEST(UdpCan, FullBusRefusesAnotherMemberUntilOneLeaves)
{
    Member *m[CL_UDPCAN_SLOTS];
    for (unsigned i = 0; i < CL_UDPCAN_SLOTS; i++) {
        m[i] = new Member("udp:29660");
        ASSERT_EQ(m[i]->rc(), 0) << "member " << i;
    }
    {
        Member extra("udp:29660");
        EXPECT_EQ(extra.rc(), -EADDRINUSE);
    }
    delete m[3];
    m[3] = new Member("udp:29660");
    EXPECT_EQ(m[3]->rc(), 0);
    EXPECT_EQ(cl_udpcan_port(m[3]->t()), 29663);
    for (Member *p : m) {
        delete p;
    }
}

TEST(UdpCan, ReopenRejoinsTheBus)
{
    Member a("udp:29670"), b("udp:29670");
    ASSERT_EQ(a.rc(), 0);
    ASSERT_EQ(b.rc(), 0);
    ASSERT_EQ(b.t()->reopen(b.t()), 0);
    const cl_can_frame_t f = frame(0x310, 2, 5);
    ASSERT_EQ(a.t()->send(a.t(), &f), 0);
    cl_can_frame_t got = {};
    EXPECT_EQ(recv_wait(b.t(), &got, 1000), 1);
}
