pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Qmodem
import Qmodem.Core

// Web Mercator raster map (OSM tiles by default) with the GNSS fix, an
// accuracy estimate, a breadcrumb track and theme-tinted tiles.
Item {
    id: map
    property real centerLat: 48.8584
    property real centerLon: 2.2945
    property int zoom: App.settings.mapZoom
    property bool follow: true
    property bool hasMarker: false
    property real markerLat: 0
    property real markerLon: 0
    property real accuracyM: 0
    property real heading: -1
    property var track: []
    property string tileUrl: App.settings.tileUrl
    property bool tint: App.settings.mapTint
    property bool privacy: App.settings.redact

    readonly property int tileSize: 256
    readonly property real worldSize: tileSize * Math.pow(2, zoom)
    readonly property real centerX: lonToX(centerLon)
    readonly property real centerY: latToY(centerLat)
    readonly property real originX: centerX - width / 2
    readonly property real originY: centerY - height / 2
    readonly property int firstTileX: Math.floor(originX / tileSize)
    readonly property int firstTileY: Math.floor(originY / tileSize)
    readonly property int cols: Math.ceil(width / tileSize) + 1
    readonly property int rows: Math.ceil(height / tileSize) + 1

    function lonToX(lon) { return (lon + 180) / 360 * worldSize }
    function latToY(lat) {
        const r = Math.max(-85.0511, Math.min(85.0511, lat)) * Math.PI / 180
        return (1 - Math.log(Math.tan(r) + 1 / Math.cos(r)) / Math.PI) / 2 * worldSize
    }
    function xToLon(x) { return x / worldSize * 360 - 180 }
    function yToLat(y) {
        const n = Math.PI * (1 - 2 * y / worldSize)
        return Math.atan(Math.sinh(n)) * 180 / Math.PI
    }
    function metersPerPixel() {
        return 156543.03392 * Math.cos(centerLat * Math.PI / 180) / Math.pow(2, zoom)
    }
    function setZoom(z) {
        zoom = Math.max(2, Math.min(19, z))
        App.settings.mapZoom = zoom
    }
    function recenter() {
        if (hasMarker) { centerLat = markerLat; centerLon = markerLon }
    }

    onMarkerLatChanged: if (follow && hasMarker) recenter()
    onMarkerLonChanged: if (follow && hasMarker) recenter()
    onHasMarkerChanged: if (follow && hasMarker) recenter()
    onFollowChanged: if (follow) recenter()

    clip: true

    Rectangle { anchors.fill: parent; color: Theme.darkerBackground }

    Item {
        id: tiles
        anchors.fill: parent
        visible: !map.privacy
        layer.enabled: map.tint && GraphicsInfo.api !== GraphicsInfo.Software
        layer.effect: ShaderEffect {
            property color lowColor: Theme.dark ? Theme.darkerBackground : Theme.lighterBackground
            property color highColor: Theme.dark ? Theme.mix(Theme.foreground, Theme.background, 0.25) : Theme.mix(Theme.foreground, Theme.background, 0.35)
            property color waterColor: Theme.mix(Theme.blue, Theme.background, 0.55)
            property real invert: Theme.dark ? 1.0 : 0.0
            property real strength: 0.88
            fragmentShader: "qrc:/qmodem/shaders/maptint.frag.qsb"
        }
        Repeater {
            model: map.width > 0 && map.height > 0 ? map.cols * map.rows : 0
            Image {
                required property int index
                readonly property int tx: map.firstTileX + index % map.cols
                readonly property int ty: map.firstTileY + Math.floor(index / map.cols)
                readonly property int n: Math.pow(2, map.zoom)
                x: tx * map.tileSize - map.originX
                y: ty * map.tileSize - map.originY
                width: map.tileSize
                height: map.tileSize
                visible: ty >= 0 && ty < n
                asynchronous: true
                cache: true
                smooth: true
                fillMode: Image.Stretch
                source: visible ? map.tileUrl.replace("{z}", map.zoom).replace("{x}", ((tx % n) + n) % n).replace("{y}", ty) : ""
            }
        }
    }

    Label {
        anchors.centerIn: parent
        visible: map.privacy
        text: qsTr("Map hidden in redaction mode")
        dim: true
    }

    Canvas {
        id: overlay
        anchors.fill: parent
        visible: !map.privacy
        renderStrategy: Canvas.Cooperative
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const pts = map.track
            if (pts && pts.length > 1) {
                ctx.strokeStyle = Theme.alpha(Theme.accent, 0.85)
                ctx.lineWidth = 2.5
                ctx.lineJoin = "round"
                ctx.beginPath()
                for (let i = 0; i < pts.length; ++i) {
                    const x = map.lonToX(pts[i].lon) - map.originX
                    const y = map.latToY(pts[i].lat) - map.originY
                    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }
            if (!map.hasMarker) return
            const mx = map.lonToX(map.markerLon) - map.originX
            const my = map.latToY(map.markerLat) - map.originY
            if (map.accuracyM > 0) {
                const r = map.accuracyM / map.metersPerPixel()
                if (r > 6) {
                    ctx.fillStyle = Theme.alpha(Theme.accent, 0.14)
                    ctx.strokeStyle = Theme.alpha(Theme.accent, 0.6)
                    ctx.lineWidth = 1
                    ctx.beginPath()
                    ctx.arc(mx, my, r, 0, Math.PI * 2)
                    ctx.fill()
                    ctx.stroke()
                }
            }
            if (map.heading >= 0) {
                const a = (map.heading - 90) * Math.PI / 180
                ctx.strokeStyle = Theme.accent
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(mx, my)
                ctx.lineTo(mx + Math.cos(a) * 22, my + Math.sin(a) * 22)
                ctx.stroke()
            }
            ctx.fillStyle = Theme.accent
            ctx.strokeStyle = Theme.brightForeground
            ctx.lineWidth = 2
            ctx.beginPath()
            ctx.arc(mx, my, 6, 0, Math.PI * 2)
            ctx.fill()
            ctx.stroke()
        }
        Connections {
            target: map
            function onOriginXChanged() { overlay.requestPaint() }
            function onOriginYChanged() { overlay.requestPaint() }
            function onTrackChanged() { overlay.requestPaint() }
            function onMarkerLatChanged() { overlay.requestPaint() }
            function onMarkerLonChanged() { overlay.requestPaint() }
            function onAccuracyMChanged() { overlay.requestPaint() }
            function onHasMarkerChanged() { overlay.requestPaint() }
        }
        Connections {
            target: Theme
            function onChanged() { overlay.requestPaint() }
        }
    }

    DragHandler {
        id: drag
        target: null
        property real startX
        property real startY
        onActiveChanged: {
            if (active) {
                map.follow = false
                startX = map.centerX
                startY = map.centerY
            }
        }
        onTranslationChanged: {
            if (!active) return
            map.centerLon = map.xToLon(startX - translation.x)
            map.centerLat = map.yToLat(startY - translation.y)
        }
    }
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: (event) => map.setZoom(map.zoom + (event.angleDelta.y > 0 ? 1 : -1))
    }

    Rectangle {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.margins: 10
        width: mapButtons.implicitWidth + 8
        height: mapButtons.implicitHeight + 8
        color: Theme.alpha(Theme.darkerBackground, 0.88)
        border.width: Theme.borderWidth
        border.color: Theme.alpha(Theme.controlColor, 0.3)
    ColumnLayout {
        id: mapButtons
        anchors.centerIn: parent
        spacing: 4
        QButton { glyph: Icons.plus; compact: true; onClicked: map.setZoom(map.zoom + 1) }
        QButton { glyph: Icons.minus; compact: true; onClicked: map.setZoom(map.zoom - 1) }
        QButton {
            glyph: Icons.crosshairs
            compact: true
            checked: map.follow
            primary: map.follow
            onClicked: map.follow = !map.follow
        }
    }
    }

    Rectangle {
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        color: Theme.alpha(Theme.darkerBackground, 0.8)
        width: attribution.implicitWidth + 10
        height: attribution.implicitHeight + 4
        Label {
            id: attribution
            anchors.centerIn: parent
            text: "© OpenStreetMap contributors · z" + map.zoom
            font.pixelSize: Theme.caption
            dim: true
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: App.openUrl("https://www.openstreetmap.org/copyright")
            }
        }
    }
}
