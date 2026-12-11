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
import QtQuick.Controls.impl
import QtQuick.Dialogs

import QtGrbl

import PolicyStateMachine
import BlueprintTheme

Column {
    id: root
    spacing: Theme.grid
    // Rows of the log shown at the least; set height and the log takes the
    // rest of it, in whole rows.
    property int minimumRows: 5
    readonly property int minimumHeight: viewport.y + minimumRows * Theme.grid
    FileDialog {
        id: saveLogDialog
        title: qsTr("Save work log")
        acceptLabel: qsTr("Save")
        defaultSuffix: "log"
        fileMode: FileDialog.SaveFile
        nameFilters: [ qsTr("Log files (*.log *.txt)"), qsTr("All files (*)") ]
        onAccepted: {
            saveFailed.visible = !GrblConsole.save(saveLogDialog.selectedFile)
        }
    }
    Row {
        spacing: Theme.grid
        Button {
            text: qsTr("Clear")
            onClicked: {
                saveFailed.visible = false
                GrblConsole.clear()
            }
        }
        Button {
            text: qsTr("Save to file…")
            enabled: viewport.count > 0
            onClicked: {
                saveFailed.visible = false
                saveLogDialog.open()
            }
        }
        Switch {
            id: followLog
            text: qsTr("Follow logs")
            onCheckedChanged: {
                viewport.positionViewAtEnd()
            }
        }
    }
    // Below the buttons: the row already fills the side panel's width.
    Label {
        id: saveFailed
        visible: false
        width: parent.width
        wrapMode: Text.WordWrap
        text: qsTr("Could not save the log")
        color: Theme.redPencil
    }
    ListView {
        id: viewport
        model: GrblConsole
        height: Math.max(root.minimumRows * Theme.grid, Theme.snap(root.height - y))
        width: parent.width
        clip: true
        ScrollBar.vertical: ScrollBar { }
        highlightMoveDuration: 100
        highlightMoveVelocity: -1
        // One grid row per record.
        delegate: Row {
            height: Theme.grid
            spacing: Theme.padding
            IconImage {
                anchors.verticalCenter: parent.verticalCenter
                source: model.type === GrblConsoleRecord.Command ? "qrc:/qtgrbl/res/arrow-left-48.png" : "qrc:/qtgrbl/res/arrow-right-48.png"
                sourceSize: Qt.size(10, 10)
                color: model.type === GrblConsoleRecord.Command ? Theme.ink : Theme.dimInk
            }
            Text {
                text: Qt.formatDateTime(model.timestamp,"yyyy-MM-dd hh:mm:ss.zzz")
                font.pointSize: 8
                font.family: Theme.monoFamily
                color: Theme.faintInk
                anchors.verticalCenter: parent.verticalCenter
            }
            TextEdit {
                font.pointSize: 9
                font.family: Theme.monoFamily
                color: model.type === GrblConsoleRecord.Command ? Theme.ink : Theme.dimInk
                selectionColor: Theme.ink
                selectedTextColor: Theme.paper
                text: model.log.trim()
                anchors.verticalCenter: parent.verticalCenter
                selectByMouse: true
                readOnly: true
            }
        }

        onCountChanged: {
            if (followLog.checked) {
                viewport.currentIndex = count - 1
            }
        }
    }
}
