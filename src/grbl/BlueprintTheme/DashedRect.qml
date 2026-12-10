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
import QtQuick.Shapes

// Rectangle outline that can be dashed, like a hidden line on a drawing.
// Rectangle.border cannot dash, so disabled controls use this instead.
// The outline is drawn on the box's edges, not inside them: an item at x
// spanning width w strokes pixel columns x and x + w (one past its right
// edge), so a grid-sized item lines up with two grid lines and neighbouring
// items share a line.
// The Shape sits inside a plain Item: a Shape derives its implicit size from
// its path, and a path that follows the control's size would otherwise make
// the control's implicit size depend on itself (binding/polish loops).
Item {
    id: root
    property color strokeColor: Theme.ink
    property real strokeWidth: Theme.line
    property bool dashed: false
    property color fillColor: "transparent"

    // Solid outline: a plain Rectangle, sized so its border covers the same
    // pixels as the stroked path ([0, w] plus the stroke width).
    Rectangle {
        visible: !root.dashed
        width: root.width + root.strokeWidth
        height: root.height + root.strokeWidth
        color: root.fillColor
        border.color: root.strokeColor
        border.width: root.strokeWidth
    }
    // Dashed outline: only a Shape can dash. Loaded only while shown, so solid
    // and hidden outlines (button focus rings) carry no path geometry.
    Loader {
        anchors.fill: parent
        active: root.dashed && root.visible
        sourceComponent: Shape {
            ShapePath {
                strokeColor: root.strokeColor
                strokeWidth: root.strokeWidth
                fillColor: root.fillColor
                strokeStyle: ShapePath.DashLine
                dashPattern: [4, 3]
                joinStyle: ShapePath.MiterJoin
                PathRectangle {
                    x: root.strokeWidth / 2
                    y: root.strokeWidth / 2
                    width: root.width
                    height: root.height
                }
            }
        }
    }
}
