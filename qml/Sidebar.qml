// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Item {
    id: sidebar
    property bool pres: false
    signal done()
    readonly property var icons: ({ home: "user-home", area: "user-desktop", doc: "folder-documents", downloads: "folder-download", music: "folder-music", picture: "folder-pictures", video: "folder-videos", trash: "user-trash", disk: "drive-harddisk", flashDrive: "drive-removable-media-usb" })
    width: Tokens.sizeSidebarWidth
    Rectangle { visible: sidebar.pres; anchors.fill: parent; color: Tokens.sidebar }
    MouseArea { anchors.fill: parent; visible: sidebar.pres }
    Flickable {
        anchors.fill: parent
        contentHeight: column.height + 2 * Tokens.space2
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Column {
            id: column
            y: Tokens.space1; width: parent.width
            Repeater {
                model: Spots.spots
                delegate: Column {
                    id: spot
                    required property var modelData
                    required property int index
                    readonly property bool here: Folder.spot === index
                    width: column.width
                    Item { visible: spot.modelData.separated; width: parent.width; height: 13 }
                    SidebarEntry {
                        toRight: spot.modelData.disk ? 36 : 0
                        chosen: spot.here
                        backdrop: dropArea.containsDrag ? Tokens.is_active : "transparent"
                        icon: sidebar.icons[spot.modelData.character] ?? ""; character: spot.modelData.character; text: spot.modelData.label
                        onTapped: { Folder.goToLocation(spot.index); sidebar.done() }
                        IconButton { visible: !!spot.modelData.disk; enabled: !spot.modelData.working; opacity: enabled ? 1 : 0.45; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } width: 32; height: 32; extent: 16; character: "eject"; hintLabel: qsTr("Eject %1").arg(spot.modelData.label); onTapped: Spots.eject(spot.index) }
                        DropArea { id: dropArea; anchors.fill: parent; onDropped: u => { Folder.dropOnLocation(u.urls, spot.index, u.supportedActions); u.accept(Qt.CopyAction) } }
                    }
                }
            }
        }
    }
}
