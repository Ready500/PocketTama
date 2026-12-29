import QtQuick 2.6
import "Style.js" as Style

FocusScope {
    id: view
    objectName: "emulatorView"
    focus: true
    signal quitRequested()
    property bool quitToHome: false
    property real pixelRatio: 1
    property string screen: app.loaded ? "play" : "library"
    property string directory: app.home
    property string purpose: "rom"
    property string selectedFile: ""
    property var selectedModel: ({})
    property string confirmation: ""
    property var libraryTarget: null
    property int libraryIndex: 0
    readonly property bool libraryGridMode: screen === "library"
    property var afterDigimon: null
    property bool pixDpadShutter: false
    property string editPurpose: ""

    Loader {
        id: pixView
        anchors.fill: parent
        z: 20
        active: view.screen === "pix"
        onLoaded: item.forceActiveFocus()
        sourceComponent: PixView {
            displayMode: app.options.mode
            pixelRatio: view.pixelRatio
            dpadShutter: view.pixDpadShutter
            progressPercent: view.progressPercent
            navigationKeys: [view.bindings[7], view.bindings[8], view.quitToHome ? Qt.Key_Escape : Qt.Key_Back]
            showButtons: app.options.touch
            showLabel: app.options.label
            plateSource: view.faceplateImage(view.effectiveFaceplate)
            onMenuRequested: view.go("menu")
        }
    }
    property int capture: -1
    property int pendingLeft: 0
    property bool softKeyRetry: false
    property int keyboard: 0
    property int touch: 0
    property bool angelTap: false
    property string statusText: ""
    readonly property bool pixAvailable: typeof pix !== "undefined"
    readonly property bool pixActive: pixAvailable && pix.running && !pix.parked
    property var afterPix: null
    readonly property bool deviceActive: pixActive || digimon.running || app.loaded
    readonly property bool digimonCatchingUp: digimon.running && digimon.catchUpSeconds > 0
    readonly property bool catchingUp: pixActive ? pix.catchUpSeconds > 0 :
                                       digimon.running ? digimonCatchingUp : app.loaded && app.backlog > 0
    // Keep progress outside the Pix loader so reopening the game preserves it.
    readonly property int secondsLeft: pixActive ? pix.catchUpSeconds :
                                       digimon.running ? digimon.catchUpSeconds : app.backlog
    property int replayTotal: 0
    onSecondsLeftChanged: replayTotal = secondsLeft > 0 ? Math.max(replayTotal, secondsLeft) : 0
    readonly property int progressPercent: replayTotal > 0 ?
        Math.max(0, Math.min(99, Math.floor(100 * (replayTotal - secondsLeft) / replayTotal))) : 0
    onCatchingUpChanged: if (catchingUp) {
        keyboard = 0
        touch = 0
        angelTap = false
        if (ageBoostHeld) setAgeBoost(false)
    }
    readonly property var rows: menuRows()
    readonly property var bindings: app.options.bindings
    // Keep the saved image indices stable when changing their display names.
    readonly property var faceplates: ["4cdd847f_original", "35c86163_original", "a02015cd_original",
                                       "cdc6cae7_original", "d8000770_original", "dca28926_original",
                                       "de1a3c3f_original"]
    readonly property bool tamagotchiDisplay: app.loaded || classicTamaDisplay || connectionDisplay
    readonly property string effectiveFaceplate: app.options.deviceFaceplate || app.options.globalFaceplate || ""
    readonly property bool connectionDisplay: digimon.running && digimon.connection
    readonly property bool classicTamaDisplay: digimon.running && digimon.classicTama
    readonly property string backdropKey: classicTamaDisplay ? "tamaClassicBackdrop"
                                        : connectionDisplay ? "tamaConnectionBackdrop" : "digimonBackdrop"
    readonly property string backdropTitle: classicTamaDisplay ? qsTr("Tamagotchi Background")
                                          : connectionDisplay ? qsTr("Connection Background")
                                          : qsTr("Digimon Background")
    readonly property var backdropNames: classicTamaDisplay
        ? ["gen_1", "gen_2", "angel", "rdy500_1", "rdy500_2", "rdy500_3", "rdy500_4",
           "rdy500_5", "rdy500_6", "rdy500_7", "rdy500_8"]
        : connectionDisplay
        ? ["akai", "rdy500_butterfly", "rdy500_clouds", "rdy500_forest", "rdy500_nature_gift",
           "rdy500_planets", "rdy500_sky"]
        : ["Default", "Field 1", "Field 4", "Field 2", "Field 3", "Desert", "Park", "Mountain"]
    readonly property int backdropCount: backdropNames.length
    readonly property int backdropIndex: Number(app.options[backdropKey])
    readonly property int backdropDefault: classicTamaDisplay
        ? (digimon.modelId === "tamaang" ? 2 : digimon.modelId === "tamag2" ? 1 : 0) : 0
    readonly property int backdrop: backdropIndex >= 0 && backdropIndex < backdropCount
                                    ? backdropIndex : backdropDefault
    readonly property int backdropIntensity: Math.max(0, Math.min(100, Number(app.options.backdropIntensity)))
    readonly property bool monochromeDisplay: digimon.running && (digimon.monochrome || connectionDisplay)
    readonly property var lcdColors: [qsTr("Dark Gray"), qsTr("Black"), qsTr("Strawberry"),
                                      qsTr("Sunflower"), qsTr("Mint"), qsTr("Orange"),
                                      qsTr("Tokyo Sunrise"), qsTr("Peach Blossom"), qsTr("Twilight"),
                                      qsTr("Cyber Neon Night"), qsTr("Blue to Magenta"), qsTr("Pink to Lime")]
    readonly property var names: [qsTr("Button A"), qsTr("Button B"),
                                  qsTr("Button C"), qsTr("Menu"),
                                  qsTr("Display"), qsTr("Sound"), qsTr("Fast Forward (Hold)"),
                                  qsTr("Back / Library"), qsTr("Menu (right)")]
    readonly property var ageSpeeds: [1, 2, 4, 5, 10, 30, 60, 0]
    function speedLabel(speed) { return Number(speed) === 0 ? qsTr("Unlimited") : speed + "×" }

    function row(label, action, detail, preview, pet) {
        return { name: label, run: action, detail: detail || "", preview: preview || "", pet: pet || "" }
    }
    function faceplateImage(name) {
        return app.options.localArtwork && faceplates.indexOf(name) >= 0 ? "qrc:/tama/faceplates/" + name + ".png" : ""
    }
    function faceplateLabel(name) {
        return name === "off" ? qsTr("Off") : name || qsTr("Use App Setting")
    }
    function backdropName(index) {
        return backdropNames[index]
    }
    function backdropImage(index) {
        if (!app.options.localArtwork) return ""
        if (classicTamaDisplay || connectionDisplay)
            return "qrc:/tama/backgrounds/" + (classicTamaDisplay ? "Gen_1-3/" : "connection/")
                    + backdropName(index) + ".png"
        return "qrc:/digimon/backgrounds/" + index + ".png"
    }
    function resumeDevice() {
        if (pixActive) go("pix")
        else if (deviceActive) go(digimon.running ? "digimonPlay" : "play")
    }
    function switchDevice(action) {
        if (app.switching || afterDigimon || afterPix) return
        go("loading")
        if (pixActive) {
            pix.savePreview()
            pix.park()
            action()
        } else if (digimon.busy) {
            afterDigimon = action
            digimon.stop()
        } else action()
    }
    function openPix(firmware) {
        if (pixActive && firmware === pix.firmware) { resumeDevice(); return }
        switchDevice(function() {
            app.closeDevice()
            if (pix.resumeSession(firmware)) {
                app.rememberPet(pix.libraryKey)
                pix.setSpeed(Number(app.options.fastForward))
                pix.setKeepDisplayOn(!!app.options.keepDisplayOn)
                go("pix")
            } else {
                var start = function() { go(pix.start(firmware) ? "pix" : "library") }
                if (pix.running) stopPixForChange(start)
                else start()
            }
        })
    }
    function stopPixForChange(action) {
        go("loading")
        afterPix = action
        pix.stop()
    }
    Connections {
        target: view.pixAvailable ? pix : null
        onChanged: if (!pix.running && view.afterPix) pixSwitchTimer.start()
        onSessionReady: {
            if (pix.parked) return
            app.rememberPet(pix.libraryKey)
            pix.setSpeed(Number(app.options.fastForward))
            pix.setKeepDisplayOn(!!app.options.keepDisplayOn)
        }
    }
    Timer {
        id: pixSwitchTimer
        interval: 0
        onTriggered: {
            var action = view.afterPix
            view.afterPix = null
            if (action) action()
        }
    }
    function openTama(id) {
        if (app.loaded && app.currentId === id) { resumeDevice(); return }
        switchDevice(function() { app.start(id) })
    }
    function openDigimon(id, archive, english) {
        if (digimon.running && digimon.modelId === id && !archive) { resumeDevice(); return }
        switchDevice(function() {
            app.closeDevice()
            var options = app.optionsFor("digimon/" + id)
            digimon.setVolume(options.mute ? 0 : options.volume)
            digimon.setLcdShadow(options.lcdShadow)
            digimon.setLcdColor(options.lcdColor)
            digimon.setAudioSmoothing(options.audioSmoothing)
            digimon.setKeepDisplayOn(options.keepDisplayOn)
            digimon.setAgeSpeed(Number(options.fastForward))
            digimon.setEnglish(english === undefined ? options.digimonEnglish : english)
            digimon.start(id, archive || "")
            if (id === "digimon" && english !== undefined && digimon.running)
                app.deviceOption("digimonEnglish", english)
        })
    }
    function openLibraryMenu(index) {
        libraryIndex = Math.max(0, index)
        libraryTarget = rows[index] && rows[index].pet ? rows[index] : null
        go("libraryMenu")
    }
    function changeLibraryDevice() {
        var key = libraryTarget.pet
        var remove = confirmation === "erase"
        var id = key.slice(key.indexOf("/") + 1)
        if (key.indexOf("tama/") === 0) {
            if (remove) app.remove(id)
            else app.resetProfile(id)
            go("library")
            return
        }
        if (key.indexOf("pix/") === 0) {
            var changePix = function() {
                if (pix.changeProfile(id, remove) && remove) app.forgetPet(key)
                go("library")
            }
            if (pix.running) stopPixForChange(changePix)
            else changePix()
            return
        }
        var selected = digimon.busy && digimon.modelId === id
        var change = function() {
            if (remove) {
                if (digimon.erase(id)) app.forgetPet(key)
            } else if (digimon.resetState(id) && selected) {
                digimon.start(id, "")
            }
            go("library")
        }
        if (selected) switchDevice(change)
        else change()
    }
    Component.onCompleted: {
        if (app.lastPet.indexOf("digimon/") === 0)
            openDigimon(app.lastPet.slice(8), "")
        else if (pixAvailable && app.lastPet === pix.libraryKey && pix.firmware)
            openPix(pix.firmware)
    }
    function setAgeBoost(enabled) {
        ageBoostHeld = enabled
        app.setAgeBoost(enabled)
        digimon.setAgeSpeed(enabled ? 30 : Number(app.options.fastForward))
        if (pixActive) pix.setSpeed(enabled ? 30 : Number(app.options.fastForward))
    }

    property bool ageBoostHeld: false

    property bool deviceMenu: false
    function go(where) {
        pendingLeft = 0
        softKeyRetry = false
        if (where === "menu" || where === "libraryMenu") deviceMenu = where === "menu"
        view.setAgeBoost(false)
        keyboard = 0
        touch = 0
        capture = -1
        if (where === "library") {
            app.savePreview()
            digimon.savePreview()
            if (pixActive) pix.savePreview()
        }
        screen = where
        var selection = where === "library" && rows.length ? Math.max(0, Math.min(libraryIndex, rows.length - 1)) : 0
        if (!menus.item) return
        list.currentIndex = selection
        libraryGrid.currentIndex = selection
        if (where === "edit") {
            field.forceActiveFocus()
        } else {
            // A FocusScope can retain the hidden Silica TextField's editor.
            // Drop its entire loader branch before routing arrows to the grid.
            menus.focus = false
            if (where === "pix" && pixView.item) pixView.item.forceActiveFocus()
            else view.forceActiveFocus()
        }
    }
    readonly property bool inPet: screen === "pix" || screen === "play" || screen === "digimonPlay"
    function leftKey() {
        if (inPet) go("library")
        else if (screen === "library") {
            if (deviceActive || digimonCatchingUp) resumeDevice()
            else if (quitToHome) quitRequested()
        } else back()
    }
    function rightKey() {
        if (screen === "softKeys" || screen === "keyTest") { back(); return }
        if (capture >= 0) { capture = -1; return }
        if (screen === "loading" && !digimonCatchingUp) return
        if (screen === "library") openLibraryMenu(libraryGrid.currentIndex)
        else if (screen === "menu" || screen === "libraryMenu") back()
        else if (inPet || screen === "loading" || (deviceMenu && deviceActive)) go("menu")
        else go("libraryMenu")
    }
    function back() {
        if (capture >= 0) { capture = -1; return }
        if (screen === "loading") {
            if (digimonCatchingUp) go("menu")
            return
        }
        if (screen === "play" || screen === "digimonPlay") { go("menu"); return }
        if (screen === "files" && directory !== app.parentPath(directory)) {
            directory = app.parentPath(directory)
            list.currentIndex = 0
        } else if (screen === "files") go(purpose === "pix" ? "new" : purpose === "connection" ? "classicTama" :
                                           purpose === "rom" ? "colorTama" : isArchiveCategory(purpose) ? purpose : "deviceSettings")
        else if (screen === "globalFaceplates") go("settings")
        else if (screen === "deviceFaceplates") go(pixActive ? "pixSettings" : "deviceSettings")
        else if (screen === "digimonLanguage") go("files")
        else if (screen === "colorTama" || isArchiveCategory(screen)) go("new")
        else if (screen === "libraryMenu") go("library")
        else if (screen === "hardwareReset") go(pixActive ? "pixSettings" : "deviceSettings")
        else if (screen === "confirm" || screen === "settings" || screen === "new") go("libraryMenu")
        else if (screen === "backgroundWarning") go("settings")
        else if (screen === "edit") go(editPurpose === "rename" ? "deviceSettings" : "files")
        else if (screen === "models") go("files")
        else if (screen === "ageSpeed") go(pixActive ? "pixSettings" : "deviceSettings")
        else if (screen === "bindings" || screen === "about" || screen === "softKeys" || screen === "keyTest") go("settings")
        else if (screen === "backdrops" || screen === "backdropStrength" || screen === "lcdColors") go("deviceSettings")
        else if (screen === "library") {
            if (deviceActive || digimonCatchingUp) go("menu")
            else openLibraryMenu(-1)
        } else if (screen !== "menu") go(deviceActive ? "menu" : "library")
        else resumeDevice()
    }
    function isArchiveCategory(category) {
        return category === "classicTama" || category === "classicDigi" || category === "colorDigi"
    }
    function browse(task) {
        purpose = task
        directory = app.documents || app.home
        go("files")
    }
    function exporting() { return purpose === "export" }
    function edit(task, text) {
        editPurpose = task
        field.text = text
        go("edit")
        field.selectAll()
    }
    function submit() {
        if (!field.text.trim()) return
        if (editPurpose === "rename") {
            app.rename(app.currentId, field.text)
            go("deviceSettings")
        } else if (field.text.indexOf("/") < 0 && field.text.indexOf("\\") < 0 &&
                   field.text !== "." && field.text !== "..") {
            var filename = field.text
            var extension = ".tamasave"
            if (filename.slice(-extension.length) !== extension) filename += extension
            app.exportSave(directory + "/" + filename)
            go("deviceSettings")
        }
    }
    function switchMode() { app.deviceOption("mode", (app.options.mode + 1) % 3) }
    function toggle(key) { app.deviceOption(key, !app.options[key]) }
    function flag(key) { return app.options[key] ? qsTr("On") : qsTr("Off") }
    function move(delta) {
        if (screen === "about") {
            var pane = menus.item.info
            pane.contentY = Math.max(0, Math.min(pane.contentHeight - pane.height, pane.contentY + delta * pane.height / 2))
        } else if (list.count > 0) {
            list.currentIndex = (list.currentIndex + delta + list.count) % list.count
            list.positionViewAtIndex(list.currentIndex, ListView.Contain)
        }
    }
    function select() {
        var index = libraryGridMode ? libraryGrid.currentIndex : list.currentIndex
        if (index >= 0 && index < rows.length) {
            if (libraryGridMode) libraryIndex = index
            rows[index].run()
        }
    }

    function sendButtons() {
        if (catchingUp) return
        if (screen === "digimonPlay") digimon.buttons(keyboard | touch | (angelTap ? 8 : 0))
        else app.setButtons(keyboard | touch)
    }
    onKeyboardChanged: sendButtons()
    onTouchChanged: sendButtons()
    onActiveFocusChanged: if (!activeFocus) {
        keyboard = 0
        touch = 0
        view.setAgeBoost(false)
    }

    Keys.onPressed: {
        if (nativeMenus && (event.key === Qt.Key_F1 || event.key === Qt.Key_F2)) {
            event.accepted = false
            return
        }
        if (screen === "softKeys") {
            event.accepted = true
            if (event.isAutoRepeat) return
            if (pendingLeft === 0) {
                pendingLeft = event.key
                softKeyRetry = false
            } else if (app.bindSoftKeys(pendingLeft, event.key)) {
                go("settings")
            } else {
                pendingLeft = 0
                softKeyRetry = true
            }
            return
        }
        var action = bindings.indexOf(event.key)
        var confirm = event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Select
        var left = action === 7 || (action < 0 && (event.key === Qt.Key_Back ||
                    event.key === Qt.Key_Context1 || (quitToHome && screen !== "edit" &&
                    (event.key === Qt.Key_Escape || event.key === Qt.Key_Backspace))))
        var right = action === 8 || (action < 0 && (event.key === Qt.Key_Menu ||
                    event.key === Qt.Key_Context2 || event.key === Qt.Key_Context4))
        if (screen === "edit" && event.key !== Qt.Key_Escape && !left && !right) return
        if (capture >= 0) {
            if (!event.isAutoRepeat) {
                if (capture < 7 && (event.key === Qt.Key_Escape || event.key === Qt.Key_Back)) capture = -1
                else { app.keyBinding(capture, event.key); capture = -1 }
            }
            event.accepted = true
        } else if (left || right) {
            if (!event.isAutoRepeat) {
                if (left) leftKey()
                else rightKey()
            }
            event.accepted = true
        } else if (inPet && catchingUp && ((action >= 0 && action < 3) || action === 6)) {
            event.accepted = true
        } else if (action === 6 && (screen === "play" || screen === "pix" ||
                                   (screen === "digimonPlay" && digimon.canSetAgeSpeed))) {
            if (!event.isAutoRepeat) view.setAgeBoost(true)
            event.accepted = true
        } else if ((screen === "play" || screen === "digimonPlay") && action >= 0 && action < 3) {
            if (!event.isAutoRepeat) keyboard |= (1 << action)
            event.accepted = true
        } else if (action === 3 || event.key === Qt.Key_Escape) {
            if (!event.isAutoRepeat) back()
            event.accepted = true
        } else if ((screen === "play" || screen === "digimonPlay") &&
                   (action === 4 || action === 5 || confirm)) {
            if (!event.isAutoRepeat) {
                if (action === 4) switchMode()
                else if (action === 5) toggle("mute")
                else go("menu")
            }
            event.accepted = true
        } else if (libraryGridMode && (event.key === Qt.Key_Up || event.key === Qt.Key_Down ||
                   event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            if (libraryGrid.count > 0) {
                var cell = libraryGrid.currentIndex
                var columns = libraryGrid.columnsPerRow
                if (event.key === Qt.Key_Up && cell >= columns) cell -= columns
                if (event.key === Qt.Key_Down && (Math.floor(cell / columns) + 1) * columns < libraryGrid.count)
                    cell = Math.min(cell + columns, libraryGrid.count - 1)
                if (event.key === Qt.Key_Left && cell % columns > 0) --cell
                if (event.key === Qt.Key_Right && cell % columns < columns - 1 && cell + 1 < libraryGrid.count) ++cell
                libraryGrid.currentIndex = cell
                libraryGrid.positionViewAtIndex(libraryGrid.currentIndex, GridView.Contain)
            }
            event.accepted = true
        } else if (screen !== "play" && screen !== "digimonPlay" && screen !== "edit") {
            if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                move(event.key === Qt.Key_Up ? -1 : 1)
                event.accepted = true
            } else if (confirm || event.key === Qt.Key_Right) {
                if (!event.isAutoRepeat) select()
                event.accepted = true
            } else if (event.key === Qt.Key_Left) {
                if (!event.isAutoRepeat) back()
                event.accepted = true
            }
        }
    }
    Keys.onReleased: {
        var action = bindings.indexOf(event.key)
        if (action === 6) {
            if (!event.isAutoRepeat) view.setAgeBoost(false)
            event.accepted = true
        } else if (action >= 0 && action < 3 && (screen === "play" || screen === "digimonPlay")) {
            if (!event.isAutoRepeat) keyboard &= ~(1 << action)
            event.accepted = true
        }
    }

    Connections {
        target: Qt.application
        onStateChanged: if (Qt.application.state !== Qt.ApplicationActive) {
            view.keyboard = 0
            view.touch = 0
            view.setAgeBoost(false)
        }
    }
    Connections {
        target: digimon
        onStarted: {
            app.rememberPet("digimon/" + digimon.modelId)
            if (view.screen === "loading") view.go("digimonPlay")
        }
        onChanged: {
            if (digimon.notice) { view.statusText = digimon.notice; noticeTimer.restart() }
            if (!digimon.busy && view.afterDigimon) {
                var action = view.afterDigimon
                view.afterDigimon = null
                action()
            } else if (!digimon.busy && (view.screen === "digimonPlay" ||
                                         (!view.deviceActive && (view.screen === "deviceSettings" ||
                                                                  view.screen === "backdrops" || view.screen === "backdropStrength" || view.screen === "lcdColors")) ||
                                         (view.screen === "loading" && digimon.notice))) view.go("library")
        }
    }
    Connections {
        target: app
        onSessionOpened: view.go("play")
        onDisplayChanged: if (!app.displayOn) {
            view.keyboard = 0
            view.touch = 0
        }
        onChanged: {
            digimon.setAudioSmoothing(app.options.audioSmoothing)
            if (view.pixActive) pix.setKeepDisplayOn(!!app.options.keepDisplayOn)
            if (view.pixActive) pix.setSpeed(view.ageBoostHeld ? 30 : Number(app.options.fastForward))
            if (digimon.running && app.lastPet === "digimon/" + digimon.modelId) {
                digimon.setVolume(app.options.mute ? 0 : app.options.volume)
                digimon.setLcdShadow(app.options.lcdShadow)
                digimon.setLcdColor(app.options.lcdColor)
                digimon.setKeepDisplayOn(app.options.keepDisplayOn)
                digimon.setAgeSpeed(view.ageBoostHeld ? 30 : Number(app.options.fastForward))
            }
            if (app.notice !== view.statusText) {
                view.statusText = app.notice
                if (app.notice) noticeTimer.restart()
            }
            if ((!app.loaded && view.screen === "play") ||
                   (view.screen === "loading" && !app.switching && app.notice)) view.go("library")
        }
    }

    Rectangle { anchors.fill: parent; color: "#101316" }

    Item {
        id: play
        anchors.fill: parent
        readonly property bool digimonPlaying: view.screen === "digimonPlay"
        visible: view.screen === "play" || digimonPlaying
        readonly property bool controls: app.options.touch
        readonly property real availableHeight: height - (controls ? buttons.height : 0)
        readonly property real usableHeight: Math.max(0, availableHeight - 2 * Math.max(controls ? 0 : Style.softKeyHeight, caption.height))
        readonly property bool pixelPerfect: app.options.mode === 0
        readonly property bool faceplateMode: app.options.mode === 2
        readonly property real frameWidthLimit: Math.max(0, Math.min(width - 16, usableHeight * 2042 / 1926))
        readonly property real frameHeightLimit: frameWidthLimit * 1926 / 2042
        Item {
            width: parent.width
            height: parent.height
            clip: true
            Image {
                id: faceplate
                objectName: "displayFaceplate"
                readonly property bool framed: status === Image.Ready
                // The opening follows the final, pixel-aligned LCD dimensions.
                // A one-unit underlap covers rounding differences across the PNGs.
                width: Math.max(0, lcd.width - 1) * 2042 / 1167
                height: Math.max(0, lcd.height - 1) * 1926 / 1212
                fillMode: Image.Stretch
                x: lcd.x + lcd.width / 2 - width * 1018 / 2042
                y: lcd.y + lcd.height / 2 - height * 990 / 1926
                source: play.faceplateMode && play.visible && view.tamagotchiDisplay
                    ? view.faceplateImage(view.effectiveFaceplate) : ""
                smooth: true
                mipmap: true

            }
        }
        Rectangle {
            anchors.fill: lcd
            visible: play.digimonPlaying && view.monochromeDisplay
            color: "white"
        }
        Image {
            id: printedBackground
            objectName: "printedLcdBackground"
            anchors.fill: lcd
            visible: play.digimonPlaying && (digimon.monochrome || view.connectionDisplay)
            mipmap: view.connectionDisplay || view.classicTamaDisplay
            sourceSize: (view.connectionDisplay || view.classicTamaDisplay) ? Qt.size(468, 468) : Qt.size(0, 0)
            source: visible ? view.backdropImage(view.backdrop) : ""
        }
        Rectangle {
            anchors.fill: printedBackground
            visible: printedBackground.status === Image.Ready && printedBackground.visible
            color: Qt.rgba(1, 1, 1, 1 - view.backdropIntensity / 100)
        }
        Image {
            id: lcd
            objectName: "lcdImage"
            source: play.digimonPlaying ? (digimon.frame ? "image://digimon/current?" + digimon.frame : "") :
                    play.visible && app.loaded && app.frame ? "image://lcd/current?" + app.frame : ""
            cache: false
            smooth: false
            mipmap: false
            readonly property real dpr: view.pixelRatio > 0 ? view.pixelRatio : 1
            readonly property real nativeWidth: sourceSize.width || 128
            readonly property real nativeHeight: sourceSize.height || 128
            readonly property bool fitInsideFrame: faceplate.framed
            readonly property real fit: Math.min(Math.floor((fitInsideFrame ? play.frameWidthLimit * 1167 / 2042 : play.width) * dpr) / nativeWidth,
                                                  Math.floor((fitInsideFrame ? play.frameHeightLimit * 1212 / 1926 : play.usableHeight) * dpr) / nativeHeight)
            // Use one physical screen pixel per pixel of the rendered LCD image.
            readonly property real scalePixels: play.pixelPerfect ? 1 : Math.max(0, fit)
            width: Math.floor(nativeWidth * scalePixels + 0.00001) / dpr
            height: Math.floor(nativeHeight * scalePixels + 0.00001) / dpr
            readonly property real frameOffsetX: fitInsideFrame ? faceplate.width * (1018 / 2042 - 0.5) : 0
            readonly property real frameOffsetY: fitInsideFrame ? faceplate.height * (990 / 1926 - 0.5) : 0
            x: Math.round(((play.width - width) / 2 + frameOffsetX) * dpr) / dpr
            y: Math.round(((play.availableHeight - height) / 2 + frameOffsetY) * dpr) / dpr
        }
        MouseArea {
            anchors.fill: lcd
            enabled: !view.catchingUp && play.digimonPlaying && digimon.modelId === "tamaang"
            Accessible.name: qsTr("Tap Sensor")
            onPressedChanged: { view.angelTap = pressed; view.sendButtons() }
        }
        CatchUpOverlay {
            anchors.fill: lcd
            visible: play.visible && view.catchingUp
            percent: view.progressPercent
            speedFactor: view.pixActive ? pix.catchUpSpeed : 0
        }
        Text {
            id: caption
            objectName: "deviceTitle"
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            anchors.horizontalCenter: parent.horizontalCenter
            z: 2
            y: (lcd.fitInsideFrame ? faceplate.y : lcd.y) - height
            height: visible ? implicitHeight + 8 : 0
            visible: app.options.label || (play.digimonPlaying ? digimon.paused : app.paused)
            text: play.digimonPlaying ? (digimon.paused ? qsTr("Paused") : digimon.title) :
                                        app.paused ? qsTr("Paused") : app.model
            font.pixelSize: Style.headerSize
            color: "white"
        }
        PetButtons {
            id: buttons
            z: 2
            visible: play.controls
            enabled: !view.catchingUp
            y: faceplate.framed
                ? Math.min(play.height - height,
                           Math.max(lcd.y + lcd.height + 4, faceplate.y + faceplate.height - height * 0.72))
                : play.height - height
            anchors.horizontalCenter: parent.horizontalCenter
            availableWidth: play.width
            onLevelMaskChanged: view.touch = levelMask
        }
    }

    // Keep platform controls outside the game viewport. Only one surface exists.
    Loader {
        id: menus
        anchors.fill: parent
        z: 21
        property var controllerView: view
        source: view.nativeMenus ? "SilicaMenus.qml" : "DesktopMenus.qml"
    }
    property bool nativeMenus: false
    readonly property var list: menus.item ? menus.item.entries : null
    readonly property var libraryGrid: menus.item ? menus.item.tiles : null
    readonly property var field: menus.item ? menus.item.editor : null
    readonly property string menuTitle: view.capture === 7 ? qsTr("Press the left key") :
            view.capture === 8 ? qsTr("Press the right key") : view.capture >= 0 ? qsTr("Press a key") : ({
                keyTest: qsTr("Key Test"), softKeys: qsTr("Set Up Softkeys"), menu: qsTr("Menu"), library: qsTr("V-Pet Library"), libraryMenu: qsTr("Library Menu"),
                classicTama: qsTr("Classic Tama"), colorTama: qsTr("Color Tama"), classicDigi: qsTr("Classic Digi"), colorDigi: qsTr("Color Digi"),
                new: qsTr("New V-Pet"), digimonLanguage: qsTr("Digimon V1 Language"), loading: qsTr("Opening V-Pet"), lcdColors: qsTr("LCD Color"),
                hardwareReset: qsTr("Press the reset button?"),
                confirm: view.libraryTarget ? (view.confirmation === "erase" ?
                         qsTr("Erase %1 and its save data?").arg(view.libraryTarget.name) :
                         qsTr("Reset %1?").arg(view.libraryTarget.name)) : view.confirmation === "erase" ? qsTr("Erase this device and its save data?") :
                         qsTr("Reset this device's save data?"), files: view.directory,
                models: qsTr("Firmware Model"), settings: qsTr("App Settings"), globalFaceplates: qsTr("Faceplate"), deviceFaceplates: qsTr("Faceplate"), deviceSettings: qsTr("Device Settings"), pixSettings: qsTr("Device Settings"),
                ageSpeed: qsTr("Fast Forward"), backgroundWarning: qsTr("Background Emulation"), bindings: qsTr("Key Bindings"), backdrops: view.backdropTitle, backdropStrength: qsTr("Background Intensity"),
                edit: view.editPurpose === "rename" ?
                    qsTr("Rename Device") : qsTr("Export Filename"), about: qsTr("About TamaEmu")
            })[view.screen] || ""
    readonly property string warningText: qsTr("Background emulation may use more battery and cause this device to warm up. Enable it at your own risk.")
    readonly property string aboutHtml: qsTr("<h3>PocketTama</h3>"
                      + "<p>A native Sailfish OS app for the Commodore Callback, by <b>Ready500</b>. "
                      + "TamaEmu runs locally using firmware you supply.</p>"
                      + "<h4>Emulation</h4>"
                      + "<ul>"
                      + "<li><b>Color Tamagotchi:</b> <a href='https://github.com/maragotchi/tamaemu'>TamaEmu by maragotchi</a>, "
                      + "via <a href='https://github.com/mameise/TamaEmu_Android/tree/4cd580a009268d05b3002ae93f4a52918e1c50ca'>mameise’s Android port</a> (core and DLC support).</li>"
                      + "<li><b>Gen 1, Gen 2, Angel and Digimon V1–V3:</b> <a href='https://github.com/jcrona/tamalib'>TamaLIB by Jean-Christophe Rona</a>, "
                      + "with Digimon input and buzzer fixes based on <a href='https://github.com/mameise/Paramix-Studio/tree/main/v1'>mameise’s V1Emu</a>.</li>"
                      + "<li><b>Connection V3:</b> <a href='https://github.com/mameise/Paramix-Studio/tree/main/v3'>mameise’s V3Emu</a>, based on "
                      + "<a href='https://github.com/azya52/BrickEmuPy'>BrickEmuPy by azya52</a>.</li>"
                      + "<li><b>Digimon Color:</b> Native GPCE4 core with a µ’nSP interpreter adapted from <a href='https://github.com/mamedev/mame/tree/mame0289'>MAME 0.289</a>. "
                      + "MAME’s Epson driver also served as a reference for the classic devices.</li>"
                      + "</ul>"
                      + "<h4>Libraries and references</h4>"
                      + "<ul>"
                      + "<li><a href='https://www.qt.io/'>Qt</a> and <a href='https://docs.sailfishos.org/'>Sailfish OS APIs</a> for the native app. "
                      + "<a href='https://github.com/richgel999/miniz/tree/3.0.2'>miniz by Rich Geldreich and contributors</a> reads firmware ZIPs.</li>"
                      + "<li>The classic Digimon English labels draw on the "
                      + "<a href='https://www.bandai.com/amfile/file/download/file/53/product/1276001/'>Bandai Digital Monster Ver.20th manual</a> "
                      + "and <a href='https://github.com/willmcginnis/digimon-vpet-1997-disassembly'>Will McGinnis’s firmware analysis</a>.</li>"
                      + "<li>The Connection icon sheet comes from Bandai’s manual. Background images were supplied for the project. "
                      + "Classic device LCD artwork comes from the firmware ZIPs you import.</li>"
                      + "</ul>"
                      + "<h4>Faceplates</h4>"
                      + "<p>Official Tamagotchi/Bandai artwork, edited by <a href='https://jellysnacks.carrd.co/#freebies'>JellySnacks</a>. "
                      + "The supplied sheets are from the Official Tamagotchi/Bandai Artwork - Edited collection. "
                      + "JellySnacks identifies that collection as an exception to the notice for original JellySnacks designs. "
                      + "See the creator’s site for the usage policy and copyright notice.</p>"
                      + "<p><b>Special thanks to the Tama community for all their work and effort.</b></p>"
                      + "<p>PocketTama is licensed under GNU GPL-3.0-or-later. "
                      + "See THIRD_PARTY_NOTICES.md for individual components and licenses. "
                      + "Independent project, unaffiliated with Bandai, Commodore or Jolla.</p>")

    function chooseBackdropOption(key, value) {
        return function() { app.deviceOption(key, value); go("deviceSettings") }
    }
    function menuRows() {
        var rows = []
        if (screen === "menu") {
            if (deviceActive || digimonCatchingUp)
                rows.push(row(qsTr("Resume"), resumeDevice, pixActive ? pix.model : digimon.running || digimonCatchingUp ? digimon.title : app.model))
            rows.push(row(qsTr("V-Pet Library"), function() { go("library") }))
            if (pixActive) {
                rows.push(row(qsTr("Device Settings"), function() { go("pixSettings") }))
                rows.push(row(qsTr("Save"), function() { pix.save() }))
                rows.push(row(pix.paused ? qsTr("Unpause Device") : qsTr("Pause Device"), function() {
                    pix.togglePause()
                    resumeDevice()
                }))
            } else if (deviceActive) {
                rows.push(row(qsTr("Device Settings"), function() { go("deviceSettings") }))
                rows.push(row(qsTr("Save"), function() {
                    if (!digimon.running) app.save()
                    else digimon.save()
                }))
                rows.push(row((digimon.running ? digimon.paused : app.paused) ?
                              qsTr("Unpause Device") : qsTr("Pause Device"), function() {
                    if (digimon.running) digimon.togglePause()
                    else app.togglePause()
                    resumeDevice()
                }))
            }
        } else if (screen === "new") {
            rows.push(row(qsTr("Classic Tama"), function() { go("classicTama") }))
            rows.push(row(qsTr("Color Tama"), function() { go("colorTama") }))
            rows.push(row(qsTr("Classic Digi"), function() { go("classicDigi") }))
            rows.push(row(qsTr("Color Digi"), function() { go("colorDigi") }))
            if (pixAvailable)
                rows.push(row(qsTr("Tamagotchi Pix"), function() { browse("pix") },
                              qsTr("Wave 2 / Party")))
        } else if (screen === "colorTama") {
            app.models.forEach(function(m) {
                rows.push(row(m.name, function() { selectedModel = m; browse("rom") }))
            })
        } else if (isArchiveCategory(screen)) {
            var category = screen
            var models = category === "classicTama" ? digimon.classicTamaModels :
                         digimon.models.filter(function(m) { return (m.id === "digicolr") === (category === "colorDigi") })
            models.forEach(function(m) {
                var installed = digimon.hasFirmware(m.id)
                rows.push(row(m.name, function() {
                    if (installed) openDigimon(m.id, "")
                    else { selectedModel = m; browse(category) }
                }, installed ? qsTr("In Library") : ""))
            })
            if (category === "classicTama") {
                rows.push(row(qsTr("Tamagotchi Connection V3"), function() {
                    if (digimon.hasFirmware("connectionv3")) openDigimon("connectionv3", "")
                    else browse("connection")
                }, digimon.hasFirmware("connectionv3") ? qsTr("In Library") : ""))
            }
        } else if (screen === "loading") {
            rows.push(row(view.digimonCatchingUp ?
                          qsTr("Catching up · %1%").arg(view.progressPercent) : qsTr("Starting"), function() {}))
        } else if (screen === "library") {
            if (pixAvailable) pix.profiles.forEach(function(p) {
                rows.push(row(p.name, function() { openPix(p.path) },
                              pixActive && pix.libraryKey === p.key ? qsTr("Active") : qsTr("Tamagotchi"),
                              p.image.toString(), p.key))
            })
            app.profiles.forEach(function(p) {
                rows.push(row(p.name, function() { openTama(p.id) },
                              app.loaded && app.currentId === p.id ? qsTr("Active") : p.device,
                              app.libraryPreview("tama/" + p.id).toString(), "tama/" + p.id))
            })
            if (digimon.hasFirmware("connectionv3"))
                rows.push(row(qsTr("Tamagotchi Connection V3"), function() { openDigimon("connectionv3", "") },
                              digimon.running && digimon.connection ? qsTr("Active") : qsTr("Tamagotchi"),
                              app.libraryPreview("digimon/connectionv3").toString(), "digimon/connectionv3"))
            digimon.models.concat(digimon.classicTamaModels).forEach(function(m) {
                if (digimon.hasFirmware(m.id))
                    rows.push(row(m.name, function() { openDigimon(m.id, "") },
                                  digimon.running && digimon.modelId === m.id ? qsTr("Active") : (m.id.indexOf("tama") === 0 ? qsTr("Tamagotchi") : qsTr("Digimon")),
                                  app.libraryPreview("digimon/" + m.id).toString(), "digimon/" + m.id))
            })

        } else if (screen === "libraryMenu") {
            rows.push(row(qsTr("New V-Pet"), function() { go("new") }))
            if (libraryTarget) {
                rows.push(row(qsTr("Delete Save Data"), function() { confirmation = "reset"; go("confirm") }, libraryTarget.name))
                rows.push(row(qsTr("Erase Device"), function() { confirmation = "erase"; go("confirm") }, libraryTarget.name))
            }
            rows.push(row(qsTr("App Settings"), function() { go("settings") }))
            rows.push(row(qsTr("Quit"), function() {
                if (quitToHome && deviceActive) resumeDevice()
                quitRequested()
            }, quitToHome ? qsTr("Return to Home") : ""))
        } else if (screen === "hardwareReset" && deviceActive) {
            rows.push(row(qsTr("Cancel"), function() { back() }))
            rows.push(row(qsTr("Hardware Reset"), function() {
                if (catchingUp) return
                var device = pixActive ? pix : digimon.running ? digimon : app
                if (device.paused) device.togglePause()
                device.hardwareReset()
                resumeDevice()
            }, digimon.running && digimon.modelId !== "connectionv3" ?
                qsTr("Clears RAM. Backup kept.") : qsTr("Keeps saved data")))
        } else if (screen === "confirm") {
            rows.push(row(qsTr("Cancel"), function() { back() }))
            rows.push(row(confirmation === "erase" ? qsTr("Erase Permanently") : qsTr("Reset"),
                          changeLibraryDevice))
        } else if (screen === "files") {
            var above = app.parentPath(directory)
            if (above !== directory)
                rows.push(row("..", function() { directory = above; list.currentIndex = 0 }))
            if (exporting())
                rows.push(row(qsTr("Save Here"), function() { edit("export", "TamaEmu") }))
            app.files(directory).forEach(function(f) {
                if ((!exporting() || f.directory) && (!isArchiveCategory(purpose) || f.directory || /\.zip$/i.test(f.name))
                        && (purpose !== "pix" || f.directory || /\.(zip|bin|u5)$/i.test(f.name))
                        && (purpose !== "connection" || f.directory || /\.bin$/i.test(f.name))) {
                    rows.push(row(f.name, function() {
                        if (f.directory) { directory = f.path; list.currentIndex = 0 }
                        else if (purpose === "pix") openPix(f.path)
                        else if (purpose === "import") { app.importSave(f.path); go("deviceSettings") }
                        else if (purpose === "dlc") { app.installDlc(f.path); go("deviceSettings") }
                        else if (isArchiveCategory(purpose)) {
                            if (selectedModel.id === "digimon") {
                                selectedFile = f.path
                                go("digimonLanguage")
                            } else openDigimon(selectedModel.id, f.path)
                        }
                        else if (purpose === "connection") openDigimon("connectionv3", f.path)
                        else if (purpose === "rom" && selectedModel.id)
                            switchDevice(function() { app.add(f.path, selectedModel.id) })
                        else { selectedFile = f.path; go("models") }
                    }, f.directory ? "›" : ""))
                }
            })
        } else if (screen === "digimonLanguage") {
            rows.push(row(qsTr("Original"), function() { openDigimon("digimon", selectedFile, false) }))
            rows.push(row(qsTr("English (Beta)"), function() { openDigimon("digimon", selectedFile, true) }))
        } else if (screen === "models") {
            var detected = app.guess(selectedFile)
            app.models.forEach(function(m) {
                rows.push(row(m.name, function() { switchDevice(function() { app.add(selectedFile, m.id) }) },
                              m.id && m.id === detected ? qsTr("Detected") : ""))
            })
        } else if (screen === "backgroundWarning") {
            ;["Off", "Smart", "Forced"].forEach(function(label, index) {
                rows.push(row(label, function() {
                    app.option("forcedBackground", index === 2)
                    app.option("background", index !== 0)
                    go("settings")
                }))
            })
            rows.push(row(qsTr("Cancel"), function() { go("settings") }))
        } else if (screen === "globalFaceplates" || screen === "deviceFaceplates") {
            var globalSelection = screen === "globalFaceplates"
            var chosen = globalSelection ? app.options.globalFaceplate : app.options.deviceFaceplate
            var setFaceplate = function(name) {
                if (globalSelection) app.option("faceplate", name)
                else app.deviceOption("faceplate", name)
                go(globalSelection ? "settings" : pixActive ? "pixSettings" : "deviceSettings")
            }
            if (!globalSelection)
                rows.push(row(qsTr("Use App Setting"), function() { setFaceplate("") },
                              chosen === "" ? qsTr("Selected") : ""))
            rows.push(row(qsTr("Off"), function() { setFaceplate("off") },
                          chosen === "off" ? qsTr("Selected") : ""))
            faceplates.forEach(function(name) {
                rows.push(row(faceplateLabel(name), function() { setFaceplate(name) },
                              chosen === name ? qsTr("Selected") : "", faceplateImage(name)))
            })
        } else if (screen === "settings") {
            if (nativeMenus) rows.push(row(qsTr("Key Test"), function() { go("keyTest") }))
            if (nativeMenus) rows.push(row(qsTr("Set Up Softkeys"), function() { go("softKeys") }))
            if (app.options.localArtwork) rows.push(row(qsTr("Faceplate"), function() { go("globalFaceplates") },
                          faceplateLabel(app.options.globalFaceplate)))
            if (quitToHome)
                rows.push(row(qsTr("Keep Screen On"), function() {
                    app.option("keepScreenOn", !app.options.keepScreenOn)
                }, flag("keepScreenOn")))
            rows.push(row(qsTr("Run in Background"), function() {
                go("backgroundWarning")
            }, app.options.background ? (app.options.forcedBackground ? "Forced" : "Smart") : qsTr("Off")))
            rows.push(row(qsTr("Change Key Bindings"), function() { go("bindings") }))
            rows.push(row(qsTr("Audio Smoothing"),
                          function() { app.option("audioSmoothing", !app.options.audioSmoothing) }, flag("audioSmoothing")))
            rows.push(row(qsTr("Log Key Codes"),
                          function() { app.option("debug", !app.options.debug) }, flag("debug")))
            rows.push(row(qsTr("About TamaEmu"), function() { go("about") }))
        } else if (screen === "pixSettings" && pixActive) {
            rows.push(row(qsTr("Timing Monitor"), function() { pix.timingEnabled = !pix.timingEnabled },
                          pix.timingEnabled ? qsTr("On") : qsTr("Off")))
            rows.push(row(qsTr("Clock Mode"), function() { pix.clockMode = (pix.clockMode + 1) % 3 },
                          [qsTr("Real Time"), qsTr("Application Time"), qsTr("Freeze")][pix.clockMode]))
            if (pix.clockMode === 0)
                rows.push(row(qsTr("Sync Device Clock"), function() { app.option("pixSync", !app.options.pixSync) }, flag("pixSync")))
            rows.push(row(qsTr("Speed Fix"), function() { app.option("speedFix", !app.options.speedFix) }, flag("speedFix")))
            if (nativeMenus)
                rows.push(row(qsTr("Care Notifications"), function() { toggle("notify") }, flag("notify")))
            if (nativeMenus && pix.cameras.length) {
                rows.push(row(qsTr("Camera"), function() {
                    pix.selectCamera((pix.cameraIndex + 1) % pix.cameras.length)
                }, pix.cameraIndex < 0 ? qsTr("Off") : pix.cameras[pix.cameraIndex]))
            }
            rows.push(row(qsTr("Mirror selfie camera"), function() {
                app.option("mirrorSelfieCamera", !app.options.mirrorSelfieCamera)
            }, flag("mirrorSelfieCamera")))
            if (nativeMenus) rows.push(row(qsTr("Camera status"), function() { resumeDevice() }, pix.cameraStatus))
            rows.push(row(qsTr("Fast Forward"), function() { go("ageSpeed") }, speedLabel(app.options.fastForward)))
            rows.push(row(qsTr("Keep LCD On"), function() { toggle("keepDisplayOn") }, flag("keepDisplayOn")))
            if (app.options.localArtwork)
                rows.push(row(qsTr("Faceplate"), function() { go("deviceFaceplates") },
                              faceplateLabel(effectiveFaceplate)))
            rows.push(row(qsTr("Display"), switchMode, [qsTr("Pixel Perfect"), qsTr("Maximum Display"), qsTr("Faceplate Mode")][app.options.mode]))
            rows.push(row(qsTr("On-screen Buttons"), function() { toggle("touch") }, flag("touch")))
            rows.push(row(qsTr("Show Model Name"), function() { toggle("label") }, flag("label")))
            rows.push(row(qsTr("Mute"), function() { toggle("mute") }, flag("mute")))
            rows.push(row(qsTr("Volume"), function() {
                var volume = Number(app.options.volume)
                app.deviceOption("volume", volume >= 100 ? 0 : Math.min(100, volume + 10))
            }, app.options.volume + " %"))
            if (!catchingUp) rows.push(row(qsTr("Hardware Reset"), function() { go("hardwareReset") }))
        } else if (screen === "deviceSettings" && deviceActive) {
            if (tamagotchiDisplay && app.options.localArtwork)
                rows.push(row(qsTr("Faceplate"), function() { go("deviceFaceplates") },
                              faceplateLabel(effectiveFaceplate)))
            rows.push(row(qsTr("Display"), switchMode, [qsTr("Pixel Perfect"), qsTr("Maximum Display"), qsTr("Faceplate Mode")][app.options.mode]))
            if (monochromeDisplay && app.options.localArtwork)
                rows.push(row(backdropTitle,
                              function() { go("backdrops") }, backdropName(backdrop)))
            if (monochromeDisplay && app.options.localArtwork)
                rows.push(row(qsTr("Background Intensity"), function() { go("backdropStrength") },
                              backdropIntensity + "%"))
            if (monochromeDisplay)
                rows.push(row(qsTr("LCD Shadow"), function() { toggle("lcdShadow") }, flag("lcdShadow")))
            rows.push(row(qsTr("On-screen Buttons"), function() { toggle("touch") }, flag("touch")))
            rows.push(row(qsTr("Show Model Name"), function() { toggle("label") }, flag("label")))
            rows.push(row(qsTr("Mute"), function() { toggle("mute") }, flag("mute")))
            rows.push(row(qsTr("Volume"),
                          function() {
                              var volume = Number(app.options.volume)
                              app.deviceOption("volume", volume >= 100 ? 0 : Math.min(100, volume + 10))
                          }, app.options.volume + " %"))
            if (monochromeDisplay)
                rows.push(row(qsTr("LCD Color"), function() { go("lcdColors") },
                              lcdColors[app.options.lcdColor] || lcdColors[0]))
            if (digimon.running ? digimon.canKeepDisplayOn : app.canKeepDisplayOn)
                rows.push(row(qsTr("Keep LCD On"), function() { toggle("keepDisplayOn") }, flag("keepDisplayOn")))
            if (app.loaded || (digimon.running && digimon.canSetAgeSpeed))
                rows.push(row(qsTr("Fast Forward"), function() { go("ageSpeed") }, speedLabel(app.options.fastForward)))
            if (app.loaded) {
                rows.push(row(qsTr("Autosave"), function() { toggle("autosave") }, flag("autosave")))
                rows.push(row(qsTr("Care Notifications"), function() { toggle("notify") }, flag("notify")))
                var profile = app.profiles.filter(function(p) { return p.id === app.currentId })[0]
                if (profile) rows.push(row(qsTr("Rename"), function() { edit("rename", profile.name) }))
                rows.push(row(qsTr("Import Save"), function() { browse("import") }))
                rows.push(row(qsTr("Export Save"), function() { browse("export") }))
                rows.push(row(qsTr("Install DLC"), function() { browse("dlc") }))
            }
            if (!catchingUp) rows.push(row(qsTr("Hardware Reset"), function() { go("hardwareReset") }))
        } else if (screen === "ageSpeed" && (pixActive || app.loaded || (digimon.running && digimon.canSetAgeSpeed))) {
            ageSpeeds.forEach(function(speed) {
                rows.push(row(speedLabel(speed), function() {
                    app.deviceOption("fastForward", speed)
                    go(pixActive ? "pixSettings" : "deviceSettings")
                }, Number(app.options.fastForward) === speed ? qsTr("Selected") : ""))
            })
        } else if (screen === "lcdColors" && monochromeDisplay) {
            lcdColors.forEach(function(name, index) {
                rows.push(row(name, function() { app.deviceOption("lcdColor", index); go("deviceSettings") },
                              Number(app.options.lcdColor) === index ? qsTr("Selected") : ""))
            })
        } else if (screen === "backdropStrength" && monochromeDisplay) {
            for (var strength = 100; strength >= 0; strength -= 10) {
                rows.push(row(strength + "%", chooseBackdropOption("backdropIntensity", strength),
                              backdropIntensity === strength ? qsTr("Selected") : ""))
            }
        } else if (screen === "backdrops") {
            for (var i = 0; i < backdropCount; ++i) {
                rows.push(row(backdropName(i), chooseBackdropOption(backdropKey, i),
                              backdrop === i ? qsTr("Selected") : "", backdropImage(i)))
            }
        } else if (screen === "bindings") {
            names.forEach(function(name, i) {
                rows.push(row(name, function() { capture = i }, app.keyName(bindings[i])))
            })
            rows.push(row(qsTr("Restore Default Bindings"), function() { app.resetBindings() }))
        }
        return rows
    }

    Timer { id: noticeTimer; interval: 7000; onTriggered: view.statusText = "" }
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        anchors.bottomMargin: Style.softKeyHeight
        z: 22
        height: notice.implicitHeight + 18
        color: "#303d37"
        visible: view.statusText !== ""
        Text {
            id: notice
            anchors.centerIn: parent
            width: parent.width - 24
            wrapMode: Text.WordWrap
            color: "#ffffff"
            font.pixelSize: Style.bodySize
            text: view.statusText
        }
    }
}






