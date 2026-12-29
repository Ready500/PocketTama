import QtQuick 2.6

Rectangle {
    id: overlay
    objectName: "catchUpOverlay"
    anchors.fill: parent
    z: 8
    color: Qt.rgba(0, 0, 0, 0.7)
    readonly property real side: Math.min(width, height)
    Accessible.role: Accessible.StaticText
    property int percent: 0
    property real speedFactor: 0
    Accessible.name: caption.text + " " + progress.text
    Column {
        anchors.centerIn: parent
        spacing: Math.max(3, overlay.side * 0.035)
        Rectangle {
            id: clock
            anchors.horizontalCenter: parent.horizontalCenter
            width: 1.25 * Math.min(66, overlay.side * 0.23)
            height: width
            radius: width / 2
            color: "transparent"
            border.width: Math.max(1, Math.round(width * 0.064))
            border.color: "white"
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: clock.height * 0.21
                width: clock.border.width
                height: clock.height * 0.32
                radius: width / 2
                color: "white"
            }
            Rectangle {
                x: clock.width / 2 - height / 2
                y: clock.height / 2 - height / 2
                width: clock.width * 0.25
                height: clock.border.width
                radius: height / 2
                rotation: 32
                transformOrigin: Item.Left
                antialiasing: true
                color: "white"
            }
        }
        Text {
            id: caption
            anchors.horizontalCenter: parent.horizontalCenter
            text: qsTr("Catching up")
            font.bold: true
            font.pixelSize: Math.round(1.25 * Math.min(28, Math.max(8, overlay.side * 0.095)))
            color: "white"
            style: Text.Raised
            styleColor: "#80000000"
        }
        Text {
            id: progress
            objectName: "catchUpPercent"
            anchors.horizontalCenter: parent.horizontalCenter
            text: overlay.percent + "%" + (overlay.speedFactor > 0
                  ? "  ·  " + overlay.speedFactor.toFixed(2) + "×" : "")
            color: "white"
            font.bold: true
            font.pixelSize: caption.font.pixelSize
        }
    }
}
