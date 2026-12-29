// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import Design.Core
import FilesApp.Core

// What the selected thing is and what can be done with it
Item {
    id: pane
    required property var window
    readonly property var d: Folder.detail
    readonly property var c: Folder.contents
    readonly property int count: d.count || 0
    readonly property string label: d.label || ""
    readonly property int dot: d.folder ? -1 : label.lastIndexOf(".")
    property int page: 0
    onDChanged: page = 0
    // Kept while typing, a new selection saves the previous text first
    function store() { if (saver.running) { saver.stop(); say.saved = Folder.saveText(edit.text); say.failed = !say.saved } }
    Connections { target: Folder; function onContentsChanged() { if (edit.activeFocus && edit.text === pane.c.text) return; saver.stop(); say.saved = say.failed = false; edit.text = pane.c.text || "" } }
    Flickable {
        anchors { fill: parent; leftMargin: Tokens.space3; rightMargin: Tokens.space4; topMargin: Tokens.space1; bottomMargin: Tokens.space3 }
        contentHeight: column.height; clip: true; boundsBehavior: Flickable.StopAtBounds
        Column {
            id: column
            width: parent.width; spacing: Tokens.space3
            Item {
                visible: pane.count === 0
                width: parent.width; height: Tokens.space3 + nothing.height
                Column {
                    id: nothing
                    y: Tokens.space3; width: parent.width; spacing: Tokens.space1
                    TextLabel { width: parent.width; elide: Text.ElideRight; styleName: "headline"; text: Folder.searched_text ? qsTr("Search") : Folder.label }
                    TextLabel { styleName: "male"; text: Folder.loading ? qsTr("Loading…") : Folder.summary }
                    TextLabel { topPadding: Tokens.space3; width: parent.width; wrapMode: Text.WordWrap; styleName: "quiet"; text: qsTr("Select a file to see what is inside.") }
                }
            }
            Rectangle {
                visible: pane.count > 0
                width: parent.width; height: Math.min(260, width); radius: Tokens.radiusL; color: Tokens.lowered; clip: true
                Row {
                    visible: pane.count > 1
                    anchors.centerIn: parent; spacing: -20
                    Repeater { model: pane.d.icons || []; Icon { required property string modelData; sourceRef: modelData; extent: 72 } }
                }
                Image {
                    id: picture
                    anchors { fill: parent; margins: pane.c.pages ? Tokens.space3 : 2 }
                    source: pane.count !== 1 ? "" : pane.c.pages ? pane.c.page + pane.page : pane.d.preview || ""
                    asynchronous: true; retainWhileLoading: true; fillMode: Image.PreserveAspectFit; mipmap: true; visible: pane.count === 1 && source != "" && status !== Image.Error
                }
                Column {
                    visible: !!pane.c.names
                    anchors { fill: parent; margins: Tokens.space4 } spacing: Tokens.space2
                    Repeater {
                        model: pane.c.names || []
                        Row { required property var modelData; spacing: Tokens.space2; Character { anchors.verticalCenter: parent.verticalCenter; name: parent.modelData.folder ? "folder" : "doc"; extent: 16; tint: Tokens.text2 } TextLabel { width: column.width - 60; elide: Text.ElideMiddle; text: parent.modelData.label } }
                    }
                    TextLabel { visible: pane.c.more > 0; styleName: "quiet"; text: qsTr("and %n more", "", pane.c.more || 0) }
                }
                Flickable {
                    id: paper
                    visible: pane.c.text !== undefined
                    anchors { fill: parent; margins: Tokens.space3 }
                    contentWidth: width; contentHeight: edit.height; clip: true; boundsBehavior: Flickable.StopAtBounds
                    TextEdit {
                        id: edit
                        width: paper.width; height: Math.max(paper.height, implicitHeight); wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText; selectByMouse: true
                        color: Tokens.text; selectionColor: Tokens.fill; selectedTextColor: Tokens.fillText; font.family: Tokens.fontFamily; font.pixelSize: Tokens.fontSmall
                        readOnly: !pane.c.write
                        Accessible.name: qsTr("Contents of the file")
                        onTextChanged: if (activeFocus) { say.saved = say.failed = false; saver.restart() }
                        onActiveFocusChanged: if (!activeFocus) pane.store()
                        Keys.onEscapePressed: pane.window.readBack()
                        onCursorRectangleChanged: { const r = cursorRectangle; if (r.y < paper.contentY) paper.contentY = r.y; else if (r.y + r.height > paper.contentY + paper.height) paper.contentY = r.y + r.height - paper.height }
                    }
                }
                Timer { id: saver; interval: 700; onTriggered: { say.saved = Folder.saveText(edit.text); say.failed = !say.saved } }
                Icon { visible: pane.count === 1 && !picture.visible && !pane.c.names && pane.c.text === undefined; anchors.centerIn: parent; sourceRef: pane.d.icon || ""; extent: 96 }
                MouseArea { anchors.fill: picture; visible: picture.visible; cursorShape: Qt.PointingHandCursor; onClicked: pane.window.look() }
            }
            Row {
                visible: (pane.c.pages || 0) > 1
                anchors.horizontalCenter: parent.horizontalCenter; spacing: Tokens.space2
                IconButton { character: "toLeft"; enabled: pane.page > 0; hintLabel: qsTr("Previous page"); onTapped: --pane.page }
                TextLabel { anchors.verticalCenter: parent.verticalCenter; styleName: "male"; font.features: ({ "tnum": 1 }); text: qsTr("page %1 of %2").arg(pane.page + 1).arg(pane.c.pages || 1) }
                IconButton { character: "toRight"; enabled: pane.page + 1 < (pane.c.pages || 1); hintLabel: qsTr("Next page"); onTapped: ++pane.page }
            }
            TextLabel { id: say; property bool saved: false; property bool failed: false; visible: !!pane.c.write; styleName: "quiet"; color: failed ? Tokens.error : Tokens.text3; text: failed ? qsTr("Not saved, the file changed in the meantime") : saved ? qsTr("Saved") : qsTr("You can edit the text right here") }
            TextButton { visible: !!pane.d.archive; width: parent.width; character: "newFolder"; text: qsTr("Extract here"); onTapped: Folder.expand() }
            Row {
                visible: !!pane.c.turns
                width: parent.width; spacing: Tokens.space2
                TextButton { width: (parent.width - parent.spacing) / 2; backdrop: "transparent"; character: "rotateLeft"; text: qsTr("Left"); hintLabel: qsTr("Rotate left"); onTapped: Folder.rotate(false) }
                TextButton { width: (parent.width - parent.spacing) / 2; backdrop: "transparent"; character: "rotateRight"; text: qsTr("Right"); hintLabel: qsTr("Rotate right"); onTapped: Folder.rotate(true) }
            }
            TextButton { visible: !!pane.c.wallpaper; width: parent.width; character: "area"; text: qsTr("Set as wallpaper"); onTapped: pane.window.asWallpaper(pane.d.address) }
            Column {
                visible: pane.count > 0
                width: parent.width; spacing: Tokens.space2
                TextLabel {
                    width: parent.width; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight; styleName: "headline"; font.weight: Tokens.weightStrong
                    text: pane.count > 1 ? qsTr("%n selected", "", pane.count) : pane.label
                }
                Repeater {
                    model: 4
                    Row {
                        required property int index
                        readonly property var fact: [[qsTr("Kind"), pane.d.kind], [qsTr("Size"), pane.d.sizeText], [qsTr("Changed"), pane.d.changedText], [Folder.inTrash ? qsTr("Was in") : qsTr("In folder"), pane.d.where]][index]
                        visible: !!fact[1]
                        TextLabel { width: 84; styleName: "quiet"; text: parent.fact[0] }
                        TextLabel { width: column.width - 84; elide: Text.ElideRight; styleName: "male"; color: Tokens.text; font.features: ({ "tnum": 1 }); text: parent.fact[1] || "" }
                    }
                }
            }
            Row {
                visible: pane.count > 0 && !Folder.inTrash
                width: parent.width; spacing: Tokens.space2
                TextButton { visible: pane.count === 1; width: (parent.width - parent.spacing) / 2; main: true; text: qsTr("Open"); onTapped: Folder.openSelection() }
                TextButton { id: share; visible: !Folder.inArchive; width: pane.count === 1 ? (parent.width - parent.spacing) / 2 : parent.width; character: "share"; text: qsTr("Share"); onTapped: pane.window.shareMenu(share) }
            }
            Grid {
                visible: pane.count > 0
                width: parent.width; columns: 2; columnSpacing: Tokens.space2; rowSpacing: 2
                Repeater {
                    model: pane.window.commands.length
                    TextButton {
                        id: command
                        required property int index
                        readonly property var co: pane.window.commands[index] || ({ text: "", character: "", main: false })
                        visible: !co.main
                        width: (column.width - Tokens.space2) / 2; backdrop: "transparent"; character: co.character; text: co.text; onTapped: co.action(command)
                    }
                }
            }
        }
    }
}
