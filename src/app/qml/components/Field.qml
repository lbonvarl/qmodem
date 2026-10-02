import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Label / value row. Values are selectable for copying; the unit follows the
// value. The value cell takes the remaining width without feeding its own
// width back into the layout.
RowLayout {
    id: field
    property string label
    property var value
    property string unit
    property color valueColor: Theme.foreground
    property int labelWidth: Math.round(132 * Theme.scale)
    property string hint
    property bool wrap: false

    spacing: 8
    Layout.fillWidth: true

    Label {
        text: field.label
        dim: true
        font.pixelSize: Theme.bodySmall
        Layout.preferredWidth: field.labelWidth
        Layout.alignment: Qt.AlignTop
        topPadding: 1
    }
    Item {
        id: cell
        Layout.fillWidth: true
        implicitWidth: 60
        implicitHeight: Math.max(valueText.height, unitLabel.implicitHeight)
        clip: true

        TextEdit {
            id: valueText
            readonly property real room: cell.width - (unitLabel.visible ? unitLabel.implicitWidth + 6 : 0)
            width: field.wrap ? room : Math.min(implicitWidth, room)
            text: Fmt.dash(field.value)
            readOnly: true
            selectByMouse: true
            color: Fmt.missing(field.value) ? Theme.darkForeground : field.valueColor
            selectionColor: Theme.alpha(Theme.accent, 0.45)
            selectedTextColor: Theme.brightForeground
            font.family: Theme.fontFamily
            font.pixelSize: Theme.body
            wrapMode: field.wrap ? TextEdit.WrapAnywhere : TextEdit.NoWrap
        }
        Label {
            id: unitLabel
            visible: field.unit.length > 0 && !Fmt.missing(field.value)
            x: valueText.width + 6
            y: 1
            text: field.unit
            dim: true
            font.pixelSize: Theme.bodySmall
        }
    }
}
