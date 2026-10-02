import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Item {
    id: page
    property int historyIndex: -1
    property var completions: []
    property bool showTime: true

    function submit() {
        const text = input.text.trim()
        if (!text.length) return
        // Multi-line paste: one command per line.
        const lines = text.split(/\r?\n/).map(l => l.trim()).filter(l => l.length)
        input.text = ""
        historyIndex = -1
        completions = []
        for (const line of lines) {
            const r = App.terminal.submitLine(line)
            if (r.status === "confirm") {
                Ui.confirm(qsTr("Send %1?").arg(r.risk === "!" ? qsTr("a dangerous command") : qsTr("a write command")),
                           line + "\n\n" + (r.summary || qsTr("Unknown command")) + (r.notes ? "\n" + r.notes : ""),
                           r.risk, () => App.terminal.execute(line))
            }
        }
    }
    function recall(delta) {
        const h = App.terminal.history
        if (!h.length) return
        if (historyIndex < 0) historyIndex = h.length
        historyIndex = Math.max(0, Math.min(h.length, historyIndex + delta))
        input.text = historyIndex < h.length ? h[historyIndex] : ""
        input.cursorPosition = input.text.length
    }
    function kindColor(kind) {
        switch (kind) {
        case "cmd": return Theme.accent
        case "ok": return Theme.green
        case "error": return Theme.red
        case "urc": return Theme.magenta
        case "warn": return Theme.yellow
        case "info": return Theme.cyan
        case "bg": return Theme.alpha(Theme.darkForeground, 0.8)
        default: return Theme.foreground
        }
    }

    Connections {
        target: Ui
        function onTerminalPrefill(command) {
            input.text = command
            input.forceActiveFocus()
            input.cursorPosition = command.length
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 14

        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: qsTr("AT terminal")
            glyph: Icons.terminal
            subtitle: App.modem.atPort ? App.modem.atPort + (App.terminal.pending > 0 ? qsTr(" · %1 pending").arg(App.terminal.pending) : "") : qsTr("not connected")
            fillBody: true
            actions: [
                QButton { text: qsTr("Clear"); compact: true; onClicked: App.terminal.clear() },
                QButton {
                    text: qsTr("Export")
                    compact: true
                    glyph: Icons.save
                    onClicked: {
                        const path = App.terminal.exportLog("")
                        Ui.toast(path.length ? qsTr("Saved %1").arg(path) : qsTr("Export failed"), path.length ? "ok" : "error")
                    }
                }
            ]

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.darkerBackground
                border.width: Theme.borderWidth
                border.color: Theme.alpha(Theme.controlColor, 0.15)

                ListView {
                    id: output
                    anchors.fill: parent
                    anchors.margins: 8
                    clip: true
                    model: App.terminal
                    boundsBehavior: Flickable.StopAtBounds
                    property bool follow: true
                    onCountChanged: if (follow) Qt.callLater(positionViewAtEnd)
                    onMovementEnded: follow = atYEnd
                    delegate: RowLayout {
                        required property string time
                        required property string kind
                        required property string text
                        required property string detail
                        width: output.width
                        spacing: 10
                        Text {
                            visible: page.showTime
                            text: time
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.caption
                            color: Theme.alpha(Theme.darkForeground, 0.7)
                            Layout.alignment: Qt.AlignTop
                        }
                        TextEdit {
                            text: (kind === "cmd" ? "› " : kind === "urc" ? "⚑ " : "") + App.redactText(parent.text)
                            readOnly: true
                            selectByMouse: true
                            wrapMode: TextEdit.WrapAnywhere
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.body
                            font.bold: kind === "cmd"
                            color: page.kindColor(kind)
                            selectionColor: Theme.alpha(Theme.accent, 0.45)
                            Layout.fillWidth: true
                        }
                        Text {
                            visible: detail.length > 0
                            text: detail
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.caption
                            color: Theme.darkForeground
                            Layout.alignment: Qt.AlignTop
                        }
                    }
                    C.ScrollBar.vertical: C.ScrollBar { }
                }
                Label {
                    anchors.centerIn: parent
                    visible: output.count === 0
                    text: qsTr("Type an AT command below. ↑/↓ history · Tab completes · Enter sends")
                    dim: true
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: page.completions
                    Rectangle {
                        required property string modelData
                        required property int index
                        Layout.fillWidth: true
                        implicitHeight: compLabel.implicitHeight + 6
                        color: compMouse.containsMouse ? Theme.alpha(Theme.accent, 0.2) : Theme.alpha(Theme.controlColor, 0.04)
                        Label {
                            id: compLabel
                            anchors.verticalCenter: parent.verticalCenter
                            x: 8
                            text: modelData
                            color: Theme.lightForeground
                        }
                        MouseArea {
                            id: compMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: { input.text = modelData; page.completions = []; input.forceActiveFocus() }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: "AT›"; color: Theme.accent; strong: true }
                    QField {
                        id: input
                        Layout.fillWidth: true
                        placeholderText: qsTr("AT command")
                        enabled: App.modem.ready
                        focus: true
                        onTextEdited: page.completions = text.length >= 3 ? App.library.complete(text, 6).filter(c => c.toUpperCase() !== text.toUpperCase()) : []
                        Keys.onReturnPressed: page.submit()
                        Keys.onEnterPressed: page.submit()
                        Keys.onUpPressed: page.recall(-1)
                        Keys.onDownPressed: page.recall(1)
                        Keys.onTabPressed: (event) => {
                            if (page.completions.length) {
                                input.text = page.completions[0]
                                input.cursorPosition = input.text.length
                                page.completions = []
                            }
                            event.accepted = true
                        }
                        Keys.onEscapePressed: page.completions = []
                    }
                    QButton {
                        text: qsTr("Send")
                        glyph: Icons.send
                        primary: true
                        enabled: App.modem.ready && input.text.length > 0
                        onClicked: page.submit()
                    }
                }
                Label {
                    readonly property var cls: input.text.length > 2 ? App.library.classify(input.text) : null
                    visible: cls !== null
                    text: cls ? Ui.riskText(cls.risk) + (cls.known ? " · " + cls.summary : qsTr(" · not in the command library")) : ""
                    color: cls && cls.risk === "!" ? Theme.red : cls && cls.risk === "W" ? Theme.yellow : Theme.darkForeground
                    font.pixelSize: Theme.caption
                }
            }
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
                    text: qsTr("Timestamps")
                    checked: page.showTime
                    onToggled: (on) => page.showTime = on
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
                Layout.fillHeight: true
                Flow {
                    Layout.fillWidth: true
                    spacing: 6
                    Repeater {
                        model: ["ATI", "AT+CSQ", "AT+QCSQ", "AT+COPS?", "AT+CEREG?", "AT+QNWINFO", "AT+QENG=\"servingcell\"",
                                "AT+CPIN?", "AT+QCCID", "AT+CGDCONT?", "AT+CGPADDR", "AT+QGPS?", "AT+QGPSLOC=2", "AT+QTEMP", "AT+CCLK?"]
                        QButton {
                            required property string modelData
                            text: modelData
                            compact: true
                            enabled: App.modem.ready
                            onClicked: App.terminal.submitLine(modelData)
                        }
                    }
                }
                Item { Layout.fillHeight: true }
            }
        }
    }
}
