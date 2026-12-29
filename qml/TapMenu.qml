import QtQuick 2.6
import "Style.js" as Style
Rectangle {
    property alias label: glyph.text
    property bool hamburger: false
    readonly property bool pressed: click.pressed
    property bool activateOnPress: false
    signal clicked()
    width: 42
    height: 42
    color: click.pressed ? "#42574d" : "transparent"
    Accessible.role: Accessible.Button
    Accessible.name: label
    Accessible.onPressAction: clicked()
    Column {
        anchors.centerIn: parent
        visible: parent.hamburger
        scale: Style.softKeyScale
        spacing: 4
        Repeater {
            model: 3
            Rectangle { width: 20; height: 2; radius: 1; color: "#d9e9df" }
        }
    }
    Text { id: glyph; visible: !parent.hamburger; anchors.centerIn: parent; color: "#d9e9df"; font.pixelSize: 25 }
    MouseArea {
        id: click
        anchors.fill: parent
        onPressed: if (parent.activateOnPress) parent.clicked()
        onClicked: if (!parent.activateOnPress) parent.clicked()
    }
}
