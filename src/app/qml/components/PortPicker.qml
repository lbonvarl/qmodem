pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Port picker: the USB serial ports grouped by device, with the modem profile and
// role of each, and Connect / Disconnect / Auto. Opened from the sidebar port line.
C.Popup {
    id: picker

    readonly property string mode: App.modem.portMode
    readonly property string current: App.modem.ports.at || ""
    readonly property string nmea: App.modem.ports.nmea || ""
    // Ports grouped by USB device, in enumeration order.
    readonly property var groups: {
        const out = []
        const index = {}
        for (const p of App.serialPorts.ports) {
            if (index[p.device] === undefined) {
                index[p.device] = out.length
                out.push({ device: p.device, vendorId: p.vendorId, productId: p.productId, product: p.product,
                           manufacturer: p.manufacturer, serial: p.serial, profileName: p.profileName, ports: [] })
            }
            out[index[p.device]].ports.push(p)
        }
        return out
    }
    // The open port is not a USB serial port (simulator PTY, --at to another device).
    readonly property bool currentListed: App.serialPorts.ports.some(p => p.path === picker.current)

    function roleText(role) {
        return role === "at" ? "AT" : role === "nmea" ? "NMEA" : role === "dm" ? "DM" : role === "modem" ? qsTr("AT 2") : role
    }
    function roleTone(role) {
        return role === "at" ? Theme.accent : role === "nmea" ? Theme.green : role === "modem" ? Theme.controlColor : Theme.darkForeground
    }

    onOpened: App.serialPorts.refresh()

    modal: false
    focus: true
    padding: 14
    width: Math.min(Math.round(500 * Theme.scale), (parent && parent.Window.window ? parent.Window.window.width : 800) - 40)
    closePolicy: C.Popup.CloseOnEscape | C.Popup.CloseOnPressOutsideParent

    background: Rectangle {
        color: Theme.darkBackground
        border.width: Math.max(1, Theme.borderWidth)
        border.color: Theme.alpha(Theme.controlColor, Theme.hoverBorderAlpha)
    }

    contentItem: ColumnLayout {
        spacing: 10

        RowLayout {
            spacing: 10
            Glyph { text: Icons.plug; color: Theme.accent; font.pixelSize: Theme.title }
            Label { text: qsTr("Serial ports"); font.pixelSize: Theme.title; strong: true; Layout.fillWidth: true }
            Badge {
                text: picker.mode === "auto" ? qsTr("AUTO") : picker.mode === "manual" ? qsTr("MANUAL") : qsTr("DISCONNECTED")
                tone: picker.mode === "disconnected" ? Theme.yellow : Theme.accent
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            dim: true
            font.pixelSize: Theme.bodySmall
            text: picker.mode === "disconnected"
                  ? qsTr("qmodem has let go of the AT and NMEA ports; other tools can use them.")
                  : App.modem.ready ? qsTr("Connected to %1%2.").arg(picker.current).arg(picker.nmea ? qsTr(", NMEA on %1").arg(picker.nmea) : "")
                  : App.modem.stateDetail || App.modem.state
        }

        // The open port when it is not in the USB list.
        RowLayout {
            visible: picker.current.length > 0 && !picker.currentListed && picker.mode !== "disconnected"
            Layout.fillWidth: true
            spacing: 8
            Glyph { text: Icons.link; color: Theme.green; font.pixelSize: Theme.bodySmall }
            Label { text: picker.current; Layout.fillWidth: true }
            Label { text: qsTr("not a USB port"); dim: true; font.pixelSize: Theme.caption }
        }

        Label {
            visible: picker.groups.length === 0
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("No USB serial ports. Plug in the modem; the list follows.")
        }

        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(list.implicitHeight, Math.round(360 * Theme.scale))
            visible: picker.groups.length > 0
            contentHeight: list.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            C.ScrollBar.vertical: C.ScrollBar { policy: list.implicitHeight > parent.height ? C.ScrollBar.AsNeeded : C.ScrollBar.AlwaysOff }

            ColumnLayout {
                id: list
                width: parent.width
                spacing: 12

                Repeater {
                    model: picker.groups
                    ColumnLayout {
                        id: group
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: 4

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label {
                                text: group.modelData.product || group.modelData.manufacturer || qsTr("USB device")
                                strong: true
                                Layout.fillWidth: true
                            }
                            Badge {
                                visible: !!group.modelData.profileName
                                text: group.modelData.profileName || ""
                                tone: Theme.green
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            dim: true
                            font.pixelSize: Theme.caption
                            text: [group.modelData.vendorId + ":" + group.modelData.productId,
                                   group.modelData.manufacturer,
                                   group.modelData.serial ? qsTr("serial %1").arg(App.redact("serial", group.modelData.serial)) : "",
                                   qsTr("USB %1").arg(group.modelData.device)].filter(s => !!s).join("  ·  ")
                        }

                        Repeater {
                            model: group.modelData.ports
                            Rectangle {
                                id: portRow
                                required property var modelData
                                readonly property bool isAt: modelData.path === picker.current && picker.mode !== "disconnected"
                                readonly property bool isNmea: modelData.path === picker.nmea && picker.mode !== "disconnected"
                                Layout.fillWidth: true
                                implicitHeight: Math.round(32 * Theme.scale)
                                color: isAt ? Theme.alpha(Theme.accent, 0.10)
                                     : rowMouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                                MouseArea { id: rowMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 4
                                    spacing: 8
                                    Dot {
                                        tone: portRow.isAt ? (App.modem.ready ? Theme.green : Theme.yellow)
                                            : portRow.isNmea ? Theme.green : Theme.alpha(Theme.darkForeground, 0.4)
                                    }
                                    Label { text: portRow.modelData.path; Layout.preferredWidth: Math.round(140 * Theme.scale) }
                                    Badge {
                                        visible: !!portRow.modelData.role
                                        text: picker.roleText(portRow.modelData.role)
                                        tone: picker.roleTone(portRow.modelData.role)
                                    }
                                    Label {
                                        text: portRow.modelData.interface >= 0 ? qsTr("if%1").arg(("0" + portRow.modelData.interface.toString(16)).slice(-2)) : ""
                                        dim: true
                                        font.pixelSize: Theme.caption
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: portRow.isAt ? qsTr("in use (AT)") : portRow.isNmea ? qsTr("in use (GNSS)") : ""
                                        dim: true
                                        font.pixelSize: Theme.caption
                                        horizontalAlignment: Text.AlignRight
                                    }
                                    QButton {
                                        compact: true
                                        visible: !portRow.isAt && !portRow.isNmea
                                        primary: portRow.modelData.role === "at"
                                        text: qsTr("Connect")
                                        tooltip: portRow.modelData.role === "at" || !portRow.modelData.role
                                                 ? qsTr("Use %1 as the AT port").arg(portRow.modelData.path)
                                                 : qsTr("Use %1 as the AT port (the profile calls it %2)").arg(portRow.modelData.path).arg(picker.roleText(portRow.modelData.role))
                                        onClicked: App.modem.connectPort(portRow.modelData.path)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            QButton {
                text: qsTr("Auto")
                glyph: Icons.search
                compact: true
                checked: picker.mode === "auto"
                tooltip: qsTr("Find the first supported modem, as at start")
                onClicked: App.modem.autoConnect()
            }
            QButton {
                glyph: Icons.refresh
                compact: true
                tooltip: qsTr("Read the port list again")
                onClicked: App.serialPorts.refresh()
            }
            Item { Layout.fillWidth: true }
            QButton {
                visible: picker.mode !== "disconnected"
                text: qsTr("Disconnect")
                glyph: Icons.unlink
                danger: true
                compact: true
                tooltip: qsTr("Close the AT and NMEA ports and keep them closed for other tools")
                onClicked: App.modem.disconnectPort()
            }
            QButton {
                visible: picker.mode === "disconnected"
                text: qsTr("Connect")
                glyph: Icons.link
                primary: true
                compact: true
                tooltip: qsTr("Open the ports again")
                onClicked: App.modem.resume()
            }
        }
    }
}
