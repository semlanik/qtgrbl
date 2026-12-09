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

import BlueprintTheme

// The running operation and the last connection or operation error, framed
// like the other panels. The error stays until the next operation replaces or
// clears it. Always shown at one height: without an error or an operation,
// dashes fill the note and the text, the bar is empty and Cancel disabled.
BlueprintPanel {
    id: root
    property string connectionError
    readonly property string message: connectionError.length ? connectionError : GrblEngine.error
    readonly property string placeholder: "-----"
    objectName: "operationPanel"
    title: qsTr("Operation")
    note: connectionError.length ? qsTr("CONNECTION")
                                 : GrblEngine.busy ? qsTr("RUNNING")
                                 : message.length ? qsTr("ERROR") : placeholder

    Column {
        width: parent.width
        spacing: Theme.grid / 2
        Label {
            objectName: "operationMessage"
            width: parent.width
            wrapMode: Text.WordWrap
            color: root.message.length ? Theme.redPencil : Theme.dimInk
            text: root.message.length ? root.message : root.placeholder
        }
        ProgressBar {
            objectName: "operationProgress"
            width: parent.width
            // A scan reports its own progress; a job its acknowledged lines.
            // Find Z 0 has no steps to count (the map's progress is not its).
            value: !GrblEngine.busy || GrblEngine.probe.findingZero ? 0
                 : GrblEngine.probe.busy ? GrblEngine.probe.progress : GrblEngine.jobProgress
        }
        Button {
            objectName: "cancelOperationButton"
            width: parent.width
            text: qsTr("Cancel operation")
            enabled: GrblEngine.busy
            onClicked: GrblEngine.cancelOperation()
        }
    }
}
