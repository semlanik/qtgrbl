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

import QtGrbl
import BlueprintTheme

// Plan view of the machine's X/Y travel, drawn like a blueprint detail.
// GRBL machine coordinates run from 0 at home down to -$130/-$131, so machine
// zero is the top-right corner (X+ right, Y+ up) and the tool is drawn at MPos.
Item {
    id: root
    readonly property real travelX: Math.max(Math.abs(GrblEngine.jog.xUpperLimit), Math.abs(GrblEngine.jog.xLowerLimit))
    readonly property real travelY: Math.max(Math.abs(GrblEngine.jog.yUpperLimit), Math.abs(GrblEngine.jog.yLowerLimit))
    readonly property bool known: travelX > 0 && travelY > 0
    readonly property real scale: known ? Math.min((width - 140) / travelX, (height - 150) / travelY) : 0

    DashedRect {
        anchors.fill: parent
        dashed: true
        strokeColor: Theme.faintInk
    }
    Text {
        x: 12; y: 8
        text: qsTr("work envelope — plan view")
        color: Theme.dimInk
        font { family: Theme.handFamily; pointSize: 12 }
    }
    Text {
        anchors.centerIn: parent
        visible: !root.known
        width: parent.width - 40
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: qsTr("Connect to draw the work envelope from $130 / $131")
        color: Theme.dimInk
        font { family: Theme.handFamily; pointSize: 13 }
    }

    Item {
        id: envelope
        visible: root.known
        width: root.travelX * root.scale
        height: root.travelY * root.scale
        anchors.centerIn: parent
        // Shift up so the dimension line under the envelope stays clear of the title block.
        anchors.verticalCenterOffset: -20

        Rectangle {
            anchors.fill: parent
            color: "transparent"
            border.color: Theme.ink
            border.width: Theme.lineStrong
        }
        // X dimension line above the envelope.
        Row {
            anchors { bottom: parent.top; bottomMargin: 14; horizontalCenter: parent.horizontalCenter }
            width: parent.width
            spacing: 6
            Rectangle { width: (parent.width - xDim.width) / 2 - 6; height: 1; color: Theme.faintInk; anchors.verticalCenter: parent.verticalCenter }
            Text {
                id: xDim
                text: "X " + root.travelX.toFixed(0) + " MM · $130"
                color: Theme.dimInk
                font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1 }
            }
            Rectangle { width: (parent.width - xDim.width) / 2 - 6; height: 1; color: Theme.faintInk; anchors.verticalCenter: parent.verticalCenter }
        }
        // Y dimension line right of the envelope.
        Column {
            anchors { left: parent.right; leftMargin: 14; verticalCenter: parent.verticalCenter }
            height: parent.height
            spacing: 6
            Rectangle { height: (parent.height - yDim.width) / 2 - 6; width: 1; color: Theme.faintInk; anchors.horizontalCenter: parent.horizontalCenter }
            Item {
                width: yDim.height; height: yDim.width
                Text {
                    id: yDim
                    anchors.centerIn: parent
                    rotation: 90
                    text: "Y " + root.travelY.toFixed(0) + " MM · $131"
                    color: Theme.dimInk
                    font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1 }
                }
            }
            Rectangle { height: (parent.height - yDim.width) / 2 - 6; width: 1; color: Theme.faintInk; anchors.horizontalCenter: parent.horizontalCenter }
        }
        // Machine zero (home) at the top-right corner.
        Item {
            x: parent.width; y: 0
            Rectangle { x: -22; y: -0.5; width: 44; height: 1; color: Theme.ink }
            Rectangle { x: -0.5; y: -22; width: 1; height: 44; color: Theme.ink }
            Rectangle { x: -12; y: -12; width: 24; height: 24; radius: 12; color: "transparent"; border.color: Theme.ink; border.width: Theme.line }
            Text {
                anchors { right: parent.left; rightMargin: 16; top: parent.top; topMargin: 8 }
                text: qsTr("machine zero (home)")
                color: Theme.ink
                font { family: Theme.handFamily; pointSize: 11 }
            }
        }
        // Tool position.
        Item {
            visible: GrblEngine.grblStatus.isValid
            x: parent.width + GrblEngine.grblStatus.mPos.x * root.scale
            y: -GrblEngine.grblStatus.mPos.y * root.scale
            Rectangle { x: -7; y: -7; width: 14; height: 14; radius: 7; color: Theme.ink }
            Rectangle { x: -14; y: -0.5; width: 28; height: 1; color: Theme.ink }
            Rectangle { x: -0.5; y: -14; width: 1; height: 28; color: Theme.ink }
        }
    }

    // Drawing title block.
    Rectangle {
        anchors { right: parent.right; bottom: parent.bottom }
        width: 300
        height: titleColumn.height
        color: Theme.paper
        border.color: Theme.ink
        border.width: Theme.line
        Column {
            id: titleColumn
            width: parent.width
            Text {
                leftPadding: 10; topPadding: 4; bottomPadding: 4
                text: "QtGrbl CNC Controller"
                color: Theme.ink
                font { family: Theme.handFamily; pointSize: 14 }
            }
            Rectangle { width: parent.width; height: 1; color: Theme.ink }
            Row {
                Repeater {
                    model: [
                        { label: qsTr("STATUS"), value: GrblEngine.grblStatus.isValid ? GrblEngine.grblStatus.grblStateString.toUpperCase() : "—" },
                        { label: qsTr("UNITS"), value: GrblEngine.gcodeState.unitsModeString || "—" },
                        { label: qsTr("SHEET"), value: "1 / 1" }
                    ]
                    delegate: Rectangle {
                        required property var modelData
                        required property int index
                        width: titleColumn.width / 3
                        height: cell.height
                        color: "transparent"
                        Rectangle { visible: index > 0; width: 1; height: parent.height; color: Theme.ink }
                        Column {
                            id: cell
                            padding: 6
                            Text { text: modelData.label; color: Theme.dimInk; font { family: Theme.monoFamily; pointSize: Theme.captionFontSize; letterSpacing: 1 } }
                            Text { text: modelData.value; color: Theme.ink; font { family: Theme.monoFamily; pointSize: Theme.smallFontSize } }
                        }
                    }
                }
            }
        }
    }
}
