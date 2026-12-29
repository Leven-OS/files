// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Newest files on Home; a new one slides in from the left
Item {
    id: recents
    required property var window
    readonly property int side: Tokens.space3
    readonly property int fits: Math.max(2, Math.floor((width - 2 * side) / 168))
    readonly property bool any: list.count > 0
    height: any ? 236 : 0
    visible: any
    signal opened()
    ListModel { id: items }
    function align() {
        const now = Folder.recent.slice(0, fits), keys = now.map(o => o.path)
        for (let i = items.count - 1; i >= 0; --i) if (!keys.includes(items.get(i).path)) items.remove(i)
        now.forEach((o, i) => {
            let j = -1
            for (let k = i; k < items.count && j < 0; ++k) if (items.get(k).path === o.path) j = k
            if (j < 0) items.insert(i, o); else { if (j !== i) items.move(j, i, 1); items.set(i, o) }
        })
    }
    onFitsChanged: align()
    Component.onCompleted: align()
    Connections { target: Folder; function onRecentChanged() { recents.align() } }
    component Glide: NumberAnimation { duration: Tokens.reduceMotion ? 0 : Tokens.durationLarge; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve }
    TextLabel { x: recents.side + 4; y: Tokens.space2; styleName: "headline"; text: qsTr("Recent"); Accessible.role: Accessible.Heading }
    ListView {
        id: list
        x: recents.side; y: 42; width: parent.width - 2 * x; height: 152
        orientation: ListView.Horizontal; interactive: false; clip: true
        model: items
        readonly property real cell: width / recents.fits
        add: Transition { Glide { property: "x"; from: -list.cell } }
        displaced: Transition { Glide { property: "x" } }
        move: Transition { Glide { property: "x" } }
        remove: Transition { Glide { property: "opacity"; to: 0 } }
        delegate: Item {
            id: spot
            required property int index
            required property string label
            required property string icon
            required property string preview
            required property string changedText
            width: list.cell; height: list.height
            PushButton {
                id: body
                anchors { fill: parent; margins: 4 }
                chosen: Folder.peeked === spot.index; hintLabel: spot.label; tooltip: name.truncated
                Accessible.role: Accessible.ListItem
                Timer { id: second; interval: Application.styleHints.mouseDoubleClickInterval }
                onTapped: { if (second.running) Folder.openRecent(spot.index); else { second.restart(); Folder.peek(spot.index); recents.opened() } }
                Keys.onReturnPressed: Folder.openRecent(spot.index)
                onRightClick: (x, y) => {
                    Folder.peek(spot.index)
                    recents.window.revealMenu(body, x, y, [
                        { text: qsTr("Open"), hotkey: "Enter", action: () => Folder.openRecent(spot.index) },
                        { text: qsTr("Show in its folder"), action: () => Folder.showRecent(spot.index) },
                        { text: qsTr("Share"), separated: true, action: () => Qt.callLater(() => recents.window.shareMenu(body)) },
                        { text: qsTr("Copy"), hotkey: "Ctrl+C", action: () => Folder.copy(false) },
                        { text: qsTr("Move to trash"), hotkey: "Delete", separated: true, action: () => Folder.toTrash() }], false)
                }
                Rectangle {
                    x: 6; y: 6; width: parent.width - 12; height: 88; radius: Tokens.radiusM; color: Tokens.lowered; clip: true
                    Image { id: picture; anchors { fill: parent; margins: 2 } source: spot.preview; asynchronous: true; fillMode: Image.PreserveAspectCrop; mipmap: true; clip: true; visible: status === Image.Ready }
                    Icon { visible: !picture.visible; anchors.centerIn: parent; sourceRef: spot.icon; extent: 52 }
                }
                TextLabel { id: name; x: 8; y: 99; width: parent.width - 16; elide: Text.ElideMiddle; styleName: "emphasis"; text: spot.label }
                TextLabel { x: 8; y: 119; width: parent.width - 16; styleName: "quiet"; color: body.chosen ? Tokens.text : Tokens.text3; text: spot.changedText }
            }
        }
    }
    TextLabel { x: recents.side + 4; y: 204; styleName: "headline"; text: qsTr("Folders"); Accessible.role: Accessible.Heading }
}
