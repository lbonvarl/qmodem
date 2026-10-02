import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

RowLayout {
    id: toggle
    property bool checked: false
    property string text
    property string hint
    signal toggled(bool checked)
    spacing: 10
    opacity: enabled ? 1 : 0.45

    Rectangle {
        id: track
        implicitWidth: Math.round(34 * Theme.scale)
        implicitHeight: Math.round(18 * Theme.scale)
        color: toggle.checked ? Theme.alpha(Theme.accent, 0.45) : Theme.alpha(Theme.controlColor, Theme.normalFillAlpha + 0.04)
        border.width: Theme.borderWidth
        border.color: toggle.checked ? Theme.accent : Theme.alpha(Theme.controlColor, mouse.containsMouse ? 0.7 : Theme.normalBorderAlpha)
        Rectangle {
            width: parent.height - 6
            height: width
            y: 3
            x: toggle.checked ? parent.width - width - 3 : 3
            color: toggle.checked ? Theme.brightForeground : Theme.darkForeground
            Behavior on x { NumberAnimation { duration: 120 } }
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: toggle.toggled(!toggle.checked)
        }
    }
    ColumnLayout {
        visible: toggle.text.length > 0
        spacing: 1
        Layout.fillWidth: true
        Label { text: toggle.text; Layout.fillWidth: true }
        Label {
            visible: toggle.hint.length > 0
            text: toggle.hint
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }
}
