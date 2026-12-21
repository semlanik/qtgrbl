/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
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
import QtQuick.Layouts

import QtGrbl
import BlueprintTheme

// The selected G-code file, line by line. The list reads only the rows in
// view from GrblJobFile, which reads them from the file in chunks; the model
// is attached while the viewer is open, and its cached lines and filter are
// dropped on close. The filter (a regular expression) runs in the background:
// the rows stay as they are until it ends, then only matching lines show.
// A line number clears the filter and shows that line among all of them.
Popup {
    id: root
    readonly property GrblJobFile job: GrblEngine.job
    readonly property int totalLines: job.ready ? job.statistics.lines : 0
    // The line last jumped to, marked in the list; 0 for none.
    property int markedLine: 0
    // Job recovery: the recovery dialog asked for a line; Use this line answers linePicked().
    property bool pickingLine: false
    signal linePicked(int line)
    signal startFromLineRequested(int line)
    modal: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onClosed: {
        filterDelay.stop()
        filterField.text = ""
        lineField.text = ""
        root.markedLine = 0
        root.pickingLine = false
        root.job.releaseLines()
    }
    // A rescan (another file, or this one changed) renumbers the lines.
    Connections {
        target: root.job
        function onStatisticsChanged() { root.markedLine = 0 }
    }

    // Clears the filter and shows line (1-based) among all lines.
    function jumpTo(line) {
        filterDelay.stop()
        filterField.text = ""
        root.job.filter = ""
        const row = Math.min(line, lines.count) - 1
        if (row < 0)
            return
        root.markedLine = row + 1
        lines.positionViewAtIndex(row, ListView.Center)
    }

    // Typing applies the filter after a pause; Enter at once.
    Timer {
        id: filterDelay
        interval: 400
        onTriggered: root.job.filter = filterField.text
    }

    contentItem: ColumnLayout {
        spacing: 10
        Label {
            text: qsTr("G-code file")
            font { family: Theme.handFamily; pointSize: 15 }
        }
        Label {
            objectName: "jobFilePath"
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            color: Theme.dimInk
            text: root.job.path
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.grid
            Label { text: qsTr("Filter") }
            TextField {
                id: filterField
                objectName: "jobFilter"
                Layout.fillWidth: true
                selectByMouse: true
                placeholderText: qsTr("Regular expression, e.g. ^G0 or M[0-9]+")
                onTextEdited: filterDelay.restart()
                onAccepted: {
                    filterDelay.stop()
                    root.job.filter = text
                }
            }
            Label {
                objectName: "jobFilterStatus"
                Layout.preferredWidth: 16 * Theme.grid
                elide: Text.ElideRight
                color: root.job.filterError.length ? Theme.redPencil : Theme.dimInk
                text: root.job.filterError.length ? root.job.filterError
                    : root.job.filtering ? qsTr("Filtering… %1%").arg(Math.round(root.job.filterProgress * 100))
                    : !root.job.filterActive ? ""
                    : root.job.filterTruncated ? qsTr("First %1 matching lines").arg(Number(lines.count).toLocaleString(Qt.locale(), 'f', 0))
                    : qsTr("%n matching line(s)", "", lines.count)
                ToolTip.visible: root.job.filterError.length > 0 && statusHover.hovered
                ToolTip.text: root.job.filterError
                HoverHandler { id: statusHover }
            }
        }
        ListView {
            id: lines
            objectName: "jobFileLines"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            reuseItems: true
            boundsBehavior: Flickable.StopAtBounds
            model: root.opened ? root.job : null
            ScrollBar.vertical: ScrollBar { }
            // No lines while the file is read again or cannot be: say so.
            Label {
                objectName: "jobFileLinesStatus"
                anchors.centerIn: parent
                width: Math.min(implicitWidth, parent.width)
                visible: lines.count === 0 && text.length > 0
                wrapMode: Text.Wrap
                color: root.job.error.length ? Theme.redPencil : Theme.dimInk
                text: root.job.error.length ? root.job.error
                    : root.job.scanning ? qsTr("Reading the file… %1%").arg(Math.round(root.job.scanProgress * 100))
                    : ""
            }
            readonly property int numberWidth: Math.max(4, String(root.totalLines).length) * Theme.padding + Theme.padding
            delegate: Item {
                id: line
                required property var lineNumber
                required property string text
                width: lines.width
                height: Theme.grid
                Rectangle {
                    anchors.fill: parent
                    visible: line.lineNumber === root.markedLine
                    color: Theme.wash
                }
                Text {
                    id: number
                    objectName: "jobLineNumber"
                    width: lines.numberWidth
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: line.lineNumber
                    color: numberArea.containsMouse ? Theme.ink : Theme.faintInk
                    font { family: Theme.monoFamily; pointSize: 9; underline: numberArea.containsMouse }
                    MouseArea {
                        id: numberArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.jumpTo(line.lineNumber)
                    }
                    ToolTip.visible: numberArea.containsMouse && root.job.filterActive
                    ToolTip.delay: 600
                    ToolTip.text: qsTr("Clear the filter and show this line")
                }
                Text {
                    x: lines.numberWidth + Theme.grid
                    width: Math.max(0, parent.width - x - Theme.grid)
                    anchors.verticalCenter: parent.verticalCenter
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: line.text
                    color: Theme.ink
                    font { family: Theme.monoFamily; pointSize: 9 }
                }
            }
        }
        RowLayout {
            spacing: Theme.grid
            Label { text: qsTr("Go to line") }
            TextField {
                id: lineField
                objectName: "jobGoToLine"
                Layout.preferredWidth: 7 * Theme.grid
                selectByMouse: true
                validator: RegularExpressionValidator { regularExpression: /[1-9][0-9]{0,9}/ }
                onAccepted: root.jumpTo(Number(text))
            }
            Label {
                color: Theme.dimInk
                text: qsTr("of %1").arg(Number(root.totalLines).toLocaleString(Qt.locale(), 'f', 0))
            }
            Item { Layout.fillWidth: true }
            // The marked line: back to the recovery dialog that asked for it, or a new
            // start from it.
            Button {
                objectName: "startFromThisLineItem"
                text: root.pickingLine ? qsTr("Use this line") : qsTr("Start from this line…")
                enabled: root.markedLine > 0 && (root.pickingLine || !GrblEngine.busy)
                onClicked: {
                    const line = root.markedLine
                    const picking = root.pickingLine
                    root.close()
                    if (picking)
                        root.linePicked(line)
                    else
                        root.startFromLineRequested(line)
                }
            }
            Button {
                objectName: "jobFileCloseButton"
                text: qsTr("Close")
                onClicked: root.close()
            }
        }
    }
}
