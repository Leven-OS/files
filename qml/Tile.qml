// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design

Item {
    id: tile
    required property int index
    required property string label
    required property string icon
    required property bool chosenCount
    required property bool mutedLook
    required property bool link
    required property string preview
    required property real progress
    property int side: 96
    property bool hoveredOne: false
    property bool cursor: false
    property bool goal: false
    Accessible.role: Accessible.ListItem
    Accessible.name: label
    Accessible.selected: chosenCount
    FontMetrics { id: measure; font: textLabel.font }
    Rectangle {
        anchors { fill: parent; margins: 2 }
        radius: Tokens.radiusM
        color: tile.chosenCount ? Tokens.chosenCount : tile.goal ? Tokens.is_active : tile.hoveredOne ? Tokens.hover : "transparent"
        border { width: tile.goal ? Tokens.focusWidth : tile.cursor ? 1 : 0; color: tile.goal ? Tokens.accent : Tokens.fieldMargin }
    }
    Finish { id: finish; anchors { fill: parent; margins: 2 } line: tile.index; progress: tile.progress }
    Character { z: 1; visible: finish.checked || tile.progress >= 0 && tile.hoveredOne; anchors { right: parent.right; top: parent.top; margins: 12 } name: finish.checked ? "checkmark" : "closeAction"; extent: 16; tint: finish.checked ? Tokens.accent : Tokens.text }
    Item {
        id: spot
        anchors.horizontalCenter: parent.horizontalCenter
        y: Tokens.space2 + 2; width: tile.side; height: tile.side
        opacity: tile.mutedLook ? 0.5 : 1
        Icon { visible: !picture.visible; anchors.centerIn: parent; sourceRef: tile.icon; extent: tile.side }
        Image {
            id: picture
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            // A small image is not enlarged
            width: Math.min(parent.width, implicitWidth); height: Math.min(parent.height, implicitHeight)
            source: tile.preview; asynchronous: true; fillMode: Image.PreserveAspectFit; verticalAlignment: Image.AlignBottom; mipmap: true
            visible: status === Image.Ready
        }
        Character { visible: tile.link; anchors { right: parent.right; bottom: parent.bottom } name: "toRight"; extent: 16; stroke: 3; tint: Tokens.text }
    }
    TextLabel {
        id: textLabel
        anchors { top: spot.bottom; topMargin: Tokens.space1 + 2; horizontalCenter: parent.horizontalCenter }
        width: parent.width - 2 * Tokens.space2
        horizontalAlignment: Text.AlignHCenter
        styleName: "male"; color: Tokens.text; opacity: tile.mutedLook ? 0.6 : 1
        text: measure.elidedText(tile.label, Qt.ElideMiddle, width * 1.75)
        wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
    }
}
