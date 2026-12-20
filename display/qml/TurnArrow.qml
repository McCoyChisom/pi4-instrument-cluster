// TurnArrow.qml - turn indicator telltale (green arrow). The blink phase comes
// from cluster-core via CAN; this item only shows lit/unlit.
import QtQuick

Item {
    property bool pointsLeft: true
    property bool lit: false
    width: 56
    height: 40

    Canvas {
        anchors.fill: parent
        property bool on: parent.lit
        onOnChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            const w = width, h = height;
            ctx.save();
            if (!parent.pointsLeft) {
                ctx.translate(w, 0);
                ctx.scale(-1, 1);
            }
            ctx.beginPath();
            ctx.moveTo(4, h / 2);
            ctx.lineTo(24, 4);
            ctx.lineTo(24, 13);
            ctx.lineTo(w - 4, 13);
            ctx.lineTo(w - 4, h - 13);
            ctx.lineTo(24, h - 13);
            ctx.lineTo(24, h - 4);
            ctx.closePath();
            ctx.fillStyle = on ? "#2fd06b" : "#1c242e";
            ctx.fill();
            ctx.restore();
        }
    }
}
