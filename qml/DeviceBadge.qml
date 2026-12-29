import QtQuick 2.6

Item {
    id: badge
    property string device: ""
    property string title: ""
    property url preview
    readonly property bool box: device.indexOf("digimon/digi") === 0
    readonly property bool pix: device.indexOf("pix/") === 0
    readonly property bool classic: device.indexOf("digimon/tama") === 0 || device.indexOf("digimon/connection") === 0
    readonly property string shell: box ? "#ffa65b" : pix ? "#45d4be" : classic ? "#ffd570" :
        title.indexOf("P's") >= 0 ? "#f697ba" : "#aaa1fa"
    readonly property real unit: Math.min(width / 150, height / 128)
    Item {
        anchors.centerIn: parent
        width: Math.round(150 * badge.unit)
        height: Math.round(128 * badge.unit)
        Canvas {
            id: casing
            anchors.fill: parent
            property string tint: badge.shell
            onTintChanged: requestPaint()
            onPaint: {
                var ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                ctx.save()
                ctx.scale(width / 150, height / 128)
                function shellPath() {
                    ctx.beginPath()
                    if (badge.box) {
                        ctx.moveTo(12, 14); ctx.lineTo(138, 14); ctx.lineTo(148, 24)
                        ctx.lineTo(148, 104); ctx.lineTo(138, 114); ctx.lineTo(12, 114)
                        ctx.lineTo(2, 104); ctx.lineTo(2, 24)
                    } else {
                        ctx.moveTo(75, 2)
                        ctx.bezierCurveTo(109, 2, 131, 46, 131, 75)
                        ctx.bezierCurveTo(131, 107, 108, 126, 75, 126)
                        ctx.bezierCurveTo(42, 126, 19, 107, 19, 75)
                        ctx.bezierCurveTo(19, 46, 41, 2, 75, 2)
                    }
                    ctx.closePath()
                }
                function dot(x, y, r, color) {
                    ctx.beginPath(); ctx.arc(x, y, r, 0, Math.PI * 2)
                    ctx.fillStyle = color; ctx.fill()
                }
                shellPath()
                var paint = ctx.createLinearGradient(0, 0, 0, 126)
                paint.addColorStop(0, "#fff5dc"); paint.addColorStop(0.35, tint)
                paint.addColorStop(1, Qt.darker(tint, 1.24).toString())
                ctx.fillStyle = paint; ctx.fill()
                ctx.strokeStyle = tint; ctx.lineWidth = 2; ctx.stroke()
                if (badge.box) {
                    for (var n = 0; n < 4; ++n) {
                        ctx.fillStyle = "#ba622e"
                        ctx.fillRect(10, 36 + n * 17, 8, 8)
                    }
                } else {
                    dot(75, 14, badge.pix ? 6 : 4, "#244052")
                    dot(74, 13, 1.6, "white")
                }
                for (var i = 0; i < 3; ++i) {
                    var x = badge.box ? 128 : 55 + i * 20
                    var y = badge.box ? 42 + i * 22 : (i === 1 ? 113 : 109)
                    dot(x, y + 1, 5.2, "#344157")
                    dot(x, y, 4.3, "#fff7e2")
                }
                ctx.restore()
            }
        }
        Rectangle {
            id: bezel
            anchors.centerIn: parent
            anchors.horizontalCenterOffset: badge.box ? -7 * badge.unit : 0
            anchors.verticalCenterOffset: badge.box ? 0 : -2 * badge.unit
            width: Math.round((badge.box ? 88 : 78) * badge.unit)
            height: Math.round(78 * badge.unit)
            radius: width * 0.1
            color: "#20323f"
            Rectangle {
                anchors.fill: parent
                anchors.margins: Math.max(2, Math.round(4 * badge.unit))
                color: "#c5d3ab"
                Image {
                    id: shot
                    anchors.fill: parent
                    source: badge.preview
                    cache: false
                    smooth: false
                    fillMode: Image.PreserveAspectFit
                }
                // Pixel face for new devices and old saves with a blank LCD.
                Item {
                    visible: shot.status !== Image.Ready
                    anchors.centerIn: parent
                    width: 11 * pitch
                    height: 9 * pitch
                    readonly property int pitch: Math.max(1, Math.floor(parent.width / 13))
                    Repeater {
                        model: [0, 1, 9, 10, 11, 13, 19, 21, 22, 25, 26, 27, 28, 29, 32,
                                33, 43, 44, 47, 51, 54, 55, 60, 65, 66, 76, 78, 86,
                                90, 91, 92, 93, 94, 95, 96]
                        Rectangle {
                            width: parent.pitch; height: width
                            x: modelData % 11 * width
                            y: Math.floor(modelData / 11) * height
                            color: "#384937"
                        }
                    }
                }
            }
        }
    }
}
