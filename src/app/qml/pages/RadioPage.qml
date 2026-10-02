import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Radio")
    subtitle: qsTr("Serving cell, signal history, neighbours and radio configuration")
    headerActions: [
        QButton { text: qsTr("Refresh"); glyph: Icons.refresh; onClicked: { App.modem.refresh("radio"); App.modem.refresh("network"); App.modem.refresh("config") } }
    ]

    readonly property var srv: App.modem.serving
    readonly property var sig: App.modem.signal
    readonly property var cfg: App.modem.radioConfig
    readonly property var bandCfg: cfg.band || ({})
    property var selectedBands: []
    property int chartWindow: 900

    Connections {
        target: App.modem
        function onRadioConfigChanged() { page.selectedBands = (App.modem.radioConfig.band && App.modem.radioConfig.band.lteBands) ? App.modem.radioConfig.band.lteBands.slice() : [] }
    }
    Component.onCompleted: selectedBands = bandCfg.lteBands ? bandCfg.lteBands.slice() : []

    Card {
        title: qsTr("Serving cell")
        glyph: Icons.broadcast
        subtitle: Fmt.dash(page.srv.state)
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Technology"); value: page.srv.rat ? page.srv.rat + (page.srv.duplex ? " " + page.srv.duplex : "") : undefined }
        Field { label: qsTr("PLMN"); value: page.srv.mcc !== undefined ? String(page.srv.mcc).padStart(3, "0") + "-" + String(page.srv.mnc).padStart(2, "0") : undefined }
        Field { label: qsTr("Cell ID"); value: page.srv.ciHex !== undefined ? App.redact("cell", page.srv.ciHex + "  (eNB " + page.srv.enbId + ", sector " + page.srv.sector + ")") : undefined }
        Field { label: qsTr("PCI"); value: page.srv.pci }
        Field { label: qsTr("EARFCN · band"); value: page.srv.earfcn !== undefined ? page.srv.earfcn + " · B" + page.srv.band : undefined }
        Field { label: qsTr("Downlink"); value: Fmt.mhz(page.srv.dlMHz); unit: page.srv.dlBwMHz !== undefined ? page.srv.dlBwMHz + " MHz wide" : "" }
        Field { label: qsTr("Uplink"); value: Fmt.mhz(page.srv.ulMHz); unit: page.srv.ulBwMHz !== undefined ? page.srv.ulBwMHz + " MHz wide" : "" }
        Field { label: qsTr("TAC"); value: page.srv.tacHex !== undefined ? App.redact("cell", page.srv.tacHex + " (" + page.srv.tac + ")") : undefined }
        Field { label: qsTr("RSRP"); value: page.srv.rsrp; unit: "dBm"; valueColor: Theme.quality(page.sig.rsrpQuality || 0) }
        Field { label: qsTr("RSRQ"); value: page.srv.rsrq; unit: "dB"; valueColor: Theme.quality(page.sig.rsrqQuality || 0) }
        Field { label: qsTr("SINR"); value: Fmt.num(page.sig.sinr, 1); unit: "dB"; valueColor: Theme.quality(page.sig.sinrQuality || 0) }
        Field { label: qsTr("RSSI"); value: page.srv.rssi; unit: "dBm" }
        Field { label: qsTr("Srxlev"); value: page.srv.srxlev }
    }

    Card {
        title: qsTr("Signal history")
        glyph: Icons.bars
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        actions: [
            QButton { text: "5m"; compact: true; checked: page.chartWindow === 300; onClicked: page.chartWindow = 300 },
            QButton { text: "15m"; compact: true; checked: page.chartWindow === 900; onClicked: page.chartWindow = 900 },
            QButton { text: "1h"; compact: true; checked: page.chartWindow === 3600; onClicked: page.chartWindow = 3600 },
            QButton { glyph: historyCard.chartsPaused ? Icons.play : Icons.pause; compact: true; checked: historyCard.chartsPaused; onClicked: historyCard.chartsPaused = !historyCard.chartsPaused }
        ]
        property bool chartsPaused: false
        id: historyCard

        component Chart: ColumnLayout {
            id: chart
            property string name
            property var series
            property color tone
            property real lo
            property real hi
            property var bands: []
            property int windowSeconds: 900
            property bool paused: false
            spacing: 2
            Layout.fillWidth: true
            RowLayout {
                Layout.fillWidth: true
                Label { text: chart.name; font.pixelSize: Theme.caption; color: chart.tone; strong: true }
                Item { Layout.fillWidth: true }
                Label {
                    text: chart.series && chart.series.hasData ? Number(chart.series.last).toFixed(1) + " " + chart.series.unit : "—"
                    font.pixelSize: Theme.caption
                    dim: true
                }
            }
            LineChart {
                Layout.fillWidth: true
                Layout.preferredHeight: 92
                series: [chart.series]
                colors: [chart.tone]
                bands: chart.bands
                windowSeconds: chart.windowSeconds
                minY: chart.lo
                maxY: chart.hi
                paused: chart.paused
                gridColor: Theme.alpha(Theme.controlColor, 0.12)
                textColor: Theme.darkForeground
                fontFamily: Theme.fontFamily
                fontPixelSize: Theme.caption
            }
        }

        Chart {
            windowSeconds: page.chartWindow; paused: historyCard.chartsPaused
            name: "RSRP"; series: App.modem.rsrpSeries; tone: Theme.accent; lo: -130; hi: -60
            bands: [{ from: -130, to: -100, color: Theme.alpha(Theme.red, 0.05) }, { from: -80, to: -60, color: Theme.alpha(Theme.green, 0.05) }]
        }
        Chart {
            windowSeconds: page.chartWindow; paused: historyCard.chartsPaused
            name: "RSRQ"; series: App.modem.rsrqSeries; tone: Theme.cyan; lo: -25; hi: -3
            bands: [{ from: -25, to: -15, color: Theme.alpha(Theme.red, 0.05) }]
        }
        Chart {
            windowSeconds: page.chartWindow; paused: historyCard.chartsPaused
            name: "SINR"; series: App.modem.sinrSeries; tone: Theme.green; lo: -10; hi: 30
            bands: [{ from: -10, to: 0, color: Theme.alpha(Theme.red, 0.05) }, { from: 20, to: 30, color: Theme.alpha(Theme.green, 0.05) }]
        }
        Chart {
            windowSeconds: page.chartWindow; paused: historyCard.chartsPaused
            name: "RSSI"; series: App.modem.rssiSeries; tone: Theme.magenta; lo: -110; hi: -40
        }
    }

    Card {
        title: qsTr("Neighbour cells")
        glyph: Icons.sitemap
        subtitle: qsTr("%1 measured").arg(App.modem.neighbours.length)
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Layout.alignment: Qt.AlignTop

        DataTable {
            Layout.fillWidth: true
            rows: App.modem.neighbours.slice().sort((a, b) => (b.rsrp !== undefined ? b.rsrp : (b.rscp || -999)) - (a.rsrp !== undefined ? a.rsrp : (a.rscp || -999)))
            emptyText: qsTr("No neighbour measurements yet.")
            columns: [
                { title: qsTr("TYPE"), width: 0.11, format: r => r.rat + (r.kind === "intra" || r.kind === "inter" ? " " + r.kind : "") },
                { title: qsTr("CHANNEL"), width: 0.11, format: r => Fmt.dash(r.earfcn !== undefined ? r.earfcn : r.uarfcn) },
                { title: qsTr("BAND"), width: 0.08, format: r => r.band !== undefined ? "B" + r.band : "—" },
                { title: qsTr("FREQ"), width: 0.12, format: r => Fmt.mhz(r.dlMHz) },
                { title: qsTr("PCI/PSC"), width: 0.09, format: r => Fmt.dash(r.pci !== undefined ? r.pci : r.psc) },
                { title: qsTr("RSRP/RSCP"), width: 0.12, align: "right",
                  format: r => r.rsrp !== undefined ? r.rsrp + " dBm" : (r.rscp !== undefined ? Number(r.rscp).toFixed(1) + " dBm" : "—"),
                  color: r => r.rsrp !== undefined ? Theme.quality(r.rsrp >= -80 ? 4 : r.rsrp >= -90 ? 3 : r.rsrp >= -100 ? 2 : 1) : Theme.foreground },
                { title: qsTr("RSRQ/ECNO"), width: 0.12, align: "right",
                  format: r => r.rsrq !== undefined ? r.rsrq + " dB" : (r.ecno !== undefined ? Number(r.ecno).toFixed(1) + " dB" : "—") },
                { title: qsTr("SRXLEV"), width: 0.08, align: "right", format: r => Fmt.dash(r.srxlev) },
                { title: qsTr("VS SERVING"), width: 0.13, align: "right",
                  format: r => (r.rsrp !== undefined && page.srv.rsrp !== undefined) ? (r.pci === page.srv.pci && r.earfcn === page.srv.earfcn ? qsTr("serving") : Fmt.signed(r.rsrp - page.srv.rsrp) + " dB") : "—",
                  color: r => (r.rsrp !== undefined && page.srv.rsrp !== undefined && r.rsrp - page.srv.rsrp > 3 && !(r.pci === page.srv.pci && r.earfcn === page.srv.earfcn)) ? Theme.green : Theme.darkForeground }
            ]
        }
    }

    Card {
        title: qsTr("LTE bands")
        glyph: Icons.sliders
        subtitle: qsTr("mask %1").arg(Fmt.dash(page.bandCfg.lteMask))
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Label {
            text: qsTr("Bands the module may use. Disabling the serving band forces a reselection.")
            dim: true
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: Theme.bodySmall
        }
        Flow {
            Layout.fillWidth: true
            spacing: 14
            Repeater {
                model: [1, 3, 5, 7, 8, 20, 38, 40, 41]
                QCheck {
                    required property int modelData
                    text: "B" + modelData + (page.srv.band === modelData ? " ●" : "")
                    checked: page.selectedBands.indexOf(modelData) >= 0
                    onToggled: (on) => {
                        const list = page.selectedBands.filter(b => b !== modelData)
                        if (on) list.push(modelData)
                        page.selectedBands = list.sort((a, b) => a - b)
                    }
                }
            }
        }
        Field { label: qsTr("2G/3G bands"); value: page.bandCfg.gwBands ? page.bandCfg.gwBands.join(", ") : undefined; wrap: true }
        RowLayout {
            spacing: 6
            QButton {
                text: qsTr("Apply bands")
                primary: true
                busy: App.modem.busyActions.indexOf("bands") >= 0
                enabled: App.modem.ready && page.selectedBands.length > 0
                         && JSON.stringify(page.selectedBands) !== JSON.stringify(page.bandCfg.lteBands || [])
                onClicked: Ui.guarded(qsTr("Change LTE bands"),
                                      qsTr("Allow only bands %1? The module may drop the current cell.").arg(page.selectedBands.map(b => "B" + b).join(", ")),
                                      "W", () => App.modem.setLteBands(page.selectedBands))
            }
            QButton {
                text: qsTr("Revert")
                onClicked: Ui.guarded(qsTr("Revert bands"), qsTr("Restore the band masks from before the last change?"), "W", () => App.modem.revertBands())
            }
            QButton {
                text: qsTr("All EC25-E bands")
                onClicked: page.selectedBands = [1, 3, 5, 7, 8, 20, 38, 40, 41]
            }
        }
    }

    Card {
        title: qsTr("Network selection")
        glyph: Icons.globe
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        GridLayout {
            columns: 3
            columnSpacing: 8
            rowSpacing: 8
            Layout.fillWidth: true

            Label { text: qsTr("Scan mode"); dim: true }
            QCombo {
                id: scanMode
                Layout.fillWidth: true
                items: [{ value: 0, label: qsTr("Automatic") }, { value: 1, label: qsTr("GSM only") }, { value: 2, label: qsTr("WCDMA only") }, { value: 3, label: qsTr("LTE only") }]
                selectedValue: page.cfg.nwscanmode
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && scanMode.currentValue !== undefined && scanMode.currentValue !== page.cfg.nwscanmode
                onClicked: Ui.guarded(qsTr("Scan mode"), qsTr("Set RAT scan mode to %1?").arg(scanMode.currentText), "W", () => App.modem.setScanMode(scanMode.currentValue))
            }

            Label { text: qsTr("Scan order"); dim: true }
            QField {
                id: scanSeq
                Layout.fillWidth: true
                text: Fmt.dash(page.cfg.nwscanseq) === "—" ? "" : page.cfg.nwscanseq
                placeholderText: "0403010205"
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && scanSeq.text !== page.cfg.nwscanseq
                onClicked: Ui.guarded(qsTr("Scan order"), qsTr("Set the RAT scan order to %1 (04 LTE, 03 WCDMA, 01 GSM)?").arg(scanSeq.text), "W", () => App.modem.setScanSequence(scanSeq.text))
            }

            Label { text: qsTr("Roaming"); dim: true }
            QCombo {
                id: roam
                Layout.fillWidth: true
                items: [{ value: 255, label: qsTr("Automatic") }, { value: 2, label: qsTr("Enabled") }, { value: 1, label: qsTr("Disabled") }]
                selectedValue: page.cfg.roamservice
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && roam.currentValue !== undefined && roam.currentValue !== page.cfg.roamservice
                onClicked: Ui.guarded(qsTr("Roaming"), qsTr("Set roaming service to %1?").arg(roam.currentText), "W", () => App.modem.setRoamService(roam.currentValue))
            }

            Label { text: qsTr("Service domain"); dim: true }
            QCombo {
                id: domain
                Layout.fillWidth: true
                items: [{ value: 2, label: qsTr("CS and PS") }, { value: 1, label: qsTr("PS only") }, { value: 0, label: qsTr("CS only") }]
                selectedValue: page.cfg.servicedomain
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && domain.currentValue !== undefined && domain.currentValue !== page.cfg.servicedomain
                onClicked: Ui.guarded(qsTr("Service domain"), qsTr("Set the service domain to %1?").arg(domain.currentText), "W", () => App.modem.setServiceDomain(domain.currentValue))
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.alpha(Theme.controlColor, 0.15) }

        RowLayout {
            spacing: 8
            Label { text: qsTr("Operators"); strong: true }
            Item { Layout.fillWidth: true }
            QButton {
                text: App.modem.scanning ? qsTr("Scanning (up to 3 min)…") : qsTr("Scan")
                glyph: Icons.search
                busy: App.modem.scanning
                enabled: App.modem.ready
                onClicked: App.modem.scanOperators()
            }
            QButton {
                text: qsTr("Automatic")
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Automatic selection"), qsTr("Return to automatic operator selection?"), "W", () => App.modem.selectAutomaticOperator())
            }
        }
        Repeater {
            model: App.modem.operators
            RowLayout {
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                Badge {
                    text: modelData.statText
                    tone: modelData.stat === 2 ? Theme.green : modelData.stat === 3 ? Theme.red : Theme.accent
                    Layout.preferredWidth: 86
                }
                Label { text: modelData.longName; Layout.fillWidth: true }
                Label { text: modelData.numeric + " · " + Fmt.dash(modelData.actText); dim: true }
                QButton {
                    text: qsTr("Select")
                    compact: true
                    enabled: App.modem.ready && modelData.stat !== 3
                    onClicked: Ui.guarded(qsTr("Manual selection"),
                                          qsTr("Register on %1 (%2)? If it fails the modem stays deregistered until you choose Automatic.").arg(modelData.longName).arg(modelData.numeric),
                                          "W", () => App.modem.selectOperator(modelData.numeric, modelData.act !== undefined ? modelData.act : 7))
                }
            }
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.alpha(Theme.controlColor, 0.15) }

        RowLayout {
            spacing: 8
            Label { text: qsTr("Cell lock"); strong: true }
            Badge {
                text: page.cfg.lock && page.cfg.lock.locked ? qsTr("LOCKED") : qsTr("free")
                tone: page.cfg.lock && page.cfg.lock.locked ? Theme.yellow : Theme.green
            }
            Label {
                visible: !!(page.cfg.lock && page.cfg.lock.locked)
                text: page.cfg.lock && page.cfg.lock.cells ? page.cfg.lock.cells.map(c => c.earfcn + "/" + c.pci).join(", ") : ""
                dim: true
            }
        }
        RowLayout {
            spacing: 6
            QField { id: lockEarfcn; placeholderText: "EARFCN"; Layout.preferredWidth: 110; text: page.srv.earfcn !== undefined ? String(page.srv.earfcn) : "" }
            QField { id: lockPci; placeholderText: "PCI"; Layout.preferredWidth: 80; text: page.srv.pci !== undefined ? String(page.srv.pci) : "" }
            QButton {
                text: qsTr("Lock")
                danger: true
                enabled: App.modem.ready && lockEarfcn.text.length > 0 && lockPci.text.length > 0
                onClicked: Ui.guarded(qsTr("Lock to cell"),
                                      qsTr("Lock the modem to EARFCN %1, PCI %2? If that cell disappears the modem has no service until the lock is cleared.").arg(lockEarfcn.text).arg(lockPci.text),
                                      "!", () => App.modem.lockCell(parseInt(lockEarfcn.text), parseInt(lockPci.text)))
            }
            QButton {
                text: qsTr("Clear lock")
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Clear cell lock"), qsTr("Remove the LTE cell lock?"), "W", () => App.modem.clearCellLock())
            }
        }
    }
}
