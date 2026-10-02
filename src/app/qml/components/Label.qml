import QtQuick
import Qmodem.Core

Text {
    property bool dim: false
    property bool strong: false
    font.family: Theme.fontFamily
    font.pixelSize: Theme.body
    font.bold: strong
    color: dim ? Theme.darkForeground : Theme.foreground
    elide: Text.ElideRight
    verticalAlignment: Text.AlignVCenter
}
