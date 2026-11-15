pragma ComponentBehavior: Bound
import QtQuick
import Qmodem.Core

// Four-step signal indicator; `quality` 0..4.
Row {
    id: bars
    property int quality: 0
    property int barWidth: 4
    property int maxHeight: 14
    spacing: 2
    Repeater {
        model: 4
        Rectangle {
            id: bar
            required property int index
            width: bars.barWidth
            height: Math.round(bars.maxHeight * (bar.index + 1) / 4)
            anchors.bottom: parent.bottom
            color: bar.index < bars.quality ? Theme.quality(bars.quality) : Theme.alpha(Theme.controlColor, 0.18)
        }
    }
}
