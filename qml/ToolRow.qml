// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

ToolbarRow {
    id: toolRow
    required property var window
    signal openSidebar()
    signal following(Item element)
    signal done()
    property bool isSearching: false
    function search() { if (!Folder.inTrash) { isSearching = true; pole.takeFocus(); pole.input.selectAll() } }
    function typePath() { path.writeOut() }
    function end() { isSearching = false; pole.text = ""; Folder.searched_text = ""; done() }
    Connections { target: Folder; function onPathChanged() { if (toolRow.isSearching && Folder.searched_text === "") { toolRow.isSearching = false; pole.text = "" } } }

    Row {
        id: toLeft
        anchors.verticalCenter: parent.verticalCenter
        spacing: 2
        IconButton { visible: toolRow.window.narrow; character: "sidebar"; hintLabel: qsTr("Places"); onTapped: toolRow.openSidebar() }
        IconButton { character: "toLeft"; hintLabel: qsTr("Back"); enabled: Folder.canUndo; onTapped: Folder.back() }
        IconButton { character: "toRight"; hintLabel: qsTr("Forward"); enabled: Folder.canGoForward; onTapped: Folder.forward() }
        IconButton { visible: !toolRow.window.narrow; character: "up"; hintLabel: qsTr("Up"); enabled: Folder.canGoUp; onTapped: Folder.up() }
    }
    PathBar {
        id: path
        anchors { left: toLeft.right; right: toRight.left; leftMargin: Tokens.space2; rightMargin: Tokens.space2; verticalCenter: parent.verticalCenter }
        onDone: toolRow.done()
    }
    Row {
        id: toRight
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        spacing: 2
        PushButton {
            visible: Folder.inTrash
            width: trashLabel.width + 2 * Tokens.space3; height: Tokens.sizeControl
            enabled: Folder.count > 0; opacity: enabled ? 1 : 0.4
            hintLabel: qsTr("Empty trash…")
            onTapped: toolRow.window.empty_out()
            TextLabel { id: trashLabel; anchors.centerIn: parent; text: qsTr("Empty trash…") }
        }
        TextButton { visible: Folder.inArchive; main: true; text: qsTr("Extract all"); onTapped: Folder.extractAll() }
        IconButton { visible: !toolRow.isSearching && !Folder.inTrash; character: "searchField"; hintLabel: qsTr("Search"); onTapped: toolRow.search() }
        Field {
            id: pole
            visible: toolRow.isSearching
            width: toolRow.window.narrow ? 180 : 240
            character: "searchField"; hint: qsTr("Search here and below")
            onTextChanged: Folder.searched_text = text
            onConfirmed: toolRow.done()
            onCancelled: toolRow.end()
            IconButton { anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } width: 28; height: 28; corner: Tokens.radiusXs; character: "closeAction"; extent: 14; hintLabel: qsTr("Close search"); onTapped: toolRow.end() }
        }
        IconButton { character: "grid"; hintLabel: qsTr("Grid"); chosen: Folder.grid; onTapped: { Folder.grid = true; toolRow.done() } }
        IconButton { character: "list"; hintLabel: qsTr("List"); chosen: !Folder.grid; onTapped: { Folder.grid = false; toolRow.done() } }
        IconButton { id: moreButton; character: "following"; hintLabel: qsTr("More"); onTapped: toolRow.following(moreButton) }
    }
}
