import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Transient message for action results.
Rectangle {
    id: toast
    property string kind: "info"
    readonly property color tone: kind === "error" ? Theme.red : kind === "warn" ? Theme.yellow : kind === "ok" ? Theme.green : Theme.accent

    function show(text, k) {
        message.text = text
        kind = k || "info"
        opacity = 1
        hideTimer.restart()
    }

    width: Math.min(row.implicitWidth + 28, parent ? parent.width - 40 : 600)
    height: row.implicitHeight + 16
    color: Theme.darkerBackground
    border.width: Theme.borderWidth
    border.color: Theme.alpha(tone, 0.8)
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: 160 } }

    RowLayout {
        id: row
        anchors.centerIn: parent
        width: Math.min(implicitWidth, toast.width - 28)
        spacing: 10
        Glyph {
            text: toast.kind === "error" ? Icons.cross : toast.kind === "warn" ? Icons.warning : toast.kind === "ok" ? Icons.check : Icons.info
            color: toast.tone
        }
        Label {
            id: message
            Layout.maximumWidth: 640
            wrapMode: Text.WordWrap
        }
    }
    MouseArea { anchors.fill: parent; onClicked: toast.opacity = 0 }
    Timer { id: hideTimer; interval: toast.kind === "error" ? 7000 : 3800; onTriggered: toast.opacity = 0 }
}
