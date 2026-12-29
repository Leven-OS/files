// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Item {
    id: sidebar
    property bool pres: false
    signal done()
    signal pinnedMenu(Item element, real x, real y, int spot)
    width: Tokens.sizeSidebarWidth
    Rectangle { visible: sidebar.pres; anchors.fill: parent; color: Tokens.sidebar }
    MouseArea { anchors.fill: parent; visible: sidebar.pres }
    // Free space below the entries takes folders to pin
    DropArea {
        id: pinArea
        anchors.fill: parent
        onEntered: u => u.accepted = Spots.canPin(u.urls)
        onDropped: u => { Spots.pin(u.urls); u.accept(Qt.CopyAction) }
    }
    Rectangle { visible: pinArea.containsDrag; anchors { fill: parent; margins: 2 } radius: Tokens.radiusM; color: "transparent"; border { width: Tokens.focusWidth; color: Tokens.accent } }
    Flickable {
        anchors.fill: parent
        contentHeight: column.height + 2 * Tokens.space2
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Column {
            id: column
            x: Tokens.space2; y: Tokens.space1; width: parent.width - 2 * x; spacing: 2
            Repeater {
                model: Spots.spots.length
                delegate: Column {
                    id: spot
                    required property int index
                    readonly property var place: Spots.spots[index] || ({ label: "", character: "folder" })
                    width: column.width
                    Item { visible: !!spot.place.separated; width: parent.width; height: Tokens.space4 }
                    TextLabel { visible: !!spot.place.heading; x: Tokens.space3; width: parent.width - 2 * x; height: 36; verticalAlignment: Text.AlignBottom; bottomPadding: 6; styleName: "quiet"; text: spot.place.heading ?? ""; elide: Text.ElideRight }
                    PushButton {
                        id: entry
                        width: parent.width; height: meter.visible ? 58 : 38
                        quiet: true; chosen: Folder.spot === spot.index
                        backdrop: dropArea.containsDrag ? Tokens.is_active : "transparent"
                        hintLabel: spot.place.label
                        Accessible.role: Accessible.PageTab
                        Accessible.selected: chosen
                        onTapped: { Folder.goToLocation(spot.index); sidebar.done() }
                        onMiddle: Folder.newTabAt(spot.index)
                        Character { x: Tokens.space3; y: 10; name: spot.place.character; extent: 18; tint: entry.chosen ? Tokens.text : Tokens.text2 }
                        TextLabel { x: 42; y: 0; height: 38; width: parent.width - x - (eject.visible ? 38 : Tokens.space2); verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight; styleName: entry.chosen ? "emphasis" : "text"; color: entry.chosen ? Tokens.text : Tokens.text2; text: spot.place.label }
                        IconButton { id: eject; visible: !!spot.place.disk; enabled: !spot.place.working; anchors { right: parent.right; rightMargin: 3 } y: 3; width: 32; height: 32; extent: 16; character: "eject"; hintLabel: qsTr("Eject %1").arg(spot.place.label); onTapped: Spots.eject(spot.index) }
                        Item {
                            id: meter
                            visible: spot.place.used !== undefined
                            x: 42; y: 35; width: parent.width - x - Tokens.space3
                            Rectangle { width: parent.width; height: 4; radius: 2; color: Tokens.lowered; Rectangle { width: parent.width * (spot.place.used || 0); height: 4; radius: 2; color: spot.place.used > 0.92 ? Tokens.warning : Tokens.text2 } }
                            TextLabel { y: 5; styleName: "quiet"; font.pixelSize: Tokens.fontSmall - 1; font.features: ({ "tnum": 1 }); text: qsTr("%1 free").arg(spot.place.vacant || "") }
                        }
                        TapHandler { enabled: !!spot.place.pinned; acceptedButtons: Qt.RightButton; gesturePolicy: TapHandler.WithinBounds; onTapped: p => sidebar.pinnedMenu(entry, p.position.x, p.position.y, spot.index) }
                        DropArea { id: dropArea; anchors.fill: parent; onDropped: u => { Folder.dropOnLocation(u.urls, spot.index, u.supportedActions); u.accept(Qt.CopyAction) } }
                    }
                }
            }
            TextLabel { visible: pinArea.containsDrag; width: parent.width; height: Tokens.sizeSidebarEntry; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: Tokens.accent; text: qsTr("Drop here to pin"); elide: Text.ElideRight }
        }
    }
}
