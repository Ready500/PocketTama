import QtQuick 2.6
Rectangle {
    property alias label: glyph.text
    property bool hamburger: false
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
        spacing: 4
        Repeater {
            model: 3
            Rectangle { width: 20; height: 2; radius: 1; color: "#d9e9df" }
        }
    }
    Text { id: glyph; visible: !parent.hamburger; anchors.centerIn: parent; color: "#d9e9df"; font.pixelSize: 25 }
    MouseArea { id: click; anchors.fill: parent; onClicked: parent.clicked() }
}
