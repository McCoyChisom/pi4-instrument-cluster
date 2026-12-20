// Main.qml - instrument-cluster layout (1280x480).
// All values come from the `cluster` context property (ClusterModel).
// No timing or decision logic here: blink phase, faults and modes are
// computed by cluster-core and arrive over CAN.
import QtQuick
import QtQuick.Window

Window {
    id: root
    width: 1280
    height: 480
    visible: true
    color: "#0b0e13"
    title: "cluster-display"

    readonly property color dimColor: "#26303b"
    readonly property bool noData: cluster.gaugesStale && cluster.telltalesStale

    // ---- Telltale strip --------------------------------------------------------
    Row {
        id: telltales
        anchors.top: parent.top
        anchors.topMargin: 18
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 14

        TurnArrow { objectName: "ttLeft"; pointsLeft: true; lit: cluster.turnLeft }
        Telltale { objectName: "ttLow"; label: "LOW"; litColor: "#2fd06b"; lit: cluster.lowBeam }
        Telltale { objectName: "ttHigh"; label: "HIGH"; litColor: "#2f7dff"; lit: cluster.highBeam }
        Telltale { objectName: "ttHazard"; label: "HAZARD"; litColor: "#ff3b30"; lit: cluster.hazard }
        Telltale { objectName: "ttMil"; label: "CHECK ENGINE"; litColor: "#ffb020"; lit: cluster.mil }
        Telltale { objectName: "ttEcu"; label: "ECU DATA"; litColor: "#ff3b30"; lit: cluster.ecuFault }
        Telltale { objectName: "ttInput"; label: "INPUT"; litColor: "#ffb020"; lit: cluster.inputFault }
        TurnArrow { objectName: "ttRight"; pointsLeft: false; lit: cluster.turnRight }
    }

    // ---- Gauges ------------------------------------------------------------------
    Gauge {
        id: speedGauge
        objectName: "speedGauge"
        anchors.left: parent.left
        anchors.leftMargin: 70
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 30
        size: 360
        maxValue: 240
        majorStep: 20
        redFrom: 1000
        value: cluster.speedKph
        valid: cluster.speedValid
        valueText: cluster.speedValid ? Math.round(cluster.speedKph).toString() : "--"
        unit: "km/h"
    }

    Gauge {
        id: rpmGauge
        objectName: "rpmGauge"
        anchors.right: parent.right
        anchors.rightMargin: 70
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: 30
        size: 360
        maxValue: 8000
        majorStep: 1000
        labelDivisor: 1000
        redFrom: 6500
        value: cluster.rpm
        valid: cluster.rpmValid
        valueText: cluster.rpmValid ? cluster.rpm.toString() : "--"
        unit: "rpm"
    }

    // ---- Centre panel ------------------------------------------------------------
    Column {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: 40
        spacing: 16
        width: 300

        Text {
            objectName: "modeText"
            anchors.horizontalCenter: parent.horizontalCenter
            text: cluster.coreModeName
            font.pixelSize: 26
            font.bold: true
            color: cluster.coreMode === 1 ? "#7f8c99" : (cluster.coreMode === 2 ? "#ffb020" : "#ff3b30")
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: cluster.telltalesStale ? "IGNITION --" : (cluster.ignition ? "IGNITION ON" : "IGNITION OFF")
            font.pixelSize: 16
            color: "#7f8c99"
        }

        // Coolant bar: 40..130 degC
        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 6
            Text {
                objectName: "coolantText"
                anchors.horizontalCenter: parent.horizontalCenter
                text: "COOLANT " + (cluster.coolantValid ? cluster.coolantC + " °C" : "--")
                font.pixelSize: 16
                color: cluster.coolantValid && cluster.coolantC >= 115 ? "#ff3b30" : "#c9d4df"
            }
            Rectangle {
                width: 220; height: 10; radius: 5
                color: root.dimColor
                Rectangle {
                    height: parent.height; radius: 5
                    width: cluster.coolantValid
                           ? parent.width * Math.max(0, Math.min(1, (cluster.coolantC - 40) / 90)) : 0
                    color: cluster.coolantC >= 115 ? "#ff3b30" : "#2fd06b"
                }
            }
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: cluster.canLinkUp ? "" : "CAN LINK DOWN"
            font.pixelSize: 16
            font.bold: true
            color: "#ff3b30"
        }
    }

    // ---- Data-lost overlay ---------------------------------------------------------
    Rectangle {
        objectName: "noDataBanner"
        visible: root.noData
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        width: 420; height: 44; radius: 8
        color: "#3a1215"
        border.color: "#ff3b30"
        Text {
            anchors.centerIn: parent
            text: "CLUSTER DATA LOST"
            color: "#ff6b60"
            font.pixelSize: 20
            font.bold: true
        }
    }
}
