// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Three newest images of the folder above the list, behaving like their rows
Item {
    id: pas
    required property var contents
    readonly property var pictures: Folder.pictures
    readonly property bool isPossible: !Folder.grid && pictures.length === 3 && contents.width >= 560 && contents.height >= 460
    readonly property int space: 2
    readonly property real piece: (width - 2 * space) / 3.6
    visible: isPossible
    height: isPossible ? 176 : 0
    clip: true
    Repeater {
        model: 3
        delegate: Item {
            id: shot
            required property int index
            readonly property var co: pas.pictures[index] || ({ line: -1, label: "", preview: "" })
            readonly property bool chosenOne: Folder.howManyChosen > 0 && Folder.chosenCount(co.line)
            x: index === 0 ? 0 : 1.6 * pas.piece + pas.space + (index - 1) * (pas.piece + pas.space)
            width: index === 0 ? 1.6 * pas.piece : pas.piece; height: pas.height
            Accessible.role: Accessible.Button
            Accessible.name: co.label
            Accessible.onPressAction: Folder.open_up(co.line)
            Rectangle { anchors.fill: parent; color: Tokens.lowered }
            Icon { visible: picture.status === Image.Error; anchors.centerIn: parent; sourceRef: "image-x-generic"; extent: 48 }
            Image { id: picture; anchors.fill: parent; source: shot.co.preview; asynchronous: true; fillMode: Image.PreserveAspectCrop; mipmap: true; clip: true }
            Rectangle {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 32; color: shot.chosenOne ? Tokens.chosenCount : Qt.alpha(Tokens.shadow, 0.62)
                TextLabel { anchors { left: parent.left; right: parent.right; leftMargin: Tokens.space3; rightMargin: Tokens.space3; verticalCenter: parent.verticalCenter } styleName: "male"; color: shot.chosenOne ? Tokens.text : Tokens.fillText; text: shot.co.label; elide: Text.ElideMiddle }
            }
            Rectangle { anchors.fill: parent; visible: mouse.containsMouse && !shot.chosenOne; color: Tokens.hover }
            MouseArea {
                id: mouse
                anchors.fill: parent; hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: u => {
                    const r = shot.co.line
                    if (r < 0) return
                    pas.contents.takeFocus()
                    if (u.button === Qt.RightButton) {
                        if (!Folder.chosenCount(r)) Folder.selection(r, false, false)
                        pas.contents.window.revealMenu(mouse, u.x, u.y, pas.contents.window.selectionMenu(), false)
                    } else {
                        Folder.selection(r, !!(u.modifiers & Qt.ControlModifier), !!(u.modifiers & Qt.ShiftModifier))
                        pas.contents.reveal(r)
                    }
                }
                onDoubleClicked: u => { if (u.button === Qt.LeftButton && shot.co.line >= 0) Folder.open_up(shot.co.line) }
            }
        }
    }
}
