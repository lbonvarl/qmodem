pragma Singleton
import QtQuick
import Qmodem.Core

// UI bus: pages request confirmations, toasts and navigation; Main renders them.
QtObject {
    signal confirmRequested(string title, string message, string risk, var onAccept)
    signal toastRequested(string text, string kind)
    signal pageRequested(string name)
    signal terminalPrefill(string command)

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
