// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Item {
    id: line
    required property int index
    required property string label
    required property string icon
    required property bool isFolder
    required property string changedText
    required property string sizeText
    required property bool chosenCount
    required property bool mutedLook
    required property bool link
    required property string preview
    required property string kde
    required property real progress
    property var layoutPlan
    property bool hoveredOne: false
    property bool cursor: false
    property bool goal: false
    readonly property bool busy: progress >= 0
    readonly property int dot: isFolder ? -1 : label.lastIndexOf(".")
    readonly property string end: dot > 0 && label.length - dot < 9 ? label.slice(dot) : ""
    // Where file dragging ends; right of the name starts a selection rectangle
    readonly property real dragWidth: textLabel.x + textLabel.contentWidth + ending.width + Tokens.space2
    height: Tokens.sizeFileRow
    Accessible.role: Accessible.ListItem
    Accessible.name: label
    Accessible.description: [changedText, sizeText].filter(t => t).join(", ")
    Accessible.selected: chosenCount
    Rectangle {
        id: plate
        anchors { fill: parent; leftMargin: Tokens.space1; rightMargin: Tokens.space2 }
        radius: Tokens.radiusM
        color: line.chosenCount ? Tokens.chosenCount : line.goal ? Tokens.is_active : line.hoveredOne && !line.busy ? Tokens.hover : "transparent"
        border { width: line.goal ? Tokens.focusWidth : line.cursor ? 1 : 0; color: line.goal ? Tokens.accent : Tokens.fieldMargin }
    }
    Finish { id: finish; anchors.fill: plate; line: line.index; progress: line.progress }
    Icon { x: Tokens.space4; anchors.verticalCenter: parent.verticalCenter; sourceRef: line.icon; extent: Tokens.iconRow; opacity: line.mutedLook ? 0.5 : 1; visible: !picture.visible; Behavior on opacity { NumberAnimation { duration: Tokens.durationMedium } } }
    Image {
        id: picture
        x: Tokens.space4; anchors.verticalCenter: parent.verticalCenter
        width: Tokens.iconRow; height: Tokens.iconRow
        source: line.preview; asynchronous: true; fillMode: Image.PreserveAspectFit; mipmap: true
        visible: status === Image.Ready; opacity: line.mutedLook ? 0.5 : 1
    }
    Character { visible: line.link; x: Tokens.space4 + 16; y: 22; name: "toRight"; extent: 12; stroke: 3; tint: Tokens.text }
    TextLabel {
        id: textLabel
        x: line.layoutPlan.titleX; width: Math.min(implicitWidth, line.layoutPlan.titleWidth - ending.width); anchors.verticalCenter: parent.verticalCenter
        text: line.end ? line.label.slice(0, line.dot) : line.label; elide: Text.ElideMiddle; styleName: "emphasis"; opacity: line.mutedLook ? 0.6 : 1
    }
    TextLabel { id: ending; anchors { left: textLabel.right; verticalCenter: parent.verticalCenter } text: line.end; color: line.chosenCount ? Tokens.text : Tokens.text3; opacity: textLabel.opacity }
    component Detail: TextLabel { anchors.verticalCenter: parent.verticalCenter; styleName: "male"; font.features: ({ "tnum": 1 }) }
    Detail { visible: line.layoutPlan.whereWidth > 0; x: line.layoutPlan.whereX; width: line.layoutPlan.whereWidth; text: line.kde; elide: Text.ElideMiddle }
    Detail { x: line.layoutPlan.changedX; width: line.layoutPlan.changedWidth; text: line.changedText; elide: Text.ElideRight }
    Detail { id: extent; visible: !finish.checked && !stop.visible; x: line.layoutPlan.sizeX; width: line.layoutPlan.sizeWidth; horizontalAlignment: Text.AlignRight; text: line.sizeText; color: line.chosenCount ? Tokens.text : line.busy ? Tokens.text2 : Tokens.text3 }
    Character { id: stop; visible: line.busy && line.hoveredOne; anchors.verticalCenter: parent.verticalCenter; x: line.layoutPlan.sizeX + line.layoutPlan.sizeWidth - width; name: "closeAction"; extent: 16 }
    Character { visible: finish.checked; anchors.verticalCenter: parent.verticalCenter; x: stop.x; name: "checkmark"; extent: 18; tint: Tokens.accent }
}
