pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Overview")
    subtitle: Fmt.dash(App.modem.identity.model) + " · " + Fmt.dash(App.modem.identity.revision || App.modem.identity.firmware)
    headerActions: [
        QButton { text: qsTr("Refresh"); glyph: Icons.refresh; onClicked: App.modem.refresh("all") }
    ]

    readonly property var sig: App.modem.signal
    readonly property var srv: App.modem.serving
    readonly property var net: App.modem.network
    readonly property var sim: App.modem.sim
    readonly property var fix: App.gnss.fix

    Card {
        title: qsTr("Signal")
        glyph: Icons.radio
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        RowLayout {
            spacing: 18
            ColumnLayout {
                spacing: 2
                RowLayout {
                    spacing: 6
                    Label {
                        text: page.sig.rsrp !== undefined ? page.sig.rsrp : page.sig.rscp !== undefined ? page.sig.rscp : "—"
                        font.pixelSize: Theme.display
                        color: Theme.quality(page.sig.quality || 0)
                    }
                    Label { text: page.sig.rscp !== undefined ? "dBm RSCP" : "dBm RSRP"; dim: true; Layout.alignment: Qt.AlignBottom; Layout.bottomMargin: 4 }
                }
                RowLayout {
                    spacing: 8
                    SignalBars { quality: page.sig.quality || 0; maxHeight: 16; barWidth: 5 }
                    Label { text: Fmt.dash(page.sig.qualityText); color: Theme.quality(page.sig.quality || 0) }
                }
            }
            GridLayout {
                columns: 2
                columnSpacing: 12
                rowSpacing: 2
                Layout.fillWidth: true
                Label { text: page.sig.rscp !== undefined ? "Ec/Io" : "RSRQ"; dim: true }
                Label {
                    text: Fmt.dash(page.sig.rscp !== undefined ? page.sig.ecio : page.sig.rsrq) + " dB"
                    color: Theme.quality((page.sig.rscp !== undefined ? page.sig.ecioQuality : page.sig.rsrqQuality) || 0)
                }
                Label { visible: App.modem.capabilities.signalRatio !== false && page.sig.rscp === undefined; text: App.modem.capabilities.signalRatioLabel || "SINR"; dim: true }
                Label { visible: App.modem.capabilities.signalRatio !== false && page.sig.rscp === undefined; text: Fmt.num(page.sig.sinr, 1) + " dB"; color: Theme.quality(page.sig.sinrQuality || 0) }
                Label { text: "RSSI"; dim: true }
                Label { text: Fmt.dash(page.sig.rssi) + " dBm"; color: Theme.quality(page.sig.rssiQuality || 0) }
            }
        }
        LineChart {
            Layout.fillWidth: true
            Layout.preferredHeight: 110
            series: [App.modem.rsrpSeries]
            colors: [Theme.accent]
            windowSeconds: 900
            minY: -130
            maxY: -60
            fill: true
            gridColor: Theme.alpha(Theme.controlColor, 0.12)
            textColor: Theme.darkForeground
            fontFamily: Theme.fontFamily
            fontPixelSize: Theme.caption
            unit: (page.sig.rscp !== undefined ? "RSCP" : "RSRP") + " dBm · 15 min"
        }
    }

    Card {
        title: qsTr("Network")
        glyph: Icons.broadcast
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Operator"); value: page.net.operator }
        Field {
            label: qsTr("Registration")
            // The domain of the technology in use: PS on 3G/2G, EPS on LTE.
            readonly property string rat: String(page.srv.rat || (page.net.nwinfo ? page.net.nwinfo.act : "") || "").toUpperCase()
            readonly property bool legacy: rat.indexOf("WCDMA") >= 0 || rat.indexOf("UMTS") >= 0 || rat.indexOf("GSM") >= 0
            value: (legacy && (page.net.ps || page.net.cs)) ? (page.net.ps || page.net.cs).statText
                 : page.net.eps ? page.net.eps.statText : undefined
            valueColor: page.net.registered ? Theme.green : Theme.red
        }
        Field {
            label: qsTr("Technology")
            value: page.net.nwinfo ? page.net.nwinfo.act
                 : App.modem.serving.rat ? App.modem.serving.rat + (App.modem.serving.duplex ? " " + App.modem.serving.duplex : "")
                 : page.net.cops ? page.net.cops.actText : undefined
        }
        Field {
            label: qsTr("Band")
            // Same form as the status strip on every modem: "LTE B3", "LTE-M B20".
            value: page.srv.band !== undefined ? (page.srv.rat ? page.srv.rat + " " : "") + "B" + page.srv.band
                 : page.net.nwinfo ? page.net.nwinfo.band : undefined
        }
        Field { label: page.srv.uarfcn !== undefined ? qsTr("UARFCN") : qsTr("EARFCN"); value: page.srv.earfcn !== undefined ? page.srv.earfcn : page.srv.uarfcn; unit: page.srv.dlMHz !== undefined ? "↓ " + Fmt.mhz(page.srv.dlMHz) : "" }
        Field {
            label: qsTr("Cell")
            value: page.srv.enbId !== undefined ? App.redact("cell", "eNB " + page.srv.enbId + " / " + page.srv.sector)
                 : page.srv.lacHex !== undefined && page.srv.ciHex !== undefined ? App.redact("cell", page.srv.ciHex) : undefined
        }
        Field {
            label: page.srv.psc !== undefined ? qsTr("PSC · LAC") : qsTr("PCI · TAC")
            value: page.srv.pci !== undefined ? page.srv.pci + " · " + App.redact("cell", page.srv.tacHex)
                 : page.srv.psc !== undefined ? page.srv.psc + " · " + App.redact("cell", page.srv.lacHex) : undefined
        }
        Field { label: qsTr("Radio"); value: page.net.cfunText }
    }

    Card {
        title: qsTr("Data connection")
        glyph: Icons.data
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field {
            label: Ui.networkManager
            value: App.systemIntegration ? (App.nm.available ? App.nm.deviceState : qsTr("not running")) : qsTr("disabled")
            valueColor: App.nm.connected ? Theme.green : Theme.foreground
        }
        Field { label: qsTr("Profile"); value: Ui.profileLabel(App.nm.activeConnection) }
        Field { label: qsTr("Address"); value: App.nm.ip4.length ? App.redact("ip", App.nm.ip4.join(", ")) : undefined }
        Field { label: qsTr("DNS"); value: App.nm.dns.length ? App.nm.dns.join(", ") : undefined }
        Field { label: qsTr("Interface"); value: App.net.interfaceName; unit: App.net.up ? "up" : "" }
        Field { label: qsTr("Throughput"); value: App.net.present ? "↓ " + Fmt.rate(App.net.rxRate) + "   ↑ " + Fmt.rate(App.net.txRate) : undefined }
        Field {
            label: qsTr("Module counters")
            visible: !!App.modem.capabilities.counters
            value: App.modem.packet.counters ? "↑ " + Fmt.bytes(App.modem.packet.counters.sent) + "   ↓ " + Fmt.bytes(App.modem.packet.counters.received) : undefined
        }
        RowLayout {
            spacing: 6
            visible: App.systemIntegration
            QButton {
                text: App.nm.connected ? qsTr("Disconnect") : qsTr("Connect")
                glyph: App.nm.connected ? Icons.unlink : Icons.link
                primary: !App.nm.connected
                busy: App.nm.busy
                enabled: App.nm.available && App.nm.device.length > 0
                onClicked: {
                    if (App.nm.connected) { App.nm.disconnectDevice(); return }
                    const uuid = App.settings.preferredProfile.length ? App.settings.preferredProfile
                               : (App.nm.profiles.length ? App.nm.profiles[0].uuid : "")
                    if (uuid.length) App.nm.connectProfile(uuid)
                    else Ui.go("data")
                }
            }
            QButton { text: qsTr("Manage…"); onClicked: Ui.go("data") }
        }
    }

    Card {
        title: qsTr("SIM")
        glyph: Icons.sim
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("State"); value: page.sim.state; valueColor: page.sim.ready ? Theme.green : Theme.red }
        Field { label: qsTr("ICCID"); value: App.redact("iccid", page.sim.iccid) }
        Field { label: qsTr("IMSI"); value: App.redact("imsi", page.sim.imsi) }
        Field { label: qsTr("Provider (SPN)"); value: page.sim.spn; visible: page.sim.spn !== undefined || !!App.modem.capabilities.simDetails }
        Field {
            label: qsTr("eUICC")
            value: App.modem.uicc.euicc === undefined ? qsTr("not read") : App.modem.uicc.euicc ? qsTr("yes") : qsTr("no")
        }
        Field { label: qsTr("EID"); value: App.redact("eid", App.modem.uicc.eid) }
        Field {
            label: qsTr("PIN / PUK left")
            value: page.sim.pin1 !== undefined ? page.sim.pin1 + " / " + page.sim.puk1 : undefined
            valueColor: (page.sim.pin1 || 3) < 2 ? Theme.red : Theme.foreground
        }
    }

    Card {
        title: qsTr("GNSS")
        glyph: Icons.gnss
        visible: Ui.hasGnss
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field {
            label: qsTr("Fix")
            value: page.fix.hasFix ? page.fix.fixText : App.modem.gnssEngine.on ? qsTr("searching") : qsTr("engine off")
            valueColor: page.fix.hasFix ? Theme.green : Theme.yellow
        }
        Field { label: qsTr("Satellites"); value: App.gnss.satellitesUsed + " used / " + App.gnss.satellitesInView + " in view" }
        Field { label: qsTr("Latitude"); value: page.fix.lat !== undefined ? App.redact("location", Fmt.coord(page.fix.lat, true)) : undefined }
        Field { label: qsTr("Longitude"); value: page.fix.lon !== undefined ? App.redact("location", Fmt.coord(page.fix.lon, false)) : undefined }
        Field { label: qsTr("Accuracy (est.)"); value: page.fix.accuracyM !== undefined ? "±" + Fmt.num(page.fix.accuracyM, 1) : undefined; unit: "m" }
        Field { label: qsTr("TTFF"); value: App.gnss.ttffSeconds >= 0 ? Fmt.duration(App.gnss.ttffSeconds) : undefined }
        Field { label: qsTr("Source"); value: App.gnss.sourceDetail }
    }

    Card {
        title: qsTr("Module")
        glyph: Icons.chip
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Model"); value: (App.modem.identity.manufacturer || "") + " " + (App.modem.identity.model || "") }
        Field { label: qsTr("Firmware"); value: App.modem.identity.firmware }
        Field { label: qsTr("IMEI"); value: App.redact("imei", App.modem.identity.imei) }
        Field {
            label: qsTr("Temperature")
            value: App.modem.health.temps ? App.modem.health.temps.map(t => t.name + " " + t.celsius + "°").join("  ") : undefined
        }
        Field { label: qsTr("Supply"); value: App.modem.health.millivolts; unit: "mV" }
        Field { label: qsTr("Module clock"); value: App.modem.health.clock ? App.modem.health.clock.text : undefined }
    }

    Card {
        title: qsTr("Events")
        glyph: Icons.history
        Layout.fillWidth: true
        Layout.columnSpan: page.columns
        actions: [
            QButton { text: qsTr("Clear"); compact: true; onClicked: App.modem.clearEvents() }
        ]
        Label {
            visible: App.modem.events.length === 0
            text: qsTr("No events yet.")
            dim: true
        }
        Repeater {
            model: App.modem.events.slice(0, 12)
            RowLayout {
                id: event
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                Label { text: event.modelData.time; dim: true; font.pixelSize: Theme.bodySmall }
                Badge {
                    text: event.modelData.kind
                    tone: event.modelData.kind === "port" ? Theme.red : event.modelData.kind === "gnss" ? Theme.cyan
                        : event.modelData.kind === "radio" || event.modelData.kind === "network" ? Theme.accent
                        : event.modelData.kind === "data" ? Theme.green : Theme.magenta
                    Layout.preferredWidth: 72
                }
                Label { text: App.redactText(event.modelData.text); Layout.fillWidth: true }
            }
        }
    }
}
