import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

Page {
    id: page
    title: qsTr("Settings")

    Card {
        title: qsTr("Safety")
        glyph: Icons.lock
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        QToggle {
            text: qsTr("Read-only mode")
            hint: qsTr("Blocks every command that changes the modem: radio, bands, PIN, contexts, GNSS settings. On by default.")
            checked: App.settings.readOnly
            onToggled: (on) => {
                if (on) App.settings.readOnly = true
                else Ui.confirm(qsTr("Enable writes"), qsTr("Allow qmodem to change modem settings? AT commands from the terminal and quick commands are then sent without further confirmation."), "W",
                                () => App.settings.readOnly = false)
            }
        }
        QToggle {
            text: qsTr("Confirm page actions")
            hint: qsTr("Ask before the write buttons on the Radio, SIM, Data, GNSS and Device pages run. Dangerous ones (reboot, cell lock, PIN changes) always ask. AT commands from the terminal never ask; read-only mode is their guard.")
            checked: App.settings.confirmWrites
            onToggled: (on) => App.settings.confirmWrites = on
        }
        QToggle {
            // Windows never shares a COM port, so there is nothing to choose there.
            visible: Qt.platform.os !== "windows"
            text: qsTr("Exclusive AT port")
            hint: qsTr("Locks the AT port (TIOCEXCL) so other programs cannot interleave commands. Applies on reconnect.")
            checked: App.settings.exclusivePort
            onToggled: (on) => App.settings.exclusivePort = on
        }
        QToggle {
            text: qsTr("Nordic CMUX transport")
            hint: Qt.platform.os === "windows"
                  ? qsTr("Automatically multiplex supported Nordic firmware. AT and GNSS share one channel. Applies on reconnect.")
                  : qsTr("Automatically multiplex supported Nordic firmware. AT and GNSS share one channel; PPP has a separate serial port. Applies on reconnect.")
            checked: App.settings.cmuxEnabled
            onToggled: (on) => App.settings.cmuxEnabled = on
        }
    }

    Card {
        title: qsTr("Privacy")
        glyph: Icons.eyeSlash
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        QToggle {
            text: qsTr("Redaction mode")
            hint: qsTr("Masks IMEI, IMSI, ICCID, EID, cell IDs, IP addresses and position everywhere, including the map. Ctrl+Shift+P.")
            checked: App.settings.redact
            onToggled: (on) => App.settings.redact = on
        }
        QToggle {
            text: qsTr("Desktop notifications")
            hint: qsTr("Registration lost, SIM changes, module restarts.")
            checked: App.settings.notifications
            onToggled: (on) => App.settings.notifications = on
        }
    }

    Card {
        title: qsTr("Polling")
        glyph: Icons.clock
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        GridLayout {
            columns: 2
            columnSpacing: 10
            rowSpacing: 8
            Layout.fillWidth: true
            Label { text: qsTr("Signal & serving cell"); dim: true }
            QCombo {
                Layout.fillWidth: true
                items: [{ value: 1000, label: "1 s" }, { value: 2000, label: "2 s" }, { value: 3000, label: "3 s" }, { value: 5000, label: "5 s" }, { value: 10000, label: "10 s" }]
                selectedValue: App.settings.pollFastMs
                onPicked: (v) => App.settings.pollFastMs = v
            }
            Label { text: qsTr("Registration, neighbours, data"); dim: true }
            QCombo {
                Layout.fillWidth: true
                items: [{ value: 5000, label: "5 s" }, { value: 10000, label: "10 s" }, { value: 20000, label: "20 s" }, { value: 60000, label: "60 s" }]
                selectedValue: App.settings.pollMediumMs
                onPicked: (v) => App.settings.pollMediumMs = v
            }
            Label { text: qsTr("Health, clock, SIM"); dim: true }
            QCombo {
                Layout.fillWidth: true
                items: [{ value: 15000, label: "15 s" }, { value: 30000, label: "30 s" }, { value: 60000, label: "60 s" }, { value: 300000, label: "5 min" }]
                selectedValue: App.settings.pollSlowMs
                onPicked: (v) => App.settings.pollSlowMs = v
            }
        }
    }

    Card {
        title: qsTr("Appearance")
        glyph: Icons.eye
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Current theme"); value: Theme.name + "  (" + Theme.origin + ")" }
        Field { label: qsTr("Font"); value: Theme.fontFamily + " · " + Theme.fontBase + " px" }
        RowLayout {
            spacing: 8
            Label { text: qsTr("Theme"); dim: true; Layout.preferredWidth: Math.round(132 * Theme.scale) }
            QCombo {
                Layout.fillWidth: true
                items: [{ value: "", label: Qt.platform.os === "windows" ? qsTr("Default") : qsTr("Follow Omarchy") }].concat(Theme.availableThemes.map(t => ({ value: t, label: t })))
                selectedValue: App.settings.theme
                onPicked: (v) => App.settings.theme = v
            }
        }
        Label {
            text: Qt.platform.os === "windows"
                  ? qsTr("Colours can be overridden in %1.").arg(App.displayPath(App.themeOverrideFile()))
                  : qsTr("Following Omarchy reads ~/.local/state/omarchy/current/theme and switches live with `omarchy theme set`. Colours can be overridden in %1.").arg(App.displayPath(App.themeOverrideFile()))
            dim: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.caption
            Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("Map")
        glyph: Icons.map
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        RowLayout {
            spacing: 6
            QField {
                id: tileUrl
                Layout.fillWidth: true
                text: App.settings.tileUrl
                onEditingFinished: App.settings.tileUrl = text
            }
            QButton { text: qsTr("Default"); compact: true; onClicked: { App.settings.tileUrl = ""; tileUrl.text = App.settings.tileUrl } }
        }
        QToggle {
            text: qsTr("Tint tiles with the theme")
            checked: App.settings.mapTint
            onToggled: (on) => App.settings.mapTint = on
        }
        Label {
            text: qsTr("Public OpenStreetMap tiles are fine for personal use (cached in %1, attribution shown). Use your own tile server for heavier use.").arg(App.displayPath(App.tileCacheDirectory()))
            dim: true
            wrapMode: Text.WordWrap
            font.pixelSize: Theme.caption
            Layout.fillWidth: true
        }
    }

    Card {
        title: qsTr("About")
        glyph: Icons.info
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        Field { label: qsTr("Version"); value: "qmodem " + App.version }
        Field { label: qsTr("State directory"); value: App.displayPath(App.stateDirectory()); wrap: true }
        Field { label: qsTr("Setup helper"); value: App.system.helperPath.length ? App.system.helperPath : qsTr("not found"); wrap: true }
        Field { label: qsTr("Commands in library"); value: App.library.commands.length }
        Label {
            text: qsTr("Shortcuts: Ctrl+1…0 pages · Ctrl+R refresh · Ctrl+Shift+P redaction · Ctrl+Q quit")
            dim: true
            font.pixelSize: Theme.caption
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }
    }
}
