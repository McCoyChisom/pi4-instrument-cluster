// ClusterModel.cpp - see ClusterModel.h
#include "ClusterModel.h"

ClusterModel::ClusterModel(QObject* parent) : QObject(parent) {}

QString ClusterModel::coreModeName() const
{
    switch (coreMode()) {
    case CL_MODE_INIT: return QStringLiteral("INIT");
    case CL_MODE_RUN: return QStringLiteral("RUN");
    case CL_MODE_DEGRADED: return QStringLiteral("DEGRADED");
    case CL_MODE_FAULT: return QStringLiteral("FAULT");
    default: return QStringLiteral("NO DATA");
    }
}

cl_decode_result_t ClusterModel::handleFrame(const cl_can_frame_t& f, qint64 nowMs)
{
    cl_decode_result_t r = CL_DEC_WRONG_ID;
    if (f.id == CL_CAN_ID_CLUSTER_GAUGES) {
        cl_cluster_gauges_t g;
        r = cl_decode_cluster_gauges(&f, &g);
        if (r == CL_DEC_OK) {
            // A repeated alive counter means a frozen sender: do not refresh.
            if (haveGaugesCtr_ && g.alive_counter == g_.alive_counter) {
                ++framesBad_;
                emit changed();
                return CL_DEC_BAD_VALUE;
            }
            g_ = g;
            haveGaugesCtr_ = true;
            gaugesStale_ = false;
            lastGaugesMs_ = nowMs;
        }
    } else if (f.id == CL_CAN_ID_CLUSTER_TELLTALES) {
        cl_cluster_telltales_t t;
        r = cl_decode_cluster_telltales(&f, &t);
        if (r == CL_DEC_OK) {
            if (haveTtCtr_ && t.alive_counter == t_.alive_counter) {
                ++framesBad_;
                emit changed();
                return CL_DEC_BAD_VALUE;
            }
            t_ = t;
            haveTtCtr_ = true;
            telltalesStale_ = false;
            lastTtMs_ = nowMs;
        }
    } else {
        return r;  // not ours: ignored silently (the socket filter should drop these)
    }
    if (r == CL_DEC_OK) {
        ++framesOk_;
    } else {
        ++framesBad_;
    }
    emit changed();
    return r;
}

void ClusterModel::tick(qint64 nowMs)
{
    bool ch = false;
    if (!gaugesStale_ && nowMs - lastGaugesMs_ >= CL_GAUGES_TIMEOUT_MS) {
        gaugesStale_ = true;
        haveGaugesCtr_ = false;
        ch = true;
    }
    if (!telltalesStale_ && nowMs - lastTtMs_ >= CL_TELLTALES_TIMEOUT_MS) {
        telltalesStale_ = true;
        haveTtCtr_ = false;
        ch = true;
    }
    if (ch) {
        emit changed();
    }
}

void ClusterModel::setCanLinkUp(bool up)
{
    if (up != canLinkUp_) {
        canLinkUp_ = up;
        emit changed();
    }
}

QString ClusterModel::stateLine() const
{
    return QStringLiteral("speed=%1 rpm=%2 coolant=%3 left=%4 right=%5 high=%6 low=%7 hazard=%8 mil=%9 "
                          "ecu_fault=%10 input_fault=%11 ign=%12 mode=%13 gauges_stale=%14 telltales_stale=%15 "
                          "link=%16")
        .arg(speedValid() ? QString::number(speedKph(), 'f', 2) : QStringLiteral("--"))
        .arg(rpmValid() ? QString::number(rpm()) : QStringLiteral("--"))
        .arg(coolantValid() ? QString::number(coolantC()) : QStringLiteral("--"))
        .arg(int(turnLeft()))
        .arg(int(turnRight()))
        .arg(int(highBeam()))
        .arg(int(lowBeam()))
        .arg(int(hazard()))
        .arg(int(mil()))
        .arg(int(ecuFault()))
        .arg(int(inputFault()))
        .arg(int(ignition()))
        .arg(coreModeName())
        .arg(int(gaugesStale_))
        .arg(int(telltalesStale_))
        .arg(canLinkUp_ ? QStringLiteral("up") : QStringLiteral("down"));
}
