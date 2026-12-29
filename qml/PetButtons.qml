import QtQuick 2.6

Item {
    id: buttons
    property real availableWidth: parent.width
    property int pressedMask: 0
    property bool swipeEnabled: false
    // Pix contacts are levels. Hold very short taps for a scan, but release
    // immediately when handing a contact to the gesture sequencer.
    property bool contactLevels: false
    property int touchMask: 0
    property int levelMask: 0
    signal swiped(int direction)
    property real maxDiameter: 53
    readonly property real diameter: Math.min(maxDiameter, availableWidth * 0.145)
    readonly property real pitch: diameter * 1.55
    readonly property real arc: diameter * 0.24
    width: 2 * pitch + diameter + 12
    height: diameter + arc + 18
    Repeater {
        id: faces
        model: [qsTr("Button A"), qsTr("Button B"), qsTr("Button C")]
        Item {
            width: buttons.diameter + 12
            height: width
            x: index * buttons.pitch
            y: index === 1 ? buttons.arc : 0
            readonly property bool pressedNow: ((buttons.pressedMask | buttons.touchMask) & (1 << index)) !== 0
            readonly property bool down: pressedNow || feedback.running
            onPressedNowChanged: if (buttons.swipeEnabled && pressedNow) feedback.restart()
            Timer { id: feedback; interval: 80 }
            Accessible.role: Accessible.Button
            Accessible.name: modelData
            Rectangle {
                width: buttons.diameter
                height: width
                radius: width / 2
                anchors.centerIn: parent
                anchors.verticalCenterOffset: 2
                color: "#0b1110"
            }
            Rectangle {
                width: buttons.diameter - 3
                height: width
                radius: width / 2
                anchors.centerIn: parent
                anchors.verticalCenterOffset: down ? 2 : 0
                border.color: down ? "#273934" : "#596b63"
                gradient: Gradient {
                    GradientStop { position: 0.0; color: down ? "#485b53" : "#657b70" }
                    GradientStop { position: 0.45; color: down ? "#3d4d47" : "#50645b" }
                    GradientStop { position: 1.0; color: down ? "#273630" : "#3c4d45" }
                }
            }
            Timer {
                id: minimumContact
                interval: 80
                onTriggered: if (!(buttons.touchMask & (1 << index)))
                    buttons.levelMask &= ~(1 << index)
            }
            function startHold() { minimumContact.restart() }
            function stopHold() { minimumContact.stop() }
            function holding() { return minimumContact.running }
        }
    }

    // Bind each pointer to its original pad until release, even if it moves.
    // Publish one combined mask per event so a chord has no intermediate taps.
    MultiPointTouchArea {
        id: surface
        objectName: "petContacts"
        anchors.fill: parent
        minimumTouchPoints: 1
        maximumTouchPoints: 10
        mouseEnabled: true
        property var contacts: ({})
        property bool multiple: false
        property bool swipeSent: false

        function hit(x, y) {
            var pad = Math.round((x - (buttons.diameter + 12) / 2) / buttons.pitch)
            if (pad < 0 || pad >= 3) return -1
            var face = faces.itemAt(pad)
            return face && x >= face.x && x < face.x + face.width &&
                   y >= face.y && y < face.y + face.height ? pad : -1
        }
        function sync(cancel) {
            var mask = 0, count = 0
            for (var key in contacts) {
                mask |= 1 << contacts[key].pad
                ++count
            }
            if (count > 1) multiple = true
            var levels = mask
            for (var i = 0; i < 3; ++i) {
                var face = faces.itemAt(i)
                if (!face) continue
                var bit = 1 << i
                if (cancel || swipeSent) face.stopHold()
                else if (buttons.contactLevels && (mask & bit) && !(buttons.touchMask & bit))
                    face.startHold()
                if (face.holding()) levels |= bit
            }
            buttons.touchMask = mask
            buttons.levelMask = swipeSent ? 0 : levels
            if (!count) { multiple = false; swipeSent = false }
        }
        function begin(points) {
            for (var i = 0; i < points.length; ++i) {
                var p = points[i]
                var pad = hit(p.x, p.y)
                if (pad >= 0) contacts[p.pointId] = {pad:pad, x:p.x, y:p.y}
            }
            sync(false)
        }
        function move(points) {
            if (!buttons.swipeEnabled || multiple || swipeSent) return
            for (var i = 0; i < points.length; ++i) {
                var p = points[i], origin = contacts[p.pointId]
                if (!origin) continue
                var dx = p.x - origin.x, dy = p.y - origin.y
                if (Math.max(Math.abs(dx), Math.abs(dy)) < 24) continue
                swipeSent = true
                sync(true)
                buttons.swiped(Math.abs(dx) >= Math.abs(dy) ? (dx > 0 ? 1 : 0) : 2)
                return
            }
        }
        function finish(points) {
            move(points)
            for (var i = 0; i < points.length; ++i) delete contacts[points[i].pointId]
            sync(false)
        }
        function resetContacts() {
            contacts = ({})
            sync(true)
        }
        onPressed: begin(touchPoints)
        onUpdated: move(touchPoints)
        onReleased: finish(touchPoints)
        onCanceled: resetContacts()
        onEnabledChanged: if (!enabled) resetContacts()
        onVisibleChanged: if (!visible) resetContacts()
    }
    function clearContacts() { surface.resetContacts() }
}
