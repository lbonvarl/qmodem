pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Terminal on the left, command library top right, details bottom right.
Item {
    id: page
    property string area: ""
    property string query: ""
    property var selected: null
    property var params: ({})
    property bool allVendors: false
    // Command sets of the connected modem (profile "library"), e.g. 3gpp + sierra.
    readonly property var vendors: App.modem.profile.library || ["3gpp", "quectel", "qualcomm"]
    readonly property string modemId: App.modem.profile.id || App.settings.activeModem
    readonly property string modemName: App.modem.profile.name || ""

    readonly property var filtered: App.library.commands.filter(c =>
        (area === "" || c.area === area)
        && (allVendors || vendors.indexOf(c.vendor) >= 0)
        && (allVendors || !c.firmware || !App.modem.capabilities.serialDialect
            || (c.firmware === "serial" ? ["slm", "sm"].indexOf(App.modem.capabilities.serialDialect) >= 0 : c.firmware === App.modem.capabilities.serialDialect))
        && (query === "" || (c.template + " " + c.summary + " " + (c.notes || "")).toLowerCase().indexOf(query.toLowerCase()) >= 0))
    function support(c) { return c && c.support ? c.support[page.modemId] : undefined }
    readonly property string built: selected ? App.library.build(selected.id, params) : ""
    readonly property bool sensitive: !!selected && selected.sensitive === true
    readonly property bool inQuick: built.length > 0 && App.settings.quickCommands.indexOf(built) >= 0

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

    RowLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 14

        TerminalView {
            id: terminal
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.preferredWidth: 1
        }

        ColumnLayout {
            Layout.fillHeight: true
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            spacing: 14

            Card {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: 1
                title: qsTr("Command library")
                glyph: Icons.book
                subtitle: qsTr("%1 of %2").arg(page.filtered.length).arg(App.library.commands.length)
                fillBody: true

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    QField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Search: band, gnss, pin…")
                        onTextChanged: page.query = text
                    }
                    QCombo {
                        Layout.preferredWidth: Math.round(190 * Theme.scale)
                        items: [{ value: "", label: qsTr("All areas") }].concat(App.library.areas.map(a => ({ value: a.id, label: a.title })))
                        selectedValue: page.area
                        onPicked: (v) => page.area = v
                    }
                    QButton {
                        text: page.allVendors ? qsTr("All modems") : (page.modemName || qsTr("This modem"))
                        compact: true
                        checked: page.allVendors
                        onClicked: page.allVendors = !page.allVendors
                    }
                }
                ListView {
                    id: list
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: page.filtered
                    spacing: 1
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: Rectangle {
                        id: row
                        required property var modelData
                        width: list.width - 8
                        implicitHeight: col.implicitHeight + 8
                        color: page.selected && page.selected.id === modelData.id ? Theme.alpha(Theme.controlColor, Theme.selectedFillAlpha)
                             : rowMouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                        Rectangle {
                            visible: !!page.selected && page.selected.id === row.modelData.id
                            width: 2
                            height: parent.height
                            color: Theme.accent
                        }
                        ColumnLayout {
                            id: col
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 8
                            anchors.rightMargin: 6
                            spacing: 0
                            RowLayout {
                                spacing: 8
                                Layout.fillWidth: true
                                Label { text: row.modelData.template; color: Theme.lightForeground; Layout.fillWidth: true }
                                Glyph {
                                    visible: App.settings.quickCommands.indexOf(row.modelData.template) >= 0
                                    text: Icons.bolt
                                    color: Theme.accent
                                    font.pixelSize: Theme.caption
                                }
                                Glyph { visible: page.support(row.modelData) === "verified"; text: Icons.check; color: Theme.green; font.pixelSize: Theme.caption }
                                Glyph { visible: page.support(row.modelData) === "unsupported"; text: Icons.cross; color: Theme.red; font.pixelSize: Theme.caption }
                                Badge { text: row.modelData.risk; tone: page.riskTone(row.modelData.risk) }
                            }
                            Label { text: row.modelData.summary; dim: true; font.pixelSize: Theme.caption; Layout.fillWidth: true }
                        }
                        MouseArea { id: rowMouse; anchors.fill: parent; hoverEnabled: true; onClicked: page.select(row.modelData) }
                    }
                    C.ScrollBar.vertical: C.ScrollBar { }
                }
            }

            Card {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: 1
                title: page.selected ? page.selected.id : qsTr("Details")
                glyph: Icons.code
                fillBody: true

                Label {
                    visible: !page.selected
                    text: qsTr("Pick a command above to see its syntax, risk and parameters, run it in the terminal or add it to the quick commands.")
                    dim: true
                    wrapMode: Text.WordWrap
                    Layout.fillWidth: true
                }
                Item {
                    visible: !page.selected
                    Layout.fillHeight: true
                }

                C.ScrollView {
                    id: detailScroll
                    visible: page.selected !== null
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentWidth: availableWidth
                    clip: true

                    ColumnLayout {
                        width: detailScroll.availableWidth
                        spacing: 8

                        Label {
                            text: page.selected ? page.selected.template : ""
                            font.pixelSize: Theme.subtitle
                            color: Theme.brightForeground
                            wrapMode: Text.WrapAnywhere
                            Layout.fillWidth: true
                        }
                        Label {
                            text: page.selected ? page.selected.summary : ""
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            Badge { text: page.selected ? Ui.riskText(page.selected.risk) : ""; tone: page.selected ? page.riskTone(page.selected.risk) : Theme.accent; solid: true }
                            Badge { text: page.selected ? page.selected.vendor : ""; tone: Theme.accent }
                            Badge {
                                readonly property var state: page.support(page.selected)
                                visible: !!page.selected
                                text: state === "verified" ? qsTr("verified on %1").arg(page.modemName || page.modemId)
                                    : state === "unsupported" ? qsTr("not supported on %1").arg(page.modemName || page.modemId)
                                    : state === "documented" ? qsTr("documented; hardware validation pending") : qsTr("unverified on this modem")
                                tone: state === "verified" ? Theme.green : state === "unsupported" ? Theme.red : Theme.darkForeground
                            }
                            Badge { visible: page.sensitive; text: qsTr("sensitive"); tone: Theme.magenta }
                            Badge { visible: !!page.selected && page.selected.urc !== undefined; text: qsTr("result via URC"); tone: Theme.cyan }
                        }
                        Label {
                            visible: !!page.selected && (page.selected.notes || "").length > 0
                            text: page.selected ? (page.selected.notes || "") : ""
                            wrapMode: Text.WordWrap
                            color: Theme.yellow
                            font.pixelSize: Theme.bodySmall
                            Layout.fillWidth: true
                        }

                        Repeater {
                            model: page.selected ? (page.selected.params || []) : []
                            RowLayout {
                                id: paramRow
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: 8
                                Label { text: paramRow.modelData.name; dim: true; Layout.preferredWidth: 90 }
                                QCombo {
                                    visible: paramRow.modelData.type === "enum"
                                    Layout.fillWidth: true
                                    items: paramRow.modelData.options || []
                                    selectedValue: page.params[paramRow.modelData.name]
                                    onPicked: (v) => page.setParam(paramRow.modelData.name, String(v))
                                }
                                QField {
                                    visible: paramRow.modelData.type !== "enum"
                                    Layout.fillWidth: true
                                    text: page.params[paramRow.modelData.name] !== undefined ? page.params[paramRow.modelData.name] : ""
                                    echoMode: paramRow.modelData.type === "secret" ? TextInput.Password : TextInput.Normal
                                    placeholderText: paramRow.modelData.hint || paramRow.modelData.type
                                    onTextEdited: page.setParam(paramRow.modelData.name, text)
                                }
                                Label {
                                    visible: paramRow.modelData.min !== undefined || paramRow.modelData.unit !== undefined
                                    text: (paramRow.modelData.min !== undefined ? paramRow.modelData.min + "…" + paramRow.modelData.max : "")
                                          + (paramRow.modelData.unit ? " " + paramRow.modelData.unit : "")
                                    dim: true
                                    font.pixelSize: Theme.caption
                                }
                            }
                        }

                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: builtText.implicitHeight + 14
                            color: Theme.darkerBackground
                            border.width: Theme.borderWidth
                            border.color: Theme.alpha(page.selected ? page.riskTone(page.selected.risk) : Theme.accent, 0.5)
                            TextEdit {
                                id: builtText
                                anchors.fill: parent
                                anchors.margins: 7
                                text: page.sensitive && page.built.indexOf("=") > 0 ? page.built.replace(/"[^"]*"/g, "\"****\"") : page.built
                                readOnly: true
                                selectByMouse: true
                                wrapMode: TextEdit.WrapAnywhere
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.body
                                color: Theme.accent
                            }
                        }
                        Flow {
                            Layout.fillWidth: true
                            spacing: 6
                            QButton {
                                text: qsTr("Run")
                                glyph: Icons.play
                                primary: !!page.selected && page.selected.risk === "R"
                                danger: !!page.selected && page.selected.risk === "!"
                                enabled: App.modem.ready && page.built.length > 0
                                onClicked: terminal.submitText(page.built)
                            }
                            QButton {
                                text: qsTr("Edit in terminal")
                                glyph: Icons.terminal
                                enabled: page.built.length > 0
                                onClicked: terminal.prefill(page.built)
                            }
                            QButton {
                                text: page.inQuick ? qsTr("In quick commands") : qsTr("Add to quick commands")
                                glyph: Icons.bolt
                                checked: page.inQuick
                                enabled: page.built.length > 0 && !page.inQuick
                                onClicked: {
                                    const shown = page.sensitive ? page.built.replace(/"[^"]*"/g, "\"****\"") : page.built
                                    if (App.settings.addQuickCommand(page.built)) Ui.toast(qsTr("Added %1 to quick commands").arg(shown), "ok")
                                }
                            }
                            QButton {
                                text: qsTr("Copy")
                                glyph: Icons.copy
                                enabled: page.built.length > 0 && !page.sensitive
                                onClicked: { App.copyToClipboard(page.built); Ui.toast(qsTr("Copied"), "ok") }
                            }
                        }
                    }
                }
            }
        }
    }
}
