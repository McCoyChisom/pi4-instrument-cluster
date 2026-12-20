// cluster-display - Qt/QML instrument-cluster display (separate process).
//
//   cluster-display [--can IFACE] [--fullscreen] [--state-log]
//                   [--demo sweep|static|stale]
//                   [--screenshot FILE --screenshot-after-ms N] [--strict]
//
//  --can IFACE      SocketCAN interface carrying 0x310/0x311 (default vcan0)
//  --demo MODE      no CAN: feed the model with locally encoded frames
//                   (sweep = animated, static = fixed values with telltales on,
//                   stale = no frames at all, shows the data-lost state)
//  --state-log      print the model state (key=value) whenever it changes
//  --screenshot     render, save the window to FILE after N ms, then exit
//  --strict         exit with code 3 if QML reported any warning
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <memory>

#include "CanReader.h"
#include "ClusterModel.h"

namespace {

// Locally encoded frames for --demo, so the demo exercises the same decode path.
class DemoSource : public QObject {
public:
    DemoSource(QString mode, ClusterModel* model, const QElapsedTimer* clock, QObject* parent)
        : QObject(parent), mode_(std::move(mode)), model_(model), clock_(clock)
    {
        connect(&timer_, &QTimer::timeout, this, [this] { step(); });
    }
    void start()
    {
        if (mode_ != QLatin1String("stale")) {
            timer_.start(int(CL_GAUGES_CYCLE_MS));
        }
    }

private:
    void step()
    {
        const qint64 now = clock_->elapsed();
        cl_cluster_gauges_t g{};
        cl_cluster_telltales_t t{};
        t.ignition_on = true;
        t.core_mode = CL_MODE_RUN;
        if (mode_ == QLatin1String("static")) {
            g.vehicle_speed_ckph = 8850;
            g.engine_speed_rpm = 2500;
            g.coolant_raw = 90 + CL_COOLANT_OFFSET_C;
            t.turn_left_lamp = true;
            t.turn_request = CL_TURN_REQ_LEFT;
            t.low_beam = true;
            t.high_beam = true;
            t.mil = true;
        } else {  // sweep: 10 s triangle, blinking left indicator
            const double ph = std::fmod(now / 10000.0, 1.0);
            const double tri = ph < 0.5 ? ph * 2.0 : (1.0 - ph) * 2.0;
            g.vehicle_speed_ckph = uint16_t(std::lround(tri * 20000.0));
            g.engine_speed_rpm = uint16_t(std::lround(800.0 + tri * 6000.0));
            g.coolant_raw = uint8_t(std::lround(60.0 + tri * 40.0 + CL_COOLANT_OFFSET_C));
            t.turn_request = CL_TURN_REQ_LEFT;
            t.turn_left_lamp = (now % 666) < 333;  // demo only; real blink phase comes from the core
            t.low_beam = true;
        }
        g.alive_counter = ctr_;
        t.alive_counter = ctr_;
        ctr_ = uint8_t((ctr_ + 1) & 0x0F);
        cl_can_frame_t f;
        cl_encode_cluster_gauges(&g, &f);
        model_->handleFrame(f, now);
        cl_encode_cluster_telltales(&t, &f);
        model_->handleFrame(f, now);
    }

    QString mode_;
    ClusterModel* model_;
    const QElapsedTimer* clock_;
    QTimer timer_;
    uint8_t ctr_ = 0;
};

int g_qml_warnings = 0;

}  // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QStringLiteral("cluster-display"));
    QGuiApplication::setApplicationVersion(QStringLiteral("0.2.0"));

    QCommandLineParser p;
    p.setApplicationDescription(QStringLiteral("Instrument-cluster display"));
    p.addHelpOption();
    p.addVersionOption();
    QCommandLineOption canOpt(QStringLiteral("can"), QStringLiteral("SocketCAN interface."), QStringLiteral("iface"),
                              QStringLiteral("vcan0"));
    QCommandLineOption demoOpt(QStringLiteral("demo"), QStringLiteral("Demo mode: sweep, static or stale."),
                               QStringLiteral("mode"));
    QCommandLineOption fullOpt(QStringLiteral("fullscreen"), QStringLiteral("Show full screen."));
    QCommandLineOption logOpt(QStringLiteral("state-log"), QStringLiteral("Print state changes to stdout."));
    QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Save a screenshot and exit."),
                               QStringLiteral("file"));
    QCommandLineOption shotMsOpt(QStringLiteral("screenshot-after-ms"), QStringLiteral("Delay before screenshot."),
                                 QStringLiteral("ms"), QStringLiteral("1000"));
    QCommandLineOption strictOpt(QStringLiteral("strict"), QStringLiteral("Fail on QML warnings."));
    p.addOptions({canOpt, demoOpt, fullOpt, logOpt, shotOpt, shotMsOpt, strictOpt});
    p.process(app);

    QElapsedTimer clock;
    clock.start();
    ClusterModel model;

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, [](const QList<QQmlError>& ws) {
        for (const auto& w : ws) {
            std::fprintf(stderr, "QML warning: %s\n", qPrintable(w.toString()));
            ++g_qml_warnings;
        }
    });
    engine.rootContext()->setContextProperty(QStringLiteral("cluster"), &model);
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "cluster-display: failed to load QML\n");
        return 2;
    }
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (window != nullptr && p.isSet(fullOpt)) {
        window->showFullScreen();
    }

    QTimer supervision;
    QObject::connect(&supervision, &QTimer::timeout, [&] { model.tick(clock.elapsed()); });
    supervision.start(20);

    if (p.isSet(logOpt)) {
        auto last = std::make_shared<QString>();
        *last = model.stateLine();
        std::printf("%s\n", qPrintable(*last));
        std::fflush(stdout);
        QObject::connect(&model, &ClusterModel::changed, [&model, last] {
            const QString s = model.stateLine();
            if (s != *last) {
                *last = s;
                std::printf("%s\n", qPrintable(s));
                std::fflush(stdout);
            }
        });
    }

    CanReader* reader = nullptr;
    DemoSource* demo = nullptr;
    if (p.isSet(demoOpt)) {
        model.setCanLinkUp(true);
        demo = new DemoSource(p.value(demoOpt), &model, &clock, &app);
        demo->start();
    } else {
        reader = new CanReader(p.value(canOpt), &model, &clock, &app);
        reader->start();
    }

    if (p.isSet(shotOpt)) {
        const QString file = p.value(shotOpt);
        const bool strict = p.isSet(strictOpt);
        QTimer::singleShot(p.value(shotMsOpt).toInt(), &app, [window, file, strict] {
            if (window == nullptr) {
                QCoreApplication::exit(2);
                return;
            }
            const QImage img = window->grabWindow();
            if (img.isNull() || !img.save(file)) {
                std::fprintf(stderr, "cluster-display: screenshot failed\n");
                QCoreApplication::exit(4);
                return;
            }
            std::fprintf(stderr, "cluster-display: saved %s (%dx%d)\n", qPrintable(file), img.width(), img.height());
            QCoreApplication::exit(strict && g_qml_warnings > 0 ? 3 : 0);
        });
    }
    return QGuiApplication::exec();
}
