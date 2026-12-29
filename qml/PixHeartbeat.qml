import QtQuick 2.6
import Nemo.KeepAlive 1.2

Item {
    PeriodicBackgroundProcessing {
        id: heartbeat
        interval: 60
        enabled: true
        onActiveChanged: if (active) {
            pix.checkAlarm()
            release.restart()
        }
    }
    Timer {
        id: release
        interval: 1000
        onTriggered: heartbeat.active = false
    }
}
