import QtQuick 2.6
import "Style.js" as Style

FocusScope {
    id: view
    objectName: "pixView"
    property int progressPercent: 0
    property bool dpadShutter: false
    property var navigationKeys: []
    signal menuRequested()
    property int held: 0
    readonly property bool catchingUp: pix.catchUpSeconds > 0
    property int padLevels: 0
    onCatchingUpChanged: if (catchingUp) { held = 0; padLevels = 0 }
    function sendLevels() {
        pix.setButtons(held | padLevels | (photo.pressed ? 8 : 0))
    }
    property int displayMode: 1
    property real pixelRatio: 1
    property bool showButtons: true
    property bool showLabel: true
    property url plateSource
    readonly property real dpr: Math.max(pixelRatio, 0.01)

    function cycleCamera() {
        if (!pix.cameras.length) return
        pix.selectCamera(pix.cameraIndex + 1 < pix.cameras.length ? pix.cameraIndex + 1 : (dpadShutter ? 0 : -1))
    }

    function keyBit(key) {
        if (key === Qt.Key_Select ||
                (dpadShutter && (key === Qt.Key_Return || key === Qt.Key_Enter))) return 8
        if (key === Qt.Key_1) return 1
        if (key === Qt.Key_2 || key === Qt.Key_Enter || key === Qt.Key_Return) return 2
        if (key === Qt.Key_3) return 4
        if (key === Qt.Key_Space || key === Qt.Key_Camera) return 8
        return 0
    }

    Keys.onPressed: {
        if (navigationKeys.indexOf(event.key) >= 0) { event.accepted = false; return }
        if (catchingUp) {
            event.accepted = keyBit(event.key) !== 0 || event.key === Qt.Key_Left ||
                    event.key === Qt.Key_Right || event.key === Qt.Key_Up || event.key === Qt.Key_Down
            return
        }
        var bit = keyBit(event.key)
        if (event.key === Qt.Key_Left || event.key === Qt.Key_Right ||
                event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            if (!event.isAutoRepeat)
                pads.swiped(event.key === Qt.Key_Left ? 0 : event.key === Qt.Key_Right ? 1 : 2)
            event.accepted = true
        } else if (bit) {
            if (!event.isAutoRepeat) {
                var button = bit === 8 ? 3 : bit === 4 ? 2 : bit === 2 ? 1 : 0
                pix.tap(button)
                held |= bit
                sendLevels()
            }
            event.accepted = true
        } else if (event.key === Qt.Key_0 || event.key === Qt.Key_C) {
            if (!event.isAutoRepeat) cycleCamera()
            event.accepted = true
        } else if (event.key === Qt.Key_Escape) {
            menuRequested()
            event.accepted = true
        }
    }
    Keys.onReleased: {
        if (navigationKeys.indexOf(event.key) >= 0) { event.accepted = false; return }
        var bit = keyBit(event.key)
        if (bit && !event.isAutoRepeat) {
            held &= ~bit
            sendLevels()
            event.accepted = true
        }
    }
    onActiveFocusChanged: if (!activeFocus) {
        held = 0
        padLevels = 0
        if (pads) pads.clearContacts()
        pix.setButtons(0)
    }

    Rectangle { anchors.fill: parent; color: "#171d25" }
    Column {
        anchors.top: parent.top
        width: view.width

        Item {
            width: parent.width
            id: header
            height: 29
            Rectangle {
                id: sourceSelector
                objectName: "pixSourceSelector"
                anchors.right: parent.right
                anchors.rightMargin: 6
                visible: pix.cameras.length > 0
                width: visible ? Math.max(0, deviceTitle.x - 12) : 0
                height: parent.height
                radius: 5
                color: "#334056"
                Text {
                    anchors.fill: parent
                    anchors.margins: 6
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideRight
                    text: pix.cameraIndex >= 0 ? pix.cameras[pix.cameraIndex] : qsTr("Camera")
                    color: "white"; font.pixelSize: Style.bodySize
                }
                MouseArea { anchors.fill: parent; onClicked: view.cycleCamera() }
            }

            Text {
                id: deviceTitle
                objectName: "deviceTitle"
                anchors.centerIn: parent
                width: 2 * Math.floor(parent.width * (sourceSelector.visible ? 0.29 : 0.48))
                horizontalAlignment: Text.AlignHCenter
                fontSizeMode: Text.HorizontalFit
                minimumPixelSize: 12
                elide: Text.ElideRight
                visible: view.showLabel || pix.paused
                text: pix.paused ? qsTr("Paused") : pix.model
                color: "white"
                font.pixelSize: Style.headerSize
            }
        }

        Item {
            readonly property real fit: Math.min(width, height)
            readonly property bool framed: plate.status === Image.Ready
            width: parent.width
            height: Math.max(0, view.height - header.height - cameraControls.height
                             - (view.showButtons ? pads.height : 0) - (notice.visible ? notice.height : 0))
            Image {
                id: plate
                objectName: "pixFaceplate"
                // Fit the rectangular opening to a square LCD. Leave one
                // logical unit of overlap for PNG and raster rounding.
                width: Math.max(0, lcd.width - 1) * 2042 / 1167
                height: Math.max(0, lcd.height - 1) * 1926 / 1212
                fillMode: Image.Stretch
                anchors.centerIn: parent
                anchors.alignWhenCentered: false
                source: view.displayMode === 2 ? view.plateSource : ""
            }
            Image {
                id: lcd
                Rectangle {
                    visible: pix.timingEnabled && !view.catchingUp
                    width: parent.width
                    height: timingLabel.implicitHeight + width * 0.02
                    color: "#cc000000"
                    Text {
                        id: timingLabel
                        anchors.centerIn: parent
                        width: parent.width * 0.97
                        text: pix.timingText
                        color: "white"
                        font.pixelSize: Math.max(1, Math.floor(parent.width / 23))
                        fontSizeMode: Text.HorizontalFit
                        minimumPixelSize: 1
                        horizontalAlignment: Text.AlignHCenter
                    }
                }
                CatchUpOverlay { visible: view.catchingUp; percent: view.progressPercent }
                objectName: "pixLcd"
                Component.onCompleted: pix.attachDisplay(lcd)
                readonly property real framedFit: Math.min(parent.width * 1167 / 2042,
                                                           parent.height * 1212 / 1926)
                width: view.displayMode === 0 ? 128 / view.dpr :
                       Math.floor((parent.framed ? framedFit : parent.fit) * view.dpr) / view.dpr
                height: width
                x: (parent.width - width) / 2 + (parent.framed ? plate.width * (1018 / 2042 - 0.5) : 0)
                y: (parent.height - height) / 2 + (parent.framed ? plate.height * (990 / 1926 - 0.5) : 0)
                fillMode: Image.PreserveAspectFit
                smooth: false
                cache: false
                source: pix.frame > 0 ? "image://pix/current?" + pix.frame : ""
            }
            MouseArea {
                objectName: "pixGestureSurface"
                anchors.fill: parent
                enabled: !view.catchingUp && !pix.paused
                preventStealing: true
                property point origin
                property bool sent: false
                property bool startedOnLcd: false
                onPressed: {
                    sent = false
                    origin = Qt.point(mouse.x, mouse.y)
                    startedOnLcd = mouse.x >= lcd.x && mouse.x < lcd.x + lcd.width &&
                                   mouse.y >= lcd.y && mouse.y < lcd.y + lcd.height
                }
                function checkSwipe(point) {
                    if (sent) return
                    var dx = point.x - origin.x
                    var dy = point.y - origin.y
                    var threshold = Math.max(16, Math.min(30, height * 0.075))
                    if (Math.max(Math.abs(dx), Math.abs(dy)) < threshold) return
                    var vertical = Math.abs(dy) > Math.abs(dx)
                    // The surrounding faceplate also accepts a downward
                    // stroke. Direction 2 uses the physical A+B+C gesture.
                    if (!startedOnLcd && !(vertical && dy > 0)) return
                    sent = true
                    pads.swiped(vertical ? 2 : (dx > 0 ? 1 : 0))
                }
                onPositionChanged: if (pressed) checkSwipe(mouse)
                onReleased: checkSwipe(mouse)
            }
        }

        PetButtons {
            id: pads
            // Leave room for a full-width square when the button arc can fit.
            maxDiameter: Math.max(42, Math.min(53, Math.floor(
                (view.height - view.width - header.height - cameraControls.height - 12) / 1.24)))
            height: diameter + arc + 12
            enabled: !view.catchingUp && !pix.paused
            objectName: "pixTouchButtons"
            anchors.horizontalCenter: parent.horizontalCenter
            availableWidth: view.width
            visible: view.showButtons
            pressedMask: view.held
            swipeEnabled: true
            contactLevels: true
            onLevelMaskChanged: {
                view.padLevels = levelMask
                view.sendLevels()
            }
            onSwiped: pix.swipe(direction)
        }

        Text {
            id: notice
            font.pixelSize: Style.bodySize
            width: parent.width
            text: pix.status
            visible: text.length > 0
            color: "#f6d174"; wrapMode: Text.Wrap
        }
        Item {
            id: cameraControls
            width: parent.width
            height: Style.softKeyHeight
            TapMenu {
                id: photo
                enabled: !view.catchingUp
                objectName: "pixShutter"
                anchors.horizontalCenter: parent.horizontalCenter
                y: (parent.height - height) / 2
                width: 96
                height: 44
                radius: 5
                color: pressed ? "#4c6878" : "#334056"
                Accessible.name: qsTr("Photo")
                Rectangle {
                    anchors.centerIn: parent
                    anchors.verticalCenterOffset: 1
                    width: 26; height: 18; radius: 4
                    color: "#eaf4f5"
                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: -3; width: 12; height: 5; radius: 2
                        color: parent.color
                    }
                    Rectangle {
                        anchors.centerIn: parent
                        width: 12; height: 12; radius: 6
                        color: photo.color
                        Rectangle {
                            anchors.centerIn: parent
                            width: 8; height: 8; radius: 4
                            color: "transparent"; border.color: "#eaf4f5"
                        }
                    }
                }
                activateOnPress: true
                onPressedChanged: if (!pressed) view.sendLevels()
                onClicked: {
                    pix.tap(3)
                    if (pressed) view.sendLevels()
                }
            }
        }

    }
}
