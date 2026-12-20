// CanReader.cpp - see CanReader.h
#include "CanReader.h"

#include <QDebug>
#include <cstring>

#include "ClusterModel.h"

CanReader::CanReader(QString ifname, ClusterModel* model, const QElapsedTimer* clock, QObject* parent)
    : QObject(parent), ifname_(std::move(ifname)), model_(model), clock_(clock)
{
    retry_.setInterval(int(CL_LINK_RETRY_MS));
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &CanReader::tryOpen);
}

CanReader::~CanReader()
{
    delete notifier_;
    if (haveTransport_) {
        t_.close(&t_);
    }
}

void CanReader::start() { tryOpen(); }

void CanReader::tryOpen()
{
    int rc;
    if (!haveTransport_) {
        static const uint32_t ids[] = {CL_CAN_ID_CLUSTER_GAUGES, CL_CAN_ID_CLUSTER_TELLTALES};
        const QByteArray name = ifname_.toLocal8Bit();
        rc = cl_can_open(&t_, name.constData(), ids, 2);
        if (rc == -EINVAL || rc == -ENOMEM) {
            qCritical("cluster-display: invalid CAN interface '%s'", name.constData());
            return;
        }
        haveTransport_ = true;
    } else {
        rc = t_.reopen(&t_);
    }
    if (rc < 0) {
        static bool warned = false;
        if (!warned) {
            qWarning("cluster-display: CAN %s not available (%s); retrying every %u ms", qPrintable(ifname_),
                     std::strerror(-rc), CL_LINK_RETRY_MS);
            warned = true;
        }
        model_->setCanLinkUp(false);
        retry_.start();
        return;
    }
    qInfo("cluster-display: CAN %s up", qPrintable(ifname_));
    model_->setCanLinkUp(true);
    notifier_ = new QSocketNotifier(cl_can_fd(&t_), QSocketNotifier::Read, this);
    connect(notifier_, &QSocketNotifier::activated, this, &CanReader::onReadable);
}

void CanReader::onReadable()
{
    cl_can_frame_t f;
    for (int i = 0; i < 64; ++i) {
        const int r = t_.recv(&t_, &f);
        if (r == 0) {
            return;
        }
        if (r < 0) {
            goDown(r);
            return;
        }
        model_->handleFrame(f, clock_->elapsed());
    }
}

void CanReader::goDown(int err)
{
    qWarning("cluster-display: CAN %s receive error: %s", qPrintable(ifname_), std::strerror(-err));
    if (notifier_ != nullptr) {  // we are inside its activated() slot: defer deletion
        notifier_->setEnabled(false);
        notifier_->deleteLater();
        notifier_ = nullptr;
    }
    model_->setCanLinkUp(false);
    retry_.start();
}
