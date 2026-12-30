// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

FocusScope {
    id: contents
    required property var window
    readonly property bool writer: editor.visible
    // Home shows folders as cards under the recent files
    readonly property bool cards: Folder.home && Folder.searched_text === "" && !Selection.is_active
    readonly property bool grid: Folder.grid || cards
    readonly property Flickable view: grid ? tile : list
    readonly property bool withLocation: Folder.inTrash || Folder.searched_text !== ""
    property int hoveredOne: -1
    property int dropTarget: -1
    property bool byKeyboard: false
    function takeFocus() { if (!editor.visible) keyHandler.forceActiveFocus() }
    function rename(i) { if (i < 0 || Folder.inTrash || Folder.inArchive) return; reveal(i); editor.begin(i) }
    function reveal(i) { if (grid) tile.positionViewAtIndex(i, GridView.Contain); else list.positionViewAtIndex(i, ListView.Contain) }
    function zoomIn(o) {
        if (cards) return
        if (!grid) { if (o > 0) Folder.grid = true; return }
        const v = [48, 64, 96, 128, 192], i = v.findIndex(x => x >= Folder.tileSize) + o
        if (i >= 0 && i < v.length) Folder.tileSize = v[i]
    }

    QtObject {
        id: layoutPlan
        readonly property int margin: Tokens.space5
        readonly property int sizeWidth: 88
        readonly property int changedWidth: 112
        readonly property int titleX: Tokens.space4 + Tokens.iconRow + Tokens.space3
        readonly property int sizeX: list.width - margin - sizeWidth
        readonly property int changedX: sizeX - Tokens.space4 - changedWidth
        readonly property int whereWidth: contents.withLocation && list.width > 520 ? Math.round(list.width * 0.26) : 0
        readonly property int whereX: changedX - Tokens.space4 - whereWidth
        readonly property int titleWidth: (whereWidth > 0 ? whereX : changedX) - Tokens.space4 - titleX
    }
    component Header: PushButton {
        id: header
        property int based_on
        property bool toRight: false
        readonly property bool isValid: Folder.based_on === based_on
        height: 28; corner: Tokens.radiusXs
        activeFocusOnTab: false
        Accessible.role: Accessible.ColumnHeader
        onTapped: { Folder.sort(based_on); keyHandler.forceActiveFocus() }
        TextLabel { id: headerLabel; x: header.toRight ? parent.width - width - Tokens.space2 : Tokens.space2; anchors.verticalCenter: parent.verticalCenter; styleName: "male"; color: header.isValid ? Tokens.text : Tokens.text2; text: header.hintLabel }
        Character { visible: header.isValid; x: header.toRight ? headerLabel.x - width - 4 : headerLabel.x + headerLabel.width + 4; anchors.verticalCenter: parent.verticalCenter; name: Folder.descending ? "down" : "up"; extent: 12; stroke: 2.4; tint: Tokens.text2 }
    }

    Rectangle {
        id: head
        color: "transparent"
        visible: !contents.grid
        width: parent.width; height: visible ? 36 : 0
        Header { x: layoutPlan.titleX - Tokens.space2; anchors.verticalCenter: parent.verticalCenter; width: Math.min(layoutPlan.titleWidth, 160); based_on: 0; hintLabel: qsTr("Name") }
        TextLabel { visible: layoutPlan.whereWidth > 0; x: layoutPlan.whereX; anchors.verticalCenter: parent.verticalCenter; styleName: "male"; text: Folder.inTrash ? qsTr("Original place") : qsTr("In folder") }
        Header { x: layoutPlan.changedX - Tokens.space2; anchors.verticalCenter: parent.verticalCenter; width: layoutPlan.changedWidth; based_on: 1; hintLabel: Folder.inTrash ? qsTr("Deleted") : qsTr("Modified") }
        Header { x: layoutPlan.sizeX; anchors.verticalCenter: parent.verticalCenter; width: layoutPlan.sizeWidth + Tokens.space2; toRight: true; based_on: 2; hintLabel: qsTr("Size") }
    }

    Item {
        id: keyHandler
        focus: true
        anchors { fill: parent; topMargin: head.height }
        Accessible.role: Accessible.List
        Accessible.name: Folder.label
        clip: true
        ListView {
            id: list
            visible: !contents.grid
            anchors.fill: parent
            topMargin: Tokens.space1; bottomMargin: Tokens.space4
            model: visible ? Folder : null
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            cacheBuffer: 400
            delegate: Line { width: list.width; layoutPlan: layoutWrapper.r; hoveredOne: contents.hoveredOne === index; cursor: contents.byKeyboard && keyHandler.activeFocus && Folder.cursor === index; goal: contents.dropTarget === index }
        }
        // Inside a delegate the name "rozvrh" would refer to its own property
        QtObject { id: layoutWrapper; readonly property var r: layoutPlan }
        GridView {
            id: tile
            readonly property int least: contents.cards ? 232 : Folder.tileSize + 2 * Tokens.space4
            readonly property int column_count: Math.max(1, Math.floor((width - leftMargin - rightMargin) / least))
            visible: contents.grid
            anchors.fill: parent
            leftMargin: contents.cards ? Tokens.space3 : Tokens.space2; rightMargin: Tokens.space3; topMargin: contents.cards ? Math.max(Tokens.space2, recents.height) : Tokens.space2; bottomMargin: Tokens.space4
            cellWidth: Math.floor((width - leftMargin - rightMargin) / column_count); cellHeight: contents.cards ? 76 : Folder.tileSize + 60
            model: visible ? Folder : null
            boundsBehavior: Flickable.StopAtBounds
            cacheBuffer: 400
            onTopMarginChanged: if (contentY <= 0 && !moving) contentY = -topMargin
            delegate: contents.cards ? card : one
        }
        Component { id: card; Card { width: tile.cellWidth; height: tile.cellHeight; hoveredOne: contents.hoveredOne === index; cursor: contents.byKeyboard && keyHandler.activeFocus && Folder.cursor === index; goal: contents.dropTarget === index } }
        Component {
            id: one
            Tile { width: tile.cellWidth; height: tile.cellHeight; side: Folder.tileSize; hoveredOne: contents.hoveredOne === index; cursor: contents.byKeyboard && keyHandler.activeFocus && Folder.cursor === index; goal: contents.dropTarget === index }
        }

        MouseArea {
            id: mouse
            anchors.fill: parent
            acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton
            hoverEnabled: true
            preventStealing: true
            property int tappedEntry: -1
            property int snoozed: -1
            property bool draggingFile: false
            property bool draggingRectangle: false
            property point od
            function lineAt(x, y) { return contents.view.indexAt(x + contents.view.contentX, y + contents.view.contentY) }
            // In a list the icon or name counts as the file, in a grid the whole tile
            function byFile(i, x) { const p = contents.view.itemAtIndex(i); return contents.grid || (p && x < p.dragWidth) }
            function recompute() { contents.hoveredOne = containsMouse && !draggingRectangle ? lineAt(mouseX, mouseY) : -1 }
            onContainsMouseChanged: recompute()
            onPressed: u => {
                contents.byKeyboard = false
                Work.forgetMessage()
                editor.closedByOther()
                keyHandler.forceActiveFocus()
                if (u.button === Qt.BackButton) return Folder.back()
                if (u.button === Qt.ForwardButton) return Folder.forward()
                const under = lineAt(u.x, u.y)
                if (Folder.busy(under)) { const p = contents.view.itemAtIndex(under), at = p.mapFromItem(mouse, u.x, u.y); tappedEntry = -1; if (u.button === Qt.LeftButton && at.x > p.width - 56) Folder.cancelPack(under); return }
                if (u.button === Qt.MiddleButton) { if (Folder.isFolder(under)) Folder.newTab(under); return }
                const i = under, ctrl = !!(u.modifiers & Qt.ControlModifier), shift = !!(u.modifiers & Qt.ShiftModifier)
                tappedEntry = i; snoozed = -1; draggingFile = false; draggingRectangle = false
                od = Qt.point(u.x + contents.view.contentX, u.y + contents.view.contentY)
                if (u.button === Qt.RightButton) {
                    if (i < 0) Folder.cancelSelection(); else if (!Folder.chosenCount(i)) Folder.selection(i, false, false)
                    contents.window.revealMenu(mouse, u.x, u.y, i < 0 ? contents.window.backgroundMenu() : contents.window.selectionMenu(), false)
                    return
                }
                if (i < 0) { if (!ctrl && !shift) Folder.cancelSelection(); return }
                // Deselect others on release, so several files can be dragged
                if (Folder.chosenCount(i) && !ctrl && !shift) snoozed = i
                else Folder.selection(i, ctrl, shift)
            }
            onPositionChanged: u => {
                recompute()
                if (!(pressedButtons & Qt.LeftButton) || draggingFile) return
                if (draggingRectangle) return rectangle.align()
                const x = od.x - contents.view.contentX, y = od.y - contents.view.contentY
                if (Math.abs(u.x - x) + Math.abs(u.y - y) < Application.styleHints.startDragDistance) return
                if (tappedEntry >= 0 && (snoozed >= 0 || byFile(tappedEntry, x))) {
                    draggingFile = true
                    if (!Folder.chosenCount(tappedEntry)) Folder.selection(tappedEntry, true, false)
                    Folder.drag(mouse)
                } else {
                    draggingRectangle = true
                    Folder.beginRectangle(!!(u.modifiers & Qt.ControlModifier))
                    rectangle.align()
                }
            }
            property bool dragged: false
            onReleased: { dragged = draggingFile || draggingRectangle; if (snoozed >= 0 && !dragged) Folder.selection(snoozed, false, false); end() }
            onClicked: u => { if (Application.styleHints.singleClickActivation && !dragged && u.button === Qt.LeftButton && !(u.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) { const i = lineAt(u.x, u.y); if (i >= 0) Folder.open_up(i) } }
            onCanceled: end()
            function end() { draggingRectangle = false; draggingFile = false; snoozed = -1; tappedEntry = -1; recompute() }
            onDoubleClicked: u => { if (u.button === Qt.LeftButton && !Application.styleHints.singleClickActivation && !(u.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) { end(); const i = lineAt(u.x, u.y); if (i >= 0) Folder.open_up(i) } }
            onWheel: u => { if (u.modifiers & Qt.ControlModifier) contents.zoomIn(u.angleDelta.y > 0 ? 1 : -1); else u.accepted = false }
            Connections { target: contents.view; function onContentYChanged() { mouse.recompute(); if (mouse.draggingRectangle) rectangle.align() } }
            Timer {
                interval: 16; repeat: true
                running: mouse.draggingRectangle && (mouse.mouseY < 24 || mouse.mouseY > mouse.height - 24)
                onTriggered: { const p = contents.view, k = mouse.mouseY < 24 ? mouse.mouseY - 24 : mouse.mouseY - mouse.height + 24; p.contentY = Math.max(p.originY - p.topMargin, Math.min(Math.max(p.originY - p.topMargin, p.originY + p.contentHeight + p.bottomMargin - p.height), p.contentY + k * 0.5)) }
            }
        }
        Rectangle {
            id: rectangle
            visible: mouse.draggingRectangle
            color: Qt.alpha(Tokens.accent, 0.12); border { width: 1; color: Tokens.accent }
            radius: 2
            function align() {
                const p = contents.view, mx = Math.max(0, Math.min(mouse.width, mouse.mouseX)) + p.contentX, my = Math.max(0, Math.min(mouse.height, mouse.mouseY)) + p.contentY
                const x1 = Math.min(mx, mouse.od.x), x2 = Math.max(mx, mouse.od.x), y1 = Math.min(my, mouse.od.y), y2 = Math.max(my, mouse.od.y)
                x = x1 - p.contentX; y = y1 - p.contentY; width = x2 - x1; height = y2 - y1
                const v = []
                if (!contents.grid) {
                    const h = Tokens.sizeFileRow
                    for (let i = Math.max(0, Math.floor((y1 - p.originY) / h)); i <= Math.min(Folder.count - 1, Math.floor((y2 - p.originY) / h)); i++) v.push(i)
                } else {
                    const s = tile.column_count, w = tile.cellWidth, h = tile.cellHeight, m = tile.leftMargin
                    for (let r = Math.max(0, Math.floor((y1 - p.originY + m) / h)); r <= Math.floor((y2 - p.originY - m) / h); r++)
                        for (let c = Math.max(0, Math.floor((x1 + m) / w)); c <= Math.min(s - 1, Math.floor((x2 - m) / w)); c++) if (r * s + c < Folder.count) v.push(r * s + c)
                }
                Folder.rectangle(v)
            }
        }
        Recents { id: recents; window: contents.window; visible: contents.cards && any; width: parent.width; y: -tile.contentY - tile.topMargin; onOpened: { contents.byKeyboard = false } }
        DropArea {
            id: dropArea
            anchors.fill: parent
            function align(u) {
                const i = mouse.lineAt(u.x, u.y)
                contents.dropTarget = Folder.canDrop(i) && i >= 0 ? i : -1
                u.accepted = u.hasUrls && Folder.canDrop(contents.dropTarget)
            }
            onEntered: u => align(u)
            onPositionChanged: u => align(u)
            onExited: contents.dropTarget = -1
            onDropped: u => { align(u); const i = contents.dropTarget; contents.dropTarget = -1; Folder.release(u.urls, i, u.supportedActions); u.accept(Qt.CopyAction) }
        }
        Rectangle { visible: dropArea.containsDrag && contents.dropTarget < 0; anchors { fill: parent; margins: 2 } radius: Tokens.radiusM; color: "transparent"; border { width: Tokens.focusWidth; color: Tokens.accent } }

        Item {
            id: scrollTrack
            readonly property real everything: contents.view.contentHeight + contents.view.topMargin + contents.view.bottomMargin
            readonly property real path: Math.max(1, everything - contents.view.height)
            visible: everything > contents.view.height + 1
            anchors { right: parent.right; top: parent.top; bottom: parent.bottom; margins: 2 }
            width: 12
            Rectangle {
                id: thumb
                anchors.right: parent.right; anchors.rightMargin: 2
                width: scrollGrip.containsMouse || scrollGrip.pressed ? 6 : 3; radius: width / 2
                height: Math.max(32, scrollTrack.height * contents.view.height / scrollTrack.everything)
                y: (scrollTrack.height - height) * Math.max(0, Math.min(1, (contents.view.contentY - contents.view.originY + contents.view.topMargin) / scrollTrack.path))
                color: Tokens.fieldMargin
                Behavior on width { NumberAnimation { duration: Tokens.durationInstant } }
            }
            MouseArea {
                id: scrollGrip
                anchors.fill: parent; hoverEnabled: true; preventStealing: true
                property real holds: 0
                function go(y) { contents.view.contentY = contents.view.originY - contents.view.topMargin + scrollTrack.path * Math.max(0, Math.min(1, (y - holds) / (scrollTrack.height - thumb.height))) }
                onPressed: u => { holds = u.y >= thumb.y && u.y <= thumb.y + thumb.height ? u.y - thumb.y : thumb.height / 2; go(u.y) }
                onPositionChanged: u => { if (pressed) go(u.y) }
            }
        }

        Renaming {
            id: editor
            function closedByOther() { if (visible) keyHandler.forceActiveFocus() }
            x: contents.cards ? cell.x + tile.leftMargin + 56 : contents.grid ? cell.x + 4 : layoutPlan.titleX - Tokens.space2 - 1
            y: contents.cards ? cell.y + 22 : contents.grid ? cell.y + Folder.tileSize + 12 : cell.y + 4
            width: contents.cards ? tile.cellWidth - 72 : contents.grid ? tile.cellWidth - 8 : Math.min(layoutPlan.titleWidth + Tokens.space2, 420)
            readonly property point cell: {
                const p = contents.view
                return contents.grid ? Qt.point((line % tile.column_count) * tile.cellWidth - p.contentX, p.originY + Math.floor(line / tile.column_count) * tile.cellHeight - p.contentY)
                                    : Qt.point(0, p.originY + line * Tokens.sizeFileRow - p.contentY)
            }
            onDone: contents.takeFocus()
        }

        Column {
            visible: Folder.isDone && !Folder.loading && Folder.count === 0
            x: Tokens.space4; y: Tokens.space4 + (contents.cards ? recents.height : 0)
            spacing: Tokens.space3
            TextLabel { text: Folder.error || (Folder.searched_text ? qsTr("Nothing found.") : Folder.inTrash ? qsTr("The trash is empty.") : Folder.inArchive ? qsTr("There is nothing here.") : qsTr("The folder is empty.")) }
            PushButton {
                readonly property bool back: Folder.error !== ""
                visible: back ? Folder.canUndo : !Folder.searched_text && Folder.write
                width: actionLabel.width + 2 * Tokens.space4; height: Tokens.sizeControl
                backdrop: Tokens.is_active
                hintLabel: back ? qsTr("Back") : qsTr("New folder")
                onTapped: back ? Folder.back() : Folder.newFolder()
                TextLabel { id: actionLabel; anchors.centerIn: parent; text: parent.parent.hintLabel }
            }
        }

        Keys.onPressed: u => {
            const ctrl = !!(u.modifiers & Qt.ControlModifier), shift = !!(u.modifiers & Qt.ShiftModifier), alt = !!(u.modifiers & Qt.AltModifier)
            const s = contents.grid ? tile.column_count : 1, k = Folder.cursor
            const side = Math.max(1, Math.floor(contents.view.height / (contents.grid ? tile.cellHeight : Tokens.sizeFileRow)) - 1) * s
            const go = destination => { contents.byKeyboard = true; Work.forgetMessage(); Folder.shiftCursor(k < 0 ? 0 : destination, shift, ctrl && !shift) }
            u.accepted = true
            if (alt) { u.accepted = false; return }
            switch (u.key) {
            case Qt.Key_Down: if (k + s < Folder.count || k < 0) go(k + s); else if (Math.floor(k / s) < Math.floor((Folder.count - 1) / s)) go(Folder.count - 1); break
            case Qt.Key_Up: if (k - s >= 0 || k < 0) go(k - s); break
            case Qt.Key_Left: if (contents.grid) go(k - 1); break
            case Qt.Key_Right: if (contents.grid) go(k + 1); break
            case Qt.Key_PageDown: go(k + side); break
            case Qt.Key_PageUp: go(k - side); break
            case Qt.Key_Home: go(0); break
            case Qt.Key_End: go(Folder.count - 1); break
            case Qt.Key_Return: case Qt.Key_Enter: if (!u.isAutoRepeat) Folder.openSelection(); break
            case Qt.Key_Backspace: Folder.up(); break
            case Qt.Key_F2: if (Folder.howManyChosen === 1) contents.rename(Folder.cursor); break
            // Holding the key deletes only once
            case Qt.Key_Delete: if (!u.isAutoRepeat && !Selection.is_active) { if (shift || Folder.inTrash) contents.window.erase(); else Folder.toTrash() } break
            case Qt.Key_Space: if (ctrl) { if (k >= 0) Folder.selection(k, true, false) } else contents.window.look(); break
            case Qt.Key_Escape: if (Folder.searched_text) Folder.searched_text = ""; else Folder.cancelSelection(); break
            case Qt.Key_Menu: case Qt.Key_F10:
                if (u.key === Qt.Key_F10 && !shift) { u.accepted = false; break }
                const p = k >= 0 && Folder.chosenCount(k) ? contents.view.itemAtIndex(k) : null
                if (p) contents.window.revealMenu(p, contents.grid ? p.width / 2 : layoutPlan.titleX, p.height - 4, contents.window.selectionMenu(), true)
                else contents.window.revealMenu(keyHandler, Tokens.space4, Tokens.space4, contents.window.backgroundMenu(), true)
                break
            default:
                if (!ctrl && u.text.length && u.text.charCodeAt(0) > 32 && u.text.charCodeAt(0) !== 127) Folder.jumpToCharacter(u.text)
                else u.accepted = false
            }
        }
    }
    Connections { target: Folder; function onReveal(line) { contents.reveal(line) } function onRenameRequested(line) { contents.rename(line) } }

    Rectangle {
        visible: Work.error !== ""
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: Tokens.space2 }
        height: Math.max(44, faultLabel.height + 2 * Tokens.space3)
        radius: Tokens.radiusM; color: Tokens.raised
        Accessible.role: Accessible.AlertMessage
        Accessible.name: Work.error
        MouseArea { anchors.fill: parent; hoverEnabled: true }
        Rectangle { x: 4; y: 4; width: 3; height: parent.height - 8; radius: 1.5; color: Tokens.error }
        TextLabel { id: faultLabel; anchors { left: parent.left; right: closeUp.left; leftMargin: Tokens.space4; rightMargin: Tokens.space2; verticalCenter: parent.verticalCenter } text: Work.error; wrapMode: Text.Wrap }
        IconButton { id: closeUp; anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter } character: "closeAction"; extent: 16; hintLabel: qsTr("Close"); onTapped: { Work.closeError(); keyHandler.forceActiveFocus() } }
    }
}
