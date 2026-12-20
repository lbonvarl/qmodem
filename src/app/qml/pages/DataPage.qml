pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Data")
    subtitle: !page.hostData ? qsTr("Module contexts, connectivity statistics and diagnostics")
            : Ui.windows ? qsTr("Connection through Windows mobile broadband, module contexts and diagnostics")
            : qsTr("Connection through NetworkManager + ModemManager, module contexts and diagnostics")
    headerActions: [
        QButton { text: qsTr("Refresh"); glyph: Icons.refresh; onClicked: { App.nm.refresh(); App.mm.refresh(); App.modem.refresh("packet") } }
    ]

    property string editUuid: ""
    readonly property var editing: {
        for (const p of App.nm.profiles) if (p.uuid === editUuid) return p
        return null
    }
    readonly property var diag: App.modem.diagnostics
    readonly property bool hostData: App.modem.capabilities.hostData !== false
    readonly property int moduleCid: App.modem.capabilities.cidMinimum === 0 ? 0 : 1

    // Windows' provisioned profiles keep their name: Windows would provision them again.
    readonly property bool nameFixed: !!editing && editing.renamable === false
    function loadEditor(p) {
        editUuid = p ? p.uuid : ""
        pName.text = p ? (p.label || p.name) : "qmodem"
        pApn.text = p ? (p.apn || "") : (App.modem.packet.qicsgp ? App.modem.packet.qicsgp.apn : "internet")
        pUser.text = p ? (p.username || "") : ""
        pPass.text = ""
        pIp.selectedValue = p ? p.ipType : "ipv4v6"
        pMetric.text = p && p.routeMetric >= 0 ? String(p.routeMetric) : "700"
        pAuto.checked = p ? p.autoconnect : false
        pHome.checked = p ? p.homeOnly : false
    }
    function editorValues() {
        const v = {
            name: page.nameFixed ? page.editing.name : pName.text, apn: pApn.text, username: pUser.text,
            ipType: pIp.currentValue, routeMetric: parseInt(pMetric.text) || 700,
            autoconnect: pAuto.checked, homeOnly: pHome.checked
        }
        if (pPass.text.length) v.password = pPass.text
        return v
    }
    Component.onCompleted: loadEditor(App.nm.profiles.length ? App.nm.profiles[0] : null)
    Connections {
        target: App.nm
        function onChanged() { if (page.editUuid === "" && App.nm.profiles.length && pName.text === "qmodem" && !pApn.activeFocus) page.loadEditor(App.nm.profiles[0]) }
    }

    Card {
        title: qsTr("CMUX data port")
        glyph: Icons.link
        visible: App.modem.transport.state === "cmux" && !!App.modem.transport.pppPort
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Field { label: qsTr("AT / GNSS channel"); value: App.modem.transport.atChannel }
        Field { label: qsTr("PPP channel"); value: App.modem.transport.pppChannel || undefined }
        Field { label: qsTr("PPP serial port"); value: App.modem.transport.pppPort || undefined }
        Label {
            text: qsTr("A PPP client can use this serial port while qmodem continues AT and GNSS communication. Enable PPP on the modem with #XPPP and configure a working cellular context first. This port exists while qmodem is connected.")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("Nordic module data")
        glyph: Icons.info
        visible: !page.hostData
        Layout.fillWidth: true
        Layout.columnSpan: Math.min(2, page.columns)
        Label {
            text: qsTr("Thingy:91 X has no USB QMI/MBIM network interface. Its cellular connection runs on the device. Configure CID 0 below; Serial LTE Modem adds ping, DNS, sockets, HTTP, MQTT, TCP/UDP and optional PPP commands in the library.")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("Connection")
        visible: page.hostData
        glyph: Icons.link
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Label {
            visible: !App.systemIntegration
            text: Qt.platform.os === "linux" ? qsTr("System integration is disabled (--no-system). NetworkManager and ModemManager are not used.")
                : Ui.windows ? qsTr("System integration is disabled (--no-system). Windows' mobile broadband service is not used.")
                : qsTr("NetworkManager and ModemManager are Linux services: qmodem cannot manage the host data connection here.")
            color: Theme.yellow
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        Field {
            label: Ui.networkManager
            value: App.nm.available ? qsTr("running") : qsTr("not available")
            valueColor: App.nm.available ? Theme.green : Theme.red
        }
        RowLayout {
            spacing: 8
            Layout.fillWidth: true
            Label { text: qsTr("Mobile radio"); dim: true; font.pixelSize: Theme.bodySmall; Layout.preferredWidth: Math.round(132 * Theme.scale) }
            QToggle {
                checked: App.nm.wwanEnabled
                enabled: App.nm.available && (!Ui.windows || App.nm.device.length > 0)
                onToggled: (on) => App.nm.setWwanEnabled(on)
            }
            Label { text: App.nm.wwanEnabled ? qsTr("WWAN enabled") : qsTr("WWAN disabled"); dim: true }
        }
        Field { label: qsTr("Modem device"); value: App.nm.device.length ? App.nm.device : Ui.windows ? qsTr("none (no mobile broadband interface)") : qsTr("none (ModemManager must run)") }
        Field { label: qsTr("State"); value: App.nm.deviceState; valueColor: App.nm.connected ? Theme.green : Theme.foreground }
        Field { label: qsTr("Active profile"); value: Ui.profileLabel(App.nm.activeConnection) }
        Field { label: qsTr("Interface"); value: App.nm.ipInterface }
        Field { label: qsTr("IPv4"); value: App.nm.ip4.length ? App.redact("ip", App.nm.ip4.join(", ")) : undefined }
        Field { label: qsTr("Gateway"); value: App.nm.gateway }
        Field { label: qsTr("DNS"); value: App.nm.dns.length ? App.nm.dns.join(", ") : undefined; wrap: true }
        Field { label: qsTr("IPv6"); value: App.nm.ip6.length ? App.redact("ip", App.nm.ip6.join(", ")) : undefined; wrap: true }

        RowLayout {
            spacing: 6
            QCombo {
                id: connectProfile
                Layout.fillWidth: true
                items: App.nm.profiles.map(p => ({ value: p.uuid, label: (p.label || p.name) + " · " + (p.apn || "?") }))
                selectedValue: App.settings.preferredProfile.length ? App.settings.preferredProfile : (App.nm.profiles.length ? App.nm.profiles[0].uuid : "")
                onPicked: (v) => App.settings.preferredProfile = v
            }
            QButton {
                text: App.nm.connected ? qsTr("Disconnect") : qsTr("Connect")
                glyph: App.nm.connected ? Icons.unlink : Icons.link
                primary: !App.nm.connected
                busy: App.nm.busy
                enabled: App.nm.available && App.nm.device.length > 0
                         && (App.nm.connected || ((!Ui.windows || App.nm.wwanEnabled) && connectProfile.currentValue !== undefined))
                onClicked: App.nm.connected ? App.nm.disconnectDevice() : App.nm.connectProfile(connectProfile.currentValue)
            }
        }
        // A profile bound to another modem's device name cannot be activated.
        ColumnLayout {
            readonly property var profile: App.nm.profiles.find(p => p.uuid === connectProfile.currentValue)
            visible: !!profile && App.nm.interfaceMismatch(profile.interfaceName, App.nm.device)
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("This profile is bound to interface %1, but the modem's device is %2, so NetworkManager will refuse to connect. It was probably created with another modem attached.")
                      .arg(parent.profile ? parent.profile.interfaceName : "").arg(App.nm.device)
                color: Theme.yellow
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                font.pixelSize: Theme.bodySmall
            }
            QButton {
                text: qsTr("Use with any modem")
                enabled: App.nm.available
                onClicked: Ui.guarded(qsTr("Profile binding"), qsTr("Remove the interface binding of this profile so it works with any modem?"), "W",
                                      () => App.nm.unpinProfile(parent.profile.uuid))
            }
        }
        Label {
            visible: (App.nm.lastError || "").length > 0
            text: App.nm.lastError
            color: Theme.red
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.alpha(Theme.controlColor, 0.15) }

        Field {
            visible: App.systemIntegration
            label: Ui.modemManager
            value: !App.mm.installed ? qsTr("not installed") : App.mm.running ? (App.mm.state || qsTr("running")) : qsTr("stopped")
            valueColor: App.mm.running ? Theme.green : Theme.yellow
        }
        Field { visible: App.systemIntegration; label: qsTr("Power state"); value: App.mm.powerState }
        Field { visible: App.systemIntegration; label: Ui.windows ? qsTr("Network adapter") : qsTr("Primary port"); value: App.mm.primaryPort }
        Field {
            visible: App.systemIntegration
            label: qsTr("Port conflicts")
            value: App.mm.conflicts.length ? App.mm.conflicts.join(", ") : qsTr("none")
            valueColor: App.mm.conflicts.length ? Theme.red : Theme.green
        }
        RowLayout {
            spacing: 6
            QButton {
                visible: App.mm.installed && !App.mm.running && !Ui.windows
                text: qsTr("Start ModemManager")
                primary: true
                busy: App.system.busy
                onClicked: App.system.runHelper("enable-mm")
            }
            QButton {
                // Windows: the service's radio switch (powerState), not a modem state.
                readonly property bool off: Ui.windows ? App.mm.powerState === "off" : App.mm.state === "disabled"
                visible: App.mm.running && App.mm.hasModem
                text: off ? qsTr("Enable modem") : qsTr("Disable modem")
                onClicked: App.mm.setEnabled(off)
            }
        }
    }

    Card {
        title: qsTr("Profiles")
        visible: page.hostData
        glyph: Icons.list
        subtitle: Ui.windows ? qsTr("Windows mobile broadband profiles") : qsTr("NetworkManager gsm connections")
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        actions: [
            QButton { text: qsTr("New"); glyph: Icons.plus; compact: true; onClicked: page.loadEditor(null) }
        ]

        Repeater {
            model: App.nm.profiles
            Rectangle {
                id: profile
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: profRow.implicitHeight + 10
                color: profile.modelData.uuid === page.editUuid ? Theme.alpha(Theme.controlColor, Theme.selectedFillAlpha)
                     : profMouse.containsMouse ? Theme.alpha(Theme.controlColor, Theme.hoverFillAlpha) : "transparent"
                RowLayout {
                    id: profRow
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    spacing: 8
                    Dot { tone: profile.modelData.active ? Theme.green : Theme.alpha(Theme.controlColor, 0.12); pulse: profile.modelData.active }
                    Label { text: profile.modelData.label || profile.modelData.name; Layout.fillWidth: true }
                    Label { text: Fmt.dash(profile.modelData.apn); dim: true }
                    Badge { visible: profile.modelData.autoconnect; text: qsTr("auto"); tone: Theme.cyan }
                    Label { text: profile.modelData.routeMetric >= 0 ? qsTr("metric %1").arg(profile.modelData.routeMetric) : ""; dim: true; font.pixelSize: Theme.caption }
                }
                MouseArea { id: profMouse; anchors.fill: parent; hoverEnabled: true; onClicked: page.loadEditor(profile.modelData) }
            }
        }
        Label {
            visible: App.nm.profiles.length === 0
            text: qsTr("No gsm profile yet — fill in the form below and create one.")
            dim: true
        }

        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.alpha(Theme.controlColor, 0.15) }

        GridLayout {
            columns: 2
            columnSpacing: 8
            rowSpacing: 6
            Layout.fillWidth: true
            Label { text: qsTr("Name"); dim: true }
            QField { id: pName; Layout.fillWidth: true; readOnly: page.nameFixed }
            Label { text: qsTr("APN"); dim: true }
            QField { id: pApn; Layout.fillWidth: true; placeholderText: "internet" }
            Label { text: qsTr("Username"); dim: true }
            QField { id: pUser; Layout.fillWidth: true; placeholderText: qsTr("usually empty") }
            Label { text: qsTr("Password"); dim: true }
            QField { id: pPass; Layout.fillWidth: true; echoMode: TextInput.Password; placeholderText: page.editing ? qsTr("unchanged") : qsTr("usually empty") }
            // Windows profiles have neither (the modem's default IP type, Windows' metric).
            Label { visible: !Ui.windows; text: qsTr("IP type"); dim: true }
            QCombo {
                id: pIp
                visible: !Ui.windows
                Layout.fillWidth: true
                items: [{ value: "ipv4v6", label: "IPv4 + IPv6" }, { value: "ipv4", label: "IPv4 only" }, { value: "ipv6", label: "IPv6 only" }]
                selectedValue: "ipv4v6"
            }
            Label { visible: !Ui.windows; text: qsTr("Route metric"); dim: true }
            QField { id: pMetric; visible: !Ui.windows; Layout.fillWidth: true; text: "700"; validator: IntValidator { bottom: 0; top: 100000 } }
        }
        QToggle {
            id: pAuto
            text: qsTr("Connect automatically")
            hint: qsTr("%1 brings the link up whenever the modem is available.").arg(Ui.windows ? "Windows" : "NetworkManager")
            onToggled: (on) => checked = on
        }
        QToggle {
            id: pHome
            text: qsTr("Home network only")
            hint: qsTr("Refuse to connect while roaming.")
            onToggled: (on) => checked = on
        }
        Label {
            visible: !Ui.windows
            text: qsTr("A metric above Wi-Fi (600) keeps cellular as a fallback; lower it to prefer cellular.")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            QButton {
                text: page.editing ? qsTr("Save changes") : qsTr("Create profile")
                glyph: Icons.save
                primary: true
                busy: App.nm.busy
                enabled: App.nm.available && pName.text.length > 0
                onClicked: {
                    if (page.editing) App.nm.updateProfile(page.editUuid, page.editorValues())
                    else App.nm.createProfile(page.editorValues())
                }
            }
            QButton {
                visible: page.editing !== null
                text: qsTr("Delete")
                glyph: Icons.trash
                danger: true
                onClicked: Ui.confirm(qsTr("Delete profile"), qsTr("Delete the %1 profile \"%2\"?").arg(Ui.networkManager).arg(pName.text), "!",
                                      () => { App.nm.deleteProfile(page.editUuid); page.loadEditor(null) })
            }
        }
    }

    Card {
        title: qsTr("Traffic")
        visible: page.hostData
        glyph: Icons.bars
        subtitle: App.net.interfaceName
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Download"); value: App.net.present ? Fmt.rate(App.net.rxRate) : undefined; valueColor: Theme.green }
        Field { label: qsTr("Upload"); value: App.net.present ? Fmt.rate(App.net.txRate) : undefined; valueColor: Theme.accent }
        Field { label: qsTr("Host totals"); value: App.net.present ? "↓ " + Fmt.bytes(App.net.rxBytes) + "   ↑ " + Fmt.bytes(App.net.txBytes) : undefined }
        LineChart {
            Layout.fillWidth: true
            Layout.preferredHeight: 120
            series: [App.net.rxSeries, App.net.txSeries]
            colors: [Theme.green, Theme.accent]
            autoRange: true
            minY: 0
            maxY: 1000
            windowSeconds: 600
            fill: true
            gridColor: Theme.alpha(Theme.controlColor, 0.12)
            textColor: Theme.darkForeground
            fontFamily: Theme.fontFamily
            fontPixelSize: Theme.caption
            unit: "B/s · 10 min"
        }
        RowLayout {
            visible: !!App.modem.capabilities.counters
            spacing: 8
            Field {
                label: qsTr("Module counters")
                value: App.modem.packet.counters ? "↑ " + Fmt.bytes(App.modem.packet.counters.sent) + "   ↓ " + Fmt.bytes(App.modem.packet.counters.received) : undefined
            }
            QButton {
                text: qsTr("Reset")
                compact: true
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Reset counters"), qsTr("Reset the module's data counters (AT+QGDCNT=0)?"), "W", () => App.modem.resetCounters())
            }
        }
    }

    Card {
        title: qsTr("Connectivity statistics")
        glyph: Icons.tachometer
        visible: !!App.modem.capabilities.connectivityStats
        Layout.fillWidth: true
        Field { label: qsTr("Module totals"); value: App.modem.packet.counters ? "↑ " + Fmt.bytes(App.modem.packet.counters.sent) + "   ↓ " + Fmt.bytes(App.modem.packet.counters.received) : undefined }
        Field { label: qsTr("SMS sent / received"); value: App.modem.packet.counters ? Fmt.dash(App.modem.packet.counters.smsSent) + " / " + Fmt.dash(App.modem.packet.counters.smsReceived) : undefined }
        Field { label: qsTr("Packet max / average"); value: App.modem.packet.counters ? Fmt.bytes(App.modem.packet.counters.packetMax) + " / " + Fmt.bytes(App.modem.packet.counters.packetAverage) : undefined }
        Label { text: qsTr("Totals cover the modem's collection period. Enable collection to measure device traffic."); dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true }
        RowLayout {
            QButton { text: qsTr("Start collection"); enabled: App.modem.ready; onClicked: Ui.guarded(qsTr("Connectivity statistics"), qsTr("Start collecting modem connectivity statistics?"), "W", () => App.modem.setConnectivityStatistics(true)) }
            QButton { text: qsTr("Stop collection"); enabled: App.modem.ready; onClicked: Ui.guarded(qsTr("Connectivity statistics"), qsTr("Stop collecting modem connectivity statistics?"), "W", () => App.modem.setConnectivityStatistics(false)) }
        }
    }

    Card {
        title: qsTr("Module contexts")
        glyph: Icons.server
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        DataTable {
            Layout.fillWidth: true
            rows: App.modem.packet.contexts || []
            emptyText: qsTr("No PDP context defined.")
            columns: [
                { title: "CID", width: 0.08, key: "cid" },
                { title: qsTr("TYPE"), width: 0.14, key: "type" },
                { title: "APN", width: 0.2, key: "apn" },
                { title: qsTr("STATE"), width: 0.13, format: r => r.active ? qsTr("active") : qsTr("inactive"), color: r => r.active ? Theme.green : Theme.darkForeground },
                { title: qsTr("ADDRESS"), width: 0.25, format: r => r.addresses && r.addresses.length ? App.redact("ip", r.addresses.join(" ")) : "—" },
                { title: "DNS", width: 0.2, format: r => r.dynamic ? Fmt.dash(r.dynamic.dns1) : "—" }
            ]
        }
        Field {
            visible: !!App.modem.capabilities.tcpipContext
            label: qsTr("TCP/IP context 1")
            value: App.modem.packet.qicsgp ? App.modem.packet.qicsgp.typeText + " · " + App.modem.packet.qicsgp.apn + " · " + App.modem.packet.qicsgp.authText : undefined
        }
        Label {
            text: page.hostData ? qsTr("The data link itself is set up by %1. Changing a context here only edits the module's stored PDP definition.").arg(Ui.windows ? "Windows" : "NetworkManager")
                                : qsTr("CID 0 is Nordic's default PDN. Set the APN while LTE is offline, then enable radio on the Device page. Additional contexts can be controlled from the terminal.")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
        RowLayout {
            spacing: 6
            QField { id: ctxApn; placeholderText: "APN"; Layout.fillWidth: true }
            QCombo {
                id: ctxType
                Layout.preferredWidth: 130
                items: [{ value: "IPV4V6", label: "IPv4v6" }, { value: "IP", label: "IPv4" }, { value: "IPV6", label: "IPv6" }]
                selectedValue: "IPV4V6"
            }
            QButton {
                text: qsTr("Define CID %1").arg(page.moduleCid)
                enabled: App.modem.ready && ctxApn.text.length > 0
                onClicked: Ui.guarded(qsTr("Define PDP context"), qsTr("Set context %1 to %2 / %3?").arg(page.moduleCid).arg(ctxType.currentValue).arg(ctxApn.text),
                                      "W", () => App.modem.defineContext(page.moduleCid, ctxType.currentValue, ctxApn.text))
            }
        }
        RowLayout {
            visible: !!App.modem.capabilities.contextActivation
            QButton {
                text: qsTr("Activate CID 0"); enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Activate context"), qsTr("Activate PDP context 0?"), "W", () => App.modem.activateContext(0, true))
            }
            QButton {
                text: qsTr("Deactivate CID 0"); enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Deactivate context"), qsTr("Deactivate PDP context 0? The module's data connection drops."), "W", () => App.modem.activateContext(0, false))
            }
        }
    }

    Card {
        title: qsTr("Cinterion internet profiles")
        visible: !!App.modem.capabilities.nativeIpStack
        glyph: Icons.server
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        DataTable {
            Layout.fillWidth: true
            rows: App.modem.packet.nativeConnections || []
            emptyText: qsTr("No native internet profile is currently open.")
            columns: [
                { title: "ID", width: 0.1, key: "id" },
                { title: qsTr("STATE"), width: 0.24, key: "state" },
                { title: qsTr("SERVICES"), width: 0.17, key: "services" },
                { title: qsTr("ADDRESS"), width: 0.49, format: r => App.redact("ip", r.address) }
            ]
        }
        // Module-side ping and DNS run on a profile of the module's own TCP/IP stack.
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.alpha(Theme.controlColor, 0.15) }
        Field {
            id: profileField
            readonly property var profiles: App.modem.packet.moduleProfiles || []
            label: qsTr("Module profile")
            value: profiles.length ? profiles.map(p => p.id + " · " + p.conType + (p.apn ? " · " + p.apn : "")).join("   ") : qsTr("none — set one up to ping or resolve")
            valueColor: profiles.length ? Theme.green : Theme.yellow
            wrap: true
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            QField {
                id: moduleApn
                Layout.fillWidth: true
                placeholderText: qsTr("APN")
                // Your SIM's APN: the NetworkManager profile's, else a user-defined PDP context
                // (not the network-assigned "….mncNNN.mccNNN.gprs" default bearer, which the
                // module's own connection cannot use).
                readonly property string suggestion: {
                    if (App.nm.profiles.length && App.nm.profiles[0].apn) return App.nm.profiles[0].apn
                    const ctx = (App.modem.packet.contexts || []).find(c => c.apn && !/\.mnc\d+\.mcc\d+/i.test(c.apn) && !/^(ims|sos|xcap)$/i.test(c.apn))
                    return ctx ? ctx.apn : ""
                }
                onSuggestionChanged: if (!activeFocus && text.length === 0) text = suggestion
                Component.onCompleted: if (text.length === 0) text = suggestion
            }
            QButton {
                text: profileField.profiles.length ? qsTr("Change APN") : qsTr("Set up profile")
                primary: !profileField.profiles.length
                busy: App.modem.busyActions.indexOf("internetprofile") >= 0
                enabled: App.modem.ready && moduleApn.text.length > 0
                onClicked: Ui.guarded(qsTr("Module internet profile"),
                                      qsTr("Define the module's internet connection with APN %1? It lasts until the module restarts and is used by the ping and DNS tests, which can use mobile data.").arg(moduleApn.text),
                                      "W", () => App.modem.setupInternetProfile(moduleApn.text))
            }
            QButton {
                visible: profileField.profiles.length > 0
                text: qsTr("Remove")
                enabled: App.modem.ready
                onClicked: Ui.guarded(qsTr("Module internet profile"), qsTr("Remove the module's internet profile? Ping and DNS stop working until you set one up again."),
                                      "W", () => App.modem.removeInternetProfile())
            }
        }
        Label {
            text: qsTr("This is the module's own TCP/IP stack, separate from the host link that %1 manages. The profile is volatile (lost at module reset; \"AT^SIPS\" in the Commands page saves it). It cannot be changed for about 20 s after a ping, until its connection closes by itself.").arg(Ui.windows ? "Windows" : "NetworkManager")
            dim: true; wrapMode: Text.WordWrap; Layout.fillWidth: true
            font.pixelSize: Theme.bodySmall
        }
    }

    Card {
        title: qsTr("Diagnostics")
        glyph: Icons.tachometer
        subtitle: qsTr("run from the module itself")
        readonly property var caps: App.modem.capabilities
        visible: !!(caps.modulePing || caps.moduleDns || caps.moduleNtp)
        id: diagCard
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop

        Label {
            visible: !!diagCard.caps.nativeIpStack
            text: qsTr("The Cinterion module executes ping and DNS through its embedded TCP/IP service. It can open a separate mobile data profile and may incur data usage.")
            color: Theme.yellow
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            font.pixelSize: Theme.bodySmall
        }

        RowLayout {
            visible: !!diagCard.caps.modulePing
            spacing: 6
            QField { id: pingHost; text: "8.8.8.8"; Layout.fillWidth: true }
            QCombo {
                id: pingCount
                Layout.preferredWidth: 90
                items: [{ value: 4, label: "4×" }, { value: 1, label: "1×" }, { value: 10, label: "10×" }]
                selectedValue: 4
            }
            QButton {
                text: qsTr("Ping")
                primary: true
                busy: App.modem.busyActions.indexOf("ping") >= 0
                enabled: App.modem.ready && pingHost.text.length > 0
                onClicked: App.modem.ping(pingHost.text, pingCount.currentValue)
            }
        }
        ColumnLayout {
            visible: page.diag.ping !== undefined
            spacing: 2
            Layout.fillWidth: true
            Repeater {
                model: page.diag.ping ? page.diag.ping.replies : []
                Label {
                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    text: qsTr("reply %1 from %2: %3 ms").arg(index + 1).arg(modelData.ip).arg(modelData.timeMs)
                          + (modelData.ttl !== undefined ? qsTr(", ttl %1").arg(modelData.ttl) : "")
                    font.pixelSize: Theme.bodySmall
                    color: modelData.result === 0 ? Theme.foreground : Theme.red
                }
            }
            Label {
                readonly property var ping: page.diag.ping
                readonly property bool failed: !!ping && ping.ok === false
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                // A failed command shows its error, never statistics; min/avg/max only when measured.
                text: !ping ? ""
                    : failed ? (ping.error || qsTr("error %1").arg(ping.result))
                    : ping.sent === undefined ? qsTr("no result")
                    : qsTr("%1 sent, %2 received, %3 lost").arg(ping.sent).arg(ping.received).arg(ping.lost)
                      + (ping.min !== undefined && ping.avg !== undefined && ping.max !== undefined
                         ? qsTr(" · min %1 / avg %2 / max %3 ms").arg(Fmt.num(ping.min, 0)).arg(Fmt.num(ping.avg, 0)).arg(Fmt.num(ping.max, 0)) : "")
                color: failed ? Theme.red : ping && ping.lost === 0 ? Theme.green : Theme.yellow
                font.pixelSize: Theme.bodySmall
            }
        }

        RowLayout {
            visible: !!diagCard.caps.moduleDns
            spacing: 6
            QField { id: dnsHost; text: "example.com"; Layout.fillWidth: true }
            QButton {
                text: qsTr("Resolve")
                busy: App.modem.busyActions.indexOf("dns") >= 0
                enabled: App.modem.ready && dnsHost.text.length > 0
                onClicked: App.modem.dnsLookup(dnsHost.text)
            }
        }
        Label {
            visible: page.diag.dns !== undefined
            text: page.diag.dns ? (page.diag.dns.ok ? page.diag.dns.addresses.join("  ")
                  + (page.diag.dns.ttl !== undefined ? "  (ttl " + page.diag.dns.ttl + " s)" : "") : Fmt.dash(page.diag.dns.errorText)) : ""
            color: page.diag.dns && page.diag.dns.ok ? Theme.green : Theme.red
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.Wrap
            Layout.fillWidth: true
        }

        RowLayout {
            visible: !!diagCard.caps.moduleNtp
            spacing: 6
            QField { id: ntpServer; text: "pool.ntp.org"; Layout.fillWidth: true }
            QButton {
                text: qsTr("Sync clock")
                busy: App.modem.busyActions.indexOf("ntp") >= 0
                enabled: App.modem.ready && ntpServer.text.length > 0
                onClicked: Ui.guarded(qsTr("NTP sync"), qsTr("Set the module clock from %1?").arg(ntpServer.text), "W", () => App.modem.ntpSync(ntpServer.text))
            }
        }
        Label {
            visible: page.diag.ntp !== undefined
            text: page.diag.ntp ? (page.diag.ntp.ok ? qsTr("clock set to %1").arg(page.diag.ntp.time) : qsTr("NTP error %1").arg(page.diag.ntp.error)) : ""
            color: page.diag.ntp && page.diag.ntp.ok ? Theme.green : Theme.red
            font.pixelSize: Theme.bodySmall
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }
}
