import QtQuick 2.6
import "Style.js" as Style

Item {
    property var view: controllerView
    property alias entries: list
    property alias tiles: libraryGrid
    property alias editor: field
    property alias info: aboutPane
    TapMenu {
        objectName: "backSoftKey"
        z: 21
        width: Style.softKeyWidth
        height: Style.softKeyHeight
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        enabled: view.screen !== "library" || view.deviceActive || view.digimonCatchingUp || view.quitToHome
        opacity: enabled ? 1 : 0.35
        Repeater {
            model: [-1, 1]
            Rectangle {
                anchors.centerIn: parent
                anchors.verticalCenterOffset: modelData * 4 * Style.softKeyScale
                scale: Style.softKeyScale
                width: 13; height: 2; radius: 1
                color: "#d9e9df"
                rotation: modelData * 45
                antialiasing: true
            }
        }
        Accessible.name: view.inPet ? qsTr("Library") : qsTr("Back")
        onClicked: view.leftKey()
    }
    TapMenu {
        objectName: "menuSoftKey"
        z: 21
        width: Style.softKeyWidth
        height: Style.softKeyHeight
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        hamburger: true
        label: view.screen === "library" ? qsTr("Library Menu") : qsTr("Menu")
        onClicked: view.rightKey()
    }
    Item {
        anchors.fill: parent
        anchors.bottomMargin: Style.softKeyHeight
        visible: !view.inPet
        Text {
            id: title
            horizontalAlignment: Text.AlignHCenter
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.right: header.left
            anchors.verticalCenter: header.verticalCenter
            text: view.menuTitle
            color: "#d9e9df"
            font.pixelSize: Style.headerSize
            elide: Text.ElideLeft
        }
        Item {
            id: header
            anchors.right: parent.right
            width: 14
            height: 42
        }
        Text {
            id: backgroundWarning
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 14
            visible: view.screen === "backgroundWarning"
            text: view.warningText
            wrapMode: Text.WordWrap
            color: "#d9e9df"
            font.pixelSize: Style.bodySize
        }
        TextInput {
            id: field
            visible: view.screen === "edit"
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 14
            font.pixelSize: Style.bodySize
            color: "#ffffff"
            selectionColor: "#507963"
            selectByMouse: true
            maximumLength: 100
            clip: true
            onAccepted: view.submit()
        }
        TapMenu {
            visible: field.visible
            anchors.top: field.bottom
            anchors.right: parent.right
            label: "✓"
            onClicked: view.submit()
        }
        Flickable {
            id: aboutPane
            visible: view.screen === "about"
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 14
            contentHeight: aboutText.height
            clip: true
            Text {
                id: aboutText
                width: aboutPane.width
                wrapMode: Text.WordWrap
                color: "#d9e9df"
                linkColor: "#9bd5bb"
                font.pixelSize: Style.bodySize
                textFormat: Text.RichText
                text: view.aboutHtml
                onLinkActivated: Qt.openUrlExternally(link)
            }
        }
        GridView {
            id: libraryGrid
            objectName: "vPetLibraryGrid"
            visible: view.libraryGridMode
            anchors.top: header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 10
            clip: true
            readonly property int columnsPerRow: 3
            cellWidth: Math.floor(width / columnsPerRow)
            cellHeight: height / 3
            model: visible ? view.rows : []
            onCountChanged: if (currentIndex < 0 && count) currentIndex = 0
            delegate: Item {
                id: petTile
                width: libraryGrid.cellWidth
                height: libraryGrid.cellHeight
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 3
                    radius: 5
                    readonly property bool selected: libraryGrid.currentIndex === index
                    color: selected ? "#2b453c" : "#161e20"
                    border.width: selected ? 3 : 1
                    border.color: selected ? "#7affe0" : "#34453e"
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 14
                        spacing: 5
                        Item {
                            id: lcdPreview
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: Math.min(parent.width, Math.max(0, petTile.height - petName.height - 25))
                            height: width
                            Rectangle {
                                anchors.centerIn: screenshot
                                width: screenshot.paintedWidth
                                height: screenshot.paintedHeight
                                visible: screenshot.status === Image.Ready
                                color: "#b9c3aa"
                            }
                            Image {
                                id: screenshot
                                anchors.fill: parent
                                source: modelData.preview
                                smooth: false
                                cache: false
                                fillMode: Image.PreserveAspectFit
                            }
                            Text {
                                anchors.centerIn: parent
                                visible: screenshot.status !== Image.Ready
                                text: "◇"
                                color: "#9eb5aa"
                                font.pixelSize: 24
                            }
                        }
                        Text {
                            id: petName
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            color: "#edf6f1"
                            text: modelData.name
                            font.pixelSize: Style.bodySize
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { libraryGrid.currentIndex = index; view.select() }
                    onPressAndHold: view.openLibraryMenu(index)
                }
            }
        }
        Text {
            visible: view.screen === "library" && view.rows.length === 0
            anchors.centerIn: libraryGrid
            text: qsTr("No V-Pets yet")
            color: "#d9e9df"
            font.pixelSize: Style.bodySize
        }
        ListView {
            id: list
            objectName: "menuList"
            anchors.top: backgroundWarning.visible ? backgroundWarning.bottom : header.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            clip: true
            visible: view.screen !== "edit" && view.screen !== "about" && !view.libraryGridMode

            model: view.rows
            onCountChanged: if (currentIndex < 0 && count) currentIndex = 0
            delegate: Rectangle {
                width: list.width
                height: Math.max(50, Math.max(entryName.implicitHeight, detail.implicitHeight) + 12)
                readonly property bool selected: list.currentIndex === index
                color: selected ? "#2b453c" : "#101316"
                Rectangle {
                    visible: parent.selected
                    width: 5
                    height: parent.height - 8
                    anchors.verticalCenter: parent.verticalCenter
                    radius: 2
                    color: "#7affe0"
                }
                Image {
                    id: thumbnail
                    anchors.left: parent.left
                    anchors.leftMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    width: visible ? 34 : 0
                    height: 34
                    visible: source.toString() !== ""
                    source: modelData.preview
                    fillMode: Image.PreserveAspectFit
                }
                Text {
                    id: detail
                    width: Math.min(implicitWidth, parent.width * 0.4)
                    horizontalAlignment: Text.AlignRight
                    wrapMode: Text.Wrap
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.detail
                    color: "#9eb5aa"
                    font.pixelSize: Style.bodySize
                }
                Text {
                    id: entryName
                    anchors.left: thumbnail.right
                    anchors.leftMargin: thumbnail.visible ? 10 : 0
                    anchors.right: detail.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.name
                    wrapMode: Text.Wrap
                    color: "#edf6f1"
                    font.pixelSize: Style.bodySize
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { list.currentIndex = index; view.select() }
                }
            }
        }
    }
}
