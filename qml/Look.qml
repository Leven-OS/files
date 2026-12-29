// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Large preview over the files, opened with the space bar
Rectangle {
    id: look
    required property var window
    readonly property var d: Folder.detail
    readonly property var c: Folder.contents
    visible: opacity > 0; opacity: 0; enabled: opacity === 1
    color: Tokens.backdrop; z: 15
    Behavior on opacity { NumberAnimation { duration: Tokens.reduceMotion ? 0 : Tokens.durationSmall } }
    property int page: 0
    onDChanged: { page = 0; if (opacity > 0 && d.count !== 1) closeUp() }
    function open_up() { if (d.count !== 1) return; opacity = 1; forceActiveFocus() }
    function closeUp() { opacity = 0; window.readBack() }
    function step(o) { if (Folder.peeked >= 0) return; let i = Folder.cursor + o; while (Folder.isFolder(i) || Folder.busy(i)) i += o; if (i >= 0 && i < Folder.count) Folder.shiftCursor(i, false, false) }
    Keys.onPressed: u => {
        u.accepted = true
        if (u.key === Qt.Key_Space || u.key === Qt.Key_Escape) closeUp()
        else if (u.key === Qt.Key_Left || u.key === Qt.Key_Up) step(-1)
        else if (u.key === Qt.Key_Right || u.key === Qt.Key_Down) step(1)
        else if (u.key === Qt.Key_PageUp) page = Math.max(0, page - 1)
        else if (u.key === Qt.Key_PageDown) page = Math.min((c.pages || 1) - 1, page + 1)
        else if (u.key === Qt.Key_Return || u.key === Qt.Key_Enter) { closeUp(); Folder.openSelection() }
        else u.accepted = false
    }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; hoverEnabled: true; onClicked: look.closeUp(); onWheel: u => { if (look.c.pages) look.page = Math.max(0, Math.min(look.c.pages - 1, look.page - Math.sign(u.angleDelta.y))) } }
    Item {
        id: area
        anchors { fill: parent; margins: Tokens.space5; leftMargin: 64; rightMargin: 64; bottomMargin: 76 }
        Image {
            id: picture
            anchors.fill: parent; fillMode: Image.PreserveAspectFit; asynchronous: true; retainWhileLoading: true; autoTransform: true; mipmap: true
            sourceSize: look.d.preview ? Qt.size(1920, 1920) : undefined
            source: !look.visible ? "" : look.c.pages ? look.c.page + look.page : look.d.preview ? look.d.address : ""
            visible: source != "" && status !== Image.Error
            scale: look.opacity === 1 || Tokens.reduceMotion ? 1 : 0.92
            Behavior on scale { NumberAnimation { duration: Tokens.durationLarge; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve } }
        }
        TextLabel { visible: look.c.text !== undefined; anchors.fill: parent; wrapMode: Text.Wrap; clip: true; text: look.c.text || "" }
        Icon { visible: !picture.visible && look.c.text === undefined; anchors.centerIn: parent; sourceRef: look.d.icon || ""; extent: 160 }
    }
    IconButton { anchors { left: parent.left; leftMargin: Tokens.space3; verticalCenter: parent.verticalCenter } visible: Folder.peeked < 0; character: "toLeft"; hintLabel: qsTr("Previous"); onTapped: look.step(-1) }
    IconButton { anchors { right: parent.right; rightMargin: Tokens.space3; verticalCenter: parent.verticalCenter } visible: Folder.peeked < 0; character: "toRight"; hintLabel: qsTr("Next"); onTapped: look.step(1) }
    Row {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: Tokens.space4 } spacing: Tokens.space3
        Column { anchors.verticalCenter: parent.verticalCenter; TextLabel { width: Math.min(implicitWidth, look.width - 260); elide: Text.ElideMiddle; styleName: "emphasis"; text: look.d.label || "" } TextLabel { styleName: "quiet"; text: [look.d.kind, look.d.sizeText, look.c.pages > 1 ? qsTr("page %1 of %2").arg(look.page + 1).arg(look.c.pages) : ""].filter(t => t).join(", ") } }
        TextButton { main: true; text: qsTr("Open"); onTapped: { look.closeUp(); Folder.openSelection() } }
        IconButton { character: "closeAction"; hintLabel: qsTr("Close"); onTapped: look.closeUp() }
    }
}
