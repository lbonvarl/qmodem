import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Flat surface with a 1 px alpha border, as used by Omarchy shell panels.
Rectangle {
    id: card
    property string title
    property string glyph
    property string subtitle
    property alias actions: actionRow.data
    default property alias content: body.data
    property int padding: Math.round(14 * Theme.scale)
    property bool fillBody: false

    color: Theme.darkBackground
    border.color: Theme.alpha(Theme.controlColor, Theme.normalBorderAlpha * 0.55)
    border.width: Theme.borderWidth
    implicitWidth: 320
    implicitHeight: column.implicitHeight + padding * 2

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: card.padding
        spacing: Math.round(10 * Theme.scale)

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: card.title.length > 0 || actionRow.children.length > 0
            Glyph {
                visible: card.glyph.length > 0
                text: card.glyph
                color: Theme.accent
                font.pixelSize: Theme.body
            }
            Label {
                text: card.title.toUpperCase()
                font.pixelSize: Theme.caption
                font.letterSpacing: 1.2
                color: Theme.darkForeground
                strong: true
            }
            Label {
                visible: card.subtitle.length > 0
                text: card.subtitle
                font.pixelSize: Theme.caption
                dim: true
                Layout.fillWidth: true
            }
            Item { Layout.fillWidth: card.subtitle.length === 0 }
            RowLayout {
                id: actionRow
                spacing: 6
            }
        }

        ColumnLayout {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: card.fillBody
            spacing: Math.round(6 * Theme.scale)
        }

        // Keeps header and body at the top when the card is stretched.
        Item {
            visible: !card.fillBody
            Layout.fillHeight: true
        }
    }
}
