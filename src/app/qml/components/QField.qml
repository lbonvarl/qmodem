import QtQuick
import QtQuick.Controls.Basic as C
import Qmodem.Core

C.TextField {
    id: field
    font.family: Theme.fontFamily
    font.pixelSize: Theme.body
    color: Theme.foreground
    placeholderTextColor: Theme.alpha(Theme.darkForeground, 0.8)
    selectionColor: Theme.alpha(Theme.accent, 0.45)
    selectedTextColor: Theme.brightForeground
    selectByMouse: true
    implicitHeight: Theme.controlHeight
    leftPadding: 8
    rightPadding: 8
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    background: Rectangle {
        color: Theme.alpha(Theme.controlColor, field.activeFocus ? Theme.focusFillAlpha : Theme.normalFillAlpha)
        border.width: Theme.borderWidth
        border.color: field.activeFocus ? Theme.accent
                    : Theme.alpha(Theme.controlColor, field.hovered ? 0.6 : Theme.normalBorderAlpha)
    }
}
