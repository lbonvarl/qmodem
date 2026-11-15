import QtQuick
import Qmodem.Core

Rectangle {
    id: dot
    property color tone: Theme.green
    property bool pulse: false
    implicitWidth: Math.round(8 * Theme.scale)
    implicitHeight: implicitWidth
    radius: width / 2
    color: tone
    SequentialAnimation on opacity {
        running: dot.pulse
        loops: Animation.Infinite
        NumberAnimation { to: 0.3; duration: 600 }
        NumberAnimation { to: 1; duration: 600 }
    }
}
