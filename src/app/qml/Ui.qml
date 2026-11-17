pragma Singleton
import QtQuick
import Qmodem.Core

// UI bus: pages request confirmations, toasts and navigation; Main renders them.
QtObject {
    signal confirmRequested(string title, string message, string risk, var onAccept)
    signal toastRequested(string text, string kind)
    signal pageRequested(string name)
    signal terminalPrefill(string command)

    // GNSS is shown when the modem declares a receiver, or when NMEA arrives
    // anyway (replay, a port given by hand). Modems without one (Cinterion ELS61)
    // get a short explanation instead of an empty map.
    readonly property bool hasGnss: !!App.modem.capabilities.gnss || App.gnss.receiving || App.gnss.source === "replay"

    // What manages the host data connection: NetworkManager over ModemManager on
    // Linux, Windows' mobile broadband service (App.nm and App.mm) on Windows.
    readonly property bool windows: Qt.platform.os === "windows"
    readonly property string networkManager: windows ? qsTr("Mobile broadband") : "NetworkManager"
    readonly property string modemManager: windows ? qsTr("Mobile broadband service") : "ModemManager"

    // A data profile as people read it: its label where it has one (Windows names
    // provisioned profiles "!!##MBIMModemProvisioned…##<ICCID>" or with a GUID).
    function profileLabel(name) {
        for (const p of App.nm.profiles) if (p.name === name) return p.label || p.name
        return name
    }

    function confirm(title, message, risk, onAccept) { confirmRequested(title, message, risk || "W", onAccept) }
    function toast(text, kind) { toastRequested(text, kind || "info") }
    function go(name) { pageRequested(name) }
    function toTerminal(command) { terminalPrefill(command); pageRequested("terminal") }

    // Runs `action` now, or after a confirmation for writes when enabled.
    function guarded(title, message, risk, action) {
        if (App.settings.readOnly) {
            toast("Read-only mode is on — turn it off in Settings to change the modem.", "warn")
            return
        }
        if (risk === "!" || App.settings.confirmWrites) confirm(title, message, risk, action)
        else action()
    }

    function riskText(risk) {
        return risk === "!" ? "Dangerous" : risk === "W" ? "Changes state" : "Read only"
    }
}
