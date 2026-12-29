import QtQuick 2.6
import Sailfish.Silica 1.0

Item {
    id: panel
    objectName: "callbackKeyTest"
    signal done()
    property int serial: 0
    readonly property int lineSize: Math.min(Math.max(18, Theme.fontSizeSmall), Math.floor(width / 22))
    readonly property int margin: Theme.paddingMedium
    Component.onCompleted: app.setKeyTest(true)
    Component.onDestruction: app.setKeyTest(false)

    ListModel { id: history }
    Connections {
        target: app
        onKeyTestEvent: {
            if (repeat && !pressed) return
            for (var i = 0; i < history.count; ++i) {
                var old = history.get(i)
                if (old.qt === qtCode && old.scan === scanCode && old.vk === virtualCode && old.held) {
                    if (repeat) history.setProperty(i, "repeats", old.repeats + 1)
                    else if (!pressed) history.setProperty(i, "held", false)
                    if (repeat || !pressed) return
                }
            }
            if (!pressed || repeat) return
            if (history.count === 32) history.remove(0)
            panel.serial++
            history.append({ number: panel.serial, qt: qtCode, scan: scanCode, vk: virtualCode,
                             held: true, repeats: 0 })
            events.positionViewAtEnd()
        }
    }

    Label {
        id: hint
        x: panel.margin
        width: parent.width - 2 * x
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        font.pixelSize: panel.lineSize
        text: qsTr("Press left dash, right dash, up, down, left, right, OK. Tap Done to exit.")
    }
    Row {
        id: headings
        anchors.top: hint.bottom
        anchors.topMargin: Theme.paddingSmall
        width: parent.width
        Repeater {
            model: ["#", "Qt", "Scan", "Virtual", qsTr("State")]
            Label {
                width: panel.width * [0.09, 0.27, 0.16, 0.27, 0.21][index]
                text: modelData
                font.pixelSize: panel.lineSize
                horizontalAlignment: Text.AlignHCenter
                color: Theme.highlightColor
            }
        }
    }
    SilicaListView {
        id: events
        objectName: "keyHistory"
        anchors.top: headings.bottom
        anchors.bottom: actions.top
        width: parent.width
        clip: true
        model: history
        delegate: Row {
            id: eventRow
            width: events.width
            height: Math.max(panel.lineSize + 6, Math.min(Theme.itemSizeSmall, events.height / 7))
            readonly property bool down: model.held
            readonly property var values: [model.number, model.qt, model.scan, model.vk,
                model.repeats ? (down ? "↓ " : "↑ ") + model.repeats : down ? qsTr("Down") : qsTr("Up")]
            Repeater {
                model: 5
                Label {
                    width: panel.width * [0.09, 0.27, 0.16, 0.27, 0.21][index]
                    height: eventRow.height
                    text: String(eventRow.values[index])
                    font.pixelSize: panel.lineSize
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 10
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    color: eventRow.down ? Theme.highlightColor : Theme.primaryColor
                }
            }
        }
        VerticalScrollDecorator {}
    }
    Row {
        id: actions
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: panel.margin
        Button {
            width: panel.width * 0.42
            text: qsTr("Clear")
            onClicked: { history.clear(); panel.serial = 0 }
        }
        Button {
            width: panel.width * 0.42
            text: qsTr("Done")
            onClicked: panel.done()
        }
    }
}
