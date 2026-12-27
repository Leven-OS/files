// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Path breadcrumbs; a click on empty space turns them into text
Item {
    id: path
    height: Tokens.sizeControl
    signal done()
    property string error
    readonly property bool writer: pole.visible
    function writeOut() { error = ""; pole.text = Folder.pathText; pole.visible = true; pole.takeFocus(); pole.input.selectAll() }
    function end() { if (!pole.visible) return; pole.visible = false; error = ""; done() }
    // If not all parts fit, the left ones disappear
    readonly property int first: {
        let s = 0, i = segments.count - 1
        for (; i >= 0; i--) { const d = segments.itemAt(i); if (!d) break; s += d.implicitWidth; if (s > width - 40 && i < segments.count - 1) break }
        return i + 1
    }
    MouseArea { anchors.fill: parent; visible: !pole.visible; cursorShape: Qt.IBeamCursor; onClicked: path.writeOut() }
    Row {
        visible: !pole.visible
        height: parent.height
        IconButton { visible: path.first > 0; character: "toLeft"; extent: 14; hintLabel: path.first > 0 && Folder.segments[path.first - 1] ? Folder.segments[path.first - 1].label : ""; tint: Tokens.text2; onTapped: Folder.goToSegment(path.first - 1) }
        Repeater {
            id: segments
            model: Folder.segments
            delegate: Item {
                id: band
                required property var modelData
                required property int index
                readonly property bool latest: index === segments.count - 1
                visible: index >= path.first
                implicitWidth: button.width + (index > 0 ? arrow.width : 0)
                width: implicitWidth; height: Tokens.sizeControl
                TextLabel { id: arrow; visible: band.index > 0; width: 8; height: parent.height; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; color: Tokens.text3; text: "/" }
                PushButton {
                    id: button
                    x: band.index > 0 ? arrow.width : 0
                    width: textLabel.width + 2 * Tokens.space2; height: parent.height
                    hintLabel: band.modelData.label
                    backdrop: dropArea.containsDrag ? Tokens.is_active : "transparent"
                    onTapped: { if (band.latest) path.writeOut(); else { Folder.goToSegment(band.index); path.done() } }
                    TextLabel { id: textLabel; anchors.centerIn: parent; width: Math.min(implicitWidth, 220); elide: Text.ElideMiddle; text: band.modelData.label; styleName: band.latest ? "emphasis" : "text"; color: band.latest ? Tokens.text : Tokens.text2 }
                    DropArea { id: dropArea; anchors.fill: parent; enabled: !band.latest; onDropped: u => { Folder.dropOnSegment(u.urls, band.index, u.supportedActions); u.accept(Qt.CopyAction) } }
                }
            }
        }
    }
    Field {
        id: pole
        visible: false
        anchors.fill: parent
        hint: qsTr("Path to a folder")
        error: path.error !== ""
        onTextChanged: path.error = ""
        onConfirmed: t => { const e = Folder.goToText(t); if (e) path.error = e; else path.end() }
        onCancelled: path.end()
        Connections { target: pole.input; function onActiveFocusChanged() { if (!pole.input.activeFocus) path.end() } }
    }
    Rectangle {
        visible: path.error !== ""
        y: parent.height + Tokens.space2; z: 10
        width: faultLabel.width + 2 * Tokens.space3; height: faultLabel.height + 2 * Tokens.space2
        radius: Tokens.radiusM; color: Tokens.raised
        TextLabel { id: faultLabel; anchors.centerIn: parent; text: path.error; color: Tokens.error }
    }
}
