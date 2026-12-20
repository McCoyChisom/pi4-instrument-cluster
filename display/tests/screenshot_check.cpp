// screenshot_check - verifies an offscreen screenshot of cluster-display.
//   screenshot_check FILE static|stale|sweep
// Checks size, that the image is not blank, and colour evidence for the
// expected state (lit green left arrow, blue high beam, amber MIL / red
// "data lost" banner). Region coordinates follow qml/Main.qml's layout.
#include <QCoreApplication>
#include <QImage>
#include <cstdio>

namespace {
int count(const QImage& img, QRect r, bool (*pred)(QColor))
{
    int n = 0;
    r = r.intersected(img.rect());
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            if (pred(img.pixelColor(x, y))) ++n;
    return n;
}
bool green(QColor c) { return c.green() > 150 && c.red() < 120 && c.blue() < 150; }
bool blue(QColor c) { return c.blue() > 200 && c.red() < 100 && c.green() < 160; }
bool amber(QColor c) { return c.red() > 200 && c.green() > 130 && c.green() < 200 && c.blue() < 80; }
bool red(QColor c) { return c.red() > 200 && c.green() < 120 && c.blue() < 120; }
bool marking(QColor c) { return c.lightness() > 140; }  // tick labels are #9aa7b4
}  // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 3) {
        std::fprintf(stderr, "usage: screenshot_check FILE static|stale|sweep\n");
        return 2;
    }
    const QImage img(QString::fromLocal8Bit(argv[1]));
    const QString mode = QString::fromLatin1(argv[2]);
    int fails = 0;
    auto check = [&](bool ok, const char* what, int n) {
        std::printf("%s: %s (%d px)\n", ok ? "PASS" : "FAIL", what, n);
        if (!ok) ++fails;
    };
    if (img.isNull()) {
        std::printf("FAIL: cannot load %s\n", argv[1]);
        return 1;
    }
    check(img.width() == 1280 && img.height() == 480, "size 1280x480", img.width() * img.height());
    const QRect top(0, 0, 1280, 80);             // telltale strip
    const QRect topLeft(0, 0, 400, 80);           // left arrow + LOW
    const QRect bottom(380, 400, 520, 80);        // data-lost banner
    const QRect gauges(0, 100, 1280, 380);
    const int brightGauge = count(img, gauges, marking);
    check(brightGauge > 500, "gauge markings/text rendered", brightGauge);
    if (mode == QLatin1String("static")) {
        const int g = count(img, topLeft, green);
        check(g > 300, "left turn arrow + low beam lit (green)", g);
        const int b = count(img, top, blue);
        check(b > 100, "high beam lit (blue)", b);
        const int a = count(img, top, amber);
        check(a > 100, "check-engine lit (amber)", a);
        const int r = count(img, bottom, red);
        check(r < 50, "no data-lost banner", r);
    } else if (mode == QLatin1String("stale")) {
        const int g = count(img, top, green);
        check(g < 50, "no telltales lit", g);
        const int r = count(img, bottom, red);
        check(r > 300, "data-lost banner shown", r);
    }
    return fails == 0 ? 0 : 1;
}
