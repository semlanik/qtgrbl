/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
import QtQuick
import QtQuick.Controls

import QtGrbl
import BlueprintTheme

// The running operation and the last connection or operation error, framed
// like the other panels. The error stays until the next operation replaces or
// clears it. While an operation runs without an error, the text names it: the
// job's file name, the grid scan, Find Z 0 or the saved position travelled
// to. Without an error or an operation, dashes fill the note and the text,
// the bar is empty and Cancel disabled. The note shows how long the operation
// has run and, once GrblEngine estimates it, the time left and when it ends.
BlueprintPanel {
    id: root
    property string connectionError
    readonly property string message: connectionError.length ? connectionError : GrblEngine.error
    readonly property string placeholder: "-----"
    // What runs and the job's file: GrblEngine's, set directly only by tests.
    // A job's file cannot change while it runs (GrblEngine refuses a
    // selection while busy).
    property int activity: GrblEngine.activity
    property string jobPath: GrblEngine.filePath
    // > 1 while a job resumed from that line runs.
    property int runningFromLine: GrblEngine.recovery.runningFromLine
    property int elapsedSeconds: GrblEngine.elapsedSeconds
    property real remainingSeconds: GrblEngine.remainingSeconds
    readonly property string timeText: !(remainingSeconds >= 0)
            ? Duration.clock(elapsedSeconds)
            : remainingSeconds >= Duration.Cap
              ? qsTr("%1 · %2").arg(Duration.clock(elapsedSeconds))
                    .arg(Duration.approximate(remainingSeconds))
              : qsTr("%1 · %2 (%3)").arg(Duration.clock(elapsedSeconds))
                    .arg(Duration.approximate(remainingSeconds))
                    .arg(Duration.finishTime(remainingSeconds))
    // The saved position a travel goes to (PositionsView.travelName).
    property string travelName
    readonly property string activityText: {
        switch (root.activity) {
        case GrblActivity.Job:
            return root.runningFromLine > 1
                    ? qsTr("Running %1 (from line %2)").arg(root.jobPath.split("/").pop())
                      .arg(root.runningFromLine)
                    : qsTr("Running %1").arg(root.jobPath.split("/").pop())
        case GrblActivity.ProbeGrid:
            return qsTr("Probing the height map grid")
        case GrblActivity.FindZero:
            return qsTr("Finding Z 0")
        case GrblActivity.GoToPosition:
            return qsTr("Moving to %1").arg(root.travelName)
        default:
            return ""
        }
    }
    objectName: "operationPanel"
    title: qsTr("Operation")
    note: connectionError.length ? qsTr("CONNECTION")
                                 : activity !== GrblActivity.None ? timeText
                                 : message.length ? qsTr("ERROR") : placeholder

    Column {
        width: parent.width
        spacing: Theme.grid / 2
        Label {
            objectName: "operationMessage"
            width: parent.width
            // An error wraps, anywhere in a long path too; the operation's
            // name is one line, a long file name elided in the middle (a
            // wrapping mode would move the name to a clipped second line).
            wrapMode: root.message.length ? Text.Wrap : Text.NoWrap
            elide: root.message.length ? Text.ElideNone : Text.ElideMiddle
            color: root.message.length ? Theme.redPencil
                 : root.activityText.length ? Theme.ink : Theme.dimInk
            text: root.message.length ? root.message
                : root.activityText.length ? root.activityText : root.placeholder
        }
        ProgressBar {
            objectName: "operationProgress"
            width: parent.width
            // A job reports its estimated time done; a scan its own progress
            // once its session runs (0 while the snapshot is read). Find Z 0
            // has no steps to count.
            value: root.activity === GrblActivity.Job ? GrblEngine.jobProgress
                 : root.activity === GrblActivity.ProbeGrid && GrblEngine.probe.busy
                   ? GrblEngine.probe.progress : 0
        }
        Button {
            objectName: "cancelOperationButton"
            width: parent.width
            text: qsTr("Cancel operation")
            enabled: root.activity !== GrblActivity.None
            onClicked: GrblEngine.cancelOperation()
        }
    }
}
