// ClusterModel.h - display-side view model of the cluster state.
//
// Fed with raw CAN frames (CLUSTER_GAUGES 0x310, CLUSTER_TELLTALES 0x311),
// decoded with the shared C protocol library (cluster_proto). Contains no
// cluster logic: lamp blinking, debouncing and fault decisions are all made
// by cluster-core. The display only decodes, supervises reception and shows.
#pragma once

#include <QObject>
#include <QString>

extern "C" {
#include "cluster/can_codec.h"
}

class ClusterModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(double speedKph READ speedKph NOTIFY changed)
    Q_PROPERTY(bool speedValid READ speedValid NOTIFY changed)
    Q_PROPERTY(int rpm READ rpm NOTIFY changed)
    Q_PROPERTY(bool rpmValid READ rpmValid NOTIFY changed)
    Q_PROPERTY(int coolantC READ coolantC NOTIFY changed)
    Q_PROPERTY(bool coolantValid READ coolantValid NOTIFY changed)
    Q_PROPERTY(bool turnLeft READ turnLeft NOTIFY changed)
    Q_PROPERTY(bool turnRight READ turnRight NOTIFY changed)
    Q_PROPERTY(bool highBeam READ highBeam NOTIFY changed)
    Q_PROPERTY(bool lowBeam READ lowBeam NOTIFY changed)
    Q_PROPERTY(bool hazard READ hazard NOTIFY changed)
    Q_PROPERTY(bool mil READ mil NOTIFY changed)
    Q_PROPERTY(bool ecuFault READ ecuFault NOTIFY changed)
    Q_PROPERTY(bool inputFault READ inputFault NOTIFY changed)
    Q_PROPERTY(bool ignition READ ignition NOTIFY changed)
    Q_PROPERTY(int coreMode READ coreMode NOTIFY changed)
    Q_PROPERTY(QString coreModeName READ coreModeName NOTIFY changed)
    Q_PROPERTY(bool gaugesStale READ gaugesStale NOTIFY changed)
    Q_PROPERTY(bool telltalesStale READ telltalesStale NOTIFY changed)
    Q_PROPERTY(bool canLinkUp READ canLinkUp NOTIFY changed)
    Q_PROPERTY(int framesOk READ framesOk NOTIFY changed)
    Q_PROPERTY(int framesBad READ framesBad NOTIFY changed)

public:
    explicit ClusterModel(QObject* parent = nullptr);

    // Returns the decode result for the frame (CL_DEC_WRONG_ID for others).
    cl_decode_result_t handleFrame(const cl_can_frame_t& f, qint64 nowMs);
    // Applies reception timeouts; call periodically (e.g. every 20 ms).
    void tick(qint64 nowMs);
    void setCanLinkUp(bool up);

    double speedKph() const { return speedValid() ? g_.vehicle_speed_ckph / 100.0 : 0.0; }
    bool speedValid() const { return !gaugesStale_ && g_.vehicle_speed_ckph != CL_U16_INVALID; }
    int rpm() const { return rpmValid() ? g_.engine_speed_rpm : 0; }
    bool rpmValid() const { return !gaugesStale_ && g_.engine_speed_rpm != CL_U16_INVALID; }
    int coolantC() const { return coolantValid() ? int(g_.coolant_raw) - CL_COOLANT_OFFSET_C : 0; }
    bool coolantValid() const { return !gaugesStale_ && g_.coolant_raw != CL_U8_INVALID; }
    bool turnLeft() const { return !telltalesStale_ && t_.turn_left_lamp; }
    bool turnRight() const { return !telltalesStale_ && t_.turn_right_lamp; }
    bool highBeam() const { return !telltalesStale_ && t_.high_beam; }
    bool lowBeam() const { return !telltalesStale_ && t_.low_beam; }
    bool hazard() const { return !telltalesStale_ && t_.hazard_active; }
    bool mil() const { return !telltalesStale_ && t_.mil; }
    bool ecuFault() const { return !telltalesStale_ && t_.ecu_comm_fault; }
    bool inputFault() const { return !telltalesStale_ && t_.input_fault; }
    bool ignition() const { return !telltalesStale_ && t_.ignition_on; }
    int coreMode() const { return telltalesStale_ ? -1 : t_.core_mode; }
    QString coreModeName() const;
    bool gaugesStale() const { return gaugesStale_; }
    bool telltalesStale() const { return telltalesStale_; }
    bool canLinkUp() const { return canLinkUp_; }
    int framesOk() const { return framesOk_; }
    int framesBad() const { return framesBad_; }

    // One-line key=value snapshot (for --state-log and tests).
    QString stateLine() const;

signals:
    void changed();

private:
    cl_cluster_gauges_t g_{};
    cl_cluster_telltales_t t_{};
    bool gaugesStale_ = true;
    bool telltalesStale_ = true;
    bool canLinkUp_ = false;
    bool haveGaugesCtr_ = false;
    bool haveTtCtr_ = false;
    qint64 lastGaugesMs_ = 0;
    qint64 lastTtMs_ = 0;
    int framesOk_ = 0;
    int framesBad_ = 0;
};
