// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

AppWindow {
    id: window
    title: Selection.is_active ? Selection.headline : Folder.label || qsTr("Files")
    defaults: Selection.is_active ? Qt.size(860, 560) : Qt.size(1000, 660)
    minimumWidth: 640; minimumHeight: 420
    visible: true
    sidebar: narrow ? 0 : Tokens.sizeSidebarWidth
    readonly property bool narrow: width < 720
    readonly property bool modal: menu.visible || eraseDialog.visible || conflictDialog.visible || closingDialog.visible || overwriteDialog.visible
    Component.onCompleted: if (!Selection.saveOption) contents.takeFocus()
    onNarrowChanged: sidebar.openedItem = false
    onClosing: u => {
        if (Work.is_running) { u.accepted = false; closingDialog.reveal() }
    }

    function revealMenu(element, x, y, entries, byKeyboard) {
        tooltip(null)
        menu.entries = entries
        menu.reveal(element, x, y, "")
        if (byKeyboard) menu.nextItemInFocusChain(true).forceActiveFocus()
    }
    // Where typing goes when nothing else is happening
    function readBack() { if (Selection.saveOption) status.item.takeFocus(); else contents.takeFocus() }
    function empty_out() { eraseDialog.everything = true; eraseDialog.reveal() }
    function erase() { if (Folder.howManyChosen) { eraseDialog.everything = false; eraseDialog.name = Folder.prepareErase(); eraseDialog.count = Folder.toErase(); eraseDialog.reveal() } }
    function selectionMenu() {
        const single = Folder.howManyChosen === 1, folder = single && Folder.isFolder(Folder.cursor)
        if (Selection.is_active) return [
            { text: folder ? qsTr("Open") : Selection.button, hotkey: "Enter", action: () => Folder.openSelection() },
            { text: qsTr("Rename"), hotkey: "F2", is_off: !single || !Folder.write, action: () => contents.rename(Folder.cursor) }]
        if (Folder.inTrash) return [
            { text: qsTr("Restore"), action: () => Folder.restoreFromTrash() },
            { text: qsTr("Delete permanently…"), hotkey: "Delete", separated: true, action: erase }]
        const v = [{ text: qsTr("Open"), hotkey: "Enter", action: () => Folder.openSelection() }]
        if (folder) v.push({ text: qsTr("Open in new window"), action: () => Folder.openInNewWindow(Folder.cursor) })
        if (Folder.inArchive) {
            v.push({ text: qsTr("Extract"), action: () => Folder.extractChosen() },
                { text: qsTr("Copy"), hotkey: "Ctrl+C", separated: true, action: () => Folder.copy(false) })
            return v
        }
        if (Folder.onlyArchives()) v.push({ text: qsTr("Extract here"), is_off: !Folder.write, action: () => Folder.expand() })
        for (const z of Sharing.targets) v.push({ text: qsTr("Send to %1").arg(z.name), action: () => Sharing.send(z.id, Folder.chosenAddresses()) })
        v.push({ text: qsTr("Open with…"), action: () => Qt.callLater(showPrograms) },
            { text: qsTr("Cut"), hotkey: "Ctrl+X", separated: true, action: () => Folder.copy(true) },
            { text: qsTr("Copy"), hotkey: "Ctrl+C", action: () => Folder.copy(false) },
            { text: qsTr("Copy path"), action: () => Folder.copyPath() },
            { text: qsTr("Compress to ZIP"), is_off: !Folder.write, action: () => Folder.pack() },
            { text: qsTr("Rename"), hotkey: "F2", is_off: !single, action: () => contents.rename(Folder.cursor) },
            { text: qsTr("Move to trash"), hotkey: "Delete", separated: true, action: () => Folder.toTrash() })
        return v
    }
    function showPrograms() {
        const p = Folder.programs()
        revealMenu(menu, menu.latest.x, menu.latest.y, p.length ? p.map(s => ({ text: s.label, action: () => Folder.openWith(s.id) })) : [{ text: qsTr("No program for this"), is_off: true, action: () => {} }], false)
    }
    function backgroundMenu() {
        if (Selection.is_active) return [
            { text: qsTr("New folder"), hotkey: "Ctrl+Shift+N", is_off: !Folder.write, action: () => Folder.newFolder() },
            { text: qsTr("Sort by…"), separated: true, action: () => Qt.callLater(showSorting) },
            { text: qsTr("Hidden files"), hotkey: Folder.dismissed ? "" : "Ctrl+H", isChecked: Folder.dismissed, action: () => Folder.dismissed = !Folder.dismissed }]
        if (Folder.inTrash) return [{ text: qsTr("Empty trash…"), is_off: !Folder.count, action: empty_out }]
        if (Folder.inArchive) return [
            { text: qsTr("Extract all"), action: () => Folder.extractAll() },
            { text: qsTr("Select all"), hotkey: "Ctrl+A", is_off: !Folder.count, action: () => Folder.selectAll() },
            { text: qsTr("Sort by…"), separated: true, action: () => Qt.callLater(showSorting) }]
        return [
            { text: qsTr("New folder"), hotkey: "Ctrl+Shift+N", is_off: !Folder.write, action: () => Folder.newFolder() },
            { text: qsTr("Paste"), hotkey: "Ctrl+V", is_off: !Folder.canInsert(), action: () => Folder.insert() },
            { text: qsTr("Select all"), hotkey: "Ctrl+A", is_off: !Folder.count, action: () => Folder.selectAll() },
            { text: qsTr("Undo"), hotkey: "Ctrl+Z", separated: true, is_off: !Work.canUndo, action: () => Work.undo() },
            { text: qsTr("Redo"), hotkey: "Ctrl+Shift+Z", is_off: !Work.canRedo, action: () => Work.again() },
            { text: qsTr("Sort by…"), separated: true, action: () => Qt.callLater(showSorting) },
            { text: qsTr("Hidden files"), hotkey: Folder.dismissed ? "" : "Ctrl+H", isChecked: Folder.dismissed, action: () => Folder.dismissed = !Folder.dismissed },
            { text: qsTr("New window"), hotkey: "Ctrl+N", action: () => Folder.newWindow() }]
    }
    function showSorting() {
        const v = [qsTr("Name"), qsTr("Modified"), qsTr("Size"), qsTr("Type")].map((t, i) => ({ text: t, isChecked: Folder.based_on === i, action: () => { if (Folder.based_on !== i) Folder.sort(i) } }))
        v.push({ text: qsTr("Descending"), separated: true, isChecked: Folder.descending, action: () => Folder.turn() })
        revealMenu(menu, menu.latest.x, menu.latest.y, v, false)
    }

    ToolRow { id: toolRow; window: window; x: window.sidebar; width: parent.width - x; onOpenSidebar: { window.tooltip(null); sidebar.openedItem = !sidebar.openedItem } onFollowing: element => window.revealMenu(element, element.width - menu.breadth, element.height + Tokens.space1, window.backgroundMenu(), false); onDone: window.readBack() }
    Contents {
        id: contents
        window: window
        anchors { left: window.narrow ? parent.left : sidebar.right; right: parent.right; top: toolRow.bottom; bottom: status.top }
    }
    MouseArea { visible: window.narrow && sidebar.openedItem; anchors.fill: contents; onPressed: sidebar.openedItem = false }
    Sidebar {
        id: sidebar
        property bool openedItem: false
        visible: !window.narrow || openedItem
        pres: window.narrow
        anchors { top: window.narrow ? toolRow.bottom : parent.top; bottom: window.narrow ? status.top : parent.bottom }
        onDone: { openedItem = false; contents.takeFocus() }
    }
    Loader {
        id: status
        x: window.sidebar; width: parent.width - x; anchors.bottom: parent.bottom
        sourceComponent: Selection.is_active ? selection : regular
        Component { id: regular; Status {} }
        Component { id: selection; SelectionBar { window: window } }
    }
    Dialog {
        id: overwriteDialog
        property string name
        Connections { target: Selection; function onOverwritePrompt(name) { overwriteDialog.name = name; overwriteDialog.reveal() } }
        headline: qsTr("Replace “%1”?").arg(name)
        text: qsTr("A file with this name is already here. Replacing it can't be undone.")
        buttonList: [{ text: qsTr("Cancel"), action: () => {} }, { text: qsTr("Replace"), destructive: true, action: () => Selection.confirmOverwrite() }]
        onClosed: status.item.takeFocus()
    }

    PopupMenu {
        id: menu
        property point latest
        z: 50; breadth: 264
        onVisibleChanged: if (visible) Qt.callLater(remember); else if (!window.modal) window.readBack()
        // A second menu (sort, open with) appears at the same place
        function remember() { const k = children[1]; if (k) latest = Qt.point(k.x, k.y) }
    }
    Dialog {
        id: eraseDialog
        property bool everything: false
        property string name
        property int count: 0
        headline: everything ? qsTr("Empty the trash?") : name ? qsTr("Permanently delete “%1”?").arg(name) : qsTr("Permanently delete %n item(s)?", "", count)
        text: everything ? qsTr("Everything in the trash will be deleted, on all disks. This can't be undone.") : qsTr("This can't be undone.")
        buttonList: [{ text: qsTr("Cancel"), action: () => {} }, { text: everything ? qsTr("Empty trash") : qsTr("Delete permanently"), destructive: true, action: () => everything ? Folder.emptyTrash() : Folder.erase() }]
        onClosed: contents.takeFocus()
    }
    ConflictDialog { id: conflictDialog; onClosed: contents.takeFocus() }
    ArchivePassword { onClosed: contents.takeFocus() }
    Dialog {
        id: closingDialog
        property bool waiting: false
        focusedIndex: 1
        headline: qsTr("Work is still in progress")
        text: qsTr("If you close the window, the rest will be canceled. What is already done stays, no file will be left half-written.")
        buttonList: [{ text: qsTr("Cancel and close"), action: () => { waiting = true; Work.cancelAll() } }, { text: qsTr("Keep going"), main: true, action: () => {} }]
        onClosed: contents.takeFocus()
        Connections { target: Work; function onChanged() { if (closingDialog.waiting && !Work.is_running) window.close() } }
    }

    component Hotkey: Shortcut { property bool sam: true; enabled: !window.modal && !contents.writer && !(Selection.is_active && sam) }
    Shortcut { sequence: "Escape"; enabled: menu.visible; onActivated: menu.closeUp() }
    Shortcut { sequence: "Escape"; enabled: Selection.is_active && !window.modal && !contents.writer && !toolRow.isSearching; onActivated: window.close() }
    Shortcut { sequences: ["Ctrl+W", "Ctrl+Q"]; onActivated: window.close() }
    Shortcut { sequence: "F11"; onActivated: window.visibility = window.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen }
    Hotkey { sam: false; sequence: "Ctrl+F"; onActivated: toolRow.search() }
    Hotkey { sam: false; sequence: "Ctrl+L"; onActivated: toolRow.typePath() }
    Hotkey { sequence: "Ctrl+O"; onActivated: Folder.openSelection() }
    Hotkey { sequence: "Ctrl+N"; onActivated: Folder.newWindow() }
    Hotkey { sam: false; sequence: "Ctrl+Shift+N"; onActivated: Folder.newFolder() }
    Hotkey { sam: false; sequence: "Ctrl+H"; onActivated: Folder.dismissed = !Folder.dismissed }
    Hotkey { sam: false; sequence: "F5"; onActivated: Folder.restore() }
    Hotkey { sequence: "Ctrl+C"; onActivated: Folder.copy(false) }
    Hotkey { sequence: "Ctrl+X"; onActivated: Folder.copy(true) }
    Hotkey { sequence: "Ctrl+V"; onActivated: Folder.insert() }
    Hotkey { sequence: "Ctrl+A"; onActivated: Folder.selectAll() }
    Hotkey { sequence: "Ctrl+Z"; onActivated: Work.undo() }
    Hotkey { sequence: "Ctrl+Shift+Z"; onActivated: Work.again() }
    Hotkey { sam: false; sequence: "Alt+Left"; onActivated: Folder.back() }
    Hotkey { sam: false; sequence: "Alt+Right"; onActivated: Folder.forward() }
    Hotkey { sam: false; sequence: "Alt+Up"; onActivated: Folder.up() }
    Hotkey { sequences: ["Ctrl++", "Ctrl+="]; onActivated: contents.zoomIn(1) }
    Hotkey { sequence: "Ctrl+-"; onActivated: contents.zoomIn(-1) }
    Hotkey { sequence: "Ctrl+0"; onActivated: Folder.tileSize = 96 }
}
