// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import Design.Core
import FilesApp.Core

AppWindow {
    id: window
    title: Selection.is_active ? Selection.headline : Folder.label || qsTr("Files")
    defaults: Selection.is_active ? Qt.size(860, 560) : Qt.size(1180, 740)
    minimumWidth: 640; minimumHeight: 420
    visible: true
    sidebar: narrow ? 0 : Tokens.sizeSidebarWidth
    readonly property bool picks: Selection.is_active
    ownHeader: !picks
    sidebarTop: toolRow.y + toolRow.height
    // Undecided until the user says so, then a wide window shows it
    property var paneChoice: undefined
    readonly property bool paneOpen: !picks && !narrow && (paneChoice ?? width >= 1060)
    function togglePane() { paneChoice = !paneOpen }
    function look() { largeView.open_up() }
    function asWallpaper(address) {
        const former = Settings.wallpaper.toString(), tint = Settings.tint
        Settings.apply("wallpaper", address)
        message.notify(qsTr("The wallpaper is set."), qsTr("Undo"), () => { Settings.apply("wallpaper", former); Settings.apply("tint", tint) })
    }
    function menuUnder(element, entries) { revealMenu(element, 0, element.height + Tokens.space1, entries, false) }
    function shareMenu(element) {
        const v = Sharing.targets.map(z => ({ text: qsTr("Send to %1").arg(z.name), action: () => Sharing.send(z.id, Folder.chosenAddresses()) }))
        if (!v.length) v.push({ text: qsTr("No device is connected"), is_off: true, action: () => {} })
        v.push({ text: qsTr("Copy"), hotkey: "Ctrl+C", separated: true, action: () => Folder.copy(false) }, { text: qsTr("Copy path"), action: () => Folder.copyPath() })
        menuUnder(element, v)
    }
    function moveMenu(element) { menuUnder(element, Spots.spots.map((o, i) => ({ text: o.label, is_off: !o.path || Folder.spot === i, action: () => Folder.moveTo(i) })).filter((o, i) => Spots.spots[i].character !== "trash")) }
    // Offered in the side pane or, when it is closed, in the bottom row
    readonly property var commands: {
        const n = Folder.detail.count || 0
        if (!n || picks) return []
        if (Folder.inTrash) return [{ text: qsTr("Restore"), character: "back", action: () => Folder.restoreFromTrash() }, { text: qsTr("Delete"), character: "trash", action: () => erase() }]
        if (Folder.inArchive) return [{ text: qsTr("Extract"), character: "newFolder", action: () => Folder.extractChosen() }, { text: qsTr("Copy"), character: "copy", action: () => Folder.copy(false) }]
        const v = [{ text: qsTr("Share"), character: "share", main: true, action: e => shareMenu(e) }, { text: qsTr("Copy"), character: "copy", action: () => Folder.copy(false) }, { text: qsTr("Move"), character: "further", action: e => moveMenu(e) }]
        if (n === 1 && Folder.peeked < 0) v.push({ text: qsTr("Rename"), character: "edit", action: () => contents.rename(Folder.cursor) })
        v.push({ text: qsTr("To trash"), character: "trash", action: () => Folder.toTrash() })
        return v
    }
    property string told: ""
    Connections { target: Work; function onChanged() { if (Work.messageText === window.told) return; window.told = Work.messageText; if (window.told && !Work.shown) message.notify(window.told, Work.messageUndoable ? qsTr("Undo") : "", Work.messageUndoable ? () => Work.undo() : null) } }
    readonly property bool narrow: width < 720
    readonly property bool modal: menu.visible || eraseDialog.visible || conflictDialog.visible || closingDialog.visible || overwriteDialog.visible
    Component.onCompleted: if (!Selection.saveOption) contents.takeFocus()
    onNarrowChanged: sidebar.openedItem = false
    onClosing: u => {
        pane.store()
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
    function erase() { if (Folder.howManyChosen || Folder.peeked >= 0) { eraseDialog.everything = false; eraseDialog.name = Folder.prepareErase(); eraseDialog.count = Folder.toErase(); eraseDialog.reveal() } }
    function selectionMenu() {
        const single = Folder.howManyChosen === 1, folder = single && Folder.isFolder(Folder.cursor)
        if (Selection.is_active) return [
            { text: folder ? qsTr("Open") : Selection.button, hotkey: "Enter", action: () => Folder.openSelection() },
            { text: qsTr("Rename"), hotkey: "F2", is_off: !single || !Folder.write, action: () => contents.rename(Folder.cursor) }]
        if (Folder.inTrash) return [
            { text: qsTr("Restore"), action: () => Folder.restoreFromTrash() },
            { text: qsTr("Delete permanently…"), hotkey: "Delete", separated: true, action: erase }]
        const v = [{ text: qsTr("Open"), hotkey: "Enter", action: () => Folder.openSelection() }]
        if (folder) v.push({ text: qsTr("Open in new tab"), action: () => Folder.newTab(Folder.cursor) }, { text: qsTr("Open in new window"), action: () => Folder.openInNewWindow(Folder.cursor) })
        if (Folder.inArchive) {
            v.push({ text: qsTr("Extract"), action: () => Folder.extractChosen() },
                { text: qsTr("Copy"), hotkey: "Ctrl+C", separated: true, action: () => Folder.copy(false) })
            return v
        }
        if (!folder && single) v.push({ text: qsTr("Preview"), hotkey: qsTr("Space"), action: () => window.look() })
        if (Folder.onlyArchives()) v.push({ text: qsTr("Extract here"), is_off: !Folder.write, action: () => Folder.expand() })
        v.push({ text: qsTr("Open with…"), action: () => Qt.callLater(showPrograms) },
            { text: qsTr("Share…"), action: () => Qt.callLater(() => { shareMenu(menuPlace) }) },
            { text: qsTr("Cut"), hotkey: "Ctrl+X", separated: true, action: () => Folder.copy(true) },
            { text: qsTr("Copy"), hotkey: "Ctrl+C", action: () => Folder.copy(false) },
            { text: qsTr("Copy path"), action: () => Folder.copyPath() },
            { text: qsTr("Compress to ZIP"), is_off: !Folder.write || Folder.onlyArchives(), action: () => Folder.pack() },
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
            { text: qsTr("New tab"), hotkey: "Ctrl+T", separated: true, action: () => Folder.newTab() },
            { text: qsTr("New window"), hotkey: "Ctrl+N", action: () => Folder.newWindow() }]
    }
    function showSorting() {
        const v = [qsTr("Name"), qsTr("Modified"), qsTr("Size"), qsTr("Type")].map((t, i) => ({ text: t, isChecked: Folder.based_on === i, action: () => { if (Folder.based_on !== i) Folder.sort(i) } }))
        v.push({ text: qsTr("Descending"), separated: true, isChecked: Folder.descending, action: () => Folder.turn() })
        revealMenu(menu, menu.latest.x, menu.latest.y, v, false)
    }

    Tabs { id: tabs; window: window; visible: !window.picks; width: parent.width; z: 3 }
    ToolRow { id: toolRow; window: window; y: window.picks ? 0 : tabs.height; z: 2; width: parent.width; onOpenSidebar: { window.tooltip(null); sidebar.openedItem = !sidebar.openedItem } onFollowing: element => window.revealMenu(element, element.width - menu.breadth, element.height + Tokens.space1, window.backgroundMenu(), false); onDone: window.readBack() }
    // Where the pointer was when a menu opened
    Item { id: menuPlace; x: menu.latest.x; y: menu.latest.y }
    Contents {
        id: contents
        window: window
        anchors { left: window.narrow ? parent.left : sidebar.right; right: pane.visible ? pane.left : parent.right; top: toolRow.bottom; bottom: status.top }
    }
    MouseArea { visible: window.narrow && sidebar.openedItem; anchors.fill: contents; onPressed: sidebar.openedItem = false }
    Sidebar {
        id: sidebar
        property bool openedItem: false
        visible: !window.narrow || openedItem
        pres: window.narrow
        anchors { top: toolRow.bottom; bottom: window.narrow ? status.top : parent.bottom }
        onDone: { openedItem = false; contents.takeFocus() }
        onPinnedMenu: (element, x, y, spot) => window.revealMenu(element, x, y, [{ text: qsTr("Unpin from sidebar"), action: () => Spots.unpin(spot) }], false)
    }
    Loader {
        id: status
        // Inside the components "window" would mean their own property
        property var host: window
        x: window.sidebar; width: parent.width - x; anchors.bottom: parent.bottom
        sourceComponent: Selection.is_active ? selection : regular
        height: Selection.is_active || !window.paneOpen ? implicitHeight : 0; visible: height > 0
        Component { id: regular; Status { window: status.host } }
        Component { id: selection; SelectionBar { window: status.host } }
    }
    Pane {
        id: pane
        window: window
        visible: width > 0 && !window.picks; clip: true
        width: window.paneOpen ? 300 : 0
        anchors { right: parent.right; top: toolRow.bottom; bottom: parent.bottom }
        property bool prepared: false
        Component.onCompleted: Qt.callLater(() => prepared = true)
        Behavior on width { enabled: pane.prepared && !Tokens.reduceMotion; NumberAnimation { duration: Tokens.durationMedium; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve } }
    }
    Look { id: largeView; window: window; anchors { left: contents.left; right: parent.right; top: toolRow.bottom; bottom: parent.bottom } }
    Column {
        z: 25; spacing: Tokens.space2
        anchors { horizontalCenter: contents.horizontalCenter; bottom: status.top; bottomMargin: Tokens.space4 }
        width: contents.width
        Message { id: message; anchors.horizontalCenter: parent.horizontalCenter }
        Job { anchors.horizontalCenter: parent.horizontalCenter }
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

    component Hotkey: Shortcut { property bool sam: true; enabled: !window.modal && !contents.writer && !(window.activeFocusItem instanceof TextEdit) && !(Selection.is_active && sam) }
    Shortcut { sequence: "Escape"; enabled: menu.visible; onActivated: menu.closeUp() }
    Shortcut { sequence: "Escape"; enabled: Selection.is_active && !window.modal && !contents.writer && !toolRow.isSearching; onActivated: window.close() }
    Shortcut { sequence: "Ctrl+W"; enabled: !window.modal; onActivated: tabs.close(Folder.tab) }
    Shortcut { sequence: "Ctrl+Q"; onActivated: window.close() }
    Hotkey { sequence: "Ctrl+T"; onActivated: Folder.newTab() }
    Hotkey { sequence: "Ctrl+Shift+T"; onActivated: Folder.reopenTab() }
    Hotkey { sequence: "Ctrl+Tab"; onActivated: Folder.tab = (Folder.tab + 1) % tabs.count }
    Hotkey { sequence: "Ctrl+Shift+Tab"; onActivated: Folder.tab = (Folder.tab + tabs.count - 1) % tabs.count }
    Hotkey { sequence: "Alt+P"; onActivated: window.togglePane() }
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
