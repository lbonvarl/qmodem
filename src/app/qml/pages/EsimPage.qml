import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// eSIM: the eUICC read through the modem session, and profile operations run
// by the Kigen SDK's `lpa` through qmodem's APDU bridge.
Page {
    id: page
    title: qsTr("eSIM")
    subtitle: qsTr("eUICC profiles, downloads and notifications (SGP.22)")
    headerActions: [
        QButton {
            text: qsTr("Read eUICC")
            glyph: Icons.refresh
            busy: page.reading
            enabled: App.modem.ready && !App.esim.busy
            onClicked: App.esim.refresh()
        }
    ]

    readonly property var uicc: App.modem.uicc
    readonly property var profiles: uicc.profiles || []
    readonly property var info1: uicc.info1 || ({})
    readonly property var info2: uicc.info2 || ({})
    readonly property var addresses: uicc.addresses || ({})
    readonly property var notifications: uicc.notifications || []
    readonly property bool reading: App.modem.busyActions.indexOf("euicc") >= 0
    readonly property bool canRun: App.modem.ready && App.esim.toolAvailable && !App.esim.busy && !reading
    readonly property var job: App.esim.job

    property string selectedIccid
    readonly property var selected: {
        for (const p of profiles) if (p.iccid === selectedIccid) return p
        return null
    }

    function profileName(p) {
        return p ? (p.nickname || p.name || p.iccid) : ""
    }
    // "1$fqdn$matchingId[$oid[$ccRequired]]", optionally after "LPA:".
    function parseCode(text) {
        let t = text.trim()
        if (t.toUpperCase().startsWith("LPA:")) t = t.slice(4)
        const f = t.split("$")
        if (f.length < 3 || f[0] !== "1" || f[1].length === 0) return null
        return { smdp: f[1], matchingId: f[2], oid: f[3] || "", ccRequired: f[4] === "1" }
    }
    function caNames(ids) {
        return (ids || []).map(k => {
            const n = App.esim.ciName(k)
            return n.length ? n : k.slice(0, 8) + "…"
        }).join(", ")
    }
    // The enabled profile carries the modem's network connection.
    function connectivityWarning(p) {
        return p && p.enabled ? "\n\n" + qsTr("This is the enabled profile: the modem loses its network registration, and a data connection through it drops.") : ""
    }

    // Read the card the first time the page is shown with a modem session.
    function autoRead() {
        if (visible && App.modem.ready && page.uicc.euicc === undefined && !page.reading && !App.esim.busy) App.esim.refresh()
    }
    onVisibleChanged: autoRead()
    Connections {
        target: App.modem
        function onSessionChanged() { page.autoRead() }
    }
    Connections {
        target: App.esim
        function onFinished(action, ok, summary) {
            Ui.toast(ok ? qsTr("eSIM: %1").arg(summary) : qsTr("eSIM failed: %1").arg(summary), ok ? "ok" : "error")
        }
        function onPromptChanged() {
            if (App.esim.prompt.id) promptDialog.show()
            else promptDialog.close()
        }
    }

    // ---- eUICC

    Card {
        title: qsTr("eUICC")
        glyph: Icons.chip
        subtitle: page.uicc.readAt ? qsTr("read at %1").arg(page.uicc.readAt) : ""
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Field {
            label: qsTr("eUICC")
            value: page.uicc.euicc === undefined ? qsTr("not read yet") : page.uicc.euicc ? qsTr("present (ISD-R answers)") : qsTr("not an eUICC")
            valueColor: page.uicc.euicc ? Theme.green : Theme.foreground
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Field { label: qsTr("EID"); value: App.redact("eid", page.uicc.eid); Layout.fillWidth: true }
            QButton {
                compact: true
                glyph: Icons.copy
                tooltip: qsTr("Copy the EID")
                visible: !!page.uicc.eid
                onClicked: { App.copyToClipboard(page.uicc.eid); Ui.toast(qsTr("EID copied"), "ok") }
            }
        }
        Field { label: qsTr("SGP.22 version"); value: page.info2.svn || page.info1.svn }
        Field { label: qsTr("Profile version"); value: page.info2.profileVersion }
        Field { label: qsTr("eUICC firmware"); value: page.info2.firmwareVersion }
        Field { label: qsTr("Free memory"); value: page.info2.freeNvmBytes !== undefined ? Fmt.bytes(page.info2.freeNvmBytes) : undefined }
        Field {
            label: qsTr("Certificates")
            value: page.info1.ciVerification ? page.caNames(page.info1.ciVerification) : undefined
            hint: qsTr("Certificate issuers the eUICC trusts: the GSMA CI for live profiles, the SGP.26 test CI for test servers.")
        }
        Field { label: qsTr("Default SM-DP+"); value: page.addresses.rootDs !== undefined ? (page.addresses.defaultDp || qsTr("none")) : undefined }
        Field { label: qsTr("Root SM-DS"); value: page.addresses.rootDs }
        Field { label: qsTr("Open channels"); value: App.modem.openChannels.length ? App.modem.openChannels.join(", ") : qsTr("none") }
        Label {
            visible: (page.uicc.error || "").length > 0
            text: page.uicc.error || ""
            color: Theme.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }

    // ---- Tool and current operation

    Card {
        title: qsTr("Operations")
        glyph: Icons.sliders
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Field {
            label: qsTr("lpa")
            value: App.esim.toolAvailable ? qsTr("Kigen SDK %1").arg(App.esim.toolVersion || "?") : qsTr("not installed")
            valueColor: App.esim.toolAvailable ? Theme.green : Theme.yellow
            hint: App.esim.toolPath
        }
        Label {
            visible: !App.esim.toolAvailable
            text: qsTr("Profile changes run the Kigen SDK's lpa (package kigen-sdk). Reading the eUICC works without it.")
            dim: true
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Label {
            visible: App.esim.toolAvailable
            text: qsTr("lpa reaches the eUICC through qmodem: its APDUs share the AT queue, on logical channels only. In read-only mode only reads pass.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        ColumnLayout {
            visible: App.esim.busy
            Layout.fillWidth: true
            spacing: 6
            Label { text: page.job.title || ""; strong: true; Layout.fillWidth: true; elide: Text.ElideRight }
            Label { text: page.job.stage || ""; Layout.fillWidth: true; wrapMode: Text.WordWrap }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 4
                color: Theme.alpha(Theme.controlColor, Theme.normalFillAlpha)
                Rectangle {
                    id: bar
                    readonly property bool determinate: (page.job.progress || -1) >= 0
                    height: parent.height
                    width: determinate ? parent.width * page.job.progress : parent.width * 0.25
                    x: determinate ? 0 : sweep.position * (parent.width - width)
                    color: Theme.accent
                    QtObject { id: sweep; property real position: 0 }
                    SequentialAnimation {
                        running: App.esim.busy && !bar.determinate
                        loops: Animation.Infinite
                        NumberAnimation { target: sweep; property: "position"; from: 0; to: 1; duration: 900; easing.type: Easing.InOutQuad }
                        NumberAnimation { target: sweep; property: "position"; from: 1; to: 0; duration: 900; easing.type: Easing.InOutQuad }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: qsTr("%n APDU(s)", "", page.job.apdus || 0)
                    dim: true
                    font.pixelSize: Theme.caption
                    Layout.fillWidth: true
                }
                QButton { text: qsTr("Cancel"); glyph: Icons.stop; onClicked: App.esim.cancel() }
            }
        }

        Label { text: qsTr("Recent"); strong: true; visible: App.esim.activity.length > 0; Layout.topMargin: 4 }
        DataTable {
            visible: App.esim.activity.length > 0
            Layout.fillWidth: true
            maxRows: 8
            rows: App.esim.activity
            columns: [
                { title: qsTr("TIME"), width: 0.16, format: r => r.time },
                { title: qsTr("OPERATION"), width: 0.38, format: r => r.title },
                { title: qsTr("RESULT"), width: 0.34, format: r => r.summary, color: r => r.ok ? Theme.green : Theme.red },
                { title: qsTr("S"), width: 0.12, align: "right", format: r => (r.durationMs / 1000).toFixed(1) }
            ]
        }
    }

    // ---- Profiles

    Card {
        title: qsTr("Profiles")
        glyph: Icons.list
        subtitle: page.profiles.length ? qsTr("%n installed", "", page.profiles.length) : ""
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Layout.alignment: Qt.AlignTop

        DataTable {
            Layout.fillWidth: true
            rows: page.profiles
            emptyText: page.uicc.euicc ? qsTr("No profiles reported.") : qsTr("Read the eUICC to list its profiles.")
            onRowClicked: (row) => page.selectedIccid = row.iccid === page.selectedIccid ? "" : row.iccid
            columns: [
                { title: "", width: 0.04, format: r => r.iccid === page.selectedIccid ? "▸" : "", color: r => Theme.accent },
                { title: qsTr("STATE"), width: 0.11, format: r => r.stateText, color: r => r.enabled ? Theme.green : Theme.darkForeground },
                { title: qsTr("ICCID"), width: 0.25, format: r => App.redact("iccid", r.iccid) },
                { title: qsTr("NAME"), width: 0.24, format: r => Fmt.dash(r.name) },
                { title: qsTr("NICKNAME"), width: 0.14, format: r => Fmt.dash(r.nickname) },
                { title: qsTr("PROVIDER"), width: 0.12, format: r => Fmt.dash(r.provider) },
                { title: qsTr("CLASS"), width: 0.1, format: r => Fmt.dash(r.classText) }
            ]
        }
        Label {
            visible: !page.selected && page.profiles.length > 0
            text: qsTr("Select a profile to enable, disable, rename or delete it.")
            dim: true
            font.pixelSize: Theme.caption
        }
        ColumnLayout {
            visible: !!page.selected
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: page.selected ? qsTr("%1 · %2").arg(page.profileName(page.selected)).arg(App.redact("iccid", page.selected.iccid)) : ""
                strong: true
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                QButton {
                    text: qsTr("Enable")
                    glyph: Icons.play
                    primary: true
                    enabled: page.canRun && !!page.selected && !page.selected.enabled
                    onClicked: {
                        const p = page.selected
                        Ui.guarded(qsTr("Enable profile"),
                                   qsTr("Enable %1? The profile enabled now is disabled, and the modem resets the card and registers again with the new profile.").arg(page.profileName(p))
                                   + page.connectivityWarning(page.profiles.find(q => q.enabled)),
                                   "!", () => App.esim.enableProfile(p.iccid))
                    }
                }
                QButton {
                    text: qsTr("Disable")
                    glyph: Icons.pause
                    enabled: page.canRun && !!page.selected && page.selected.enabled
                    onClicked: {
                        const p = page.selected
                        Ui.guarded(qsTr("Disable profile"),
                                   qsTr("Disable %1? No profile stays enabled: some modems do not start the card again until one is enabled.").arg(page.profileName(p))
                                   + page.connectivityWarning(p),
                                   "!", () => App.esim.disableProfile(p.iccid))
                    }
                }
                QField {
                    id: nickname
                    placeholderText: qsTr("nickname")
                    maximumLength: 64
                    Layout.preferredWidth: 160
                }
                QButton {
                    text: qsTr("Rename")
                    glyph: Icons.pencil
                    enabled: page.canRun && !!page.selected
                    onClicked: {
                        const p = page.selected
                        Ui.guarded(qsTr("Rename profile"), qsTr("Set the nickname of %1 to \"%2\"?").arg(page.profileName(p)).arg(nickname.text),
                                   "W", () => { App.esim.setNickname(p.iccid, nickname.text); nickname.text = "" })
                    }
                }
                QButton {
                    text: qsTr("Delete")
                    glyph: Icons.trash
                    danger: true
                    enabled: page.canRun && !!page.selected && !page.selected.enabled
                    onClicked: {
                        const p = page.selected
                        Ui.guarded(qsTr("Delete profile"),
                                   qsTr("Delete %1 (%2) for good? It cannot be undone: whether the operator lets you download it again is up to them.")
                                       .arg(page.profileName(p)).arg(p.iccid),
                                   "!", () => { App.esim.deleteProfile(p.iccid); page.selectedIccid = "" })
                    }
                }
            }
            Label {
                visible: !!page.selected && page.selected.enabled
                text: qsTr("An enabled profile cannot be deleted: enable another one first.")
                dim: true
                font.pixelSize: Theme.caption
            }
        }
    }

    // ---- Download

    Card {
        id: addCard
        title: qsTr("Add a profile")
        glyph: Icons.download
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        readonly property var code: page.parseCode(activation.text)

        QField {
            id: activation
            Layout.fillWidth: true
            placeholderText: qsTr("Activation code: LPA:1$smdp.example.com$MATCHING-ID")
        }
        Field { label: qsTr("SM-DP+"); value: addCard.code ? addCard.code.smdp : undefined; visible: activation.text.length > 0 }
        Field {
            label: qsTr("Matching ID")
            value: addCard.code ? (addCard.code.matchingId || qsTr("none")) : undefined
            visible: activation.text.length > 0
        }
        Label {
            visible: activation.text.length > 0 && !addCard.code
            text: qsTr("Not an activation code: it starts with 1$ (or LPA:1$), then the SM-DP+ address and the matching ID.")
            color: Theme.yellow
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        QField {
            id: confirmationCode
            Layout.fillWidth: true
            echoMode: TextInput.Password
            placeholderText: addCard.code && addCard.code.ccRequired ? qsTr("Confirmation code (required)") : qsTr("Confirmation code, if the operator gave one")
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            QButton {
                text: qsTr("Download")
                glyph: Icons.download
                primary: true
                enabled: page.canRun && !!addCard.code
                onClicked: {
                    const code = addCard.code
                    Ui.guarded(qsTr("Download profile"),
                               qsTr("Download a profile from %1 and install it on the eUICC? You confirm the profile before it is installed.").arg(code.smdp),
                               "W", () => App.esim.download(activation.text, confirmationCode.text, false))
                }
            }
            QButton {
                text: qsTr("From default SM-DP+")
                enabled: page.canRun && !!page.addresses.defaultDp
                tooltip: page.addresses.defaultDp || qsTr("No default SM-DP+ is configured")
                onClicked: Ui.guarded(qsTr("Download profile"),
                                      qsTr("Ask the default SM-DP+ (%1) for a profile reserved for this EID?").arg(page.addresses.defaultDp),
                                      "W", () => App.esim.download("", confirmationCode.text, true))
            }
            QButton {
                text: qsTr("Discover (SM-DS)")
                glyph: Icons.search
                enabled: page.canRun
                onClicked: Ui.guarded(qsTr("Discover profiles"),
                                      qsTr("Ask the SM-DS (%1) for pending events? lpa downloads and installs every profile it finds without asking again.")
                                          .arg(page.addresses.rootDs || "lpa.ds.gsma.com"),
                                      "!", () => App.esim.discover())
            }
        }
        Label {
            text: qsTr("The download goes through this computer's internet connection, and the eUICC talks over the modem's AT port.")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }

    // ---- Notifications

    Card {
        title: qsTr("Notifications")
        glyph: Icons.bell
        subtitle: page.notifications.length ? qsTr("%n pending", "", page.notifications.length) : ""
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        actions: [
            QButton {
                text: qsTr("Send")
                glyph: Icons.send
                enabled: page.canRun && page.notifications.length > 0
                onClicked: Ui.guarded(qsTr("Send notifications"),
                                      qsTr("Deliver the %n pending notification(s) to their servers? Each one is removed from the eUICC once delivered.", "", page.notifications.length),
                                      "W", () => App.esim.sendNotifications())
            }
        ]
        Label {
            text: qsTr("The eUICC keeps a notification for each install, enable, disable and delete until it reaches the operator's server.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        DataTable {
            Layout.fillWidth: true
            rows: page.notifications
            emptyText: page.uicc.notifications === undefined ? qsTr("Read the eUICC to list them.") : qsTr("None pending.")
            columns: [
                { title: qsTr("SEQ"), width: 0.1, format: r => r.seqNumber },
                { title: qsTr("EVENT"), width: 0.18, format: r => r.operation },
                { title: qsTr("ICCID"), width: 0.36, format: r => r.iccid ? App.redact("iccid", r.iccid) : "–" },
                { title: qsTr("SERVER"), width: 0.36, format: r => r.address }
            ]
        }
        Label {
            visible: (page.uicc.notificationsError || "").length > 0
            text: page.uicc.notificationsError || ""
            color: Theme.red
            font.pixelSize: Theme.caption
        }
    }

    // ---- Configuration and reset

    Card {
        title: qsTr("Configuration")
        glyph: Icons.settings
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            QField {
                id: defaultDp
                Layout.fillWidth: true
                placeholderText: page.addresses.defaultDp || qsTr("default SM-DP+ address")
            }
            QButton {
                text: qsTr("Set default SM-DP+")
                enabled: page.canRun && /^[A-Za-z0-9.-]{1,253}$/.test(defaultDp.text)
                onClicked: Ui.guarded(qsTr("Default SM-DP+"), qsTr("Set the default SM-DP+ address to %1?").arg(defaultDp.text),
                                      "W", () => { App.esim.setDefaultDp(defaultDp.text); defaultDp.text = "" })
            }
        }
        QButton {
            text: qsTr("Request LPAe activation")
            enabled: page.canRun
            onClicked: Ui.guarded(qsTr("LPAe activation"), qsTr("Ask the eUICC to activate its own LPA (LPAe)? Only eUICCs with an LPAe support this."),
                                  "W", () => App.esim.activateLpae())
        }

        Label { text: qsTr("Memory reset"); strong: true; color: Theme.red; Layout.topMargin: 6 }
        Label {
            text: qsTr("Deletes profiles regardless of their state and policy rules. It cannot be undone.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        QCheck { id: resetOperational; text: qsTr("Operational profiles") }
        QCheck { id: resetTest; text: qsTr("Test profiles") }
        QCheck { id: resetDefaultDp; text: qsTr("Default SM-DP+ address") }
        QButton {
            text: qsTr("Reset eUICC memory")
            glyph: Icons.trash
            danger: true
            enabled: page.canRun && (resetOperational.checked || resetTest.checked || resetDefaultDp.checked)
            onClicked: {
                const options = []
                if (resetOperational.checked) options.push("operational")
                if (resetTest.checked) options.push("test")
                if (resetDefaultDp.checked) options.push("defaultDp")
                Ui.guarded(qsTr("eUICC memory reset"),
                           qsTr("Erase %1 on the eUICC with EID %2? This cannot be undone.")
                               .arg(options.join(", ")).arg(App.redact("eid", page.uicc.eid)),
                           "!", () => App.esim.memoryReset(options))
            }
        }
    }

    // ---- lpa prompts: confirming a download, the confirmation code

    C.Popup {
        id: promptDialog
        readonly property var prompt: App.esim.prompt
        readonly property bool askCode: prompt.id === "confirmation-code"
        property int remaining: 0

        function show() {
            remaining = 55 // lpa gives up after 60 s
            code.text = ""
            open()
            if (askCode) code.forceActiveFocus()
            else installButton.forceActiveFocus()
        }

        modal: true
        focus: true
        anchors.centerIn: C.Overlay.overlay
        width: Math.min(560, (parent ? parent.width : 600) - 60)
        padding: 20
        closePolicy: C.Popup.NoAutoClose
        C.Overlay.modal: Rectangle { color: Theme.alpha(Theme.darkerBackground, 0.6) }
        background: Rectangle {
            color: Theme.darkBackground
            border.width: Math.max(1, Theme.borderWidth)
            border.color: Theme.accent
        }

        Timer {
            interval: 1000
            repeat: true
            running: promptDialog.visible
            onTriggered: promptDialog.remaining = Math.max(0, promptDialog.remaining - 1)
        }

        contentItem: ColumnLayout {
            spacing: 14
            RowLayout {
                spacing: 10
                Glyph { text: Icons.esim; color: Theme.accent; font.pixelSize: Theme.title }
                Label {
                    text: promptDialog.askCode ? qsTr("Confirmation code") : qsTr("Install this profile?")
                    font.pixelSize: Theme.title
                    strong: true
                    Layout.fillWidth: true
                }
                Badge { text: qsTr("%1 s").arg(promptDialog.remaining); tone: promptDialog.remaining < 15 ? Theme.yellow : Theme.accent }
            }
            Label {
                text: promptDialog.prompt.text || ""
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            QField {
                id: code
                visible: promptDialog.askCode
                echoMode: TextInput.Password
                placeholderText: qsTr("code from the operator")
                Layout.fillWidth: true
                onAccepted: if (text.length) App.esim.answerPrompt(text)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Item { Layout.fillWidth: true }
                QButton {
                    text: promptDialog.askCode ? qsTr("Cancel download") : qsTr("Decline")
                    onClicked: App.esim.cancel()
                }
                QButton {
                    id: installButton
                    text: promptDialog.askCode ? qsTr("Send") : qsTr("Install")
                    primary: true
                    enabled: !promptDialog.askCode || code.text.length > 0
                    onClicked: App.esim.answerPrompt(promptDialog.askCode ? code.text : "Y")
                }
            }
        }
    }
}
