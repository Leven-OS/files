// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design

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
    property var layoutPlan
    property bool hoveredOne: false
    property bool cursor: false
    property bool goal: false
    // Where file dragging ends; right of the name starts a selection rectangle
    readonly property real dragWidth: textLabel.x + textLabel.contentWidth + Tokens.space2
    height: Tokens.sizeFileRow
    Accessible.role: Accessible.ListItem
    Accessible.name: label
    Accessible.description: [changedText, sizeText].filter(t => t).join(", ")
    Accessible.selected: chosenCount
    Rectangle {
        anchors.fill: parent
        color: line.chosenCount ? Tokens.chosenCount : line.goal ? Tokens.is_active : line.hoveredOne ? Tokens.hover : "transparent"
        border { width: line.goal ? Tokens.focusWidth : line.cursor ? 1 : 0; color: line.goal ? Tokens.accent : Tokens.fieldMargin }
    }
    Icon { x: Tokens.space4; anchors.verticalCenter: parent.verticalCenter; sourceRef: line.icon; extent: Tokens.iconRow; opacity: line.mutedLook ? 0.5 : 1; visible: !picture.visible }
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
        x: line.layoutPlan.titleX; width: line.layoutPlan.titleWidth; anchors.verticalCenter: parent.verticalCenter
        text: line.label; elide: Text.ElideMiddle; opacity: line.mutedLook ? 0.6 : 1
    }
    TextLabel { visible: line.layoutPlan.whereWidth > 0; x: line.layoutPlan.whereX; width: line.layoutPlan.whereWidth; anchors.verticalCenter: parent.verticalCenter; styleName: "male"; text: line.kde; elide: Text.ElideMiddle }
    TextLabel { x: line.layoutPlan.changedX; width: line.layoutPlan.changedWidth; anchors.verticalCenter: parent.verticalCenter; styleName: "male"; text: line.changedText; elide: Text.ElideRight; font.features: ({ "tnum": 1 }) }
    TextLabel { x: line.layoutPlan.sizeX; width: line.layoutPlan.sizeWidth; anchors.verticalCenter: parent.verticalCenter; horizontalAlignment: Text.AlignRight; styleName: "male"; text: line.sizeText; font.features: ({ "tnum": 1 }) }
}
