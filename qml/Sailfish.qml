import QtQuick 2.6
import QtQuick.Window 2.2

import Nemo.Notifications 1.0
import Nemo.DBus 2.0
import Nemo.KeepAlive 1.2

Rectangle {
    id: window
    color: "black"
    DisplayBlanking {
        preventBlanking: app.options.keepScreenOn && Qt.application.state === Qt.ApplicationActive
    }
    property bool smartSleep: app.options.background && !app.options.forcedBackground
                              && pix.running && !pix.parked && !pix.paused && pix.alarmWaiting
    Loader {
        id: heartbeat
        active: window.smartSleep
        source: "PixHeartbeat.qml"
    }
    KeepAlive {
        enabled: app.options.background && (!window.smartSleep || heartbeat.status !== Loader.Ready)
    }
    Notification {
        id: attention
        appName: "Pocket Tama"
        summary: qsTr("Your Tamagotchi needs attention")
        body: app.model
        appIcon: "harbour-tamaemu"
    }
    Connections {
        target: app
        onCareRequested: attention.publish()
    }
    Notification {
        id: pixAttention
        appName: "Pocket Tama"
        appIcon: "harbour-tamaemu"
    }
    Connections {
        target: pix
        onCareCall: {
            if (app.options.notify) {
                pixAttention.summary = pix.model
                pixAttention.body = hungerSeconds && happinessSeconds ? qsTr("I'm hungry and want to play!")
                    : hungerSeconds ? qsTr("I'm hungry!") : qsTr("Let's play!")
                pixAttention.publish()
            }
        }
    }
    DBusInterface {
        bus: DBus.SystemBus
        service: "com.nokia.mce"
        path: "/com/nokia/mce/signal"
        iface: "com.nokia.mce.signal"
        signalsEnabled: true
        function display_status_ind(state) { app.setDisplayOn(state !== "off") }
    }
    DBusInterface {
        bus: DBus.SystemBus
        service: "com.nokia.mce"
        path: "/com/nokia/mce/request"
        iface: "com.nokia.mce.request"
        Component.onCompleted: call("get_display_status", undefined,
                                    function(state) { app.setDisplayOn(state !== "off") })
    }
    Loader {
        active: pix.previewToken > 0
        source: "SailfishCamera.qml"
        onStatusChanged: if (status === Loader.Error)
            pix.previewFailed(pix.previewToken, qsTr("Preview unavailable"))
    }
    // The Callback Silica page stack supplies its own softkey strip.
    Emulator {
        anchors.fill: parent
        pixelRatio: Screen.devicePixelRatio
        nativeMenus: true
        quitToHome: true
        pixDpadShutter: true
        onQuitRequested: window.Window.window.showMinimized()
    }
}
