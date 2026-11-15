import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Session problems that need attention, with a direct fix.
Rectangle {
    id: banner
    readonly property string modemState: App.modem.state
    readonly property string message: {
        if (App.integrationIssue.length) return App.integrationIssue
        if (modemState === "no-permission") return qsTr("No permission to open %1. Add yourself to the uucp group (Setup).").arg(App.modem.ports.at || "the AT port")
        if (modemState === "searching") return App.modem.stateDetail
        if (modemState === "port-busy") return qsTr("The AT port is busy: %1").arg(App.modem.stateDetail)
        if (modemState === "unresponsive" || modemState === "error" || modemState === "lost") return App.modem.stateDetail
        return ""
    }
    readonly property bool severe: modemState === "no-permission" || modemState === "error" || modemState === "lost" || App.integrationIssue.length > 0

    visible: message.length > 0
    implicitHeight: visible ? row.implicitHeight + 14 : 0
    color: Theme.alpha(severe ? Theme.red : Theme.yellow, 0.12)
    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: Theme.borderWidth
        color: Theme.alpha(banner.severe ? Theme.red : Theme.yellow, 0.5)
    }

    RowLayout {
        id: row
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.leftMargin: 16
        anchors.rightMargin: 16
        spacing: 10
        Glyph { text: Icons.warning; color: banner.severe ? Theme.red : Theme.yellow }
        Label {
            text: banner.message
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
        }
        QButton { text: qsTr("Open Setup"); compact: true; onClicked: Ui.go("setup") }
        QButton { text: qsTr("Retry"); compact: true; glyph: Icons.refresh; onClicked: App.modem.reconnect() }
    }
}
