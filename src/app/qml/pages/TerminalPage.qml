import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Item {
    id: page

    Connections {
        target: Ui
        function onTerminalPrefill(command) { terminal.prefill(command) }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 14

        TerminalView {
            id: terminal
            Layout.fillWidth: true
            Layout.fillHeight: true
            showTime: timestamps.checked
        }

        ColumnLayout {
            Layout.preferredWidth: Math.round(290 * Theme.scale)
            Layout.fillHeight: true
            spacing: 14

            Card {
                title: qsTr("Display")
                glyph: Icons.sliders
                Layout.fillWidth: true
                QToggle {
                    text: qsTr("Unsolicited results (URC)")
                    checked: App.settings.showUrcs
                    onToggled: (on) => App.settings.showUrcs = on
                }
                QToggle {
                    text: qsTr("Background polling")
                    hint: qsTr("Show qmodem's own status queries")
                    checked: App.settings.showBackgroundTraffic
                    onToggled: (on) => App.settings.showBackgroundTraffic = on
                }
                QToggle {
                    id: timestamps
                    text: qsTr("Timestamps")
                    checked: true
                    onToggled: (on) => checked = on
                }
                Label {
                    visible: App.modem.openChannels.length > 0
                    text: qsTr("Logical channels open: %1 — close them with AT+CCHC=n").arg(App.modem.openChannels.join(", "))
                    color: Theme.yellow
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                    font.pixelSize: Theme.caption
                }
            }

            Card {
                title: qsTr("Macros")
                glyph: Icons.play
                Layout.fillWidth: true
                Repeater {
                    model: App.library.macros
                    QButton {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.title
                        enabled: App.modem.ready
                        onClicked: App.terminal.runMacro(modelData.id)
                    }
                }
            }

            Card {
                title: qsTr("Quick commands")
                glyph: Icons.bolt
                Layout.fillWidth: true
                Label {
                    text: qsTr("Shown under the terminal. Click a chip to send it, hover and click × to remove it, or use \"Add input\". On the Commands page, \"Add to quick commands\" saves the command you built.")
                    wrapMode: Text.WordWrap
                    dim: true
                    font.pixelSize: Theme.caption
                    Layout.fillWidth: true
                }
                QButton {
                    text: qsTr("Restore defaults")
                    compact: true
                    onClicked: Ui.confirm(qsTr("Quick commands"), qsTr("Replace your quick commands with the default list?"), "W",
                                          () => App.settings.resetQuickCommands())
                }
            }

            Item { Layout.fillHeight: true }
        }
    }
}
