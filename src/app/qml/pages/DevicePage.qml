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

    Card {
        title: qsTr("Module")
        glyph: Icons.chip
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Manufacturer"); value: page.id_.manufacturer }
        Field { label: qsTr("Model"); value: page.id_.model }
        Field { label: qsTr("Revision"); value: page.id_.revision }
        Field { label: qsTr("Firmware"); value: page.id_.firmware; wrap: true }
        Field { label: qsTr("Sub-edition"); value: page.id_.subEdition }
        Field { label: qsTr("IMEI"); value: App.redact("imei", page.id_.imei) }
        Field { label: qsTr("USB product"); value: page.ports.product ? page.ports.manufacturer + " " + page.ports.product : undefined }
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
        Field { label: qsTr("DM (if00)"); value: page.ports.dm }
        Field { label: qsTr("NMEA (if01)"); value: page.ports.nmea }
        Field { label: qsTr("AT (if02)"); value: page.ports.at; valueColor: App.modem.ready ? Theme.green : Theme.foreground }
        Field { label: qsTr("AT / modem (if03)"); value: page.ports.modem }
        Field { label: qsTr("QMI (if04)"); value: page.ports.qmi }
        Field { label: qsTr("Network device"); value: page.ports.netdev; unit: page.ports.netDriver || "" }
        Field { label: qsTr("Serial driver"); value: page.ports.serialDriver }
        Field { label: qsTr("USB network mode"); value: page.cfg.usbnetText }
        Field { label: qsTr("Command queue"); value: App.modem.engine.queueLength }
        QButton { text: qsTr("Reconnect AT port"); glyph: Icons.refresh; onClicked: App.modem.reconnect() }
    }

    Card {
        title: qsTr("Unsolicited results")
        glyph: Icons.broadcast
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
        Label {
            visible: App.mmManagesModem
            text: qsTr("ModemManager manages this modem: use Enable/Disable so it keeps track of the radio state.")
            color: Theme.yellow
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            visible: App.mmManagesModem
            QButton { text: qsTr("Enable modem"); onClicked: App.mm.setEnabled(true) }
            QButton { text: qsTr("Disable modem"); onClicked: Ui.confirm(qsTr("Disable modem"), qsTr("Turn the radio off through ModemManager?"), "W", () => App.mm.setEnabled(false)) }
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
            glyph: Icons.power
            danger: true
            enabled: App.modem.ready
            onClicked: Ui.guarded(qsTr("Reboot module"), qsTr("Reboot the EC25 (AT+CFUN=1,1)? The data connection and GNSS session are interrupted."), "!",
                                  () => App.modem.rebootModule())
        }
    }
}
