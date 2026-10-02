import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Setup")
    subtitle: qsTr("Host prerequisites. Privileged fixes run through pkexec and ask for your password.")
    headerActions: [
        QButton { text: qsTr("Re-check"); glyph: Icons.refresh; onClicked: { App.system.refresh(); App.mm.refresh(); App.nm.refresh() } }
    ]
    columns: 1

    readonly property var ports: App.modem.ports
    readonly property string atName: ports.at ? ports.at.split("/").pop() : "ttyUSB2"

    component Check: Rectangle {
        id: check
        property string title
        property string detail
        property int status: 0 // 0 ok, 1 warn, 2 fail, 3 n/a
        property string fixText
        property string fixAction
        property string manual
        signal fix()
        Layout.fillWidth: true
        implicitHeight: row.implicitHeight + 20
        color: Theme.darkBackground
        border.width: Theme.borderWidth
        border.color: Theme.alpha(status === 2 ? Theme.red : status === 1 ? Theme.yellow : Theme.controlColor, status === 0 || status === 3 ? Theme.normalBorderAlpha * 0.55 : 0.6)
        RowLayout {
            id: row
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 14
            spacing: 14
            Glyph {
                text: check.status === 0 ? Icons.check : check.status === 3 ? Icons.minus : Icons.warning
                color: check.status === 0 ? Theme.green : check.status === 1 ? Theme.yellow : check.status === 2 ? Theme.red : Theme.darkForeground
                font.pixelSize: Theme.title
                Layout.preferredWidth: 24
            }
            ColumnLayout {
                spacing: 3
                Layout.fillWidth: true
                Label { text: check.title; strong: true }
                Label { text: check.detail; dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true; font.pixelSize: Theme.bodySmall }
                RowLayout {
                    visible: check.manual.length > 0 && check.status !== 0
                    spacing: 6
                    Label { text: check.manual; color: Theme.lightForeground; font.pixelSize: Theme.bodySmall; elide: Text.ElideMiddle; Layout.maximumWidth: 640 }
                    QButton { glyph: Icons.copy; compact: true; onClicked: { App.copyToClipboard(check.manual); Ui.toast(qsTr("Copied"), "ok") } }
                }
            }
            QButton {
                visible: check.fixText.length > 0 && check.status !== 0 && check.status !== 3
                text: check.fixText
                primary: true
                busy: App.system.busy && check.fixAction.length > 0
                onClicked: check.fix()
            }
        }
    }

    Check {
        title: qsTr("EC25 detected")
        status: page.ports.found ? 0 : 2
        detail: page.ports.found ? qsTr("%1 at %2").arg(page.ports.product || "Quectel EC25").arg(page.ports.usbPath || page.ports.at)
                                 : qsTr("No USB device 2c7c:0125 found. Check the cable/adapter and `lsusb`.")
    }
    Check {
        title: qsTr("Serial port access (uucp group)")
        status: App.system.inUucpGroup ? 0 : App.system.uucpPending ? 1 : 2
        detail: App.system.inUucpGroup ? qsTr("%1 is in uucp; ttyUSB* ports are accessible.").arg(App.system.user)
              : App.system.uucpPending ? qsTr("You were added to uucp but this session predates it. Log out and back in.")
              : qsTr("The ttyUSB ports are root:uucp 0660. Add %1 to uucp, then log out and back in.").arg(App.system.user)
        fixText: App.system.uucpPending ? "" : qsTr("Add me to uucp")
        fixAction: "add-uucp"
        manual: App.system.manualCommand("add-uucp")
        onFix: App.system.runHelper("add-uucp")
    }
    Check {
        title: qsTr("ModemManager running")
        status: !App.systemIntegration ? 3 : App.mm.running ? 0 : App.mm.installed ? 1 : 2
        detail: !App.systemIntegration ? qsTr("Integration disabled (--no-system).")
              : App.mm.running ? qsTr("ModemManager runs the data call for NetworkManager (state: %1).").arg(App.mm.state || "?")
              : App.mm.installed ? qsTr("Needed for the data connection. Everything else works without it.")
              : qsTr("ModemManager is not installed (pacman -S modemmanager).")
        fixText: App.mm.installed ? qsTr("Enable and start") : ""
        fixAction: "enable-mm"
        manual: App.system.manualCommand("enable-mm")
        onFix: App.system.runHelper("enable-mm")
    }
    Check {
        title: qsTr("Port rule: ModemManager leaves the AT and NMEA ports to qmodem")
        status: App.system.portRuleInstalled ? 0 : (App.mm.running ? 2 : 1)
        detail: App.system.portRuleInstalled ? qsTr("78-qmodem.rules is installed: ttyUSB1 (NMEA) and ttyUSB2 (AT) are ignored by ModemManager.")
              : qsTr("Without it ModemManager grabs ttyUSB1/ttyUSB2 and AT traffic would interleave. The rule keeps cdc-wdm0 and ttyUSB3 for ModemManager.")
        fixText: qsTr("Install rule")
        fixAction: "install-rule"
        manual: App.system.manualCommand("install-rule")
        onFix: App.system.runHelper("install-rule")
    }
    Check {
        title: qsTr("No port conflict")
        status: !App.systemIntegration || !App.mm.running ? 3 : App.mm.conflicts.length ? 2 : 0
        detail: App.mm.conflicts.length ? qsTr("ModemManager still uses: %1. Install the rule (above) — it restarts ModemManager.").arg(App.mm.conflicts.join(", "))
              : App.mm.running ? qsTr("ModemManager does not use %1 or the NMEA port.").arg(page.atName) : qsTr("ModemManager not running.")
    }
    Check {
        title: qsTr("NetworkManager and mobile radio")
        status: !App.systemIntegration ? 3 : !App.nm.available ? 2 : App.nm.wwanEnabled ? 0 : 1
        detail: !App.nm.available ? qsTr("NetworkManager is not running.")
              : App.nm.wwanEnabled ? qsTr("WWAN radio enabled%1.").arg(App.nm.device.length ? qsTr(", modem device %1").arg(App.nm.device) : qsTr(", waiting for ModemManager to expose the modem"))
              : qsTr("Mobile broadband is switched off in NetworkManager.")
        fixText: App.nm.available && !App.nm.wwanEnabled ? qsTr("Enable WWAN") : ""
        onFix: App.nm.setWwanEnabled(true)
    }
    Check {
        title: qsTr("Data profile")
        status: !App.systemIntegration ? 3 : App.nm.profiles.length ? 0 : 1
        detail: App.nm.profiles.length ? qsTr("%1 gsm profile(s): %2").arg(App.nm.profiles.length).arg(App.nm.profiles.map(p => p.name + " (" + (p.apn || "?") + ")").join(", "))
                                      : qsTr("No NetworkManager gsm profile yet. Create one on the Data page.")
        fixText: App.nm.profiles.length ? "" : qsTr("Open Data")
        onFix: Ui.go("data")
    }
    Check {
        title: qsTr("AT session")
        status: App.modem.ready ? 0 : App.modem.state === "hold" ? 1 : 2
        detail: App.modem.ready ? qsTr("Connected on %1.").arg(App.modem.atPort) : (App.modem.stateDetail || App.modem.state)
        fixText: App.modem.ready ? "" : qsTr("Retry")
        onFix: App.modem.reconnect()
    }
    Check {
        title: qsTr("GNSS data")
        status: App.gnss.receiving ? 0 : 1
        detail: App.gnss.receiving ? qsTr("Receiving NMEA from %1.").arg(App.gnss.sourceDetail)
              : qsTr("No NMEA yet (%1). Start the engine on the GNSS page.").arg(App.gnss.sourceDetail || qsTr("no source"))
        fixText: App.gnss.receiving ? "" : qsTr("Open GNSS")
        onFix: Ui.go("gnss")
    }
}
