pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Rectangle {
    id: sidebar
    property var pages: []
    property int current: 0
    signal selected(string name)

    color: Theme.darkBackground
    Rectangle {
        anchors.right: parent.right
        width: Theme.borderWidth
        height: parent.height
        color: Theme.alpha(Theme.controlColor, Theme.normalBorderAlpha * 0.5)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 12
        anchors.bottomMargin: 12
        spacing: 2

        RowLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            Layout.bottomMargin: 14
            Layout.fillWidth: true
            spacing: 8
            Glyph { text: Icons.broadcast; color: Theme.accent; font.pixelSize: Theme.title }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label { text: "qmodem"; strong: true; font.pixelSize: Theme.title }
                Label {
                    text: App.modem.profile.name ? App.modem.profile.name + " workbench" : qsTr("modem workbench")
                    dim: true; font.pixelSize: Theme.caption
                    Layout.fillWidth: true; elide: Text.ElideRight
                }
            }
        }

        Repeater {
            model: sidebar.pages
            Rectangle {
                id: item
                required property var modelData
                required property int index
                readonly property bool active: index === sidebar.current
                Layout.fillWidth: true
                Layout.leftMargin: 8
                Layout.rightMargin: 8
                implicitHeight: Math.round(34 * Theme.scale)
                color: active ? Theme.alpha(Theme.controlColor, Theme.selectedFillAlpha)
                     : mouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                border.width: active ? 0 : (mouse.containsMouse ? Theme.borderWidth : 0)
                border.color: Theme.alpha(Theme.controlColor, Theme.hoverBorderAlpha)

                Rectangle {
                    visible: item.active
                    width: 2
                    height: parent.height
                    color: Theme.accent
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 14
                    anchors.rightMargin: 10
                    spacing: 10
                    Glyph {
                        text: item.modelData.glyph
                        color: item.active ? Theme.accent : Theme.darkForeground
                        Layout.preferredWidth: Math.round(18 * Theme.scale)
                    }
                    Label {
                        text: item.modelData.title
                        color: item.active ? Theme.brightForeground : Theme.foreground
                        Layout.fillWidth: true
                    }
                    Label {
                        text: (item.modelData.shortcut || "").replace("Ctrl+", "^")
                        dim: true
                        font.pixelSize: Theme.caption
                        visible: mouse.containsMouse || item.active
                    }
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: sidebar.selected(item.modelData.name)
                }
            }
        }

        Item { Layout.fillHeight: true }

        ColumnLayout {
            Layout.leftMargin: 16
            Layout.rightMargin: 12
            spacing: 6
            // Port line: opens the port picker (connect, disconnect, auto).
            Rectangle {
                id: portLine
                Layout.fillWidth: true
                Layout.leftMargin: -6
                implicitHeight: portRow.implicitHeight + 8
                color: portMouse.containsMouse || portPicker.opened ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                border.width: portMouse.containsMouse ? Theme.borderWidth : 0
                border.color: Theme.alpha(Theme.controlColor, Theme.hoverBorderAlpha)
                RowLayout {
                    id: portRow
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 4
                    spacing: 8
                    Dot {
                        tone: App.modem.ready ? Theme.green
                            : App.modem.state === "hold" || App.modem.state === "searching" || App.modem.state === "disconnected" ? Theme.yellow : Theme.red
                        pulse: App.modem.state === "initialising" || App.modem.state === "searching"
                    }
                    Label {
                        text: App.modem.ready ? App.modem.atPort : App.modem.state
                        font.pixelSize: Theme.caption
                        Layout.fillWidth: true
                    }
                    Glyph { text: Icons.plug; color: Theme.darkForeground; font.pixelSize: Theme.caption }
                }
                MouseArea {
                    id: portMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: portPicker.opened ? portPicker.close() : portPicker.open()
                }
                PortPicker {
                    id: portPicker
                    x: portLine.width + 18
                    y: Math.min(0, portLine.height - height)
                }
            }
            RowLayout {
                spacing: 8
                Glyph {
                    text: App.settings.readOnly ? Icons.lock : Icons.unlock
                    color: App.settings.readOnly ? Theme.yellow : Theme.darkForeground
                    font.pixelSize: Theme.caption
                }
                Label {
                    text: App.settings.readOnly ? qsTr("read-only") : qsTr("writes enabled")
                    font.pixelSize: Theme.caption
                    dim: !App.settings.readOnly
                    color: App.settings.readOnly ? Theme.yellow : Theme.darkForeground
                }
                Item { Layout.fillWidth: true }
            }
        }
    }
}
