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
// The view itself sits on the grid, so local multiples of Theme.grid are grid
// lines. The envelope is sized in whole cells: X and Y scales may differ by
// up to one cell's worth, and the tool marker uses the per-axis scale.
Item {
    id: root
    // MPos in mm: GRBL reports inches with $13=1; the travel is always mm.
    readonly property real positionScale: GrblEngine.jog.reportInches ? 25.4 : 1
    readonly property real travelX: Math.max(Math.abs(GrblEngine.jog.xUpperLimit), Math.abs(GrblEngine.jog.xLowerLimit))
    readonly property real travelY: Math.max(Math.abs(GrblEngine.jog.yUpperLimit), Math.abs(GrblEngine.jog.yLowerLimit))
    readonly property bool known: travelX > 0 && travelY > 0
    // Room for the dimension lines (right, top) and the title block (bottom).
    readonly property real fitScale: known ? Math.min((width - 10 * Theme.grid) / travelX,
                                                      (height - 12 * Theme.grid) / travelY) : 0
    readonly property int envelopeWidth: Math.max(Theme.grid, Theme.snap(travelX * fitScale))
    readonly property int envelopeHeight: Math.max(Theme.grid, Theme.snap(travelY * fitScale))

    // The frame's stroke lies just outside the view's right and bottom edges
    // ([width, width + line]), as every outline here does: it is not clipped.
    DashedRect {
        anchors.fill: parent
        dashed: true
        strokeColor: Theme.faintInk
    }
    // A position beyond the travel (unhomed, or $130 too small) stays inside.
    Item {
        objectName: "envelopeClip"
        anchors.fill: parent
        clip: true
        Text {
            // Clear of the side panels' bookmark tabs, which hang over the
            // frame's first two cells.
            x: 3 * Theme.grid
            height: 2 * Theme.grid
            verticalAlignment: Text.AlignVCenter
            text: qsTr("work envelope — plan view")
            color: Theme.dimInk
            font { family: Theme.handFamily; pointSize: 12 }
        }
        Text {
            anchors.centerIn: parent
            visible: !root.known
            width: parent.width - 4 * Theme.grid
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: qsTr("Connect to draw the work envelope from $130 / $131")
            color: Theme.dimInk
            font { family: Theme.handFamily; pointSize: 13 }
        }

        // Dimension text breaks its line: paper behind the label hides the line
        // and the grid under it.
        component DimensionLabel: Rectangle {
            property alias text: label.text
            width: label.implicitWidth + Theme.grid
            height: Theme.grid
            color: Theme.paper
            Text {
                id: label
                anchors.centerIn: parent
                color: Theme.dimInk
                font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1 }
            }
        }

        Item {
            id: envelope
            visible: root.known
            width: root.envelopeWidth
            height: root.envelopeHeight
            // Machine zero (top-right corner) on a grid intersection; the envelope
            // sits a little above centre so its lower edge clears the title block.
            x: Theme.snap((root.width + width) / 2) - width
            y: Theme.snap((root.height - height) / 2 - Theme.grid)
            // Unknown travel (0): hidden, and no division by zero.
            readonly property real scaleX: root.known ? width / root.travelX : 0
            readonly property real scaleY: root.known ? height / root.travelY : 0

            DashedRect {
                anchors.fill: parent
                strokeWidth: Theme.lineStrong
            }
            // X dimension line one cell above the envelope.
            Item {
                y: -Theme.grid
                width: parent.width
                Rectangle { width: parent.width; height: Theme.line; color: Theme.faintInk }
                DimensionLabel {
                    anchors.centerIn: parent
                    text: qsTr("X %1 MM · $130").arg(root.travelX.toFixed(0))
                }
            }
            // Y dimension line one cell right of the envelope.
            Item {
                x: parent.width + Theme.grid
                height: parent.height
                Rectangle { width: Theme.line; height: parent.height; color: Theme.faintInk }
                DimensionLabel {
                    anchors.centerIn: parent
                    rotation: 90
                    text: qsTr("Y %1 MM · $131").arg(root.travelY.toFixed(0))
                }
            }
            // Machine zero (home) at the top-right corner: crosshair three cells
            // long, circle one cell in radius.
            Item {
                x: parent.width; y: 0
                Rectangle { x: -1.5 * Theme.grid; y: 0; width: 3 * Theme.grid; height: Theme.line; color: Theme.ink }
                Rectangle { x: 0; y: -1.5 * Theme.grid; width: Theme.line; height: 3 * Theme.grid; color: Theme.ink }
                Rectangle {
                    x: -Theme.grid; y: -Theme.grid
                    width: 2 * Theme.grid; height: 2 * Theme.grid; radius: Theme.grid
                    color: "transparent"
                    border.color: Theme.ink
                    border.width: Theme.line
                }
                Text {
                    anchors { right: parent.left; rightMargin: 2 * Theme.grid; top: parent.top }
                    height: 2 * Theme.grid
                    verticalAlignment: Text.AlignVCenter
                    text: qsTr("machine zero (home)")
                    color: Theme.ink
                    font { family: Theme.handFamily; pointSize: 11 }
                }
            }
            // Tool position: a measured value, so it is not snapped.
            Item {
                objectName: "toolMarker"
                visible: GrblEngine.grblStatus.mPosKnown
                x: parent.width + GrblEngine.grblStatus.mPos.x * root.positionScale * envelope.scaleX
                y: -GrblEngine.grblStatus.mPos.y * root.positionScale * envelope.scaleY
                Rectangle { x: -Theme.grid / 2; y: -Theme.grid / 2; width: Theme.grid; height: Theme.grid; radius: Theme.grid / 2; color: Theme.ink }
                Rectangle { x: -Theme.grid; y: 0; width: 2 * Theme.grid; height: Theme.line; color: Theme.ink }
                Rectangle { x: 0; y: -Theme.grid; width: Theme.line; height: 2 * Theme.grid; color: Theme.ink }
            }
        }

        // Drawing title block in the bottom-right corner: 18 x 4 cells, a title
        // row and a row of three 6-cell fields. It shares its right and bottom
        // lines with the view's frame.
        Item {
            id: titleBlock
            readonly property int cellWidth: 6 * Theme.grid
            x: root.width - width
            y: root.height - height
            width: 3 * cellWidth
            height: 4 * Theme.grid

            DashedRect {
                anchors.fill: parent
                fillColor: Theme.paper
            }
            Text {
                x: Theme.padding
                height: 2 * Theme.grid
                verticalAlignment: Text.AlignVCenter
                text: qsTr("QtGrbl CNC Controller")
                color: Theme.ink
                font { family: Theme.handFamily; pointSize: 14 }
            }
            Rectangle { y: 2 * Theme.grid; width: parent.width; height: Theme.line; color: Theme.ink }
            Repeater {
                model: [
                    { label: qsTr("STATUS"), value: GrblEngine.grblStatus.isValid ? GrblEngine.grblStatus.grblStateString.toUpperCase() : "—" },
                    { label: qsTr("UNITS"), value: !GrblEngine.gcodeState.isValid ? "—" : GrblEngine.gcodeState.unitsMode === GrblGCodeState.Inches ? qsTr("INCH") : qsTr("MM") },
                    { label: qsTr("SHEET"), value: "1 / 1" }
                ]
                delegate: Item {
                    required property var modelData
                    required property int index
                    x: index * titleBlock.cellWidth
                    y: 2 * Theme.grid
                    width: titleBlock.cellWidth
                    height: 2 * Theme.grid
                    Rectangle { visible: index > 0; width: Theme.line; height: parent.height; color: Theme.ink }
                    Text {
                        x: Theme.padding
                        height: Theme.grid
                        verticalAlignment: Text.AlignBottom
                        text: modelData.label
                        color: Theme.dimInk
                        font { family: Theme.monoFamily; pointSize: Theme.captionFontSize; letterSpacing: 1 }
                    }
                    Text {
                        x: Theme.padding
                        y: Theme.grid
                        height: Theme.grid
                        verticalAlignment: Text.AlignVCenter
                        text: modelData.value
                        color: Theme.ink
                        font { family: Theme.monoFamily; pointSize: Theme.smallFontSize }
                    }
                }
            }
        }
    }
}
