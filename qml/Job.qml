// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Running work above the files
Rectangle {
    id: job
    // An archive being written here shows its progress in its own row
    visible: Work.shown && !(Work.packing && Folder.packingHere)
    width: Math.min(420, parent.width - 2 * Tokens.space4); height: 56; z: 20
    radius: Tokens.radiusL; color: Tokens.raised
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }
    TextLabel { x: Tokens.space4; y: 10; width: parent.width - x - 48; elide: Text.ElideMiddle; styleName: "male"; color: Tokens.text; font.features: ({ "tnum": 1 }); text: Work.progress }
    Rectangle {
        x: Tokens.space4; y: 38; width: parent.width - x - 48; height: 4; radius: 2; color: Tokens.lowered
        Rectangle { width: Work.ratio >= 0 ? parent.width * Work.ratio : parent.width; height: 4; radius: 2; color: Tokens.accent; opacity: Work.ratio >= 0 ? 1 : 0.35; Behavior on width { NumberAnimation { duration: Tokens.durationInstant } } }
        Accessible.role: Accessible.ProgressBar
        Accessible.name: Work.progress
    }
    IconButton { anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter } character: "closeAction"; extent: 16; hintLabel: qsTr("Cancel"); onTapped: Work.cancel() }
}
