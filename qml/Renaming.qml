// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Item {
    id: editor
    readonly property int line: Folder.editedRow
    onLineChanged: if (line < 0 && pole.input.activeFocus) done()
    signal done()
    visible: line >= 0
    // Enter must not reach the list, it would open the file
    Keys.onPressed: u => u.accepted = true
    height: 32
    function begin(i) {
        Folder.beginEditing(i)
        const j = Folder.name(i)
        pole.text = j
        pole.takeFocus()
        // The suffix stays unselected
        const t = Folder.isFolder(i) ? -1 : j.lastIndexOf(".")
        if (t > 0) pole.input.select(0, t); else pole.input.selectAll()
    }
    function confirm() { if (line < 0 || faultLabel.text) return; Folder.endEditing(pole.text); done() }
    function cancel() { if (line < 0) return; Folder.endEditing(""); done() }
    Rectangle { anchors.fill: parent; radius: Tokens.radiusM; color: Tokens.raised }
    Field {
        id: pole
        anchors.fill: parent
        error: faultLabel.text !== ""
        onConfirmed: editor.confirm()
        onCancelled: editor.cancel()
        Connections { target: pole.input; function onActiveFocusChanged() { if (!pole.input.activeFocus) { if (faultLabel.text) editor.cancel(); else editor.confirm() } } }
    }
    Rectangle {
        visible: faultLabel.text !== ""
        y: parent.height + Tokens.space1
        width: faultLabel.width + 2 * Tokens.space3; height: faultLabel.height + 2 * Tokens.space2
        radius: Tokens.radiusM; color: Tokens.raised
        TextLabel { id: faultLabel; anchors.centerIn: parent; color: Tokens.error; text: editor.line >= 0 ? Folder.titleProblem(pole.text) : "" }
    }
}
