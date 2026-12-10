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

    // Scene-graph geometry: resizing moves vertices instead of repainting
    // a full-window canvas.
    BlueprintGrid {
        anchors.fill: parent
        visible: root.showGrid
        minorStep: root.minorStep
        majorStep: root.majorStep
        minorColor: Theme.gridMinor
        majorColor: Theme.gridMajor
    }
}
