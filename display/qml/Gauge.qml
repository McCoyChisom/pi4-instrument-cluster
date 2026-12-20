// Gauge.qml - circular gauge, 240 degree sweep. Shows "--" and hides the
// needle when the value is invalid (never shows a fake zero).
import QtQuick

Item {
    id: g
    property real size: 360
    property real value: 0
    property real maxValue: 100
    property real majorStep: 10
    property real labelDivisor: 1
    property real redFrom: 1e9
    property bool valid: false
    property string valueText: "--"
    property string unit: ""

    readonly property real startDeg: 150
    readonly property real sweepDeg: 240
    readonly property real clamped: Math.max(0, Math.min(maxValue, value))

    width: size
    height: size

    Canvas {
        id: dial
        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d");
            const c = width / 2, r = width / 2 - 14;
            ctx.reset();
            const rad = d => d * Math.PI / 180;
            ctx.lineCap = "round";
            ctx.lineWidth = 10;
            ctx.strokeStyle = "#1c242e";
            ctx.beginPath();
            ctx.arc(c, c, r, rad(g.startDeg), rad(g.startDeg + g.sweepDeg));
            ctx.stroke();
            if (g.redFrom < g.maxValue) {
                ctx.strokeStyle = "#7a1d1a";
                ctx.beginPath();
                ctx.arc(c, c, r, rad(g.startDeg + g.sweepDeg * g.redFrom / g.maxValue), rad(g.startDeg + g.sweepDeg));
                ctx.stroke();
            }
            ctx.fillStyle = "#9aa7b4";
            ctx.font = "bold 18px sans-serif";
            ctx.textAlign = "center";
            ctx.textBaseline = "middle";
            for (let v = 0; v <= g.maxValue + 0.001; v += g.majorStep) {
                const a = rad(g.startDeg + g.sweepDeg * v / g.maxValue);
                ctx.strokeStyle = v >= g.redFrom ? "#ff3b30" : "#9aa7b4";
                ctx.lineWidth = 3;
                ctx.beginPath();
                ctx.moveTo(c + Math.cos(a) * (r - 18), c + Math.sin(a) * (r - 18));
                ctx.lineTo(c + Math.cos(a) * (r - 4), c + Math.sin(a) * (r - 4));
                ctx.stroke();
                ctx.fillText(Math.round(v / g.labelDivisor).toString(),
                             c + Math.cos(a) * (r - 42), c + Math.sin(a) * (r - 42));
            }
        }
    }

    // Value arc
    Canvas {
        id: arc
        anchors.fill: parent
        property real shown: g.valid ? g.clamped : 0
        onShownChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d");
            const c = width / 2, r = width / 2 - 14;
            ctx.reset();
            if (!g.valid || shown <= 0) return;
            const rad = d => d * Math.PI / 180;
            ctx.lineCap = "round";
            ctx.lineWidth = 10;
            ctx.strokeStyle = shown >= g.redFrom ? "#ff3b30" : "#3fb6ff";
            ctx.beginPath();
            ctx.arc(c, c, r, rad(g.startDeg), rad(g.startDeg + g.sweepDeg * shown / g.maxValue));
            ctx.stroke();
        }
    }

    // Needle
    Rectangle {
        objectName: "needle"
        visible: g.valid
        width: 4
        height: g.size / 2 - 40
        radius: 2
        color: "#ff6b3d"
        x: g.size / 2 - width / 2
        y: g.size / 2 - height
        transformOrigin: Item.Bottom
        rotation: g.startDeg + 90 + g.sweepDeg * g.clamped / g.maxValue
        antialiasing: true
    }
    Rectangle {
        width: 18; height: 18; radius: 9
        anchors.centerIn: parent
        color: "#2a3440"
    }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.verticalCenter
        anchors.topMargin: 30
        Text {
            objectName: "valueText"
            anchors.horizontalCenter: parent.horizontalCenter
            text: g.valueText
            color: g.valid ? "#f2f5f8" : "#5d6875"
            font.pixelSize: 54
            font.bold: true
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: g.unit
            color: "#7f8c99"
            font.pixelSize: 18
        }
    }
}
