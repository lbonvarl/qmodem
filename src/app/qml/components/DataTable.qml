pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Light table: columns = [{title, key, width (fraction), align, format: fn(row) -> string, color: fn(row) -> color}]
// Widths come from the table's own width, never from its content, so it
// cannot push its card wider than the grid cell.
Item {
    id: table
    property var columns: []
    property var rows: []
    property string emptyText: qsTr("Nothing to show.")
    property int maxRows: 200
    signal rowClicked(var row)

    Layout.fillWidth: true
    implicitWidth: 120
    implicitHeight: body.implicitHeight

    readonly property real gap: 6
    readonly property real usable: Math.max(0, width - gap * Math.max(0, columns.length - 1))

    function cellText(col, row) {
        if (col.format) return col.format(row)
        return Fmt.dash(row[col.key])
    }
    function colWidth(col) {
        return usable * (col.width || (1 / Math.max(1, columns.length)))
    }

    Column {
        id: body
        width: table.width
        spacing: 0

        Row {
            spacing: table.gap
            Repeater {
                model: table.columns
                Label {
                    required property var modelData
                    width: table.colWidth(modelData)
                    text: modelData.title
                    dim: true
                    font.pixelSize: Theme.caption
                    font.bold: true
                    horizontalAlignment: modelData.align === "right" ? Text.AlignRight : Text.AlignLeft
                }
            }
        }
        Item { width: 1; height: 4 }
        Rectangle {
            width: table.width
            height: Theme.borderWidth
            color: Theme.alpha(Theme.controlColor, Theme.normalBorderAlpha * 0.5)
        }
        Item { width: 1; height: 2 }
        Label {
            visible: table.rows.length === 0
            text: table.emptyText
            dim: true
            topPadding: 6
            width: table.width
        }
        Repeater {
            model: table.rows.slice(0, table.maxRows)
            Rectangle {
                id: rowItem
                required property var modelData
                required property int index
                width: table.width
                height: cells.implicitHeight + 6
                color: rowMouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha)
                     : (index % 2 ? Theme.alpha(Theme.controlColor, 0.025) : "transparent")
                Row {
                    id: cells
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: table.gap
                    Repeater {
                        model: table.columns
                        Label {
                            required property var modelData
                            width: table.colWidth(modelData)
                            text: table.cellText(modelData, rowItem.modelData)
                            color: modelData.color ? modelData.color(rowItem.modelData) : Theme.foreground
                            horizontalAlignment: modelData.align === "right" ? Text.AlignRight : Text.AlignLeft
                        }
                    }
                }
                MouseArea {
                    id: rowMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: table.rowClicked(rowItem.modelData)
                }
            }
        }
    }
}
