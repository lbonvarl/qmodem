pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// eSIM: the eUICC read through the modem session, and profile operations run
// by the Kigen SDK's `lpa` (SGP.22) and `ipa` (SGP.32, IoT eUICC with an eIM)
// through qmodem's APDU bridge.
Page {
    id: page
    title: qsTr("eSIM")
    subtitle: page.sgp32 ? qsTr("IoT eUICC managed by an eIM (SGP.32)") : qsTr("eUICC profiles, downloads and notifications (SGP.22)")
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
    // SGP.32: the card answers GetEimConfigurationData.
    readonly property bool sgp32: uicc.sgp32 === true
    readonly property var eims: uicc.eims || []
    readonly property var packageResults: uicc.packageResults || []
    readonly property var connectivity: uicc.connectivity || ({})
    readonly property bool canIpa: App.modem.ready && App.esim.ipaAvailable && !App.esim.busy && !reading
    property int selectedEim: 0
    readonly property var eim: eims.length ? eims[Math.min(selectedEim, eims.length - 1)] : null

    property string selectedIccid
    readonly property var selected: {
        for (const p of profiles) if (p.iccid === selectedIccid) return p
        return null
    }

    function profileName(p) {
        return p ? (p.nickname || p.name || App.redact("iccid", p.iccid)) : ""
    }
    function eimServer(e) {
        return e ? (e.eimFqdn || (e.eimIdType === 2 ? e.eimId : "")) : ""
    }
    // SGP.32 attributes of a profile: emergency (eCall), fallback.
    function profileFlags(p) {
        const f = []
        if (p.ecall) f.push(qsTr("emergency"))
        if (p.fallback) f.push(qsTr("fallback"))
        return f.join(", ")
    }
    function saved(paths) {
        Ui.toast(paths.length ? qsTr("Saved %1").arg(paths.join(", ")) : qsTr("Nothing saved"), paths.length ? "ok" : "error")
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
            const text = App.redactText(summary)
            Ui.toast(ok ? qsTr("eSIM: %1").arg(text) : qsTr("eSIM failed: %1").arg(text), ok ? "ok" : "error")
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
                enabled: !App.settings.redact
                onClicked: { App.copyToClipboard(page.uicc.eid); Ui.toast(qsTr("EID copied"), "ok") }
            }
        }
        Field {
            label: qsTr("Kind")
            value: page.uicc.euicc ? (page.sgp32 ? qsTr("IoT eUICC (SGP.32), managed by an eIM") : qsTr("consumer eUICC (SGP.22)")) : undefined
            hint: qsTr("An IoT eUICC answers GetEimConfigurationData: its profile changes come from its eIM (eSIM IoT remote Manager).")
        }
        Field { label: qsTr("SGP.22 version"); value: page.info2.svn || page.info1.svn }
        Field {
            visible: !!page.info2.ipaMode || (page.info2.iotVersions || []).length > 0
            label: qsTr("IoT")
            value: [page.info2.ipaMode ? qsTr("IPA in the %1").arg(page.info2.ipaMode === "IPAe" ? qsTr("eUICC (IPAe)") : qsTr("device (IPAd)")) : "",
                    (page.info2.iotVersions || []).length ? qsTr("SGP.32 %1").arg(page.info2.iotVersions.join(", ")) : ""].filter(s => s).join(" · ")
        }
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
            text: App.redactText(page.uicc.error || "")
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
        Field {
            label: qsTr("ipa")
            value: App.esim.ipaAvailable ? qsTr("Kigen SDK %1").arg(App.esim.ipaVersion || "?") : qsTr("not installed")
            valueColor: App.esim.ipaAvailable ? Theme.green : (page.sgp32 ? Theme.yellow : Theme.foreground)
            hint: App.esim.ipaPath
        }
        Label {
            visible: !App.esim.toolAvailable
            text: Qt.platform.os === "windows"
                  ? qsTr("Profile changes run the Kigen SDK's lpa.exe and ipa.exe: put the SDK's folder on PATH or in KIGEN_SDK. Reading the eUICC works without them.")
                  : qsTr("Profile changes run the Kigen SDK's lpa and ipa (package kigen-sdk). Reading the eUICC works without them.")
            dim: true
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Label {
            visible: App.esim.toolAvailable || App.esim.ipaAvailable
            text: qsTr("lpa (SGP.22) and ipa (SGP.32) reach the eUICC through qmodem: their APDUs share the AT queue, on logical channels only. In read-only mode only reads pass.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        ColumnLayout {
            visible: App.esim.busy
            Layout.fillWidth: true
            spacing: 6
            Label { text: App.redactText(page.job.title || ""); strong: true; Layout.fillWidth: true; elide: Text.ElideRight }
            Label { text: App.redactText(page.job.stage || ""); Layout.fillWidth: true; wrapMode: Text.WordWrap }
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
                { title: qsTr("OPERATION"), width: 0.38, format: r => App.redactText(r.title) + (r.tool === "ipa" ? " (ipa)" : "") },
                { title: qsTr("RESULT"), width: 0.34, format: r => App.redactText(r.summary), color: r => r.ok ? Theme.green : Theme.red },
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
                { title: qsTr("STATE"), width: 0.1, format: r => r.stateText, color: r => r.enabled ? Theme.green : Theme.darkForeground },
                { title: qsTr("ICCID"), width: 0.22, format: r => App.redact("iccid", r.iccid) },
                { title: qsTr("NAME"), width: 0.22, format: r => Fmt.dash(r.name) },
                { title: qsTr("NICKNAME"), width: 0.11, format: r => Fmt.dash(r.nickname) },
                { title: qsTr("PROVIDER"), width: 0.11, format: r => Fmt.dash(r.provider) },
                { title: qsTr("CLASS"), width: 0.2, format: r => Fmt.dash(r.classText) + (page.profileFlags(r) ? " · " + page.profileFlags(r) : "") }
            ]
        }
        Label {
            visible: !page.selected && page.profiles.length > 0
            text: qsTr("Select a profile to enable, disable, rename or delete it.")
            dim: true
            font.pixelSize: Theme.caption
        }
        Label {
            visible: page.sgp32
            text: qsTr("On an IoT eUICC the eIM changes profiles (Poll the eIM). Enable, disable, rename and delete here are SGP.22 operations run by lpa: the card may refuse them.")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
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
                                       .arg(page.profileName(p)).arg(App.redact("iccid", p.iccid)),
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

    // ---- eIM (SGP.32)

    Card {
        id: eimCard
        visible: page.sgp32
        title: qsTr("eIM")
        glyph: Icons.server
        subtitle: page.eims.length ? qsTr("%n configured", "", page.eims.length) : qsTr("none configured")
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Layout.alignment: Qt.AlignTop
        actions: [
            QButton {
                text: qsTr("Read with ipa")
                compact: true
                enabled: page.canIpa
                tooltip: qsTr("ipa info: the eUICC information, eIM configuration, connectivity parameters and certificates as the Kigen SDK decodes them (Recent, and qmodemctl esim)")
                onClicked: App.esim.readIotInfo()
            }
        ]

        Label {
            text: qsTr("The eIM (eSIM IoT remote Manager) manages this eUICC. Polling asks it for pending eUICC packages, signed by the eIM, and runs them: profile download, enable, disable, delete, eIM changes. The results and notifications go back to the eIM.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        DataTable {
            Layout.fillWidth: true
            rows: page.eims
            emptyText: qsTr("No eIM is configured: add the first one below.")
            onRowClicked: (row) => page.selectedEim = Math.max(0, page.eims.findIndex(e => e.eimId === row.eimId))
            columns: [
                { title: "", width: 0.04, format: r => page.eim && r.eimId === page.eim.eimId ? "▸" : "", color: r => Theme.accent },
                { title: qsTr("EIM ID"), width: 0.34, format: r => r.eimId },
                { title: qsTr("TYPE"), width: 0.1, format: r => Fmt.dash(r.eimIdTypeText) },
                { title: qsTr("PROTOCOLS"), width: 0.24, format: r => (r.protocols || []).join(", ") || "–" },
                { title: qsTr("DOWNLOAD"), width: 0.12, format: r => r.indirectProfileDownload ? qsTr("indirect") : qsTr("direct") },
                { title: qsTr("KEY"), width: 0.16, format: r => r.keyFingerprint ? (r.keyType === "certificate" ? qsTr("cert ") : "") + r.keyFingerprint.slice(0, 8) : "–" }
            ]
        }
        Field {
            visible: !!page.eim
            label: qsTr("Server")
            value: page.eimServer(page.eim) || qsTr("not in the configuration (give it below)")
        }
        Field {
            visible: !!page.eim && page.eim.counterValue !== undefined
            label: qsTr("Counter")
            value: page.eim ? page.eim.counterValue : undefined
            hint: qsTr("Replay protection: the eUICC accepts only packages with a higher counter.")
        }
        Field {
            visible: !!page.eim
            label: qsTr("Certificate issuer")
            value: page.eim && page.eim.euiccCiPKId ? (App.esim.ciName(page.eim.euiccCiPKId) || page.eim.euiccCiPKId.slice(0, 8) + "…") : undefined
            hint: qsTr("The eUICC certificate the eUICC signs package results with.")
        }
        Field {
            label: qsTr("Connectivity")
            value: page.connectivity.available === undefined ? undefined
                   : page.connectivity.available ? (page.connectivity.httpParams ? qsTr("HTTP parameters %1").arg(page.connectivity.httpParams) : qsTr("available"))
                   : qsTr("no parameters on the card")
            hint: qsTr("Connectivity parameters the eUICC holds for the IPA (GetConnectivityParameters).")
        }
        Field {
            label: qsTr("Pending results")
            value: page.uicc.packageResults === undefined ? undefined
                   : page.packageResults.length ? qsTr("%n eUICC package result(s) for the eIM", "", page.packageResults.length) : qsTr("none")
            valueColor: page.packageResults.length ? Theme.yellow : Theme.foreground
            hint: qsTr("Results the eUICC keeps until the eIM acknowledges them; the next poll delivers them.")
        }
        DataTable {
            visible: page.packageResults.length > 0
            Layout.fillWidth: true
            maxRows: 10
            rows: page.packageResults
            columns: [
                { title: qsTr("SEQ"), width: 0.1, format: r => r.seqNumber !== undefined ? r.seqNumber : "–" },
                { title: qsTr("EIM"), width: 0.36, format: r => r.eimId },
                { title: qsTr("RESULT"), width: 0.54, format: r => App.redactText(r.kind === "result" ? (r.results || []).join(", ") : r.errorText),
                  color: r => r.kind === "result" ? Theme.foreground : Theme.red }
            ]
        }
        Label {
            visible: (page.uicc.packageResultsError || "").length > 0
            text: page.uicc.packageResultsError || ""
            color: Theme.red
            font.pixelSize: Theme.caption
        }

        // Poll
        RowLayout {
            visible: page.eims.length > 0
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 6
            QField {
                id: rplmn
                Layout.preferredWidth: 150
                maximumLength: 6
                placeholderText: qsTr("rPLMN (optional)")
                C.ToolTip.visible: hovered
                C.ToolTip.delay: 400
                C.ToolTip.text: qsTr("The last registered network (MCC and MNC, 5 or 6 digits) reported to the eIM, e.g. 23415.")
            }
            QField {
                id: eimFqdn
                visible: !!page.eim && !page.eimServer(page.eim)
                Layout.fillWidth: true
                placeholderText: qsTr("eIM address (the configuration has none)")
            }
            QCheck {
                id: directDownload
                text: qsTr("Direct download (ES9+)")
                onToggled: (on) => checked = on
            }
            Item { Layout.fillWidth: true; visible: !eimFqdn.visible }
            QButton {
                text: qsTr("Poll the eIM")
                glyph: Icons.refresh
                primary: true
                enabled: page.canIpa && !!page.eim && (/^([0-9]{5,6})?$/).test(rplmn.text) && (!eimFqdn.visible || /^[A-Za-z0-9.-]{1,253}$/.test(eimFqdn.text))
                onClicked: {
                    const e = page.eim
                    const options = { directDownload: directDownload.checked }
                    if (rplmn.text.length) options.rplmn = rplmn.text
                    if (eimFqdn.visible) options.fqdn = eimFqdn.text
                    Ui.guarded(qsTr("Poll the eIM"),
                               qsTr("Ask %1 for pending eUICC packages and run them? They can download, enable, disable or delete profiles and change the eIM configuration without asking again; a profile switch resets the card and the modem registers again.")
                                   .arg(page.eimServer(e) || options.fqdn || e.eimId),
                               "!", () => App.esim.pollEim(page.eims.length > 1 ? e.eimId : "", options))
                }
            }
        }
        Flow {
            visible: page.eims.length > 0
            Layout.fillWidth: true
            spacing: 6
            QButton {
                text: qsTr("Save eIM keys")
                glyph: Icons.save
                compact: true
                enabled: !!page.eim && !!page.eim.key
                tooltip: qsTr("The eIM's signing key and TLS key as PEM, in %1").arg(App.esim.exportDir)
                onClicked: page.saved(App.esim.saveEimKeys(Math.min(page.selectedEim, page.eims.length - 1)))
            }
        }

        // Add the first eIM
        ColumnLayout {
            visible: page.eims.length === 0
            Layout.fillWidth: true
            spacing: 6
            Label { text: qsTr("Add the first eIM"); strong: true; Layout.topMargin: 4 }
            Label {
                text: qsTr("Only an eUICC without an eIM accepts this; later eIMs are added by the eIM itself. The keys are DER in hex or PEM: the eIM's public key or certificate, and optionally its TLS key.")
                dim: true
                font.pixelSize: Theme.caption
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                QField { id: newEimId; Layout.fillWidth: true; placeholderText: qsTr("eIM ID, e.g. eim.example.com"); maximumLength: 128 }
                QCombo {
                    id: newEimType
                    selectedValue: 2
                    items: [{ value: 1, label: qsTr("OID") }, { value: 2, label: qsTr("FQDN") }, { value: 3, label: qsTr("proprietary") }]
                    onPicked: (value) => selectedValue = value
                    implicitWidth: 130
                }
                QField { id: newEimCounter; Layout.preferredWidth: 90; text: "1"; placeholderText: qsTr("counter") }
            }
            QField { id: newEimFqdn; Layout.fillWidth: true; placeholderText: qsTr("eIM address (FQDN), if not the ID") }
            QField { id: newEimKey; Layout.fillWidth: true; placeholderText: qsTr("eIM public key or certificate (hex or PEM)") }
            QField { id: newEimTls; Layout.fillWidth: true; placeholderText: qsTr("eIM TLS public key or certificate (optional)") }
            RowLayout {
                Layout.fillWidth: true
                QCheck { id: newEimIndirect; text: qsTr("Indirect profile download (through the eIM)"); onToggled: (on) => checked = on }
                Item { Layout.fillWidth: true }
                QButton {
                    text: qsTr("Add eIM")
                    glyph: Icons.plus
                    enabled: page.canIpa && newEimId.text.trim().length > 0 && newEimKey.text.trim().length > 0 && /^[0-9]+$/.test(newEimCounter.text)
                    onClicked: {
                        const config = { eimId: newEimId.text.trim(), eimIdType: newEimType.selectedValue, counterValue: parseInt(newEimCounter.text),
                                         eimFqdn: newEimFqdn.text.trim(), key: newEimKey.text, tlsKey: newEimTls.text,
                                         indirectProfileDownload: newEimIndirect.checked }
                        Ui.guarded(qsTr("Add eIM"),
                                   qsTr("Make %1 the eIM of this eUICC? From then on it can change the eUICC's profiles and configuration.").arg(config.eimId),
                                   "!", () => { if (!App.esim.addInitialEim(config)) Ui.toast(qsTr("The eIM configuration is not valid: check the key and the address."), "error") })
                    }
                }
            }
        }

        // An eIM package from a file
        Label { text: qsTr("eIM package"); strong: true; Layout.topMargin: 6 }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            QField {
                id: packageInput
                Layout.fillWidth: true
                placeholderText: qsTr("JSON of ESipa.GetEimPackage, or the path of a .json file")
            }
            QButton {
                text: qsTr("Process")
                enabled: page.canIpa && page.eims.length > 0 && packageInput.text.trim().length > 0
                tooltip: qsTr("ipa process: runs the package as if the eIM had sent it, without contacting the eIM")
                onClicked: Ui.guarded(qsTr("Process an eIM package"),
                                      qsTr("Run this eIM package on the eUICC? A signed eUICC package can enable, disable or delete profiles; a download trigger installs a profile."),
                                      "!", () => { if (!App.esim.processPackage(packageInput.text)) Ui.toast(qsTr("Not a JSON package or a readable file"), "error") })
            }
        }
        Label {
            visible: App.esim.lastResult.action === "process" && !!App.esim.lastResult.decoded
            text: visible ? App.redactText(JSON.stringify((App.esim.lastResult.decoded || {}).output || {})) : ""
            font.pixelSize: Theme.caption
            wrapMode: Text.WrapAnywhere
            Layout.fillWidth: true
        }

        // Exports
        Label { text: qsTr("Exports"); strong: true; Layout.topMargin: 6 }
        Label {
            text: qsTr("The eUICC Information Set (EIS) registers this eUICC with an eIM. Files go to %1.").arg(App.esim.exportDir)
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            QField { id: eisOwner; Layout.fillWidth: true; placeholderText: qsTr("owner ID (eIM account)"); maximumLength: 128 }
            QCheck { id: eisAutoEnable; text: qsTr("auto-enable"); onToggled: (on) => checked = on }
            QCheck { id: eisAutoDelete; text: qsTr("auto-delete"); onToggled: (on) => checked = on }
            QButton {
                text: qsTr("Export EIS")
                glyph: Icons.save
                enabled: page.canIpa && /^[A-Za-z0-9][A-Za-z0-9._:-]{0,127}$/.test(eisOwner.text)
                onClicked: App.esim.exportEis(eisOwner.text, eisAutoEnable.checked, eisAutoDelete.checked)
            }
        }
        QButton {
            text: qsTr("Export certificates")
            glyph: Icons.save
            enabled: page.canIpa && !!page.uicc.eid
            tooltip: qsTr("The eUICC and EUM certificates as PEM")
            onClicked: App.esim.exportCertificates()
        }
    }

    // ---- Fallback and emergency (SGP.32)

    Card {
        id: iotSwitchCard
        visible: page.sgp32
        title: qsTr("Fallback and emergency")
        glyph: Icons.warning
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        readonly property var emergency: page.profiles.find(p => p.ecall)
        readonly property var fallbackProfile: page.profiles.find(p => p.fallback)

        Label {
            text: qsTr("Local profile switches an IoT eUICC allows without its eIM. Each one switches the enabled profile: the modem resets the card and registers again.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Field { label: qsTr("Emergency profile"); value: iotSwitchCard.emergency ? page.profileName(iotSwitchCard.emergency) : qsTr("none") }
        Field { label: qsTr("Fallback profile"); value: iotSwitchCard.fallbackProfile ? page.profileName(iotSwitchCard.fallbackProfile) : qsTr("none") }
        Flow {
            Layout.fillWidth: true
            spacing: 6
            QButton {
                text: qsTr("Enable emergency")
                enabled: page.canIpa
                onClicked: Ui.guarded(qsTr("Emergency profile"),
                                      qsTr("Enable the emergency (eCall) profile? The profile enabled now is disabled until the emergency profile is disabled again.")
                                          + page.connectivityWarning(page.profiles.find(q => q.enabled)),
                                      "!", () => App.esim.emergencyProfile(true))
            }
            QButton {
                text: qsTr("Disable emergency")
                enabled: page.canIpa
                onClicked: Ui.guarded(qsTr("Emergency profile"), qsTr("Disable the emergency profile and enable the profile it replaced?"),
                                      "!", () => App.esim.emergencyProfile(false))
            }
            QButton {
                text: qsTr("Switch to fallback")
                enabled: page.canIpa
                onClicked: Ui.guarded(qsTr("Fallback"),
                                      qsTr("Enable the fallback profile, for when the enabled profile has no service?")
                                          + page.connectivityWarning(page.profiles.find(q => q.enabled)),
                                      "!", () => App.esim.fallback(true))
            }
            QButton {
                text: qsTr("Return from fallback")
                enabled: page.canIpa
                onClicked: Ui.guarded(qsTr("Fallback"), qsTr("Enable again the profile that was enabled before the fallback?"),
                                      "!", () => App.esim.fallback(false))
            }
            QButton {
                text: qsTr("Roll back")
                enabled: page.canIpa
                tooltip: qsTr("Back to the profile enabled before the last eIM package, if the eIM allowed it")
                onClicked: Ui.guarded(qsTr("Rollback"),
                                      qsTr("Enable again the profile that was enabled before the last eIM package? The eIM must have allowed a rollback.")
                                          + page.connectivityWarning(page.profiles.find(q => q.enabled)),
                                      "!", () => App.esim.rollback())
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
        // SGP.32: ipa downloads directly (ES9+) when asked locally; it needs an eIM on the card.
        readonly property bool ipaRoute: page.sgp32 && App.esim.ipaAvailable && page.eims.length > 0 && route.selectedValue !== "lpa"
        readonly property bool runnable: ipaRoute ? page.canIpa : page.canRun

        RowLayout {
            visible: page.sgp32
            Layout.fillWidth: true
            spacing: 8
            Label { text: qsTr("Through"); dim: true }
            QCombo {
                id: route
                selectedValue: "ipa"
                items: [{ value: "ipa", label: qsTr("ipa (SGP.32 IPA)") }, { value: "lpa", label: qsTr("lpa (SGP.22 LPA)") }]
                onPicked: (value) => selectedValue = value
            }
        }
        Label {
            visible: page.sgp32 && route.selectedValue !== "lpa" && !(App.esim.ipaAvailable && page.eims.length > 0)
            text: App.esim.ipaAvailable ? qsTr("ipa needs an eIM on the card: the download goes through lpa.") : qsTr("ipa is not installed: the download goes through lpa.")
            color: Theme.yellow
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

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
            visible: !addCard.ipaRoute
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
                enabled: addCard.runnable && !!addCard.code
                onClicked: {
                    const code = addCard.code
                    if (addCard.ipaRoute)
                        Ui.guarded(qsTr("Download profile"),
                                   qsTr("Download a profile from %1 and install it on the eUICC? ipa installs it without showing it first, and cannot send a confirmation code.").arg(code.smdp),
                                   "W", () => App.esim.downloadIot(activation.text, false))
                    else
                        Ui.guarded(qsTr("Download profile"),
                                   qsTr("Download a profile from %1 and install it on the eUICC? You confirm the profile before it is installed.").arg(code.smdp),
                                   "W", () => App.esim.download(activation.text, confirmationCode.text, false))
                }
            }
            QButton {
                text: qsTr("From default SM-DP+")
                enabled: addCard.runnable && !!page.addresses.defaultDp
                tooltip: page.addresses.defaultDp || qsTr("No default SM-DP+ is configured")
                onClicked: Ui.guarded(qsTr("Download profile"),
                                      qsTr("Ask the default SM-DP+ (%1) for a profile reserved for this EID?").arg(page.addresses.defaultDp),
                                      "W", () => addCard.ipaRoute ? App.esim.downloadIot("", false) : App.esim.download("", confirmationCode.text, true))
            }
            QButton {
                text: qsTr("Discover (SM-DS)")
                glyph: Icons.search
                enabled: addCard.runnable
                onClicked: Ui.guarded(qsTr("Discover profiles"),
                                      (addCard.ipaRoute
                                       ? qsTr("Ask the SM-DS (%1) for a pending event? ipa downloads and installs the profile it finds without asking again.")
                                       : qsTr("Ask the SM-DS (%1) for pending events? lpa downloads and installs every profile it finds without asking again."))
                                          .arg(page.addresses.rootDs || "lpa.ds.gsma.com"),
                                      "!", () => addCard.ipaRoute ? App.esim.downloadIot("", true) : App.esim.discover())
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
                // lpa sends each notification to the server it names; ipa (a poll)
                // reads them all in one response, which the EC25 cannot carry
                // once a few signed ones are pending.
                onClicked: Ui.guarded(qsTr("Send notifications"),
                                      qsTr("Deliver the %n pending notification(s) to their servers? Each one is removed from the eUICC once delivered.", "", page.notifications.length),
                                      "W", () => App.esim.sendNotifications())
            }
        ]
        Label {
            text: page.sgp32 ? qsTr("The eUICC keeps a notification for each install, enable, disable and delete until it reaches the server. Send delivers them with lpa, straight to the server each one names; a poll of the eIM delivers them through the eIM.")
                             : qsTr("The eUICC keeps a notification for each install, enable, disable and delete until it reaches the operator's server.")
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
            visible: !page.sgp32
            text: qsTr("Request LPAe activation")
            enabled: page.canRun
            onClicked: Ui.guarded(qsTr("LPAe activation"), qsTr("Ask the eUICC to activate its own LPA (LPAe)? Only eUICCs with an LPAe support this."),
                                  "W", () => App.esim.activateLpae())
        }
        QButton {
            visible: page.sgp32
            text: qsTr("Request IPAe activation")
            enabled: page.canIpa
            onClicked: Ui.guarded(qsTr("IPAe activation"),
                                  qsTr("Ask the eUICC to activate its own IPA (IPAe)? It then polls the eIM by itself, through the modem: polling from qmodem as well can conflict with it. Only eUICCs with an IPAe support this."),
                                  "!", () => App.esim.activateIpae())
        }

        Label { text: qsTr("Memory reset"); strong: true; color: Theme.red; Layout.topMargin: 6 }
        Label {
            text: page.sgp32 ? qsTr("Deletes profiles regardless of their state and policy rules, and can remove the eIM configuration. It cannot be undone.")
                             : qsTr("Deletes profiles regardless of their state and policy rules. It cannot be undone.")
            dim: true
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        // SGP.22 (lpa reset)
        QCheck { id: resetOperational; visible: !page.sgp32; onToggled: (on) => checked = on; text: qsTr("Operational profiles") }
        QCheck { id: resetTest; visible: !page.sgp32; onToggled: (on) => checked = on; text: qsTr("Test profiles") }
        QCheck { id: resetDefaultDp; visible: !page.sgp32; onToggled: (on) => checked = on; text: qsTr("Default SM-DP+ address") }
        // SGP.32 (ipa reset)
        Repeater {
            id: iotReset
            model: [{ key: "operational", text: qsTr("Operational profiles") },
                    { key: "fieldTest", text: qsTr("Field-loaded test profiles") },
                    { key: "preloadedTest", text: qsTr("Pre-loaded test profiles") },
                    { key: "provisioning", text: qsTr("Provisioning profiles") },
                    { key: "defaultDp", text: qsTr("Default SM-DP+ address") },
                    { key: "eim", text: qsTr("eIM configuration (the eUICC can no longer be managed)") },
                    { key: "immediateEnable", text: qsTr("Immediate enable configuration") }]
            property var chosen: []
            delegate: QCheck {
                required property var modelData
                visible: page.sgp32
                text: modelData.text
                checked: iotReset.chosen.indexOf(modelData.key) >= 0
                onToggled: (on) => iotReset.chosen = on ? iotReset.chosen.concat([modelData.key]) : iotReset.chosen.filter(k => k !== modelData.key)
            }
        }
        QButton {
            text: qsTr("Reset eUICC memory")
            glyph: Icons.trash
            danger: true
            enabled: page.sgp32 ? page.canIpa && iotReset.chosen.length > 0
                                : page.canRun && (resetOperational.checked || resetTest.checked || resetDefaultDp.checked)
            onClicked: {
                const options = []
                if (page.sgp32) {
                    for (const k of iotReset.chosen) options.push(k)
                } else {
                    if (resetOperational.checked) options.push("operational")
                    if (resetTest.checked) options.push("test")
                    if (resetDefaultDp.checked) options.push("defaultDp")
                }
                Ui.guarded(qsTr("eUICC memory reset"),
                           qsTr("Erase %1 on the eUICC with EID %2? This cannot be undone.")
                               .arg(options.join(", ")).arg(App.redact("eid", page.uicc.eid)),
                           "!", () => page.sgp32 ? App.esim.memoryResetIot(options) : App.esim.memoryReset(options))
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
