// Telltale.qml - labelled lamp. Dim when off, coloured when lit.
import QtQuick

Rectangle {
    property string label: ""
    property color litColor: "#2fd06b"
    property bool lit: false

    width: Math.max(74, txt.implicitWidth + 24)
    height: 40
    radius: 8
    color: lit ? Qt.rgba(litColor.r, litColor.g, litColor.b, 0.18) : "transparent"
    border.color: lit ? litColor : "#26303b"
    border.width: 2

    Text {
        id: txt
        anchors.centerIn: parent
        text: parent.label
        color: parent.lit ? parent.litColor : "#3a4552"
        font.pixelSize: 15
        font.bold: true
    }
}
