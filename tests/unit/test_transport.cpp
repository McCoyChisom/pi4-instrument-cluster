/* Transport failure handling: transient drops, link loss, reopen, bus-off */
#include <gtest/gtest.h>

#include <cerrno>

#include "cluster/can_transport.h"
#include "mock_transport.h"

namespace {

cl_can_frame_t frame(uint32_t id)
{
    cl_can_frame_t f = {.id = id, .dlc = 8, .data = {}};
    return f;
}

} // namespace

TEST(Link, SendOk)
{
    cl_can_transport_t t;
    mock_transport_t m;
    mock_transport_init(&t, &m);
    cl_link_t l;
    cl_link_init(&l, &t, true, 0);
    cl_can_frame_t f = frame(0x310);
    EXPECT_EQ(cl_link_send(&l, &f, 0), 0);
    EXPECT_EQ(m.n_tx, 1);
    EXPECT_EQ(l.stats.tx_ok, 1u);
}

TEST(Link, TransientErrorsKeepLinkUp)
{
    const int errs[] = {-ENOBUFS, -EAGAIN, -EINTR};
    for (unsigned i = 0; i < 3; i++) {
        SCOPED_TRACE(testing::Message() << "send error " << errs[i]);
        cl_can_transport_t t;
        mock_transport_t m;
        mock_transport_init(&t, &m);
        cl_link_t l;
        cl_link_init(&l, &t, true, 0);
        m.send_error = errs[i];
        m.send_error_count = 1;
        cl_can_frame_t f = frame(0x310);
        EXPECT_EQ(cl_link_send(&l, &f, 0), errs[i]);
        EXPECT_EQ(l.state, CL_LINK_UP);
        EXPECT_EQ(l.stats.tx_dropped, 1u);
        EXPECT_EQ(cl_link_send(&l, &f, 5), 0);
        EXPECT_EQ(m.n_tx, 1);
    }
}

TEST(Link, FatalSendErrorTakesLinkDownAndReopens)
{
    const int errs[] = {-ENETDOWN, -ENODEV, -ENXIO, -EBADF, -EIO, -CL_ERR_BUS_OFF};
    for (unsigned i = 0; i < sizeof errs / sizeof errs[0]; i++) {
        SCOPED_TRACE(testing::Message() << "send error " << errs[i]);
        cl_can_transport_t t;
        mock_transport_t m;
        mock_transport_init(&t, &m);
        cl_link_t l;
        cl_link_init(&l, &t, true, 0);
        m.send_error = errs[i];
        cl_can_frame_t f = frame(0x311);
        EXPECT_EQ(cl_link_send(&l, &f, 1000), errs[i]);
        EXPECT_EQ(l.state, CL_LINK_DOWN);
        EXPECT_EQ(l.stats.link_losses, 1u);
        /* while down: frames refused without touching the backend */
        EXPECT_EQ(cl_link_send(&l, &f, 1001), -ENETDOWN);
        EXPECT_EQ(l.stats.tx_failed, 2u);
        /* no reopen before the retry interval */
        EXPECT_EQ(cl_link_service(&l, 1000 + CL_LINK_RETRY_MS - 1), CL_LINK_DOWN);
        EXPECT_EQ(m.reopen_calls, 0);
        /* reopen fails once, then succeeds one interval later */
        m.reopen_error = -ENODEV;
        EXPECT_EQ(cl_link_service(&l, 1000 + CL_LINK_RETRY_MS), CL_LINK_DOWN);
        EXPECT_EQ(m.reopen_calls, 1);
        m.reopen_error = 0;
        m.send_error = 0;
        EXPECT_EQ(cl_link_service(&l, 1000 + CL_LINK_RETRY_MS + 10), CL_LINK_DOWN);
        EXPECT_EQ(cl_link_service(&l, 1000 + 2 * CL_LINK_RETRY_MS), CL_LINK_UP);
        EXPECT_EQ(l.stats.reopen_ok, 1u);
        EXPECT_EQ(cl_link_send(&l, &f, 3000), 0);
    }
}

TEST(Link, RecvErrorTakesLinkDown)
{
    cl_can_transport_t t;
    mock_transport_t m;
    mock_transport_init(&t, &m);
    cl_link_t l;
    cl_link_init(&l, &t, true, 0);
    cl_can_frame_t f = frame(0x0C0);
    mock_transport_push_rx(&m, &f);
    EXPECT_EQ(cl_link_recv(&l, &f, 0), 1);
    EXPECT_EQ(cl_link_recv(&l, &f, 0), 0);
    m.recv_error = -CL_ERR_BUS_OFF;
    EXPECT_LT(cl_link_recv(&l, &f, 10), 0);
    EXPECT_EQ(l.state, CL_LINK_DOWN);
    EXPECT_EQ(cl_link_recv(&l, &f, 11), 0); /* down: nothing, no backend call */
    EXPECT_EQ(l.stats.rx_errors, 1u);
}

TEST(Link, RecvTransientIsNotError)
{
    cl_can_transport_t t;
    mock_transport_t m;
    mock_transport_init(&t, &m);
    cl_link_t l;
    cl_link_init(&l, &t, true, 0);
    m.recv_error = -EAGAIN;
    cl_can_frame_t f;
    EXPECT_EQ(cl_link_recv(&l, &f, 0), 0);
    EXPECT_EQ(l.state, CL_LINK_UP);
}

TEST(Link, InitiallyDownRetriesImmediately)
{
    cl_can_transport_t t;
    mock_transport_t m;
    mock_transport_init(&t, &m);
    cl_link_t l;
    cl_link_init(&l, &t, false, 500);
    EXPECT_EQ(cl_link_service(&l, 500), CL_LINK_UP);
    EXPECT_EQ(m.reopen_calls, 1);
}

