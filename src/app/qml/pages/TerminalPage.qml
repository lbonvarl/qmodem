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
        }

        ColumnLayout {
            Layout.preferredWidth: Math.round(290 * Theme.scale)
            Layout.fillHeight: true
            spacing: 14

            Card {
                title: qsTr("Macros")
                glyph: Icons.play
                Layout.fillWidth: true
                Repeater {
                    model: App.library.macros.filter(m => (!m.modems || m.modems.indexOf(App.modem.profile.id || App.settings.activeModem) >= 0)
                        && (!m.firmware || m.firmware === App.modem.capabilities.serialDialect))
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
                    text: qsTr("Shown under the terminal. Click a chip to send it, hover and click × to remove it, or use \"Add input\". On the Commands page, \"Add to quick commands\" saves the command you built. Each modem keeps its own list (now: %1).")
                          .arg(App.modem.profile.name ? App.modem.profile.vendor + " " + App.modem.profile.name : App.settings.activeModem)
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
