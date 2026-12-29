import QtQuick 2.6
import QtTest 1.2
import "../qml"

Item {
    width: 480
    height: 300
    PetButtons {
        id: pads
        anchors.centerIn: parent
        swipeEnabled: contactLevels
    }
    SignalSpy { id: swipes; target: pads; signalName: "swiped" }
    QtObject {
        id: pix
        property int catchUpSeconds: 0
        property int frame: 0
        property int mask: 0
        property int cameraIndex: -1
        property var cameras: []
        property string status: ""
        property bool paused: false
        function tap(button) {}
        function setButtons(value) { mask = value }
        function swipe(direction) {}
    }
    PixView {
        id: player
        visible: false
        width: 220
        height: 300
    }
    TestCase {
        name: "PetContacts"
        when: windowShown

        function test_contacts_data() {
            return [{tag:"Pix", pix:true}, {tag:"Other", pix:false}]
        }
        function test_contacts(data) {
            pads.contactLevels = data.pix
            var t = touchEvent(pads)
            t.press(0,pads,30,30).press(1,pads,110,40).press(2,pads,190,30).commit()
            tryCompare(pads,"levelMask",7)
            wait(120)
            t.stationary(0).release(1,pads,110,40).stationary(2).commit()
            tryCompare(pads,"levelMask",5)
            t.move(0,pads,95,30).release(2,pads,190,30).commit()
            tryCompare(pads,"levelMask",1)
            t.release(0,pads,95,30).commit()
            tryCompare(pads,"levelMask",0)
            compare(swipes.count,0)
            t.press(0,pads,30,30).commit()
            t.stationary(0).press(1,pads,35,35).commit()
            wait(120)
            t.release(0,pads,30,30).stationary(1).commit()
            compare(pads.levelMask,1)
            t.release(1,pads,35,35).commit()
            tryCompare(pads,"levelMask",0)
        }
        function test_pixKeypad() {
            player.visible = true
            player.forceActiveFocus()
            var keys = [Qt.Key_1, Qt.Key_2, Qt.Key_3]
            var orders = [[0,1,2],[0,2,1],[1,0,2],[1,2,0],[2,0,1],[2,1,0]]
            for (var i = 0; i < orders.length; ++i) {
                for (var j = 0; j < orders.length; ++j) {
                    for (var k = 0; k < 3; ++k) keyPress(keys[orders[i][k]])
                    compare(pix.mask, 7)
                    var expected = 7
                    for (k = 0; k < 3; ++k) {
                        keyRelease(keys[orders[j][k]])
                        expected &= ~(1 << orders[j][k])
                        compare(pix.mask, expected)
                    }
                }
            }
            player.visible = false
        }
    }
}
