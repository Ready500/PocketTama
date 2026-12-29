import QtQuick 2.6
import Sailfish.Silica 1.0
import "Style.js" as Style

// One full-screen surface: no Silica PageStack or second system navigation row.
Item {
    id: surface
    // TextBase supports a standalone editor with no ApplicationWindow transform.
    readonly property var __silica_applicationwindow_instance: undefined
    property var view: controllerView
    property alias entries: list
    property alias tiles: grid
    property alias editor: field
    property alias info: about
    readonly property int gap: Theme.paddingMedium
    readonly property int margin: Theme.horizontalPageMargin
    readonly property int body: Math.max(Style.bodySize, Theme.fontSizeMedium)
    readonly property int keyHeight: Math.max(Style.softKeyHeight, Theme.itemSizeSmall)
    readonly property int keyWidth: Math.min(width / 3, Math.max(Style.softKeyWidth, Theme.itemSizeMedium))

    Rectangle {
        visible: !view.inPet
        anchors.fill: parent
        color: Theme.primaryColor.r > 0.5 ? "#101618" : "#f1f5f4"

        PageHeader {
            id: heading
            width: parent.width
            height: Math.max(Theme.itemSizeSmall, caption.implicitHeight + 2 * surface.gap)
            Label {
                id: caption
                anchors.centerIn: parent
                width: parent.width - 2 * surface.margin
                horizontalAlignment: Text.AlignHCenter
                text: view.menuTitle
                textFormat: Text.PlainText
                color: Theme.highlightColor
                font.pixelSize: Math.max(Style.headerSize, Theme.fontSizeLarge)
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
        }
        Label {
            id: warning
            visible: view.screen === "backgroundWarning"
            anchors.top: heading.bottom
            x: surface.margin
            width: parent.width - 2 * x
            text: view.warningText
            wrapMode: Text.Wrap
            font.pixelSize: surface.body
        }
        Item {
            id: area
            anchors.top: warning.visible ? warning.bottom : heading.bottom
            anchors.bottom: parent.bottom
            anchors.bottomMargin: surface.keyHeight
            width: parent.width
            clip: true

            SilicaListView {
                id: list
                objectName: "menuList"
                anchors.fill: parent
                visible: !view.libraryGridMode && view.screen !== "about" && view.screen !== "edit" && view.screen !== "softKeys" && view.screen !== "keyTest"
                model: visible ? view.rows : []
                keyNavigationWraps: false
                onCountChanged: if (count && currentIndex < 0) currentIndex = 0
                delegate: ListItem {
                    id: entry
                    width: list.width
                    contentHeight: Math.max(Theme.itemSizeMedium, Math.max(nameLabel.implicitHeight,
                        detail.implicitHeight, thumbnail.height) + 2 * surface.gap)
                    highlighted: down || list.currentIndex === index
                    onClicked: { list.currentIndex = index; view.select() }
                    Rectangle {
                        visible: entry.highlighted
                        width: Math.max(3, Theme.paddingSmall / 2)
                        height: parent.height
                        color: Theme.highlightColor
                    }
                    Image {
                        id: thumbnail
                        x: surface.margin
                        anchors.verticalCenter: parent.verticalCenter
                        source: modelData.preview
                        width: modelData.preview ? Theme.itemSizeSmall : 0
                        height: width
                        fillMode: Image.PreserveAspectFit
                    }
                    Label {
                        id: nameLabel
                        anchors.left: thumbnail.right
                        anchors.leftMargin: thumbnail.width ? surface.gap : 0
                        anchors.right: detail.left
                        anchors.rightMargin: surface.gap
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        textFormat: Text.PlainText
                        font.pixelSize: surface.body
                        color: entry.highlighted ? Theme.highlightColor : Theme.primaryColor
                        wrapMode: Text.Wrap
                    }
                    Label {
                        id: detail
                        width: Math.min(implicitWidth, list.width * 0.38)
                        anchors.right: parent.right
                        anchors.rightMargin: surface.margin
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        text: modelData.detail
                        textFormat: Text.PlainText
                        font.pixelSize: surface.body
                        color: entry.highlighted ? Theme.highlightColor : Theme.secondaryColor
                        wrapMode: Text.Wrap
                    }
                }
                VerticalScrollDecorator {}
            }
            SilicaGridView {
                id: grid
                objectName: "vPetLibraryGrid"
                anchors.fill: parent
                visible: view.libraryGridMode
                readonly property int columnsPerRow: Math.max(1, Math.min(2,
                    Math.floor(width / 184)))
                cellWidth: Math.floor(width / columnsPerRow)
                cellHeight: Math.max(176, Math.floor(height / 2))
                model: visible ? view.rows : []
                onCountChanged: if (count && currentIndex < 0) currentIndex = 0
                delegate: GridItem {
                    id: tile
                    highlighted: down || grid.currentIndex === index
                    onClicked: { grid.currentIndex = index; view.select() }
                    onPressAndHold: view.openLibraryMenu(index)
                    highlightedColor: "transparent"
                    readonly property bool chosen: grid.currentIndex === index
                    Accessible.name: modelData.name
                    Rectangle {
                        id: panel
                        anchors.fill: parent
                        anchors.margins: 6
                        radius: 17
                        color: tile.highlighted ? "#203e45" : "#1c262e"
                        border.width: tile.chosen ? 3 : 1
                        border.color: tile.chosen ? "#71e5cb" : "#35424b"
                        DeviceBadge {
                            anchors.top: parent.top
                            anchors.bottom: pet.top
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.margins: 9
                            device: modelData.pet || ""
                            title: modelData.name
                            preview: modelData.preview
                        }
                        Label {
                            id: pet
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 9
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: parent.width - 18
                            height: Math.round(Math.min(24, surface.body) * 2.6)
                            text: modelData.name
                            textFormat: Text.PlainText
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            font.pixelSize: Math.min(24, surface.body)
                            fontSizeMode: Text.Fit
                            minimumPixelSize: 15
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            color: tile.chosen ? "#a3f6e2" : "#edf5f6"
                            elide: Text.ElideRight
                        }
                    }
                }
                VerticalScrollDecorator {}
            }
            Label {
                anchors.centerIn: parent
                visible: view.libraryGridMode && !grid.count
                text: qsTr("No V-Pets yet")
                font.pixelSize: surface.body
            }
            SilicaFlickable {
                id: about
                visible: view.screen === "about"
                anchors.fill: parent
                contentHeight: credits.height
                Label {
                    id: credits
                    x: surface.margin
                    width: about.width - 2 * x
                    text: view.aboutHtml
                    textFormat: Text.RichText
                    wrapMode: Text.Wrap
                    font.pixelSize: surface.body
                    onLinkActivated: Qt.openUrlExternally(link)
                }
                VerticalScrollDecorator {}
            }
            Loader {
                anchors.fill: parent
                active: view.screen === "keyTest"
                source: "SilicaKeyTest.qml"
                onLoaded: item.done.connect(view.back)
            }
            Column {
                visible: view.screen === "softKeys"
                anchors.centerIn: parent
                width: parent.width - 2 * surface.margin
                spacing: Theme.paddingLarge
                Label {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    font.pixelSize: surface.body
                    text: view.softKeyRetry ? qsTr("Use two different, unassigned keys. Press the left dash key again.") :
                          view.pendingLeft ? qsTr("Press the right dash key for Menu.") :
                                             qsTr("Press the left dash key for Back / Library.")
                }
                Button {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Cancel")
                    onClicked: view.back()
                }
            }
            TextField {
                id: field
                visible: view.screen === "edit"
                width: parent.width
                maximumLength: 100
                font.pixelSize: surface.body
                EnterKey.onClicked: view.submit()
            }
            Button {
                visible: field.visible
                anchors.top: field.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Save")
                onClicked: view.submit()
            }
        }
    }

    // Keep the game touch targets aligned with the Pix shutter.
    BackgroundItem {
        objectName: "backSoftKey"
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: view.inPet ? Style.softKeyWidth : surface.keyWidth
        height: view.inPet ? Style.softKeyHeight : surface.keyHeight
        Accessible.name: view.inPet ? qsTr("Library") : qsTr("Back")
        onClicked: view.leftKey()
        SoftKeyIcon { anchors.centerIn: parent; ink: view.inPet ? "white" : Theme.primaryColor }
    }
    BackgroundItem {
        objectName: "menuSoftKey"
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: view.inPet ? Style.softKeyWidth : surface.keyWidth
        height: view.inPet ? Style.softKeyHeight : surface.keyHeight
        Accessible.name: qsTr("Menu")
        onClicked: view.rightKey()
        SoftKeyIcon { anchors.centerIn: parent; menu: true; ink: view.inPet ? "white" : Theme.primaryColor }
    }
}
