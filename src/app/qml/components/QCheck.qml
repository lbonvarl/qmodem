import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Item {
    id: check
    property bool checked: false
    property string text
    signal toggled(bool checked)
    implicitWidth: row.implicitWidth
    implicitHeight: Math.max(row.implicitHeight, Math.round(22 * Theme.scale))
    opacity: enabled ? 1 : 0.45

    RowLayout {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6
        Rectangle {
            implicitWidth: Math.round(16 * Theme.scale)
            implicitHeight: implicitWidth
            color: check.checked ? Theme.alpha(Theme.accent, 0.35) : Theme.alpha(Theme.controlColor, Theme.normalFillAlpha)
            border.width: Theme.borderWidth
            border.color: check.checked ? Theme.accent : Theme.alpha(Theme.controlColor, mouse.containsMouse ? 0.7 : Theme.normalBorderAlpha)
            Glyph {
                anchors.centerIn: parent
                visible: check.checked
                text: Icons.check
                font.pixelSize: Theme.caption
                color: Theme.brightForeground
            }
        }
        Label {
            visible: check.text.length > 0
            text: check.text
        }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        enabled: check.enabled
        onClicked: check.toggled(!check.checked)
    }
}
