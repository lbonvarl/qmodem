import QtQuick
import Qmodem
import Qmodem.Core

Rectangle {
    id: badge
    property string text
    property color tone: Theme.accent
    property bool solid: false
    implicitWidth: label.implicitWidth + 12
    implicitHeight: label.implicitHeight + 4
    color: solid ? Theme.alpha(tone, 0.3) : Theme.alpha(tone, 0.1)
    border.width: Theme.borderWidth
    border.color: Theme.alpha(tone, 0.7)
    Label {
        id: label
        anchors.centerIn: parent
        text: badge.text
        color: badge.tone
        font.pixelSize: Theme.caption
        font.bold: true
    }
}
