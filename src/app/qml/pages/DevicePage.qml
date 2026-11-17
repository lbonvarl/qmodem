import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Device")
    subtitle: qsTr("Module identity, health, USB ports and power")
    headerActions: [
        QButton { text: qsTr("Refresh"); glyph: Icons.refresh; onClicked: { App.modem.refresh("identity"); App.modem.refresh("health"); App.modem.refresh("config") } }
    ]

    readonly property var id_: App.modem.identity
    readonly property var health: App.modem.health
    readonly property var ports: App.modem.ports
    readonly property var cfg: App.modem.radioConfig
    readonly property var prof: App.modem.profile
    readonly property var caps: App.modem.capabilities
    // Port rows for the interfaces this modem has (from its profile, or discovered).
    function hasRole(role) { return (!!page.prof.ports && page.prof.ports[role] !== undefined) || !!page.ports[role] }
    function ifLabel(name, role) {
        const n = page.prof.ports ? page.prof.ports[role] : undefined
        return n !== undefined ? name + " (if" + String(n).padStart(2, "0") + ")" : name
    }

    Card {
        title: qsTr("Modem profile")
        glyph: Icons.book
        subtitle: page.prof.id ? Fmt.dash(page.prof.vendor) + " " + Fmt.dash(page.prof.name) : qsTr("not connected")
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Profile"); value: page.prof.id }
        Field {
            label: qsTr("Recognised by")
            value: ({ usb: qsTr("USB id"), model: qsTr("ATI model"), forced: qsTr("forced in settings"), fallback: qsTr("fallback (unknown modem)") })[page.prof.resolvedBy]
            valueColor: page.prof.resolvedBy === "fallback" ? Theme.yellow : Theme.foreground
        }
        Field { label: qsTr("Driver"); value: page.prof.driverName }
        Field { label: qsTr("Definition"); value: page.prof.source }
        Field { label: qsTr("eUICC access"); value: page.prof.euiccMethod === "csim" ? "AT+CSIM (MANAGE CHANNEL)" : page.prof.euiccMethod === "ccho" ? "AT+CCHO / AT+CGLA" : undefined }
        Field { label: qsTr("Command sets"); value: page.prof.library ? page.prof.library.join(", ") : undefined }
        Label {
            text: qsTr("Profiles describe how qmodem recognises a modem and which ports and commands it uses. Put a JSON file in %1 to override a setting or add a modem that reuses a driver.").arg(App.displayPath(App.modemProfileDirectory))
            dim: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            Layout.fillWidth: true
            QCombo {
                id: forced
                Layout.fillWidth: true
                items: [{ value: "", label: qsTr("Recognise automatically") }].concat(App.modemProfiles.map(p => ({ value: p.id, label: p.vendor + " " + p.name + " (" + p.id + ")" })))
                selectedValue: App.settings.modemProfile
            }
            QButton {
                text: qsTr("Use")
                enabled: forced.currentValue !== undefined && forced.currentValue !== App.settings.modemProfile
                onClicked: { App.settings.modemProfile = forced.currentValue; App.modem.reconnect() }
            }
            QButton { text: qsTr("Reload files"); glyph: Icons.refresh; onClicked: App.reloadModemProfiles() }
        }
    }

    Card {
        title: qsTr("Module")
        glyph: Icons.chip
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Manufacturer"); value: page.id_.manufacturer }
        Field { label: qsTr("Model"); value: page.id_.model }
        Field { label: qsTr("Revision"); value: page.id_.revision; visible: page.id_.revision !== undefined } // none on Nordic (no ATI)
        Field { visible: page.id_.slmVersion !== undefined; label: qsTr("Serial LTE Modem"); value: page.id_.slmVersion }
        Field { visible: page.id_.serialModemVersion !== undefined; label: qsTr("Serial Modem"); value: page.id_.serialModemVersion }
        Field { label: qsTr("Firmware"); value: page.id_.firmware; wrap: true; visible: page.id_.firmware !== page.id_.revision }
        Field { label: qsTr("Sub-edition"); value: page.id_.subEdition; visible: page.id_.subEdition !== undefined }
        Field { label: qsTr("Hardware"); value: page.id_.hwRevision !== undefined ? qsTr("rev %1").arg(page.id_.hwRevision) + (page.id_.sku ? " · SKU " + page.id_.sku : "") : undefined; visible: page.id_.hwRevision !== undefined }
        Field { label: qsTr("Carrier config"); value: page.id_.carrierConfig; visible: page.id_.carrierConfig !== undefined }
        Field { label: qsTr("PRI"); value: page.id_.priPartNumber !== undefined ? page.id_.priPartNumber + " · " + Fmt.dash(page.id_.carrierPri) : undefined; wrap: true; visible: page.id_.priPartNumber !== undefined }
        Field { label: qsTr("IMEI"); value: App.redact("imei", page.id_.imei) }
        Field { label: qsTr("Serial (FSN)"); value: App.redact("imei", page.id_.fsn); visible: page.id_.fsn !== undefined }
        Field { label: qsTr("USB product"); value: page.ports.product ? [page.ports.manufacturer, page.ports.product].filter(x => !!x).join(" ") : undefined;
                hint: page.ports.product === "Android" ? qsTr("default USB strings of this module") : "" }
    }

    Card {
        title: qsTr("Health")
        glyph: Icons.thermometer
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Repeater {
            model: page.health.temps || []
            Field {
                required property var modelData
                label: modelData.name
                value: modelData.celsius
                unit: "°C"
                valueColor: modelData.celsius > 75 ? Theme.red : modelData.celsius > 60 ? Theme.yellow : Theme.foreground
            }
        }
        Field {
            label: qsTr("Supply voltage")
            value: page.health.millivolts
            unit: "mV"
            valueColor: (page.health.millivolts || 3800) < 3400 ? Theme.red : Theme.foreground
        }
        Field {
            label: qsTr("Thermal, power")
            visible: page.health.tempState !== undefined
            value: [page.health.tempState, page.health.voltState].filter(v => !!v).join(" · ")
            valueColor: page.health.tempState && page.health.tempState !== "Normal" ? Theme.yellow : Theme.foreground
        }
        LineChart {
            Layout.fillWidth: true
            Layout.preferredHeight: 100
            series: [App.modem.tempSeries]
            colors: [Theme.orange]
            minY: 10
            maxY: 90
            windowSeconds: 3600
            gridColor: Theme.alpha(Theme.controlColor, 0.12)
            textColor: Theme.darkForeground
            fontFamily: Theme.fontFamily
            fontPixelSize: Theme.caption
            unit: "max °C · 1 h"
        }
        Field { label: qsTr("Module clock"); value: page.health.clock ? page.health.clock.text : undefined }
        Field { label: qsTr("Network time (UTC)"); value: page.health.networkTime ? page.health.networkTime.text : undefined }
    }

    Card {
        title: qsTr("USB & ports")
        glyph: Icons.plug
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("USB device"); value: page.ports.usbPath; wrap: true }
        Field { label: qsTr("IDs"); value: page.ports.vendorId ? page.ports.vendorId + ":" + page.ports.productId : undefined }
        Field { label: page.ifLabel(qsTr("DM"), "dm"); value: page.ports.dm; visible: page.hasRole("dm") }
        Field { label: page.ifLabel(qsTr("NMEA"), "nmea"); value: page.ports.nmea; visible: page.hasRole("nmea") }
        Field { label: page.ifLabel(qsTr("AT"), "at"); value: page.ports.at; valueColor: App.modem.ready ? Theme.green : Theme.foreground }
        Field { label: page.ifLabel(qsTr("AT / modem"), "modem"); value: page.ports.modem; visible: !!page.ports.modem }
        Field { label: page.ifLabel(qsTr("QMI"), "qmi"); value: page.ports.qmi; visible: page.hasRole("qmi") }
        Field { label: qsTr("Network device"); value: page.ports.netdev; unit: page.ports.netDriver || "" }
        Field { label: page.ifLabel(page.caps.legatoHost ? qsTr("ECM (module Linux)") : qsTr("ECM"), "ecm"); value: page.ports.ecm ? page.ports.ecm + (page.caps.legatoHost ? " → " + page.caps.legatoHost : "") : undefined; visible: !!page.ports.ecm }
        Field { label: qsTr("Serial driver"); value: page.ports.serialDriver }
        Field { label: qsTr("USB network mode"); value: page.cfg.usbnetText; visible: !!page.caps.usbNet }
        Field { label: qsTr("USB composition"); value: page.cfg.usbComposition; visible: page.cfg.usbComposition !== undefined }
        Field { label: qsTr("Command queue"); value: App.modem.engine.queueLength }
        QButton { text: qsTr("Reconnect AT port"); glyph: Icons.refresh; onClicked: App.modem.reconnect() }
    }

    Card {
        title: qsTr("Unsolicited results")
        glyph: Icons.broadcast
        visible: !!page.caps.urcPort
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("URC port"); value: page.cfg.urcport }
        Label {
            text: qsTr("URCs (registration changes, new messages…) go to one USB port. The default \"usbmodem\" is ttyUSB3, which ModemManager uses; qmodem polls, so it works either way. Command results such as ping always come back on the port that asked.")
            dim: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            QCombo {
                id: urcPort
                Layout.fillWidth: true
                items: [{ value: "usbmodem", label: "usbmodem (ttyUSB3)" }, { value: "usbat", label: "usbat (ttyUSB2)" }, { value: "uart1", label: "uart1" }]
                selectedValue: page.cfg.urcport
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && urcPort.currentValue !== undefined && urcPort.currentValue !== page.cfg.urcport
                onClicked: Ui.guarded(qsTr("URC port"), qsTr("Send URCs to %1?").arg(urcPort.currentText), "W", () => App.modem.setUrcPort(urcPort.currentValue))
            }
        }
    }

    Card {
        title: qsTr("Radio power")
        glyph: Icons.power
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Functionality"); value: App.modem.network.cfunText }
        Field { label: qsTr("Serial transport"); value: App.modem.transport.state === "cmux" ? qsTr("CMUX (AT channel %1)").arg(App.modem.transport.atChannel) : App.modem.transport.state }
        Field { label: qsTr("Transport error"); value: App.modem.transport.error; visible: !!App.modem.transport.error }
        Label {
            visible: App.mmManagesModem
            text: Ui.windows ? qsTr("Windows' mobile broadband service manages this modem's data connection: use Enable/Disable so it keeps track of the radio state.")
                          : qsTr("ModemManager manages this modem: use Enable/Disable so it keeps track of the radio state.")
            color: Theme.yellow
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            visible: App.mmManagesModem
            QButton { text: qsTr("Enable modem"); onClicked: App.mm.setEnabled(true) }
            QButton { text: qsTr("Disable modem"); onClicked: Ui.confirm(qsTr("Disable modem"), qsTr("Turn the radio off through %1?").arg(Ui.modemManager), "W", () => App.mm.setEnabled(false)) }
        }
        RowLayout {
            spacing: 6
            visible: !App.mmManagesModem
            QButton {
                text: qsTr("Full")
                checked: App.modem.network.cfun === 1
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Radio on"), qsTr("Set full functionality (AT+CFUN=1)?"), "W", () => App.modem.setFunctionality(1))
            }
            QButton {
                text: qsTr("Flight mode")
                checked: App.modem.network.cfun === 4
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Flight mode"), qsTr("Turn the radio off (AT+CFUN=4)? The data connection drops."), "W", () => App.modem.setFunctionality(4))
            }
            QButton {
                text: qsTr("Minimum")
                checked: App.modem.network.cfun === 0
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Minimum functionality"), qsTr("Set minimum functionality (AT+CFUN=0)? Radio and SIM are off."), "W", () => App.modem.setFunctionality(0))
            }
        }
    }

    Card {
        title: qsTr("Maintenance")
        glyph: Icons.warning
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Label {
            text: qsTr("Rebooting makes the USB ports disappear for about 20 s; qmodem reconnects on its own. Firmware updates and NV restores are not done from here.")
            dim: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        QButton {
            text: qsTr("Reboot module")
            visible: !!page.caps.rebootCommand
            glyph: Icons.power
            danger: true
            enabled: App.modem.ready
            onClicked: Ui.guarded(qsTr("Reboot module"), qsTr("Reboot the %1 (%2)? The data connection and GNSS session are interrupted.").arg(page.prof.name || qsTr("module")).arg(page.caps.rebootCommand || "AT+CFUN=1,1"), "!",
                                  () => App.modem.rebootModule())
        }
    }
}
