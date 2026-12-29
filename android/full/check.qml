import QtQuick
QtObject {
    Component.onCompleted: {
        let root = Qt.application.arguments[Qt.application.arguments.length-1]
        for (let file of ["Desktop","DesktopMenus","Emulator","PixView","PetButtons","DeviceBadge","TapMenu","CatchUpOverlay","SoftKeyIcon"]) {
            let item = Qt.createComponent(root+"/"+file+".qml")
            console.log(file, item.status === Component.Ready ? "OK" : item.errorString())
        }
        Qt.callLater(Qt.quit)
    }
}
