import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("SIM / eSIM")
    subtitle: qsTr("Card status, PIN management and eUICC (ES10) read-out")
    headerActions: [
        QButton { text: qsTr("Refresh"); glyph: Icons.refresh; onClicked: App.modem.refresh("sim") }
    ]

    readonly property var sim: App.modem.sim
    readonly property var uicc: App.modem.uicc
    readonly property bool euiccBusy: App.modem.busyActions.indexOf("euicc") >= 0

    function retriesColor(n, max) {
        if (n === undefined) return Theme.foreground
        return n <= 1 ? Theme.red : n < max ? Theme.yellow : Theme.green
    }

    Card {
        title: qsTr("Card status")
        glyph: Icons.sim
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("State"); value: page.sim.state; valueColor: page.sim.ready ? Theme.green : Theme.red }
        Field { label: qsTr("Initialisation"); value: page.sim.init ? page.sim.init.text : undefined; visible: page.sim.init !== undefined }
        Label {
            visible: !!App.modem.capabilities.simActivation && page.sim.init !== undefined
                     && !page.sim.init.initialized && (page.sim.init.cause === 0 || page.sim.init.cause === 12)
            text: qsTr("The SIM has not been activated. Enable it here to read the card without connecting to the mobile network.")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
        }
        QButton {
            text: qsTr("Enable SIM")
            visible: !!App.modem.capabilities.simActivation && page.sim.init !== undefined
                     && !page.sim.init.initialized && (page.sim.init.cause === 0 || page.sim.init.cause === 12)
            enabled: App.modem.ready && App.modem.busyActions.indexOf("siminit") < 0
            onClicked: Ui.guarded(qsTr("Enable SIM"), qsTr("Power on and initialize the SIM without connecting to the mobile network?"),
                                 "W", () => App.modem.initializeSim())
        }
        Field { label: qsTr("Inserted"); value: page.sim.inserted === undefined ? undefined : page.sim.inserted ? qsTr("yes") : qsTr("no"); visible: page.sim.inserted !== undefined }
        Field { label: qsTr("Hot-plug detect"); value: page.sim.hotplug === undefined ? undefined : page.sim.hotplug ? qsTr("enabled") : qsTr("disabled"); visible: page.sim.hotplug !== undefined }
        Field {
            label: qsTr("PIN lock")
            value: page.sim.pinLocked === undefined ? undefined : page.sim.pinLocked ? qsTr("enabled (PIN asked at boot)") : qsTr("disabled")
        }
        Field { label: qsTr("PIN1 retries"); value: page.sim.pin1; valueColor: page.retriesColor(page.sim.pin1, 3) }
        Field { label: qsTr("PUK1 retries"); value: page.sim.puk1; valueColor: page.retriesColor(page.sim.puk1, 10) }
        Field { label: qsTr("PIN2 retries"); value: page.sim.pin2; valueColor: page.retriesColor(page.sim.pin2, 3) }
        Field { label: qsTr("PUK2 retries"); value: page.sim.puk2; valueColor: page.retriesColor(page.sim.puk2, 10) }
    }

    Card {
        title: qsTr("Identity")
        glyph: Icons.info
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("ICCID"); value: App.redact("iccid", page.sim.iccid) }
        Field { label: qsTr("EID"); value: App.redact("eid", page.sim.eid); visible: page.sim.eid !== undefined }
        Field { label: qsTr("IMSI"); value: App.redact("imsi", page.sim.imsi) }
        Field { label: qsTr("Home MCC"); value: page.sim.homeMcc }
        Field { label: qsTr("MSISDN"); value: page.sim.msisdn ? App.redact("msisdn", page.sim.msisdn) : qsTr("not stored on SIM") }
        Field { label: qsTr("Provider (EF_SPN)"); value: page.sim.spn; visible: page.sim.spn !== undefined || !!App.modem.capabilities.simDetails }
        Field { label: qsTr("SMS centre"); value: page.sim.smsc }
        Field { label: qsTr("Registered on"); value: App.modem.network.spn ? App.modem.network.spn.fullName + " (" + App.modem.network.spn.rplmn + ")" : App.modem.network.operator }
    }

    Card {
        title: qsTr("PIN")
        glyph: Icons.lock
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Label {
            text: qsTr("PINs are sent once and never stored or logged. Check the retries above first: three wrong PINs block the card until the PUK is entered.")
            wrapMode: Text.WordWrap
            dim: true
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            visible: page.sim.state === "SIM PIN"
            QField { id: unlockPin; placeholderText: qsTr("PIN"); echoMode: TextInput.Password; Layout.preferredWidth: 140; maximumLength: 8 }
            QButton {
                text: qsTr("Unlock SIM")
                primary: true
                enabled: unlockPin.text.length >= 4
                onClicked: Ui.guarded(qsTr("Enter PIN"), qsTr("Send the PIN? %1 attempts left.").arg(Fmt.dash(page.sim.pin1)),
                                      (page.sim.pin1 || 3) <= 1 ? "!" : "W", () => { App.modem.enterPin(unlockPin.text); unlockPin.text = "" })
            }
        }
        RowLayout {
            spacing: 6
            QField { id: lockPin; placeholderText: qsTr("current PIN"); echoMode: TextInput.Password; Layout.preferredWidth: 140; maximumLength: 8 }
            QButton {
                text: page.sim.pinLocked ? qsTr("Disable PIN lock") : qsTr("Enable PIN lock")
                enabled: App.modem.ready && lockPin.text.length >= 4 && page.sim.pinLocked !== undefined
                onClicked: Ui.guarded(page.sim.pinLocked ? qsTr("Disable PIN lock") : qsTr("Enable PIN lock"),
                                      qsTr("%1 attempts left. Continue?").arg(Fmt.dash(page.sim.pin1)),
                                      (page.sim.pin1 || 3) <= 1 ? "!" : "W",
                                      () => { App.modem.setPinLock(!page.sim.pinLocked, lockPin.text); lockPin.text = "" })
            }
        }
        RowLayout {
            spacing: 6
            QField { id: oldPin; placeholderText: qsTr("old PIN"); echoMode: TextInput.Password; Layout.preferredWidth: 110; maximumLength: 8 }
            QField { id: newPin; placeholderText: qsTr("new PIN"); echoMode: TextInput.Password; Layout.preferredWidth: 110; maximumLength: 8 }
            QButton {
                text: qsTr("Change PIN")
                enabled: App.modem.ready && oldPin.text.length >= 4 && newPin.text.length >= 4 && page.sim.pinLocked === true
                onClicked: Ui.guarded(qsTr("Change PIN"), qsTr("Change the SIM PIN? %1 attempts left.").arg(Fmt.dash(page.sim.pin1)),
                                      "!", () => { App.modem.changePin(oldPin.text, newPin.text); oldPin.text = ""; newPin.text = "" })
            }
        }
        Label {
            visible: page.sim.pinLocked === false
            text: qsTr("Changing the PIN requires the PIN lock to be enabled.")
            dim: true
            font.pixelSize: Theme.caption
        }
    }

    Card {
        title: qsTr("eUICC")
        glyph: Icons.chip
        subtitle: page.uicc.readAt ? qsTr("read at %1").arg(page.uicc.readAt) : ""
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Layout.alignment: Qt.AlignTop
        actions: [
            QButton {
                text: qsTr("Read eUICC")
                glyph: Icons.download
                primary: true
                busy: page.euiccBusy
                enabled: App.modem.ready
                onClicked: App.modem.readEuicc()
            }
        ]

        Label {
            text: qsTr("Reads the ISD-R over a logical channel (%1; ES10c GetEID, GetProfilesInfo, EuiccInfo2). Read-only; the channel is always closed afterwards.")
                  .arg(App.modem.profile.euiccMethod === "csim" ? "AT+CSIM with MANAGE CHANNEL" : "AT+CCHO / AT+CGLA")
            wrapMode: Text.WordWrap
            dim: true
            font.pixelSize: Theme.bodySmall
            Layout.fillWidth: true
        }
        Field {
            label: qsTr("eUICC")
            value: page.uicc.euicc === undefined ? qsTr("not read yet") : page.uicc.euicc ? qsTr("present (ISD-R answers)") : qsTr("not an eUICC")
            valueColor: page.uicc.euicc ? Theme.green : Theme.foreground
        }
        Field { label: qsTr("EID"); value: App.redact("eid", page.uicc.eid) }
        Field { label: qsTr("SGP.22 version"); value: page.uicc.info2 ? page.uicc.info2.svn : undefined }
        Field { label: qsTr("Profile version"); value: page.uicc.info2 ? page.uicc.info2.profileVersion : undefined }
        Field { label: qsTr("eUICC firmware"); value: page.uicc.info2 ? page.uicc.info2.firmwareVersion : undefined }
        Field { label: qsTr("Free memory"); value: page.uicc.info2 && page.uicc.info2.freeNvmBytes !== undefined ? Fmt.bytes(page.uicc.info2.freeNvmBytes) : undefined }
        Field { label: qsTr("Open channels"); value: App.modem.openChannels.length ? App.modem.openChannels.join(", ") : qsTr("none") }
        Label {
            visible: (page.uicc.error || "").length > 0 || (page.uicc.profilesError || "").length > 0
            text: (page.uicc.error || "") + ((page.uicc.profilesError || "").length ? "  " + qsTr("Profiles: %1").arg(page.uicc.profilesError) : "")
            color: Theme.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Label { text: qsTr("Profiles"); strong: true; Layout.topMargin: 6 }
        DataTable {
            Layout.fillWidth: true
            rows: page.uicc.profiles || []
            emptyText: page.uicc.euicc ? qsTr("No profiles reported.") : qsTr("Read the eUICC to list its profiles.")
            columns: [
                { title: qsTr("STATE"), width: 0.12, format: r => r.stateText, color: r => r.enabled ? Theme.green : Theme.darkForeground },
                { title: qsTr("ICCID"), width: 0.28, format: r => App.redact("iccid", r.iccid) },
                { title: qsTr("NAME"), width: 0.24, format: r => Fmt.dash(r.nickname || r.name) },
                { title: qsTr("PROVIDER"), width: 0.2, format: r => Fmt.dash(r.provider) },
                { title: qsTr("CLASS"), width: 0.16, format: r => Fmt.dash(r.classText) }
            ]
        }
        Label {
            text: qsTr("Enabling, disabling or downloading profiles is done with lpac, which talks to the eUICC over QMI.")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }
}
