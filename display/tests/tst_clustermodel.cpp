// QtTest unit tests for the display view model (no CAN, no QML).
#include <QSignalSpy>
#include <QtTest>

#include "ClusterModel.h"

namespace {

cl_can_frame_t gauges(uint16_t speed, uint16_t rpm, uint8_t coolant, uint8_t ctr, uint8_t status = 0)
{
    cl_cluster_gauges_t g{};
    g.vehicle_speed_ckph = speed;
    g.engine_speed_rpm = rpm;
    g.coolant_raw = coolant;
    g.status = status;
    g.alive_counter = ctr;
    cl_can_frame_t f;
    cl_encode_cluster_gauges(&g, &f);
    return f;
}

cl_can_frame_t telltales(uint8_t ctr, bool left, bool hazard, uint8_t mode = CL_MODE_RUN)
{
    cl_cluster_telltales_t t{};
    t.turn_left_lamp = left;
    t.hazard_active = hazard;
    t.ignition_on = true;
    t.low_beam = true;
    t.core_mode = mode;
    t.alive_counter = ctr;
    cl_can_frame_t f;
    cl_encode_cluster_telltales(&t, &f);
    return f;
}

}  // namespace

class TstClusterModel : public QObject {
    Q_OBJECT
private slots:
    void startsStaleWithNoData()
    {
        ClusterModel m;
        QVERIFY(m.gaugesStale());
        QVERIFY(m.telltalesStale());
        QVERIFY(!m.speedValid());
        QCOMPARE(m.coreModeName(), QStringLiteral("NO DATA"));
        QCOMPARE(m.coreMode(), -1);
        QVERIFY(m.stateLine().startsWith(QStringLiteral("speed=-- rpm=-- coolant=--")));
    }

    void decodesGauges()
    {
        ClusterModel m;
        QSignalSpy spy(&m, &ClusterModel::changed);
        QCOMPARE(m.handleFrame(gauges(8850, 2500, 130, 0), 0), CL_DEC_OK);
        QCOMPARE(spy.count(), 1);
        QVERIFY(m.speedValid());
        QCOMPARE(m.speedKph(), 88.5);
        QCOMPARE(m.rpm(), 2500);
        QCOMPARE(m.coolantC(), 90);
        QVERIFY(!m.gaugesStale());
        QCOMPARE(m.framesOk(), 1);
    }

    void invalidSignalsShowAsInvalidNotZero()
    {
        ClusterModel m;
        m.handleFrame(gauges(CL_U16_INVALID, CL_U16_INVALID, CL_U8_INVALID, 0, CL_GAUGES_STATUS_ECU_TIMEOUT), 0);
        QVERIFY(!m.gaugesStale());
        QVERIFY(!m.speedValid());
        QVERIFY(!m.rpmValid());
        QVERIFY(!m.coolantValid());
        QVERIFY(m.stateLine().startsWith(QStringLiteral("speed=-- rpm=-- coolant=--")));
    }

    void decodesTelltales()
    {
        ClusterModel m;
        QCOMPARE(m.handleFrame(telltales(0, true, false), 0), CL_DEC_OK);
        QVERIFY(m.turnLeft());
        QVERIFY(!m.turnRight());
        QVERIFY(m.lowBeam());
        QVERIFY(m.ignition());
        QCOMPARE(m.coreModeName(), QStringLiteral("RUN"));
        m.handleFrame(telltales(1, false, true, CL_MODE_DEGRADED), 10);
        QVERIFY(!m.turnLeft());
        QVERIFY(m.hazard());
        QCOMPARE(m.coreModeName(), QStringLiteral("DEGRADED"));
    }

    void gaugesTimeoutAfter100ms()
    {
        ClusterModel m;
        m.handleFrame(gauges(1000, 900, 100, 0), 1000);
        m.tick(1000 + CL_GAUGES_TIMEOUT_MS - 1);
        QVERIFY(m.speedValid());
        QSignalSpy spy(&m, &ClusterModel::changed);
        m.tick(1000 + CL_GAUGES_TIMEOUT_MS);
        QCOMPARE(spy.count(), 1);
        QVERIFY(m.gaugesStale());
        QVERIFY(!m.speedValid());
        // fresh data recovers immediately (any counter accepted after a timeout)
        m.handleFrame(gauges(2000, 900, 100, 0), 1200);
        QVERIFY(m.speedValid());
        QCOMPARE(m.speedKph(), 20.0);
    }

    void telltalesTimeoutAfter300msClearsLamps()
    {
        ClusterModel m;
        m.handleFrame(telltales(0, true, true), 0);
        m.tick(CL_TELLTALES_TIMEOUT_MS - 1);
        QVERIFY(m.hazard());
        m.tick(CL_TELLTALES_TIMEOUT_MS);
        QVERIFY(m.telltalesStale());
        QVERIFY(!m.hazard());
        QVERIFY(!m.turnLeft());
        QCOMPARE(m.coreModeName(), QStringLiteral("NO DATA"));
    }

    void malformedFramesCountedAndIgnored()
    {
        ClusterModel m;
        m.handleFrame(gauges(5000, 1000, 100, 0), 0);
        cl_can_frame_t f = gauges(9999, 1, 1, 1);
        f.data[7] ^= 0xFF;  // CRC
        QCOMPARE(m.handleFrame(f, 10), CL_DEC_BAD_CRC);
        f = gauges(9999, 1, 1, 1);
        f.dlc = 6;
        QCOMPARE(m.handleFrame(f, 10), CL_DEC_BAD_DLC);
        cl_can_frame_t t = telltales(0, false, false);
        t.data[2] = 9;  // invalid mode
        t.data[7] = cl_msg_crc(t.id, t.data);
        QCOMPARE(m.handleFrame(t, 10), CL_DEC_BAD_VALUE);
        QCOMPARE(m.framesBad(), 3);
        QCOMPARE(m.speedKph(), 50.0);  // unchanged
        // malformed frames do not refresh the timeout
        m.tick(CL_GAUGES_TIMEOUT_MS);
        QVERIFY(m.gaugesStale());
    }

    void repeatedCounterTreatedAsFrozenSender()
    {
        ClusterModel m;
        m.handleFrame(gauges(100, 1000, 100, 7), 0);
        QCOMPARE(m.handleFrame(gauges(200, 1000, 100, 7), 50), CL_DEC_BAD_VALUE);
        QCOMPARE(m.speedKph(), 1.0);
        m.tick(CL_GAUGES_TIMEOUT_MS);
        QVERIFY(m.gaugesStale());
    }

    void foreignIdsIgnored()
    {
        ClusterModel m;
        QSignalSpy spy(&m, &ClusterModel::changed);
        cl_can_frame_t f{};
        f.id = CL_CAN_ID_ECU_POWERTRAIN;
        f.dlc = 8;
        QCOMPARE(m.handleFrame(f, 0), CL_DEC_WRONG_ID);
        QCOMPARE(spy.count(), 0);
        QCOMPARE(m.framesBad(), 0);
    }

    void linkState()
    {
        ClusterModel m;
        QSignalSpy spy(&m, &ClusterModel::changed);
        m.setCanLinkUp(true);
        m.setCanLinkUp(true);
        QCOMPARE(spy.count(), 1);
        QVERIFY(m.stateLine().endsWith(QStringLiteral("link=up")));
    }
};

QTEST_GUILESS_MAIN(TstClusterModel)
#include "tst_clustermodel.moc"
