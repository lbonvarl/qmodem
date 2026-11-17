import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Setup")
    subtitle: page.linux ? qsTr("Host prerequisites. Privileged fixes run through pkexec and ask for your password.")
                         : Ui.windows ? qsTr("Modem and session checks. Host data goes through Windows' mobile broadband service (Data page); udev and polkit are Linux services.")
                         : qsTr("Modem and session checks. ModemManager, NetworkManager and udev are Linux services and are not used here.")
    headerActions: [
        QButton { text: qsTr("Re-check"); glyph: Icons.refresh; onClicked: { App.system.refresh(); App.mm.refresh(); App.nm.refresh() } }
    ]
    columns: 1

    readonly property var ports: App.modem.ports
    readonly property var prof: App.modem.profile
    // Some modules (Quectel EG91) report "Android" as their USB product string.
    readonly property string productName: (page.ports.product && page.ports.product !== "Android" && page.ports.product !== "override")
                                          ? page.ports.product : [page.prof.vendor, page.prof.name].filter(x => !!x).join(" ")
    readonly property string atName: ports.at ? ports.at.replace("/dev/", "") : "ttyUSB2"
    readonly property string nmeaName: ports.nmea ? ports.nmea.replace("/dev/", "") : "ttyUSB1"
    readonly property bool ruleCovers: !ports.vendorId || (App.system.portRuleInstalled && App.system.portRuleCovers(ports.vendorId, ports.productId))
    readonly property string knownIds: App.modemProfiles.filter(p => p.usb && p.usb.length).map(p => p.vendor + " " + p.name + " " + p.usb.join("/")).join(", ")
    readonly property bool hostData: App.modem.capabilities.hostData !== false
    // uucp, udev rules, ModemManager and NetworkManager only exist on Linux.
    readonly property bool linux: Qt.platform.os === "linux"

    Card {
        title: qsTr("%1 notes").arg(App.modem.profile.name || qsTr("Modem"))
        glyph: Icons.info
        visible: !!App.modem.capabilities.firmwareHint
        Layout.fillWidth: true
        Label { text: App.modem.capabilities.firmwareHint || ""; dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true }
    }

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
        title: page.ports.found && page.prof.name ? qsTr("%1 %2 detected").arg(page.prof.vendor).arg(page.prof.name) : qsTr("Modem detected")
        status: page.ports.found ? (page.prof.resolvedBy === "fallback" ? 1 : 0) : 2
        detail: !page.ports.found ? qsTr("No supported USB modem found (%1). Check the cable/adapter and %3, or add a profile in %2.").arg(page.knownIds).arg(App.displayPath(App.modemProfileDirectory)).arg(page.linux ? "`lsusb`" : "`qmodemctl ports`")
              : page.prof.resolvedBy === "fallback" ? qsTr("%1 at %2: no profile matches, using generic 3GPP commands only.").arg(page.ports.product || page.ports.at).arg(page.ports.usbPath || page.ports.at)
              : qsTr("%1 at %2 (profile %3)").arg(page.productName).arg(page.ports.usbPath || page.ports.at).arg(page.prof.id || page.ports.profileId)
    }
    Check {
        title: qsTr("Serial port access (uucp group)")
        visible: page.linux
        status: App.system.inUucpGroup ? 0 : App.system.uucpPending ? 1 : 2
        detail: App.system.inUucpGroup ? qsTr("%1 is in uucp; serial ports are accessible.").arg(App.system.user)
              : App.system.uucpPending ? qsTr("You were added to uucp but this session predates it. Log out and back in.")
              : qsTr("Serial ports require uucp access. Add %1 to uucp, then log out and back in.").arg(App.system.user)
        fixText: App.system.uucpPending ? "" : qsTr("Add me to uucp")
        fixAction: "add-uucp"
        manual: App.system.manualCommand("add-uucp")
        onFix: App.system.runHelper("add-uucp")
    }
    Check {
        title: qsTr("ModemManager running")
        visible: page.hostData && page.linux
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
        title: page.hostData ? qsTr("Port rule: ModemManager leaves qmodem's AT port available") : qsTr("Port rule: ModemManager leaves the modem's ports to qmodem")
        visible: page.linux
        status: !page.ports.vendorId ? 3 : App.system.portRuleInstalled && page.ruleCovers ? 0 : (App.mm.running ? 2 : 1)
        detail: !page.ports.vendorId ? qsTr("Using a port override; USB rule coverage cannot be checked.")
              : !App.system.portRuleInstalled ? (page.hostData
                  ? (page.ports.nmea
                     ? qsTr("Without it ModemManager may claim %1 (NMEA) or %2 (AT). The rule reserves both for qmodem and leaves the modem's data interfaces with ModemManager.").arg(page.nmeaName).arg(page.atName)
                     : qsTr("Without it ModemManager may claim %1 for AT probing. The rule reserves that secondary AT channel for qmodem and leaves the primary control and data interfaces with ModemManager.").arg(page.atName))
                  : qsTr("Ignore the main UART and binary modem trace interfaces so probes do not interfere with the firmware."))
              : !page.ruleCovers ? qsTr("78-qmodem.rules is installed but does not list this modem (%1:%2). Reinstall it to update.").arg(page.ports.vendorId).arg(page.ports.productId)
              : page.hostData ? (page.ports.nmea
                  ? qsTr("78-qmodem.rules is installed: %1 (NMEA) and %2 (AT) are ignored by ModemManager.").arg(page.nmeaName).arg(page.atName)
                  : qsTr("78-qmodem.rules is installed: %1 (AT) is ignored by ModemManager; the primary control and data interfaces stay available to it.").arg(page.atName))
              : qsTr("78-qmodem.rules is installed: the main UART and binary modem trace ports are ignored by ModemManager.")
        fixText: !page.ports.vendorId ? "" : App.system.portRuleInstalled ? qsTr("Update rule") : qsTr("Install rule")
        fixAction: "install-rule"
        manual: page.ports.vendorId ? App.system.manualCommand("install-rule") : ""
        onFix: App.system.runHelper("install-rule")
    }
    Check {
        title: qsTr("No port conflict")
        visible: page.linux
        status: !App.systemIntegration || !App.mm.running ? 3 : App.mm.conflicts.length ? 2 : 0
        detail: App.mm.conflicts.length ? qsTr("ModemManager still uses: %1. Install the rule (above) — it restarts ModemManager.").arg(App.mm.conflicts.join(", "))
              : App.mm.running ? qsTr("ModemManager does not use %1.").arg(page.atName) : qsTr("ModemManager not running.")
    }
    Check {
        title: qsTr("NetworkManager and mobile radio")
        visible: page.hostData && page.linux
        status: !App.systemIntegration ? 3 : !App.nm.available ? 2 : App.nm.wwanEnabled ? 0 : 1
        detail: !App.nm.available ? qsTr("NetworkManager is not running.")
              : App.nm.wwanEnabled ? qsTr("WWAN radio enabled%1.").arg(App.nm.device.length ? qsTr(", modem device %1").arg(App.nm.device) : qsTr(", waiting for ModemManager to expose the modem"))
              : qsTr("Mobile broadband is switched off in NetworkManager.")
        fixText: App.nm.available && !App.nm.wwanEnabled ? qsTr("Enable WWAN") : ""
        onFix: App.nm.setWwanEnabled(true)
    }
    Check {
        title: qsTr("Data profile")
        visible: page.hostData && page.linux
        status: !App.systemIntegration ? 3 : App.nm.profiles.length ? 0 : 1
        detail: App.nm.profiles.length ? qsTr("%1 gsm profile(s): %2").arg(App.nm.profiles.length).arg(App.nm.profiles.map(p => (p.label || p.name) + " (" + (p.apn || "?") + ")").join(", "))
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
        status: !App.modem.capabilities.gnss ? 3 : App.gnss.receiving ? 0 : 1
        detail: !App.modem.capabilities.gnss ? qsTr("This modem profile does not document an onboard GNSS receiver.")
              : App.gnss.receiving ? qsTr("Receiving GNSS data from %1.").arg(App.gnss.sourceDetail)
              : App.modem.gnssEngine.on ? qsTr("The GNSS receiver is running and waiting for a position fix. Give its antenna a clear view of the sky.")
              : App.modem.capabilities.gnssInBand ? qsTr("GNSS uses the main AT port with SLM or Serial Modem firmware. The other CDC port is a binary trace stream.")
              : qsTr("No NMEA yet (%1). Start the engine on the GNSS page.").arg(App.gnss.sourceDetail || qsTr("no source"))
        fixText: !App.modem.capabilities.gnss || App.gnss.receiving ? "" : qsTr("Open GNSS")
        onFix: Ui.go("gnss")
    }
}
