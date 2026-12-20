// CanReader.h - SocketCAN receiver for the display (Qt event-loop driven).
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSocketNotifier>
#include <QTimer>

extern "C" {
#include "cluster/can_transport.h"
}

class ClusterModel;

class CanReader : public QObject {
    Q_OBJECT
public:
    CanReader(QString ifname, ClusterModel* model, const QElapsedTimer* clock, QObject* parent = nullptr);
    ~CanReader() override;
    void start();

private:
    void tryOpen();
    void onReadable();
    void goDown(int err);

    QString ifname_;
    ClusterModel* model_;
    const QElapsedTimer* clock_;
    cl_can_transport_t t_{};
    bool haveTransport_ = false;
    QSocketNotifier* notifier_ = nullptr;
    QTimer retry_;
};
