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

// Blueprint paper: plain blue with the drafting grid (Theme.grid / Theme.majorGrid).
// Lines sit on pixel columns/rows that are multiples of the step.
Rectangle {
    id: root
    property bool showGrid: true
    property int minorStep: Theme.grid
    property int majorStep: Theme.majorGrid
    color: Theme.paper

    Canvas {
        id: canvas
        anchors.fill: parent
        visible: root.showGrid
        // Painted once; repaint for a new size or a new palette.
        Connections {
            target: Theme
            function onNameChanged() { canvas.requestPaint() }
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const lines = (step, color) => {
                ctx.strokeStyle = color
                ctx.lineWidth = 1
                ctx.beginPath()
                for (let x = 0.5; x < width; x += step) { ctx.moveTo(x, 0); ctx.lineTo(x, height) }
                for (let y = 0.5; y < height; y += step) { ctx.moveTo(0, y); ctx.lineTo(width, y) }
                ctx.stroke()
            }
            lines(root.minorStep, Theme.gridMinor)
            lines(root.majorStep, Theme.gridMajor)
        }
    }
}
