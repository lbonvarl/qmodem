import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Rectangle {
    implicitHeight: Math.round(26 * Theme.scale)
    color: Theme.darkerBackground
    Rectangle {
        width: parent.width
        height: Theme.borderWidth
        color: Theme.alpha(Theme.controlColor, Theme.normalBorderAlpha * 0.4)
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 16
        Label {
            font.pixelSize: Theme.caption
            dim: true
            text: qsTr("AT %1 · %2%3").arg(App.modem.atPort || "—").arg(App.modem.state)
                  .arg(App.modem.transport.state === "cmux" ? qsTr(" · CMUX") : "")
        }
        Label {
            visible: Ui.hasGnss
            font.pixelSize: Theme.caption
            dim: true
            // In-band sources describe themselves ("GNSS on the shared AT port").
            text: (App.modem.capabilities.gnssInBand ? "%1 · %2" : qsTr("NMEA %1 · %2"))
                  .arg(App.gnss.sourceDetail || "—").arg(App.gnss.receiving ? qsTr("receiving")
                                                         : App.modem.gnssEngine.on ? qsTr("acquiring") : qsTr("idle"))
        }
        Label {
            visible: App.systemIntegration
            font.pixelSize: Theme.caption
            dim: true
            text: (Ui.windows ? qsTr("Mobile broadband %1 · %2") : qsTr("ModemManager %1 · NetworkManager %2"))
                  .arg(App.mm.running ? (App.mm.state || "running") : qsTr("stopped"))
                  .arg(App.nm.available ? (App.nm.device || "running") : qsTr("unavailable"))
        }
        Item { Layout.fillWidth: true }
        Label {
            font.pixelSize: Theme.caption
            dim: true
            text: qsTr("theme %1 (%2) · v%3").arg(Theme.name).arg(Theme.origin).arg(App.version)
        }
    }
}
