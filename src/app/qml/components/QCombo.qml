pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic as C
import Qmodem
import Qmodem.Core

// ComboBox over [{value, label}] items.
C.ComboBox {
    id: combo
    property var items: []
    property var selectedValue
    signal picked(var value)

    model: items
    textRole: "label"
    valueRole: "value"
    font.family: Theme.fontFamily
    font.pixelSize: Theme.body
    implicitHeight: Theme.controlHeight
    implicitWidth: Math.round(200 * Theme.scale)

    function syncIndex() {
        for (let i = 0; i < items.length; ++i) {
            if (String(items[i].value) === String(selectedValue)) { currentIndex = i; return }
        }
        currentIndex = -1
    }
    onItemsChanged: syncIndex()
    onSelectedValueChanged: syncIndex()
    Component.onCompleted: syncIndex()
    onActivated: (index) => picked(items[index].value)

    contentItem: Label {
        leftPadding: 8
        rightPadding: 22
        text: combo.currentIndex >= 0 ? combo.displayText : "—"
        color: Theme.foreground
    }
    indicator: Glyph {
        x: combo.width - width - 8
        y: (combo.height - height) / 2
        text: ""
        color: Theme.darkForeground
        font.pixelSize: Theme.bodySmall
    }
    background: Rectangle {
        color: Theme.alpha(Theme.controlColor, combo.pressed ? Theme.pressedFillAlpha : combo.hovered ? Theme.hoverFillAlpha : Theme.normalFillAlpha)
        border.width: Theme.borderWidth
        border.color: combo.activeFocus ? Theme.accent : Theme.alpha(Theme.controlColor, combo.hovered ? 0.6 : Theme.normalBorderAlpha)
    }
    delegate: C.ItemDelegate {
        id: option
        required property var modelData
        required property int index
        width: combo.width
        height: Theme.controlHeight
        highlighted: combo.highlightedIndex === option.index
        contentItem: Label {
            text: option.modelData.label
            color: option.highlighted ? Theme.brightForeground : Theme.foreground
        }
        background: Rectangle {
            color: option.highlighted ? Theme.alpha(Theme.accent, 0.3) : "transparent"
        }
    }
    popup: C.Popup {
        y: combo.height
        width: combo.width
        implicitHeight: Math.min(contentItem.implicitHeight + 2, 320)
        padding: 1
        contentItem: ListView {
            clip: true
            implicitHeight: contentHeight
            model: combo.popup.visible ? combo.delegateModel : null
            currentIndex: combo.highlightedIndex
        }
        background: Rectangle {
            color: Theme.darkerBackground
            border.color: Theme.alpha(Theme.controlColor, 0.5)
            border.width: Theme.borderWidth
        }
    }
}
