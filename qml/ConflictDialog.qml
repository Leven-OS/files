// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Dialog {
    id: dialog
    readonly property var s: held
    // The last question stays visible while closing
    property var held: ({})
    property bool allItems: false
    headline: s.folder ? qsTr("The folder “%1” is already here").arg(s.label) : qsTr("“%1” is already here").arg(s.label || "")
    text: s.folder ? qsTr("Merging puts the contents of both together. If the same file is in both, you will be asked again.")
        : !s.canReplace ? qsTr("One is a file and the other a folder, so it can't be replaced.")
        : s.toTrash ? qsTr("When replaced, the old file goes to the trash.") : qsTr("When replaced, the old file is gone for good, this disk has no trash.")
    focusedIndex: 2
    buttonList: {
        const v = [{ text: qsTr("Cancel"), action: () => Work.cancelConflict() }, { text: qsTr("Skip"), action: () => Work.respond(0, allItems) }]
        const both = { text: qsTr("Keep both"), main: !s.folder, action: () => Work.respond(1, allItems) }
        const replace = { text: s.folder ? qsTr("Merge") : qsTr("Replace"), main: s.folder === true, action: () => Work.respond(2, allItems) }
        return s.folder ? v.concat([replace]) : v.concat(s.canReplace ? [both, replace] : [both])
    }
    onCancelled: Work.cancelConflict()
    Connections {
        target: Work
        function onConflictChanged() {
            if (Work.conflict.label === undefined) { if (dialog.visible) dialog.closeUp(); return }
            dialog.held = Work.conflict
            dialog.allItems = false
            dialog.reveal()
        }
    }
    component Detail: Item {
        id: detail
        property string co
        property string dayDate
        property string extent
        property bool newer
        width: parent.width; height: 24
        TextLabel { anchors.verticalCenter: parent.verticalCenter; text: detail.co }
        TextLabel { x: 110; anchors.verticalCenter: parent.verticalCenter; styleName: detail.newer ? "emphasis" : "text"; text: detail.dayDate; font.features: ({ "tnum": 1 }) }
        TextLabel { anchors { right: parent.right; verticalCenter: parent.verticalCenter } text: detail.extent; color: Tokens.text2; font.features: ({ "tnum": 1 }) }
    }
    Column {
        visible: dialog.s.canReplace === true && !dialog.s.folder
        width: parent.width; topPadding: Tokens.space1
        Detail { co: qsTr("Here now"); dayDate: dialog.s.oldDate || ""; extent: dialog.s.oldSize || ""; newer: dialog.s.newer === -1 }
        Detail { co: qsTr("Incoming"); dayDate: dialog.s.newDate || ""; extent: dialog.s.newSize || ""; newer: dialog.s.newer === 1 }
    }
    Item {
        width: parent.width; height: Tokens.sizeControl
        TextLabel { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Do this for all the others too") }
        Switcher { is_on: dialog.allItems; hintLabel: qsTr("Do this for all the others too"); onToggled: yes => dialog.allItems = yes; anchors { right: parent.right; verticalCenter: parent.verticalCenter } }
    }
}
