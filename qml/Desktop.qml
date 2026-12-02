import QtQuick 2.6
import QtQuick.Window 2.2
Window {
    id: window
    visible: true
    width: content.width * zoomFactor
    height: content.height * zoomFactor
    minimumWidth: 240
    minimumHeight: 320
    color: "#101116"
    title: "TamaEMU Ultimate"
    property int zoomFactor: 2

    function toggleZoom() {
        if (visibility === Window.Maximized || visibility === Window.FullScreen)
            showNormal()
        zoomFactor = zoomFactor === 1 ? 2 : 1
        width = content.width * zoomFactor
        height = content.height * zoomFactor
    }

    Shortcut { sequence: "F8"; autoRepeat: false; onActivated: window.toggleZoom() }
    Shortcut { sequence: "Meta+F8"; autoRepeat: false; onActivated: window.toggleZoom() }

    Emulator {
        id: content
        width: 480
        height: 640
        anchors.centerIn: parent
        scale: Math.min(window.width / width, window.height / height)
        // Keep the emulated LCD raster fixed when doubling the desktop view.
        pixelRatio: Screen.devicePixelRatio * scale / window.zoomFactor
        onQuitRequested: window.close()
    }
}
