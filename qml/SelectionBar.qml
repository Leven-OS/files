// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Rectangle {
    id: bar
    required property var window
    property string error
    signal done()
    readonly property bool allowed: !Folder.inTrash && !Folder.inArchive && (Selection.saveOption ? name.text.trim() !== "" : Selection.folders ? Selection.more || Folder.howManyChosen < 2 : Folder.howManyChosen > 0 && (Selection.more || Folder.howManyChosen === 1))
    implicitHeight: column.height + 2 * Tokens.space3
    color: Tokens.bar
    function takeFocus() { name.takeFocus() }
    function confirm() { error = allowed ? Selection.confirm(name.text) : "" }
    Component.onCompleted: if (Selection.saveOption) {
        name.text = Selection.name
        name.takeFocus()
        // The name is replaced, the suffix stays
        const t = name.text.lastIndexOf(".")
        name.input.select(0, t > 0 ? t : name.text.length)
    }
    Connections {
        target: Folder
        function onSelectionChanged() { bar.error = ""; if (Selection.saveOption && Folder.howManyChosen === 1 && !Folder.isFolder(Folder.cursor)) name.text = Folder.name(Folder.cursor) }
        function onPathChanged() { bar.error = "" }
        function onPicked() { bar.confirm() }
    }
    Column {
        id: column
        x: Tokens.space4; y: Tokens.space3; width: parent.width - 2 * x; spacing: Tokens.space2
        Field { id: name; visible: Selection.saveOption; width: parent.width; hint: qsTr("File name"); error: bar.error !== ""; onTextChanged: bar.error = ""; onConfirmed: bar.confirm(); onCancelled: bar.window.close() }
        TextLabel { visible: text !== ""; width: parent.width; wrapMode: Text.WordWrap; styleName: "male"; color: Tokens.error; text: bar.error; Accessible.role: Accessible.AlertMessage; Accessible.name: text }
        Item {
            width: parent.width; height: Tokens.sizeControl
            PushButton {
                id: kind
                visible: Selection.filters.length > 0 && !Selection.folders
                enabled: Selection.filters.length > 1
                height: parent.height; width: Math.min(label.implicitWidth + 2 * Tokens.space3 + (enabled ? 24 : 0), buttonList.x - Tokens.space4)
                hintLabel: qsTr("Kind of files: %1").arg(label.text)
                onTapped: bar.window.revealMenu(kind, 0, 0, Selection.filters.map((t, i) => ({ text: t, isChecked: Selection.filterMode === i, action: () => Selection.filterMode = i })), false)
                TextLabel { id: label; x: Tokens.space3; width: parent.width - 2 * x - (kind.enabled ? 24 : 0); anchors.verticalCenter: parent.verticalCenter; elide: Text.ElideRight; color: Tokens.text2; text: Selection.filters[Selection.filterMode] ?? "" }
                Character { visible: kind.enabled; anchors { right: parent.right; rightMargin: Tokens.space3; verticalCenter: parent.verticalCenter } name: "down"; extent: 14; tint: Tokens.text2 }
            }
            Row {
                id: buttonList
                anchors.right: parent.right; spacing: Tokens.space2
                TextButton { text: qsTr("Cancel"); onTapped: bar.window.close() }
                TextButton { text: Selection.button; main: true; enabled: bar.allowed; onTapped: bar.confirm() }
            }
        }
    }
}
