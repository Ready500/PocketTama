import QtQuick 2.6

// A matched pair of symbols, independent of the system font and its baseline.
Item {
    id: icon
    property bool menu: false
    property color ink: "white"
    width: 36
    height: 36
    Repeater {
        model: icon.menu ? 3 : 2
        Rectangle {
            width: icon.menu ? 30 : 21
            height: 4
            radius: 2
            color: icon.ink
            anchors.centerIn: parent
            anchors.verticalCenterOffset: icon.menu ? (index - 1) * 10 : (index ? 7 : -7)
            rotation: icon.menu ? 0 : (index ? 45 : -45)
            antialiasing: true
        }
    }
}
