import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Omarchy control chrome: flat fill + alpha border, hover/pressed/focus states.
Rectangle {
    id: button
    property string text
    property string glyph
    property bool danger: false
    property bool primary: false
    property bool busy: false
    property bool compact: false
    property bool checked: false
    property string tooltip
    signal clicked()

    C.ToolTip.visible: tooltip.length > 0 && mouse.containsMouse
    C.ToolTip.delay: 400
    C.ToolTip.text: tooltip

    readonly property color tone: danger ? Theme.red : primary ? Theme.accent : Theme.controlColor
    readonly property bool hot: mouse.containsMouse || activeFocus

    implicitHeight: compact ? Math.round(Theme.controlHeight * 0.82) : Theme.controlHeight
    implicitWidth: Math.max(implicitHeight, row.implicitWidth + (compact ? 14 : 22))
    color: !enabled ? "transparent"
         : mouse.pressed ? Theme.alpha(tone, Theme.pressedFillAlpha)
         : checked ? Theme.alpha(tone, Theme.selectedFillAlpha)
         : hot ? Theme.alpha(tone, Theme.hoverFillAlpha + 0.04)
         : Theme.alpha(tone, Theme.normalFillAlpha + (primary || danger ? 0.06 : 0))
    border.width: Theme.borderWidth
    border.color: Theme.alpha(tone, hot ? 0.75 : (primary || danger ? 0.6 : Theme.normalBorderAlpha))
    opacity: enabled ? 1 : 0.4
    activeFocusOnTab: true

    Keys.onReturnPressed: if (enabled && !busy) clicked()
    Keys.onSpacePressed: if (enabled && !busy) clicked()

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Glyph {
            id: spinner
            visible: button.glyph.length > 0 || button.busy
            text: button.busy ? Icons.refresh : button.glyph
            color: button.tone
            font.pixelSize: Theme.bodySmall
            RotationAnimation on rotation {
                running: button.busy
                from: 0; to: 360; duration: 900
                loops: Animation.Infinite
                onStopped: spinner.rotation = 0
            }
        }
        Label {
            visible: button.text.length > 0
            text: button.text
            color: button.danger || button.primary ? button.tone : Theme.foreground
            font.pixelSize: button.compact ? Theme.bodySmall : Theme.body
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: button.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        enabled: button.enabled && !button.busy
        onClicked: button.clicked()
    }
}
