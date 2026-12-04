import QtQuick 2.6
import QtQuick.Window 2.2
import Sailfish.Silica 1.0
import Nemo.Notifications 1.0
import Nemo.DBus 2.0
import Nemo.KeepAlive 1.2

ApplicationWindow {
    id: window
    allowedOrientations: Orientation.Portrait
    DisplayBlanking {
        preventBlanking: app.options.keepScreenOn && Qt.application.state === Qt.ApplicationActive
    }
    KeepAlive {
        enabled: app.options.background
    }
    Notification {
        id: attention
        appName: "TamaEmu"
        summary: qsTr("Your Tamagotchi needs attention")
        body: app.model
        appIcon: "harbour-tamaemu"
    }
    Connections {
        target: app
        onCareRequested: attention.publish()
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
    initialPage: Component {
        Page {
            Emulator {
                anchors.fill: parent
                pixelRatio: Screen.devicePixelRatio
                quitToHome: true
                onQuitRequested: window.deactivate()
            }
        }
    }
    cover: Component {
        CoverBackground {
            Image {
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height) * 0.8
                height: width
                fillMode: Image.PreserveAspectFit
                source: parent.status === Cover.Active && app.displayOn && app.loaded && app.frame ?
                            "image://lcd/current?" + app.frame : ""
                smooth: false
                cache: false
            }
            Label {
                anchors.bottom: parent.bottom
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                truncationMode: TruncationMode.Fade
                text: app.loaded ? app.model : "TamaEmu"
            }
        }
    }
}



