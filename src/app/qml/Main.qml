pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

C.ApplicationWindow {
    id: window
    width: 1360
    height: 880
    minimumWidth: 900
    minimumHeight: 600
    visible: true
    title: "qmodem"
    color: Theme.background
    font.family: Theme.fontFamily
    font.pixelSize: Theme.body

    property string startPage
    readonly property var pages: [
        { name: "overview", title: qsTr("Overview"), glyph: Icons.overview, shortcut: "Ctrl+1" },
        { name: "radio", title: qsTr("Radio"), glyph: Icons.radio, shortcut: "Ctrl+2" },
        { name: "sim", title: qsTr("SIM"), glyph: Icons.sim, shortcut: "Ctrl+3" },
        { name: "esim", title: qsTr("eSIM"), glyph: Icons.esim, shortcut: "Ctrl+4" },
        { name: "data", title: qsTr("Data"), glyph: Icons.data, shortcut: "Ctrl+5" },
        { name: "gnss", title: qsTr("GNSS"), glyph: Icons.gnss, shortcut: "Ctrl+6" },
        { name: "terminal", title: qsTr("Terminal"), glyph: Icons.terminal, shortcut: "Ctrl+7" },
        { name: "commands", title: qsTr("Commands"), glyph: Icons.book, shortcut: "Ctrl+8" },
        { name: "device", title: qsTr("Device"), glyph: Icons.chip, shortcut: "Ctrl+9" },
        { name: "setup", title: qsTr("Setup"), glyph: Icons.setup, shortcut: "Ctrl+0" },
        { name: "settings", title: qsTr("Settings"), glyph: Icons.settings, shortcut: "Ctrl+," }
    ]
    property int current: 0

    function goTo(name) {
        for (let i = 0; i < pages.length; ++i) {
            if (pages[i].name === name) { current = i; App.settings.pageName = name; return true }
        }
        return false
    }

    Component.onCompleted: {
        if (!(startPage.length > 0 && goTo(startPage)) && !goTo(App.settings.pageName)) current = 0
    }

    palette.window: Theme.background
    palette.windowText: Theme.foreground
    palette.base: Theme.darkBackground
    palette.text: Theme.foreground
    palette.button: Theme.darkBackground
    palette.buttonText: Theme.foreground
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.brightForeground
    palette.toolTipBase: Theme.darkerBackground
    palette.toolTipText: Theme.foreground
    palette.placeholderText: Theme.darkForeground

    Connections {
        target: Ui
        function onConfirmRequested(title, message, risk, onAccept) { confirm.ask(title, message, risk, onAccept) }
        function onToastRequested(text, kind) { toast.show(text, kind) }
        function onPageRequested(name) { window.goTo(name) }
    }
    Connections {
        target: App.modem
        function onActionFinished(action, ok, message) {
            if (ok) Ui.toast(qsTr("%1: done").arg(action), "ok")
            else Ui.toast(message.length ? message : qsTr("%1 failed").arg(action), "error")
        }
    }
    Connections {
        target: App.nm
        function onActionFinished(action, ok, message) {
            if (ok) Ui.toast(qsTr("NetworkManager %1: done").arg(action), "ok")
            else Ui.toast(qsTr("NetworkManager %1 failed: %2").arg(action).arg(message), "error")
        }
    }
    Connections {
        target: App.system
        function onHelperFinished(action, ok, message) {
            Ui.toast(ok ? qsTr("%1: done").arg(action) : message, ok ? "ok" : "error")
        }
    }

    Repeater {
        model: window.pages.length
        Item {
            id: pageShortcut
            required property int index
            Shortcut {
                sequence: window.pages[pageShortcut.index].shortcut
                onActivated: window.goTo(window.pages[pageShortcut.index].name)
            }
        }
    }
    Shortcut { sequence: "Ctrl+R"; onActivated: App.modem.refresh("all") }
    Shortcut { sequence: "Ctrl+Shift+P"; onActivated: App.settings.redact = !App.settings.redact }
    Shortcut { sequence: "Ctrl+Q"; onActivated: Qt.quit() }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        StatusStrip { Layout.fillWidth: true }

        Banner { Layout.fillWidth: true }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Sidebar {
                Layout.fillHeight: true
                Layout.preferredWidth: Math.round(196 * Theme.scale)
                pages: window.pages
                current: window.current
                onSelected: (name) => window.goTo(name)
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: window.current
                OverviewPage {}
                RadioPage {}
                SimPage {}
                EsimPage {}
                DataPage {}
                GnssPage {}
                TerminalPage {}
                CommandsPage {}
                DevicePage {}
                SetupPage {}
                SettingsPage {}
            }
        }

        Footer { Layout.fillWidth: true }
    }

    Toast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 44
        z: 100
    }

    ConfirmDialog { id: confirm }
}
