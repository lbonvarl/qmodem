import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Always-visible summary, styled like the Omarchy bar.
Rectangle {
    id: strip
    readonly property var net: App.modem.network
    readonly property var sig: App.modem.signal
    readonly property var srv: App.modem.serving
    readonly property var fix: App.gnss.fix

    implicitHeight: Math.round(34 * Theme.scale)
    color: Theme.background
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: Theme.borderWidth
        color: Theme.alpha(Theme.controlColor, Theme.normalBorderAlpha * 0.5)
    }

    component Item_: RowLayout {
        property string glyph
        property string text
        property color tone: Theme.foreground
        property bool muted: false
        spacing: 6
        Glyph { text: parent.glyph; color: parent.muted ? Theme.darkForeground : Theme.accent; font.pixelSize: Theme.bodySmall }
        Label { text: parent.text; color: parent.muted ? Theme.darkForeground : parent.tone }
    }
    component Sep: Label { text: "·"; dim: true }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 12

        Item_ {
            glyph: Icons.broadcast
            text: Fmt.dash(strip.net.operator)
            muted: !App.modem.ready
        }
        Sep {}
        Item_ {
            glyph: Icons.radio
            text: {
                const act = strip.srv.rat || (strip.net.cops ? strip.net.cops.actText : undefined)
                const band = strip.srv.band !== undefined ? " B" + strip.srv.band : ""
                return Fmt.dash(act) + band
            }
            muted: !App.modem.ready
        }
        RowLayout {
            spacing: 6
            SignalBars { quality: strip.sig.quality !== undefined ? strip.sig.quality : 0; maxHeight: 12; barWidth: 3 }
            Label {
                text: strip.sig.rsrp !== undefined ? strip.sig.rsrp + " dBm" : strip.sig.rscp !== undefined ? strip.sig.rscp + " dBm" : "—"
                color: Theme.quality(strip.sig.quality !== undefined ? strip.sig.quality : 0)
            }
        }
        Sep {}
        Item_ {
            glyph: strip.net.roaming ? Icons.globe : Icons.check
            text: strip.net.registered === undefined ? "—" : strip.net.registered ? (strip.net.roaming ? qsTr("roaming") : qsTr("home")) : qsTr("not registered")
            tone: strip.net.registered ? Theme.foreground : Theme.red
            muted: !App.modem.ready
        }
        Sep {}
        Item_ {
            glyph: Icons.data
            text: App.modem.capabilities.hostData === false ? qsTr("module data")
                 : App.nm.connected ? (App.nm.ip4.length ? App.redact("ip", App.nm.ip4[0]) : qsTr("connected"))
                                   : App.systemIntegration ? Fmt.dash(App.nm.deviceState) : qsTr("no NM")
            tone: App.nm.connected ? Theme.green : Theme.foreground
            muted: !App.nm.connected
        }
        Sep { visible: Ui.hasGnss }
        Item_ {
            visible: Ui.hasGnss
            glyph: Icons.gnss
            text: strip.fix.hasFix ? strip.fix.fixText + (strip.fix.satsUsed !== undefined ? " · " + strip.fix.satsUsed + " sats" : "")
                                   : App.modem.gnssEngine.on ? qsTr("GNSS acquiring")
                                   : App.gnss.receiving ? qsTr("no fix · %1 in view").arg(App.gnss.satellitesInView) : qsTr("GNSS idle")
            tone: strip.fix.hasFix ? Theme.green : App.modem.gnssEngine.on ? Theme.yellow : Theme.foreground
            muted: !App.gnss.receiving && !App.modem.gnssEngine.on
        }
        Sep {}
        Item_ {
            glyph: Icons.thermometer
            text: App.modem.health.maxTemp !== undefined ? App.modem.health.maxTemp + " °C" : "—"
            tone: (App.modem.health.maxTemp || 0) > 70 ? Theme.red : Theme.foreground
            muted: !App.modem.ready
        }

        Item { Layout.fillWidth: true }

        Badge {
            visible: App.settings.redact
            text: qsTr("REDACTED")
            tone: Theme.magenta
        }
        Badge {
            visible: App.settings.readOnly
            text: qsTr("READ-ONLY")
            tone: Theme.yellow
        }
        // Fixed-size AT port activity indicator: idle, sending, receiving.
        Item {
            id: activity
            readonly property int level: App.modem.engine.activity
            readonly property bool open: App.modem.engine.open
            readonly property color tone: !open ? Theme.alpha(Theme.controlColor, 0.25)
                                        : level === 2 ? Theme.green
                                        : level === 1 ? Theme.accent
                                        : Theme.alpha(Theme.controlColor, 0.35)
            implicitWidth: activityRow.implicitWidth
            implicitHeight: activityRow.implicitHeight
            Layout.preferredWidth: implicitWidth
            RowLayout {
                id: activityRow
                spacing: 6
                Label { text: "AT"; dim: true; font.pixelSize: Theme.caption }
                Rectangle {
                    implicitWidth: Math.round(9 * Theme.scale)
                    implicitHeight: implicitWidth
                    radius: width / 2
                    color: activity.open ? activity.tone : "transparent"
                    border.width: activity.open ? 0 : 1
                    border.color: activity.tone
                }
            }
            HoverHandler { id: activityHover }
            C.ToolTip.visible: activityHover.hovered
            C.ToolTip.delay: 300
            C.ToolTip.text: !activity.open ? qsTr("AT port closed")
                          : qsTr("AT %1 — %2 · %3 queued").arg(App.modem.atPort)
                                .arg(activity.level === 2 ? qsTr("receiving") : activity.level === 1 ? qsTr("sending") : qsTr("idle"))
                                .arg(App.modem.engine.queueLength)
        }
    }
}
