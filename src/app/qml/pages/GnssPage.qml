pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("GNSS")
    subtitle: qsTr("Fix, map, sky view and engine control")
    headerActions: [
        QButton {
            visible: page.available
            text: App.gnss.recording ? qsTr("Stop recording") : qsTr("Record track")
            glyph: App.gnss.recording ? Icons.stop : Icons.record
            danger: App.gnss.recording
            onClicked: {
                if (App.gnss.recording) { App.gnss.stopRecording(); Ui.toast(qsTr("Saved %1.gpx / .nmea").arg(App.gnss.recordingPath), "ok") }
                else App.gnss.startRecording()
            }
        },
        QButton {
            visible: page.available
            text: qsTr("Export GPX")
            glyph: Icons.download
            enabled: App.gnss.track.length > 0
            onClicked: {
                const path = App.gnss.exportGpx("")
                Ui.toast(path.length ? qsTr("Track exported to %1").arg(path) : qsTr("Export failed"), path.length ? "ok" : "error")
            }
        }
    ]

    readonly property var fix: App.gnss.fix
    readonly property var engine: App.modem.gnssEngine
    readonly property string kind: App.modem.capabilities.gnss || ""
    readonly property bool available: Ui.hasGnss
    readonly property bool engineShown: available && kind.length > 0
    readonly property var systemColors: ({
        "GPS": Theme.constellation("GPS"), "GLONASS": Theme.constellation("GLONASS"), "Galileo": Theme.constellation("Galileo"),
        "BeiDou": Theme.constellation("BeiDou"), "QZSS": Theme.constellation("QZSS"), "SBAS": Theme.constellation("SBAS"),
        "NavIC": Theme.constellation("NavIC")
    })

    Card {
        title: qsTr("No GNSS receiver")
        glyph: Icons.gnss
        visible: !page.available
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Label {
            text: App.modem.profile.name
                  ? qsTr("The %1 %2 has no GNSS receiver, so there is no position, sky view or NMEA to show. Replaying an NMEA log (qmodem --replay) still works.").arg(App.modem.profile.vendor || "").arg(App.modem.profile.name)
                  : qsTr("No modem with a GNSS receiver is connected.")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("Nordic GNSS firmware")
        glyph: Icons.info
        visible: !!App.modem.capabilities.gnssInBand
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Label {
            text: page.kind.length ? qsTr("Serial modem firmware sends fixes on the shared AT port. Sky view and NMEA recording are available when firmware also outputs NMEA sentences. LTE and GNSS share the radio; request PSM/eDRX on the Radio page for concurrent operation.")
                                  : qsTr("GNSS control needs Serial LTE Modem (#XGPS) or Serial Modem (#XGNSS) firmware. AT Client exposes cellular commands; factory firmware may manage GNSS itself.")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("Engine")
        glyph: Icons.power
        subtitle: page.kind === "sierra" ? Fmt.dash(page.engine.sessionStatus) : ""
        visible: page.engineShown
        Layout.fillWidth: true
        // Top left, as tall as the map beside it.
        Layout.fillHeight: page.columns > 1
        RowLayout {
            spacing: 10
            QToggle {
                text: page.engine.on ? qsTr("GNSS engine on") : qsTr("GNSS engine off")
                checked: page.engine.on === true
                enabled: App.modem.ready
                onToggled: (on) => Ui.guarded(on ? qsTr("Start GNSS") : qsTr("Stop GNSS"),
                                              on ? qsTr("Start the GNSS engine (%1)?").arg(page.kind === "sierra" ? "AT!GPSTRACK" : page.kind === "nordic-slm" ? page.engine.command : "AT+QGPS=1")
                                                 : qsTr("Stop the GNSS engine (%1)?").arg(page.kind === "sierra" ? "AT!GPSEND" : page.kind === "nordic-slm" ? page.engine.command + "=0" : "AT+QGPSEND"),
                                              "W", () => App.modem.setGnssEnabled(on))
            }
        }

        // Quectel: AT+QGPSCFG settings
        Field { visible: page.kind === "quectel"; label: qsTr("NMEA output port"); value: page.engine.outport }
        Field { visible: page.kind === "quectel"; label: qsTr("NMEA via AT"); value: page.engine.nmeasrc === "1" ? qsTr("enabled") : page.engine.nmeasrc === "0" ? qsTr("disabled") : undefined }
        Field { visible: page.kind === "quectel"; label: qsTr("Constellations"); value: page.engine.gnssconfig; hint: qsTr("model-specific code, see AT+QGPSCFG=\"gnssconfig\"") }
        Field { visible: page.kind === "quectel"; label: qsTr("Auto start"); value: page.engine.autogps === "1" ? qsTr("yes") : page.engine.autogps === "0" ? qsTr("no") : undefined }
        Field { visible: page.kind === "quectel"; label: qsTr("GPS sentences"); value: page.engine.gpsnmeatype }

        // Sierra: AT!GPS* status and configuration
        Field { visible: page.kind === "sierra"; label: qsTr("Last fix"); value: page.engine.lastFix }
        Field { visible: page.kind === "sierra" && page.engine.moduleTtff !== undefined; label: qsTr("Module TTFF"); value: page.engine.moduleTtff; unit: "s" }
        Field { visible: page.kind === "sierra"; label: qsTr("NMEA output"); value: page.engine.nmeaEnabled === undefined ? undefined : page.engine.nmeaEnabled ? qsTr("enabled, every %1 s").arg(Fmt.dash(page.engine.nmeaRate)) : qsTr("disabled") }
        Field { visible: page.kind === "sierra"; label: qsTr("XTRA assistance"); value: page.engine.xtraEnabled === undefined ? undefined : page.engine.xtraEnabled ? qsTr("enabled (%1 h validity)").arg(Fmt.dash(page.engine.xtraValidityHours)) : qsTr("disabled") }
        RowLayout {
            visible: page.kind === "sierra"
            spacing: 6
            Layout.fillWidth: true
            Label { text: qsTr("Auto start"); dim: true }
            QCombo {
                id: autostart
                Layout.fillWidth: true
                items: [{ value: 0, label: qsTr("Disabled") }, { value: 1, label: qsTr("On boot") }, { value: 2, label: qsTr("When the NMEA port is opened") }]
                selectedValue: page.engine.autostart
            }
            QButton {
                text: qsTr("Apply")
                enabled: App.modem.ready && autostart.currentValue !== undefined && autostart.currentValue !== page.engine.autostart
                onClicked: Ui.guarded(qsTr("Auto start"), qsTr("Set GNSS auto start to \"%1\" (AT!GPSAUTOSTART)?").arg(autostart.currentText), "W",
                                      () => App.modem.setGnssConfig("autostart", String(autostart.currentValue)))
            }
        }

        RowLayout {
            spacing: 6
            QButton {
                text: qsTr("Cold start")
                visible: page.kind !== "nordic-slm" || !!App.modem.capabilities.gnssColdStart
                glyph: Icons.refresh
                busy: App.modem.busyActions.indexOf("coldstart") >= 0
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Cold start"), qsTr("Delete assistance data and restart the engine? The next fix measures a true cold-start TTFF."), "W", () => App.modem.gnssColdStart())
            }
            QButton {
                visible: page.kind === "quectel"
                text: page.engine.autogps === "1" ? qsTr("Disable auto start") : qsTr("Enable auto start")
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Auto start"), qsTr("Change GNSS auto start at boot?"), "W",
                                      () => App.modem.setGnssConfig("autogps", page.engine.autogps === "1" ? "0" : "1"))
            }
            QButton {
                visible: page.kind === "quectel"
                text: qsTr("NMEA to USB port")
                enabled: App.modem.ready && page.engine.outport !== "usbnmea"
                onClicked: Ui.guarded(qsTr("NMEA output"), qsTr("Send NMEA to the USB NMEA port (%1)?").arg(Fmt.dash(App.modem.ports.nmea)), "W",
                                      () => App.modem.setGnssConfig("outport", "\"usbnmea\""))
            }
        }
        QButton {
            text: App.modem.capabilities.gnssInBand ? qsTr("Reset GNSS view") : qsTr("Reconnect NMEA source")
            compact: true
            onClicked: App.gnss.restart()
        }
    }

    Card {
        title: qsTr("Map")
        glyph: Icons.map
        visible: page.available
        Layout.fillWidth: true
        // The Engine card takes the first column of the top row; the map takes the rest.
        Layout.columnSpan: page.engineShown ? Math.max(1, page.columns - 1) : Math.min(2, page.columns)
        Layout.preferredHeight: Math.round(440 * Theme.scale)
        fillBody: true
        actions: [
            QToggle {
                text: qsTr("Theme tint")
                checked: App.settings.mapTint
                onToggled: (on) => App.settings.mapTint = on
            },
            QButton { text: qsTr("Clear track"); compact: true; onClicked: App.gnss.clearTrack() }
        ]
        SlippyMap {
            Layout.fillWidth: true
            Layout.fillHeight: true
            hasMarker: page.fix.hasFix === true && page.fix.lat !== undefined
            markerLat: page.fix.lat !== undefined ? page.fix.lat : 0
            markerLon: page.fix.lon !== undefined ? page.fix.lon : 0
            accuracyM: page.fix.accuracyM || 0
            heading: (page.fix.speedKmh || 0) > 2 ? page.fix.course : -1
            track: App.gnss.track
        }
    }

    Card {
        title: qsTr("Fix")
        glyph: Icons.crosshairs
        visible: page.available
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        RowLayout {
            spacing: 10
            Badge {
                text: page.fix.hasFix ? page.fix.fixText + " FIX" : page.engine.on ? qsTr("ACQUIRING")
                      : App.gnss.receiving ? qsTr("NO FIX") : page.engine.known ? qsTr("OFF") : qsTr("NO DATA")
                tone: page.fix.hasFix ? Theme.green : page.engine.on || App.gnss.receiving ? Theme.yellow : Theme.red
                solid: true
            }
            Label {
                text: page.engine.on && !page.fix.hasFix ? qsTr("receiver running; waiting for a position fix…")
                      : App.gnss.waitingForFix && !page.engine.known ? qsTr("waiting for first fix…")
                      : App.gnss.ttffSeconds >= 0 ? qsTr("TTFF %1").arg(Fmt.duration(App.gnss.ttffSeconds)) : ""
                dim: true
            }
        }
        Field { label: qsTr("Latitude"); value: page.fix.lat !== undefined ? App.redact("location", Fmt.coord(page.fix.lat, true)) : undefined }
        Field { label: qsTr("Longitude"); value: page.fix.lon !== undefined ? App.redact("location", Fmt.coord(page.fix.lon, false)) : undefined }
        Field {
            label: qsTr("DMS")
            value: page.fix.lat !== undefined ? App.redact("location", Fmt.dms(page.fix.lat, true) + "  " + Fmt.dms(page.fix.lon, false)) : undefined
        }
        Field { label: page.fix.altitudeReference ? qsTr("Altitude (ellipsoid)") : qsTr("Altitude (MSL)"); value: page.fix.hasFix ? Fmt.num(page.fix.alt, 1) : undefined; unit: "m" }
        Field { label: qsTr("Geoid separation"); value: page.fix.hasFix ? Fmt.num(page.fix.geoidSep, 1) : undefined; unit: "m" }
        Field { label: qsTr("Speed"); value: page.fix.hasFix ? Fmt.num(page.fix.speedKmh, 1) : undefined; unit: "km/h" }
        Field { label: qsTr("Course"); value: page.fix.hasFix ? Fmt.num(page.fix.course, 1) : undefined; unit: "°" }
        Field { label: qsTr("HDOP / VDOP / PDOP"); value: Fmt.num(page.fix.hdop, 1) + " / " + Fmt.num(page.fix.vdop, 1) + " / " + Fmt.num(page.fix.pdop, 1) }
        Field { label: qsTr("Accuracy (est.)"); value: page.fix.accuracyM !== undefined ? "±" + Fmt.num(page.fix.accuracyM, 1) : undefined; unit: "m" }
        Field { label: qsTr("Satellites"); value: App.modem.capabilities.gnssInBand && !App.gnss.sentences ? undefined : App.gnss.satellitesUsed + " used · " + App.gnss.satellitesInView + " in view" }
        Field { label: qsTr("UTC"); value: page.fix.utc }
        Field { label: qsTr("Source"); value: App.gnss.sourceDetail + (App.gnss.receiving ? "" : page.engine.on ? qsTr(" (acquiring)") : qsTr(" (no data)")) }
        Field { label: qsTr("Sentences"); value: App.gnss.sentences }
        RowLayout {
            spacing: 6
            QButton {
                text: qsTr("Copy position")
                glyph: Icons.copy
                compact: true
                enabled: page.fix.lat !== undefined && !App.settings.redact
                onClicked: { App.copyToClipboard(page.fix.lat.toFixed(6) + ", " + page.fix.lon.toFixed(6)); Ui.toast(qsTr("Copied"), "ok") }
            }
            QButton {
                text: qsTr("Open in OSM")
                glyph: Icons.globe
                compact: true
                enabled: page.fix.lat !== undefined && !App.settings.redact
                onClicked: App.openUrl("https://www.openstreetmap.org/?mlat=%1&mlon=%2#map=17/%1/%2".arg(page.fix.lat.toFixed(6)).arg(page.fix.lon.toFixed(6)))
            }
        }
    }

    Card {
        title: qsTr("Sky")
        glyph: Icons.globe
        visible: page.available
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        SkyPlot {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(width, 360)
            satellites: App.gnss.satellites
            systemColors: page.systemColors
            lineColor: Theme.alpha(Theme.controlColor, 0.28)
            textColor: Theme.darkForeground
            backgroundColor: Theme.alpha(Theme.controlColor, 0.03)
            fontFamily: Theme.fontFamily
            fontPixelSize: Theme.caption
        }
        Flow {
            Layout.fillWidth: true
            spacing: 12
            Repeater {
                model: Object.keys(App.gnss.constellations)
                RowLayout {
                    id: constellation
                    required property string modelData
                    spacing: 5
                    Rectangle { implicitWidth: 10; implicitHeight: 10; radius: 5; color: page.systemColors[constellation.modelData] || Theme.cyan }
                    Label {
                        text: constellation.modelData + " " + (App.gnss.constellations[constellation.modelData].used || 0) + "/" + App.gnss.constellations[constellation.modelData].inView
                        font.pixelSize: Theme.bodySmall
                    }
                }
            }
        }
        Label { text: qsTr("Filled = used in fix · ring = tracked · faded = not tracked"); dim: true; font.pixelSize: Theme.caption }
    }

    Card {
        title: qsTr("Signal strength (C/N0)")
        glyph: Icons.bars
        visible: page.available
        Layout.fillWidth: true
        // Alone on its row in two columns.
        Layout.columnSpan: page.columns === 2 ? 2 : 1
        Layout.alignment: Qt.AlignTop
        Item {
            id: snrChart
            Layout.fillWidth: true
            Layout.preferredHeight: 190
            readonly property var sats: App.gnss.satellites
            readonly property real barW: Math.max(6, Math.min(26, (width - 30) / Math.max(1, sats.length) - 4))
            // 30 dB-Hz reference line
            Rectangle {
                x: 28; width: parent.width - 28; height: 1
                y: 160 - 160 * 30 / 55
                color: Theme.alpha(Theme.yellow, 0.4)
            }
            Label { x: 0; y: 160 - 160 * 30 / 55 - 8; text: "30"; dim: true; font.pixelSize: Theme.caption }
            Label { x: 0; y: 0; text: "55"; dim: true; font.pixelSize: Theme.caption }
            Row {
                x: 30
                y: 0
                height: 190
                spacing: 4
                Repeater {
                    model: snrChart.sats
                    Item {
                        id: satBar
                        required property var modelData
                        width: snrChart.barW
                        height: 190
                        Rectangle {
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 30
                            width: parent.width
                            height: Math.max(1, 160 * Math.max(0, satBar.modelData.snr) / 55)
                            color: satBar.modelData.used ? (page.systemColors[satBar.modelData.system] || Theme.cyan)
                                                  : Theme.alpha(page.systemColors[satBar.modelData.system] || Theme.cyan, 0.3)
                            border.width: satBar.modelData.used ? 0 : 1
                            border.color: page.systemColors[satBar.modelData.system] || Theme.cyan
                        }
                        Label {
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 14
                            text: satBar.modelData.prn
                            font.pixelSize: Math.max(7, Theme.caption - 2)
                            dim: true
                        }
                        Label {
                            anchors.horizontalCenter: parent.horizontalCenter
                            anchors.bottom: parent.bottom
                            text: satBar.modelData.snr > 0 ? satBar.modelData.snr : ""
                            font.pixelSize: Math.max(7, Theme.caption - 2)
                        }
                    }
                }
            }
        }
    }

    Card {
        title: qsTr("NMEA")
        glyph: Icons.code
        visible: page.available
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Layout.preferredHeight: 300
        fillBody: true
        actions: [
            QCombo {
                id: nmeaFilter
                implicitWidth: 120
                items: [{ value: "", label: qsTr("All") }, { value: "GGA", label: "GGA" }, { value: "RMC", label: "RMC" },
                        { value: "GSA", label: "GSA" }, { value: "GSV", label: "GSV" }, { value: "VTG", label: "VTG" }]
                selectedValue: ""
            },
            QButton {
                glyph: App.gnss.paused ? Icons.play : Icons.pause
                compact: true
                checked: App.gnss.paused
                onClicked: App.gnss.paused = !App.gnss.paused
            }
        ]
        ListView {
            id: nmeaList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: nmeaFilter.currentValue ? App.gnss.nmeaLines.filter(l => l.substr(3, 3) === nmeaFilter.currentValue) : App.gnss.nmeaLines
            onCountChanged: if (!App.gnss.paused) positionViewAtEnd()
            delegate: Text {
                required property string modelData
                width: nmeaList.width
                text: App.redactText(modelData)
                font.family: Theme.fontFamily
                font.pixelSize: Theme.bodySmall
                color: modelData.indexOf("GSV") === 3 ? Theme.darkForeground : modelData.indexOf("GGA") === 3 || modelData.indexOf("RMC") === 3 ? Theme.foreground : Theme.lightForeground
                elide: Text.ElideRight
            }
            C.ScrollBar.vertical: C.ScrollBar { }
        }
    }
}
