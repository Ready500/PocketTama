import QtQuick
import QtQuick.Window

Window {
    id: window
    visible: true
    visibility: Window.FullScreen
    width: Screen.width
    height: Screen.height
    color: "#101316"
    title: "PocketTama"

    Item {
        id: viewport
        anchors.fill: parent
        readonly property var insets: SafeArea.margins
        Item {
            id: safe
            anchors.fill: parent
            anchors.leftMargin: viewport.insets.left
            anchors.rightMargin: viewport.insets.right
            anchors.topMargin: viewport.insets.top
            anchors.bottomMargin: viewport.insets.bottom
            clip: true
            // Scale controls separately from the LCD fit. Never use panel pixels as dp.
            readonly property real unit: Math.max(0.8, Math.min(1.3,
                Math.max(0.9, width / 420), width / 350, height / 560))
            Emulator {
                id: content
                transformOrigin: Item.TopLeft
                scale: safe.unit
                width: Math.max(1, safe.width / scale)
                height: Math.max(1, safe.height / scale)
                pixelRatio: Screen.devicePixelRatio * scale
                onQuitRequested: mobile.minimize()
            }
        }
    }
}
