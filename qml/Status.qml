// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Bottom row when the side pane is closed: how much is here, or what to do with the selection
Item {
    id: status
    required property var window
    implicitHeight: 48
    readonly property int chosen: Folder.detail.count || 0
    Rectangle { width: parent.width; height: 1; color: Tokens.line }
    TextLabel { visible: status.chosen === 0; x: Tokens.space4; anchors.verticalCenter: parent.verticalCenter; styleName: "male"; font.features: ({ "tnum": 1 }); text: Folder.loading ? (Folder.searched_text ? qsTr("Searching…") : qsTr("Loading…")) : Folder.summary }
    Row {
        visible: status.chosen > 0
        anchors { left: parent.left; leftMargin: Tokens.space2; verticalCenter: parent.verticalCenter }
        TextLabel { visible: status.chosen > 1; anchors.verticalCenter: parent.verticalCenter; leftPadding: Tokens.space2; rightPadding: Tokens.space2; styleName: "emphasis"; text: qsTr("%n selected", "", status.chosen) }
        Repeater {
            model: status.window ? status.window.commands.length : 0
            TextButton {
                id: button
                required property int index
                readonly property var co: status.window.commands[index] || ({ text: "", character: "" })
                backdrop: "transparent"; character: status.width > 620 ? co.character : ""; text: co.text; onTapped: co.action(button)
            }
        }
    }
    IconButton { visible: status.chosen > 0; anchors { right: parent.right; rightMargin: Tokens.space2; verticalCenter: parent.verticalCenter } character: "closeAction"; extent: 16; hintLabel: qsTr("Clear selection"); onTapped: Folder.cancelSelection() }
}
