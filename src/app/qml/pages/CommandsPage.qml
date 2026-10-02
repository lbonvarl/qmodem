import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Item {
    id: page
    property string area: ""
    property string query: ""
    property var selected: null
    property var params: ({})

    readonly property var filtered: App.library.commands.filter(c =>
        (area === "" || c.area === area)
        && (query === "" || (c.template + " " + c.summary + " " + (c.notes || "")).toLowerCase().indexOf(query.toLowerCase()) >= 0))
    readonly property string built: selected ? App.library.build(selected.id, params) : ""

    function select(c) {
        selected = c
        const p = {}
        for (const def of (c.params || [])) p[def.name] = def["default"] !== undefined ? String(def["default"]) : ""
        params = p
    }
    function setParam(name, value) {
        const p = Object.assign({}, params)
        p[name] = value
        params = p
    }
    function riskTone(r) { return r === "!" ? Theme.red : r === "W" ? Theme.yellow : Theme.green }
    function run() {
        const r = App.terminal.submitLine(built)
        if (r.status === "confirm")
            Ui.confirm(qsTr("Send command"), built + "\n\n" + (r.summary || "") + (r.notes ? "\n" + r.notes : ""), r.risk, () => App.terminal.execute(built))
        else if (r.status === "blocked")
            Ui.toast(qsTr("Blocked by read-only mode"), "warn")
        else if (r.status === "sent")
            Ui.toast(qsTr("Sent — see the Terminal for the response"), "info")
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 14

        Card {
            Layout.preferredWidth: Math.round(Math.max(380, page.width * 0.42))
            Layout.fillHeight: true
            title: qsTr("Command library")
            glyph: Icons.book
            subtitle: qsTr("%1 of %2").arg(page.filtered.length).arg(App.library.commands.length)
            fillBody: true

            QField {
                Layout.fillWidth: true
                placeholderText: qsTr("Search commands, e.g. band, gnss, pin…")
                onTextChanged: page.query = text
            }
            Flow {
                Layout.fillWidth: true
                spacing: 4
                QButton { text: qsTr("All"); compact: true; checked: page.area === ""; onClicked: page.area = "" }
                Repeater {
                    model: App.library.areas
                    QButton {
                        required property var modelData
                        text: modelData.title
                        compact: true
                        checked: page.area === modelData.id
                        onClicked: page.area = modelData.id
                    }
                }
            }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: page.filtered
                spacing: 1
                delegate: Rectangle {
                    required property var modelData
                    width: list.width
                    implicitHeight: col.implicitHeight + 10
                    color: page.selected && page.selected.id === modelData.id ? Theme.alpha(Theme.controlColor, Theme.selectedFillAlpha)
                         : rowMouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                    ColumnLayout {
                        id: col
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: 8
                        anchors.rightMargin: 8
                        spacing: 1
                        RowLayout {
                            spacing: 8
                            Layout.fillWidth: true
                            Label { text: modelData.template; color: Theme.lightForeground; Layout.fillWidth: true }
                            Glyph { visible: modelData.ec25 === "verified"; text: Icons.check; color: Theme.green; font.pixelSize: Theme.caption }
                            Glyph { visible: modelData.ec25 === "unsupported"; text: Icons.cross; color: Theme.red; font.pixelSize: Theme.caption }
                            Badge { text: modelData.risk; tone: page.riskTone(modelData.risk) }
                        }
                        Label { text: modelData.summary; dim: true; font.pixelSize: Theme.bodySmall; Layout.fillWidth: true }
                    }
                    MouseArea { id: rowMouse; anchors.fill: parent; hoverEnabled: true; onClicked: page.select(modelData) }
                }
                C.ScrollBar.vertical: C.ScrollBar { }
            }
        }

        Card {
            Layout.fillWidth: true
            Layout.fillHeight: true
            title: page.selected ? page.selected.id : qsTr("Details")
            glyph: Icons.code
            fillBody: true

            Label {
                visible: !page.selected
                text: qsTr("Pick a command to see its syntax, risk and parameters.")
                dim: true
            }
            ColumnLayout {
                visible: page.selected !== null
                Layout.fillWidth: true
                spacing: 10
                Label { text: page.selected ? page.selected.template : ""; font.pixelSize: Theme.title; color: Theme.brightForeground; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
                Label { text: page.selected ? page.selected.summary : ""; wrapMode: Text.WordWrap; Layout.fillWidth: true }
                RowLayout {
                    spacing: 8
                    Badge { text: page.selected ? Ui.riskText(page.selected.risk) : ""; tone: page.selected ? page.riskTone(page.selected.risk) : Theme.accent; solid: true }
                    Badge {
                        visible: !!page.selected && page.selected.ec25 !== undefined
                        text: page.selected ? (page.selected.ec25 === "verified" ? qsTr("verified on EC25") : page.selected.ec25 === "unsupported" ? qsTr("not supported on EC25") : qsTr("unverified")) : ""
                        tone: page.selected && page.selected.ec25 === "verified" ? Theme.green : page.selected && page.selected.ec25 === "unsupported" ? Theme.red : Theme.darkForeground
                    }
                    Badge { visible: !!page.selected && page.selected.sensitive === true; text: qsTr("sensitive"); tone: Theme.magenta }
                    Badge { visible: !!page.selected && page.selected.urc !== undefined; text: qsTr("result via URC"); tone: Theme.cyan }
                }
                Label {
                    visible: !!page.selected && (page.selected.notes || "").length > 0
                    text: page.selected ? (page.selected.notes || "") : ""
                    wrapMode: Text.WordWrap
                    color: Theme.yellow
                    Layout.fillWidth: true
                }

                Label { visible: !!page.selected && (page.selected.params || []).length > 0; text: qsTr("Parameters"); strong: true; Layout.topMargin: 6 }
                Repeater {
                    model: page.selected ? (page.selected.params || []) : []
                    RowLayout {
                        id: paramRow
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 10
                        Label { text: modelData.name; dim: true; Layout.preferredWidth: 110 }
                        QCombo {
                            visible: modelData.type === "enum"
                            Layout.fillWidth: true
                            items: modelData.options || []
                            selectedValue: page.params[modelData.name]
                            onPicked: (v) => page.setParam(paramRow.modelData.name, String(v))
                        }
                        QField {
                            visible: modelData.type !== "enum"
                            Layout.fillWidth: true
                            text: page.params[modelData.name] !== undefined ? page.params[modelData.name] : ""
                            echoMode: modelData.type === "secret" ? TextInput.Password : TextInput.Normal
                            placeholderText: modelData.hint || modelData.type
                            onTextEdited: page.setParam(paramRow.modelData.name, text)
                        }
                        Label {
                            visible: modelData.min !== undefined || modelData.unit !== undefined
                            text: (modelData.min !== undefined ? modelData.min + "…" + modelData.max : "") + (modelData.unit ? " " + modelData.unit : "")
                            dim: true
                            font.pixelSize: Theme.caption
                        }
                    }
                }

                Label { text: qsTr("Command"); strong: true; Layout.topMargin: 6 }
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: builtText.implicitHeight + 16
                    color: Theme.darkerBackground
                    border.width: Theme.borderWidth
                    border.color: Theme.alpha(page.selected ? page.riskTone(page.selected.risk) : Theme.accent, 0.5)
                    TextEdit {
                        id: builtText
                        anchors.fill: parent
                        anchors.margins: 8
                        text: page.selected && page.selected.sensitive && page.built.indexOf("=") > 0 ? page.built.replace(/"[^"]*"/g, "\"****\"") : page.built
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.WrapAnywhere
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.body
                        color: Theme.accent
                    }
                }
                RowLayout {
                    spacing: 6
                    QButton {
                        text: qsTr("Run")
                        glyph: Icons.play
                        primary: !!page.selected && page.selected.risk === "R"
                        danger: !!page.selected && page.selected.risk === "!"
                        enabled: App.modem.ready && page.built.length > 0
                        onClicked: page.run()
                    }
                    QButton {
                        text: qsTr("Edit in terminal")
                        glyph: Icons.terminal
                        enabled: page.built.length > 0
                        onClicked: Ui.toTerminal(page.built)
                    }
                    QButton {
                        text: qsTr("Copy")
                        glyph: Icons.copy
                        enabled: page.built.length > 0 && !(page.selected && page.selected.sensitive)
                        onClicked: { App.copyToClipboard(page.built); Ui.toast(qsTr("Copied"), "ok") }
                    }
                }
            }
            Item { Layout.fillHeight: true }
        }
    }
}
