// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Shapes
import Design
import FilesApp.Core

// Open folders in the top row next to the window buttons; the open one joins the window below
Item {
    id: tabs
    required property var window
    height: 44
    readonly property int count: Folder.tabs.length
    readonly property real tabWidth: Math.max(64, Math.min(220, (width - controls.width - addButton.width - 72) / Math.max(1, count)))
    property int from: -1
    property int to_: -1
    component Glide: NumberAnimation { duration: Tokens.reduceMotion ? 0 : Tokens.durationMedium; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve }
    function close(i) { if (!Folder.closeTab(i)) window.close() }
    Shape {
        id: bar
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer
        readonly property real start: tabs.from === Folder.tab ? -1000 : 6 + Folder.tab * tabs.tabWidth
        ShapePath {
            fillColor: Tokens.lowered; strokeWidth: -1; fillRule: ShapePath.OddEvenFill
            PathSvg { path: { const w = tabs.width, h = tabs.height, x = bar.start, b = tabs.tabWidth, r = Tokens.radiusM; return `M0 0H${w}V${h}H0Z` + (x < 0 ? "" : `M${x} ${h}V${6 + r}a${r} ${r} 0 0 1 ${r} ${-r}H${x + b - r}a${r} ${r} 0 0 1 ${r} ${r}V${h}Z`) } }
        }
    }
    WindowHandle { anchors { fill: parent; leftMargin: tabs.count > 1 ? row.x + row.width : 0 } }
    Item {
        id: row
        x: 6; width: tabs.count * tabs.tabWidth; height: parent.height
        Accessible.role: Accessible.PageTabList
        Accessible.name: qsTr("Open folders")
        Repeater {
            id: repeater
            model: tabs.count
            Item {
                id: spot
                required property int index
                readonly property var card: Folder.tabs[index] || ({ label: "", character: "folder", path: "" })
                readonly property bool isOpen: index === Folder.tab
                readonly property int shift: tabs.from < 0 || index === tabs.from ? 0 : index > tabs.from && index <= tabs.to_ ? -1 : index < tabs.from && index >= tabs.to_ ? 1 : 0
                x: stroke.active ? stroke.destination : (index + shift) * tabs.tabWidth
                Behavior on x { enabled: tabs.from >= 0 && !stroke.active; Glide {} }
                y: 6; width: tabs.tabWidth; height: row.height - 6; z: stroke.active ? 2 : 1
                DragHandler {
                    id: stroke
                    property real grabbed: 0
                    target: null; yAxis.enabled: false; enabled: tabs.count > 1
                    readonly property real destination: active ? Math.max(0, Math.min(row.width - spot.width, row.mapFromItem(null, centroid.scenePosition).x - grabbed)) : 0
                    onDestinationChanged: if (active) tabs.to_ = Math.round(destination / tabs.tabWidth)
                    onActiveChanged: {
                        if (active) { grabbed = centroid.pressPosition.x; Folder.tab = spot.index; tabs.to_ = tabs.from = spot.index; return }
                        const a = tabs.from, b = tabs.to_
                        tabs.from = -1
                        Folder.moveTab(a, b)
                    }
                }
                PushButton {
                    id: body
                    anchors { fill: parent; leftMargin: spot.isOpen && !stroke.active ? 0 : 2; rightMargin: anchors.leftMargin; bottomMargin: spot.isOpen && !stroke.active ? 0 : 4 }
                    leftRadius: corner; backdrop: stroke.active ? Tokens.raised : dropArea.containsDrag ? Tokens.is_active : "transparent"
                    hintLabel: spot.card.path || spot.card.label; tooltip: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: spot.card.label
                    Accessible.selected: spot.isOpen
                    onTapped: { Folder.tab = spot.index; tabs.window.readBack() }
                    onMiddle: tabs.close(spot.index)
                    onRightClick: (x, y) => tabs.window.revealMenu(body, x, y, [
                        { text: qsTr("New tab"), hotkey: "Ctrl+T", action: () => Folder.newTab() },
                        { text: qsTr("Reopen closed tab"), hotkey: "Ctrl+Shift+T", action: () => Folder.reopenTab() },
                        { text: qsTr("Close tab"), hotkey: "Ctrl+W", separated: true, action: () => tabs.close(spot.index) }], false)
                    HoverHandler { id: above }
                    Character { id: glyph; x: Tokens.space3; anchors.verticalCenter: parent.verticalCenter; name: spot.card.character; extent: 16; tint: spot.isOpen ? Tokens.text : Tokens.text2 }
                    TextLabel { anchors { left: glyph.right; leftMargin: Tokens.space2; right: cross.left; verticalCenter: parent.verticalCenter } elide: Text.ElideRight; styleName: spot.isOpen ? "emphasis" : "text"; color: spot.isOpen ? Tokens.text : Tokens.text2; text: spot.card.label }
                    IconButton { id: cross; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } width: 28; height: 28; corner: Tokens.radiusS; activeFocusOnTab: false; tooltip: false; character: "closeAction"; extent: 14; hintLabel: qsTr("Close tab"); visible: spot.isOpen || above.hovered; onTapped: tabs.close(spot.index) }
                }
                // Files wait above a tab until it opens
                DropArea {
                    id: dropArea
                    anchors.fill: parent
                    onDropped: u => { Folder.dropOnTab(u.urls, spot.index, u.supportedActions); u.accept(Qt.CopyAction) }
                    Timer { running: dropArea.containsDrag && !spot.isOpen; interval: 700; onTriggered: Folder.tab = spot.index }
                }
            }
        }
    }
    IconButton { id: addButton; x: row.x + row.width + 4; y: 7; character: "plus"; hintLabel: qsTr("New tab (Ctrl+T)"); onTapped: { Folder.newTab(); tabs.window.readBack() } }
    WindowControls { id: controls; anchors { right: parent.right; rightMargin: Tokens.space1 } }
}
