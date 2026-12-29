// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Folder on Home: icon, name and how much is inside
Item {
    id: card
    required property int index
    required property string label
    required property string icon
    required property bool isFolder
    required property string sizeText
    required property bool chosenCount
    required property bool mutedLook
    required property string preview
    required property real progress
    property int side
    property bool hoveredOne: false
    property bool cursor: false
    property bool goal: false
    Accessible.role: Accessible.ListItem
    Accessible.name: label
    Accessible.description: sizeText
    Accessible.selected: chosenCount
    Rectangle {
        id: plate
        anchors { fill: parent; margins: 4 }
        radius: Tokens.radiusM
        color: card.chosenCount ? Tokens.chosenCount : card.goal ? Tokens.is_active : Tokens.card
        border { width: card.goal ? Tokens.focusWidth : card.cursor ? 1 : 0; color: card.goal ? Tokens.accent : Tokens.fieldMargin }
        Rectangle { anchors.fill: parent; radius: parent.radius; color: Tokens.hover; visible: card.hoveredOne && !card.chosenCount && card.progress < 0 }
    }
    Finish { id: finish; anchors.fill: plate; line: card.index; progress: card.progress }
    Icon { id: picture; x: 16; anchors.verticalCenter: parent.verticalCenter; sourceRef: card.icon; extent: 36; opacity: card.mutedLook ? 0.5 : 1 }
    Column {
        anchors { left: picture.right; leftMargin: Tokens.space3; right: parent.right; rightMargin: 40; verticalCenter: parent.verticalCenter }
        TextLabel { width: parent.width; elide: Text.ElideMiddle; styleName: "emphasis"; opacity: card.mutedLook ? 0.6 : 1; text: card.label }
        TextLabel { width: parent.width; elide: Text.ElideRight; styleName: "quiet"; color: card.chosenCount ? Tokens.text : Tokens.text3; font.features: ({ "tnum": 1 }); text: card.sizeText }
    }
    Character { visible: finish.checked || card.progress >= 0 && card.hoveredOne; anchors { right: parent.right; rightMargin: 18; verticalCenter: parent.verticalCenter } name: finish.checked ? "checkmark" : "closeAction"; extent: 16; tint: finish.checked ? Tokens.accent : Tokens.text }
}
