import QtQuick 2.6
import QtMultimedia 5.5

// Render only the viewfinder into a private image behind the opaque Pix display.
Item {
    id: feed
    width: 320
    height: 240
    property int token: 0
    property bool pending: false
    Component.onCompleted: {
        token = pix.previewToken
        if (!token) return
        sensor.deviceId = pix.previewDevice
        sensor.start()
    }
    Component.onDestruction: sensor.stop()
    Camera {
        id: sensor
        cameraState: Camera.UnloadedState
        onError: pix.previewFailed(feed.token, errorString || qsTr("Camera unavailable"))
    }
    VideoOutput {
        id: finder
        anchors.fill: parent
        source: sensor
        fillMode: VideoOutput.PreserveAspectCrop
    }
    Timer {
        interval: 67
        repeat: true
        running: feed.token > 0 && feed.token === pix.previewToken && sensor.cameraState === Camera.ActiveState
        onTriggered: {
            if (feed.pending || finder.sourceRect.width <= 0 || finder.sourceRect.height <= 0) return
            feed.pending = true
            var request = feed.token
            if (!finder.grabToImage(function(result) {
                feed.pending = false
                if (request === pix.previewToken) pix.previewFrame(request, result.image)
            }, Qt.size(320, 240))) feed.pending = false
        }
    }
}
