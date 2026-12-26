// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

StatusLine {
    id: status
    readonly property bool working: Work.shown
    text: working ? Work.progress : Work.messageText || Folder.summary
    toRight: working ? "" : Folder.loading ? (Folder.searched_text ? qsTr("Searching…") : qsTr("Loading…")) : Work.messageText && Work.messageUndoable ? qsTr("Ctrl+Z takes it back") : ""
    Rectangle {
        visible: status.working
        width: Work.ratio >= 0 ? parent.width * Work.ratio : parent.width; height: 2
        color: Tokens.accent; opacity: Work.ratio >= 0 ? 1 : 0.35
        Behavior on width { NumberAnimation { duration: Tokens.durationInstant } }
        Accessible.role: Accessible.ProgressBar
        Accessible.name: Work.progress
    }
    IconButton {
        visible: status.working
        anchors { right: parent.right; rightMargin: Tokens.space2; verticalCenter: parent.verticalCenter }
        width: 28; height: 28; corner: Tokens.radiusXs
        character: "closeAction"; extent: 14; hintLabel: qsTr("Cancel")
        onTapped: Work.cancel()
    }
}
