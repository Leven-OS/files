// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Item {
    id: toolRow
    required property var window
    signal openSidebar()
    signal following(Item element)
    signal done()
    height: 56
    readonly property bool wide: width >= 900
    readonly property bool isSearching: field.text !== "" || small_search.opened
    function search() { if (Folder.inTrash) return; if (wide) { field.takeFocus(); field.input.selectAll() } else small_search.open_up() }
    function typePath() { path.writeOut() }
    function end() { field.text = ""; small_search.closeUp(); Folder.searched_text = ""; done() }
    onWideChanged: if (isSearching) end()
    Connections { target: Folder; function onSearchChanged() { if (Folder.searched_text === "" && field.text.trim() !== "") field.text = ""; if (Folder.searched_text === "" && small_search.text.trim() !== "") small_search.closeUp() } }

    Row {
        id: toLeft
        anchors { left: parent.left; leftMargin: Tokens.space2; verticalCenter: parent.verticalCenter }
        spacing: 2
        IconButton { visible: toolRow.window.narrow; character: "sidebar"; hintLabel: qsTr("Places"); onTapped: toolRow.openSidebar() }
        IconButton { character: "toLeft"; hintLabel: qsTr("Back"); enabled: Folder.canUndo; onTapped: Folder.back() }
        IconButton { character: "toRight"; hintLabel: qsTr("Forward"); enabled: Folder.canGoForward; onTapped: Folder.forward() }
    }
    PathBar {
        id: path
        anchors { left: toLeft.right; right: toRight.left; leftMargin: Tokens.space2; rightMargin: Tokens.space3; verticalCenter: parent.verticalCenter }
        opacity: 1 - small_search.progress * 0.7
        onDone: toolRow.done()
    }
    Row {
        id: toRight
        anchors { right: parent.right; rightMargin: Tokens.space3; verticalCenter: parent.verticalCenter }
        spacing: Tokens.space1
        TextButton { visible: Folder.inTrash; enabled: Folder.count > 0; text: qsTr("Empty trash…"); onTapped: toolRow.window.empty_out() }
        TextButton { visible: Folder.inArchive; main: true; text: qsTr("Extract all"); onTapped: Folder.extractAll() }
        IconButton { visible: Folder.write && Folder.searched_text === "" && !Folder.home; opacity: 1 - small_search.progress; character: "newFolder"; hintLabel: qsTr("New folder (Ctrl+Shift+N)"); onTapped: Folder.newFolder() }
        Switching {
            visible: !Folder.home || toolRow.window.picks; opacity: 1 - small_search.progress; enabled: !small_search.opened
            options: [["list", qsTr("List"), "list"], ["grid", qsTr("Grid"), "grid"]]; value: Folder.grid ? "grid" : "list"
            onChosenCount: h => { Folder.grid = h === "grid"; toolRow.done() }
        }
        GrowingSearch {
            id: small_search
            visible: !toolRow.wide && !Folder.inTrash; hint: qsTr("Search here and below"); breadth: 240
            onTextChanged: if (visible) Folder.searched_text = text
        }
        IconButton { id: moreButton; character: "following"; hintLabel: qsTr("More"); onTapped: toolRow.following(moreButton) }
        IconButton { visible: !toolRow.window.picks; chosen: toolRow.window.paneOpen; character: "paneRight"; hintLabel: qsTr("Preview and details (Alt+P)"); onTapped: toolRow.window.togglePane() }
        Item { visible: field.visible; width: Tokens.space1; height: 1 }
        Field {
            id: field
            visible: toolRow.wide && !Folder.inTrash
            width: 224; character: "searchField"; hint: qsTr("Search"); readerLabel: qsTr("Search here and below")
            input.anchors.rightMargin: text ? 36 : Tokens.space2
            onTextChanged: if (visible) Folder.searched_text = text
            onConfirmed: toolRow.done()
            onCancelled: toolRow.end()
            IconButton { visible: field.text !== ""; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } width: 28; height: 28; corner: Tokens.radiusS; character: "closeAction"; extent: 14; hintLabel: qsTr("Close search"); onTapped: toolRow.end() }
        }
    }
}
