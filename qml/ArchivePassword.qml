// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

Dialog {
    id: dialog
    property string label
    property bool is_bad: false
    function expand() { if (secret.text === "") return; const h = secret.text; closeUp(); Work.submitPassword(h) }
    headline: qsTr("“%1” is locked").arg(label)
    text: qsTr("Enter the password you got from whoever sent it.")
    focusedIndex: -1
    buttonList: [{ text: qsTr("Cancel"), action: () => Work.withoutPassword() }, { text: qsTr("Extract"), main: true, action: () => { if (secret.text !== "") Work.submitPassword(secret.text); else dialog.ask() } }]
    onCancelled: Work.withoutPassword()
    function ask() { secret.text = ""; secret.revealed = false; reveal(); Qt.callLater(secret.takeFocus) }
    Connections {
        target: Work
        function onLockedChanged() {
            if (Work.locked.label === undefined) return
            dialog.label = Work.locked.label
            dialog.is_bad = Work.locked.is_bad
            dialog.ask()
        }
    }
    PasswordField { id: secret; width: parent.width; hint: qsTr("Password"); error: dialog.is_bad && text === ""; onConfirmed: dialog.expand(); onCancelled: { dialog.closeUp(); Work.withoutPassword() } }
    TextLabel { visible: dialog.is_bad; width: parent.width; wrapMode: Text.WordWrap; styleName: "male"; color: Tokens.error; text: qsTr("The password didn't match. Check upper and lower case letters.") }
}
