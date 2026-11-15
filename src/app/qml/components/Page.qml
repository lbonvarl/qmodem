import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Scrollable page body with a responsive column count.
C.ScrollView {
    id: page
    default property alias content: grid.data
    property int columns: width > 1500 ? 3 : width > 860 ? 2 : 1
    property string title
    property string subtitle
    property alias headerActions: headerRow.data
    property int gutter: Math.round(14 * Theme.scale)
    clip: true
    contentWidth: availableWidth

    C.ScrollBar.vertical: C.ScrollBar {
        id: scrollBar
        policy: C.ScrollBar.AsNeeded
        contentItem: Rectangle {
            implicitWidth: 6
            color: Theme.alpha(Theme.controlColor, scrollBar.pressed ? 0.5 : 0.25)
        }
    }

    ColumnLayout {
        width: page.availableWidth
        spacing: page.gutter

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: page.gutter
            Layout.leftMargin: page.gutter
            Layout.rightMargin: page.gutter
            spacing: 12
            visible: page.title.length > 0
            ColumnLayout {
                spacing: 2
                Label {
                    text: page.title
                    font.pixelSize: Theme.heading
                    strong: true
                }
                Label {
                    visible: page.subtitle.length > 0
                    text: page.subtitle
                    dim: true
                    font.pixelSize: Theme.bodySmall
                }
            }
            Item { Layout.fillWidth: true }
            RowLayout { id: headerRow; spacing: 6 }
        }

        GridLayout {
            id: grid
            Layout.fillWidth: true
            Layout.leftMargin: page.gutter
            Layout.rightMargin: page.gutter
            Layout.bottomMargin: page.gutter
            columns: page.columns
            columnSpacing: page.gutter
            rowSpacing: page.gutter
            // Added in Qt 6.6: keep the page loadable on the supported Qt 6.5.
            Component.onCompleted: {
                if ("uniformCellWidths" in grid) grid["uniformCellWidths"] = true
            }
        }
    }
}
