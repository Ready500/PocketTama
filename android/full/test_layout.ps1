# Smoke test layout bindings with a stand-in for the native emulator.
$env:QT_QPA_PLATFORM='offscreen'
$env:QT_FORCE_STDERR_LOGGING='1'
$dir=([IO.Path]::GetFullPath("$PSScriptRoot/../build/portqt/qml")).Replace("\","/")
qml.exe "$PSScriptRoot/check.qml" -- "file:///$dir"
$test=Join-Path $env:TEMP "pocket-layout-$PID.qml"
$source=(Get-Content "$dir/Desktop.qml" -Raw).Replace('visibility: Window.FullScreen','visibility: Window.Hidden').Replace('visible: true','visible: false').Replace('Emulator {','Item { property real pixelRatio; signal quitRequested();').Replace('readonly property var insets: SafeArea.margins','readonly property var insets: ({left:4,right:4,top:32,bottom:24})')
$source=$source.TrimEnd().TrimEnd('}')+@"
    Component.onCompleted: {
        for (let size of [[320,568],[360,640],[360,800],[393,852],[412,915],[480,960],[600,960],[768,1024],[800,1280],[1024,1366],[1024,768]]) {
            window.contentItem.width=size[0]; window.contentItem.height=size[1]
            let w=content.width, h=content.height, u=content.scale
            let d=Math.min(0.16*w, Math.max(48,Math.min(66,Math.floor((h-w-29-66-12)/1.24))))
            let lcd=Math.min(w,h-29-66-12-1.24*d)
            if (Math.abs(w*u-size[0]+8)>0.01 || Math.abs(h*u-size[1]+56)>0.01 || lcd<250 || (d+12)*u<47.99 || 4.1*d+12>w) {
                console.error("FAILED",size,w,h,u,lcd);Qt.exit(1);return
            }
            console.log(size.join("x"),"LCD",Math.floor(lcd*u),"touch",Math.round((d+12)*u))
        }
        Qt.callLater(Qt.quit)
    }
}
"@
try {
    Set-Content -LiteralPath $test -Value $source -Encoding utf8
    qml.exe $test
    if($LASTEXITCODE){throw 'Layout failure'}
} finally {Remove-Item -LiteralPath $test}
