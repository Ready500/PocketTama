    property bool choosing: false
    function browse(task) {
        if (choosing) return
        purpose = task
        choosing = true
        mobile.pick(task)
    }
    Timer {
        interval: 180; repeat: true; running: view.choosing
        onTriggered: {
            var path = mobile.take()
            if (!path) return
            view.choosing = false
            if (path === "-") return
            view.acceptDocument({path:path})
        }
    }
    readonly property bool smartSleep: pix.running && !pix.parked && !pix.paused && pix.alarmWaiting && !app.options.forcedBackground
    readonly property int runMode: app.options.background && (pixActive || app.loaded || digimon.running) ? (smartSleep ? 1 : 2) : 0
    readonly property bool holdScreen: !!app.options.keepScreenOn
    readonly property bool allowCalls: !!app.options.notify
    function refreshAndroid() {
        app.setDisplayOn(mobile.interactive())
        mobile.options(runMode,holdScreen,allowCalls)
    }
    Connections {
        target: mobile
        function onScreenChanged() { app.setDisplayOn(mobile.interactive()) }
    }
    onRunModeChanged: refreshAndroid()
    onHoldScreenChanged: refreshAndroid()
    onAllowCallsChanged: refreshAndroid()
    Connections {
        target: Qt.application
        function onStateChanged() { if (Qt.application.state === Qt.ApplicationActive) view.refreshAndroid() }
    }
    Connections {
        target: app
        function onCareRequested() { if (view.allowCalls) mobile.alert("PocketTama",qsTr("Your Tamagotchi needs attention")) }
    }
    Connections {
        target: pix
        function onCareCall(hungerSeconds,happinessSeconds) {
            if(view.allowCalls) mobile.alert(pix.model, hungerSeconds && happinessSeconds ? qsTr("I'm hungry and want to play!") : hungerSeconds ? qsTr("I'm hungry!") : qsTr("Let's play!"))
        }
    }
    Timer {
        running: view.runMode === 1
        interval: 60000; repeat: true
        onTriggered: pix.checkAlarm()
    }
    function acceptDocument(f) {
        if(purpose === "export") app.exportSave(f.path)
