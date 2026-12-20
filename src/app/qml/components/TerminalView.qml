pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// AT console bound to App.terminal: output, editable quick-command chips,
// input with history and completion, live risk hint. Used by the Terminal
// and Commands pages (both show the same session).
Card {
    id: view
    readonly property bool showTime: App.settings.terminalTimestamps
    property bool quickExpanded: true
    property int historyIndex: -1
    property var completions: []

    title: qsTr("AT terminal")
    glyph: Icons.terminal
    subtitle: App.modem.atPort ? App.modem.atPort + (App.terminal.pending > 0 ? qsTr(" · %1 pending").arg(App.terminal.pending) : "") : qsTr("not connected")
    fillBody: true
    // Same controls wherever the terminal is shown (Terminal and Commands pages).
    actions: [
        QButton {
            text: "URC"
            compact: true
            checked: App.settings.showUrcs
            onClicked: App.settings.showUrcs = !App.settings.showUrcs
            tooltip: qsTr("Show unsolicited result codes")
        },
        QButton {
            text: qsTr("Polling")
            compact: true
            checked: App.settings.showBackgroundTraffic
            onClicked: App.settings.showBackgroundTraffic = !App.settings.showBackgroundTraffic
            tooltip: qsTr("Show qmodem's own background status queries")
        },
        QButton {
            text: qsTr("Time")
            compact: true
            checked: App.settings.terminalTimestamps
            onClicked: App.settings.terminalTimestamps = !App.settings.terminalTimestamps
            tooltip: qsTr("Show timestamps")
        },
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

    // Sends one or more commands (one per line). Writes are blocked only by
    // read-only mode; there is no per-command confirmation.
    function submitText(text) {
        const lines = String(text).split(/\r?\n/).map(l => l.trim()).filter(l => l.length)
        for (const line of lines) App.terminal.submitLine(line)
    }
    function submitInput() {
        const text = input.text.trim()
        if (!text.length) return
        input.text = ""
        historyIndex = -1
        completions = []
        submitText(text)
    }
    function prefill(command) {
        completions = []
        historyIndex = -1
        input.text = command
        input.forceActiveFocus()
        input.cursorPosition = command.length
    }
    function recall(delta) {
        const h = App.terminal.history
        if (!h.length) return
        if (historyIndex < 0) historyIndex = h.length
        historyIndex = Math.max(0, Math.min(h.length, historyIndex + delta))
        completions = []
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
                id: line
                required property string time
                required property string kind
                required property string text
                required property string detail
                width: output.width
                spacing: 10
                Text {
                    visible: view.showTime
                    text: line.time
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.caption
                    color: Theme.alpha(Theme.darkForeground, 0.7)
                    Layout.alignment: Qt.AlignTop
                }
                TextEdit {
                    text: (line.kind === "cmd" ? "› " : line.kind === "urc" ? "⚑ " : "") + App.redactText(line.text)
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.WrapAnywhere
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.body
                    font.bold: line.kind === "cmd"
                    color: view.kindColor(line.kind)
                    selectionColor: Theme.alpha(Theme.accent, 0.45)
                    Layout.fillWidth: true
                }
                Text {
                    visible: line.detail.length > 0
                    text: line.detail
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
            width: parent.width - 40
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            visible: output.count === 0
            text: qsTr("Type an AT command below. ↑/↓ history · Tab completes · Enter sends")
            dim: true
        }
    }

    Label {
        visible: App.modem.openChannels.length > 0
        text: qsTr("Logical channels open: %1 — close them with AT+CCHC=n").arg(App.modem.openChannels.join(", "))
        color: Theme.yellow
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
        font.pixelSize: Theme.caption
    }

    // Quick commands: click to send, × to remove, + to add the current input.
    RowLayout {
        Layout.fillWidth: true
        spacing: 6
        QButton {
            glyph: view.quickExpanded ? "" : Icons.chevronRight
            compact: true
            onClicked: view.quickExpanded = !view.quickExpanded
        }
        Label {
            text: qsTr("QUICK COMMANDS · %1").arg(App.settings.quickCommands.length)
            font.pixelSize: Theme.caption
            font.letterSpacing: 1.0
            dim: true
            strong: true
            Layout.fillWidth: true
        }
        QButton {
            text: qsTr("Add input")
            glyph: Icons.plus
            compact: true
            enabled: input.text.trim().length > 0
            onClicked: {
                if (App.settings.addQuickCommand(input.text.trim())) Ui.toast(qsTr("Added to quick commands"), "ok")
                else Ui.toast(qsTr("Already in quick commands"), "info")
            }
        }
    }
    Flickable {
        id: quickArea
        visible: view.quickExpanded
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(quickFlow.implicitHeight, Math.round(Theme.controlHeight * 3.4))
        contentHeight: quickFlow.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        C.ScrollBar.vertical: C.ScrollBar { policy: quickFlow.implicitHeight > quickArea.height ? C.ScrollBar.AlwaysOn : C.ScrollBar.AlwaysOff }

        Flow {
            id: quickFlow
            width: quickArea.width - 10
            spacing: 5
            Repeater {
                model: App.settings.quickCommands
                Rectangle {
                    id: chip
                    required property string modelData
                    readonly property bool hot: chipMouse.containsMouse || removeMouse.containsMouse
                    // Sensitive entries (PINs…) keep their marker and never show the secret.
                    readonly property var classification: App.library.classify(modelData)
                    readonly property bool sensitive: classification.sensitiveInput === true || classification.invalid === true
                    height: Math.round(Theme.controlHeight * 0.82)
                    width: chipText.implicitWidth + 16 + (sensitive ? lockGlyph.implicitWidth + 5 : 0) + (hot ? removeGlyph.implicitWidth + 6 : 0)
                    color: chipMouse.pressed ? Theme.alpha(Theme.controlColor, Theme.pressedFillAlpha)
                         : hot ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha + 0.04)
                         : Theme.alpha(Theme.controlColor, Theme.normalFillAlpha)
                    border.width: Theme.borderWidth
                    border.color: Theme.alpha(Theme.controlColor, hot ? 0.7 : Theme.normalBorderAlpha)
                    opacity: App.modem.ready ? 1 : 0.45
                    Glyph {
                        id: lockGlyph
                        visible: chip.sensitive
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: Icons.lock
                        color: Theme.magenta
                        font.pixelSize: Theme.caption
                    }
                    Label {
                        id: chipText
                        x: chip.sensitive ? lockGlyph.x + lockGlyph.implicitWidth + 5 : 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: chip.sensitive ? App.library.maskSecrets(chip.modelData) : chip.modelData
                        font.pixelSize: Theme.bodySmall
                    }
                    MouseArea {
                        id: chipMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        enabled: App.modem.ready
                        onClicked: view.submitText(chip.modelData)
                    }
                    Glyph {
                        id: removeGlyph
                        visible: chip.hot
                        anchors.right: parent.right
                        anchors.rightMargin: 6
                        anchors.verticalCenter: parent.verticalCenter
                        text: Icons.cross
                        font.pixelSize: Theme.caption
                        color: removeMouse.containsMouse ? Theme.red : Theme.darkForeground
                        MouseArea {
                            id: removeMouse
                            anchors.fill: parent
                            anchors.margins: -4
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                const shown = chipText.text
                                App.settings.removeQuickCommand(chip.modelData)
                                Ui.toast(qsTr("Removed %1 from quick commands").arg(shown), "info")
                            }
                        }
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 4
        Repeater {
            model: view.completions
            Rectangle {
                id: completion
                required property string modelData
                Layout.fillWidth: true
                implicitHeight: compLabel.implicitHeight + 6
                color: compMouse.containsMouse ? Theme.alpha(Theme.accent, 0.2) : Theme.alpha(Theme.controlColor, 0.04)
                Label {
                    id: compLabel
                    anchors.verticalCenter: parent.verticalCenter
                    x: 8
                    text: completion.modelData
                    color: Theme.lightForeground
                }
                MouseArea {
                    id: compMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { input.text = completion.modelData; view.completions = []; input.forceActiveFocus() }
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
                echoMode: riskHint.cls && riskHint.cls.sensitiveInput === true ? TextInput.Password : TextInput.Normal
                enabled: App.modem.ready
                onTextEdited: view.completions = text.length >= 3 ? App.library.complete(text, 6).filter(c => c.toUpperCase() !== text.toUpperCase()) : []
                Keys.onReturnPressed: view.submitInput()
                Keys.onEnterPressed: view.submitInput()
                Keys.onUpPressed: view.recall(-1)
                Keys.onDownPressed: view.recall(1)
                Keys.onTabPressed: (event) => {
                    event.accepted = view.completions.length > 0
                    if (view.completions.length) {
                        input.text = view.completions[0]
                        input.cursorPosition = input.text.length
                        view.completions = []
                    }
                }
                Keys.onEscapePressed: view.completions = []
            }
            QButton {
                text: qsTr("Send")
                glyph: Icons.send
                primary: true
                enabled: App.modem.ready && input.text.length > 0
                onClicked: view.submitInput()
            }
        }
        Label {
            id: riskHint
            readonly property var cls: input.text.length > 2 ? App.library.classify(input.text) : null
            visible: cls !== null
            text: cls ? Ui.riskText(cls.risk) + (cls.known ? " · " + cls.summary : qsTr(" · not in the command library")) : ""
            color: cls && cls.risk === "!" ? Theme.red : cls && cls.risk === "W" ? Theme.yellow : Theme.darkForeground
            font.pixelSize: Theme.caption
            elide: Text.ElideRight
            Layout.fillWidth: true
        }
    }
}
