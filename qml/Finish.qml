// SPDX-FileCopyrightText: 2026 Leven OS contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import Design
import FilesApp.Core

// Progress behind a row of an archive being written; at the end a light crosses it
Item {
    id: finish
    property int line: -1
    property real progress: -1
    property int radius: Tokens.radiusM
    readonly property bool busy: progress >= 0
    property bool plays: false
    readonly property bool checked: plays && !busy
    clip: true
    Accessible.role: busy ? Accessible.ProgressBar : Accessible.NoRole
    Rectangle {
        id: fill
        width: finish.busy ? parent.width * finish.progress : parent.width; height: parent.height
        radius: finish.radius; color: Qt.alpha(Tokens.fill, 0.7)
        opacity: finish.busy ? 1 : 0
        Behavior on width { enabled: finish.busy || finish.plays; NumberAnimation { duration: Tokens.durationSmall } }
    }
    Rectangle {
        id: light
        visible: finish.plays; width: 160; height: parent.height; x: -width
        gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: "transparent" } GradientStop { position: 0.5; color: Qt.alpha(Tokens.fillText, 0.28) } GradientStop { position: 1; color: "transparent" } }
    }
    SequentialAnimation {
        id: play
        PropertyAction { target: finish; property: "plays"; value: true }
        ParallelAnimation {
            NumberAnimation { target: light; property: "x"; from: -light.width; to: finish.width; duration: 620; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve }
            SequentialAnimation { PropertyAction { target: fill; property: "opacity"; value: 1 } PauseAnimation { duration: 400 } NumberAnimation { target: fill; property: "opacity"; to: 0; duration: 500; easing.type: Easing.BezierSpline; easing.bezierCurve: Tokens.moveCurve } }
        }
        PauseAnimation { duration: 400 }
        PropertyAction { target: finish; property: "plays"; value: false }
        onStopped: fill.opacity = Qt.binding(() => finish.busy ? 1 : 0)
    }
    Connections { target: Folder; function onPacked(line) { if (line === finish.line && !Tokens.reduceMotion) play.restart() } }
}
