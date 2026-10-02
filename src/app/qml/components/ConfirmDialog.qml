import QtQuick
import QtQuick.Controls.Basic as C
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

C.Popup {
    id: dialog
    property string title
    property string message
    property string risk: "W"
    property var onAccept: null
    readonly property color tone: risk === "!" ? Theme.red : Theme.yellow

    function ask(t, m, r, cb) {
        title = t
        message = m
        risk = r
        onAccept = cb
        open()
        confirmButton.forceActiveFocus()
    }

    modal: true
    focus: true
    anchors.centerIn: C.Overlay.overlay
    width: Math.min(520, (parent ? parent.width : 600) - 60)
    padding: 20
    closePolicy: C.Popup.CloseOnEscape | C.Popup.CloseOnPressOutside

    C.Overlay.modal: Rectangle { color: Theme.alpha(Theme.darkerBackground, 0.6) }

    background: Rectangle {
        color: Theme.darkBackground
        border.width: Math.max(1, Theme.borderWidth)
        border.color: dialog.tone
    }

    contentItem: ColumnLayout {
        spacing: 14
        RowLayout {
            spacing: 10
            Glyph { text: Icons.warning; color: dialog.tone; font.pixelSize: Theme.title }
            Label { text: dialog.title; font.pixelSize: Theme.title; strong: true; Layout.fillWidth: true }
            Badge { text: Ui.riskText(dialog.risk); tone: dialog.tone }
        }
        Label {
            text: dialog.message
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            elide: Text.ElideNone
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item { Layout.fillWidth: true }
            QButton { text: qsTr("Cancel"); onClicked: dialog.close() }
            QButton {
                id: confirmButton
                text: dialog.risk === "!" ? qsTr("Yes, do it") : qsTr("Apply")
                danger: dialog.risk === "!"
                primary: dialog.risk !== "!"
                onClicked: {
                    const cb = dialog.onAccept
                    dialog.close()
                    if (cb) cb()
                }
            }
        }
    }
}
