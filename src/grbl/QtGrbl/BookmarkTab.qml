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
import QtQuick.Shapes
import QtQuick.Templates as T

import BlueprintTheme

// Bookmark tab that hides and shows a side panel: a filled ink ribbon, 2 x 2
// grid cells, with a swallowtail notch cut into its free end. The glyph points
// the way a click moves the panel.
T.AbstractButton {
    id: control
    // The side the ribbon is attached to; the notch is on the opposite end.
    property bool attachedLeft: true
    property string glyph

    width: 2 * Theme.grid
    height: 2 * Theme.grid
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    Accessible.role: Accessible.Button
    Accessible.name: text

    background: Shape {
        id: ribbon
        // Notch depth is half a cell; the stroke sits on the box edges like
        // DashedRect's, so the ribbon lines up with the grid.
        readonly property real d: Theme.grid / 2
        readonly property real w: control.width
        readonly property real h: control.height
        ShapePath {
            fillColor: control.down ? Theme.dimInk : Theme.ink
            strokeColor: control.visualFocus ? Theme.paper : Theme.ink
            strokeWidth: Theme.line
            joinStyle: ShapePath.MiterJoin
            startX: control.attachedLeft ? 0.5 : ribbon.w + 0.5
            startY: 0.5
            PathLine { x: control.attachedLeft ? ribbon.w + 0.5 : 0.5; y: 0.5 }
            PathLine { x: control.attachedLeft ? ribbon.w - ribbon.d + 0.5 : ribbon.d + 0.5; y: ribbon.h / 2 + 0.5 }
            PathLine { x: control.attachedLeft ? ribbon.w + 0.5 : 0.5; y: ribbon.h + 0.5 }
            PathLine { x: control.attachedLeft ? 0.5 : ribbon.w + 0.5; y: ribbon.h + 0.5 }
            PathLine { x: control.attachedLeft ? 0.5 : ribbon.w + 0.5; y: 0.5 }
        }
    }

    contentItem: Text {
        // Centred on the solid part of the ribbon, clear of the notch.
        leftPadding: control.attachedLeft ? 0 : Theme.grid / 2
        rightPadding: control.attachedLeft ? Theme.grid / 2 : 0
        text: control.glyph
        color: Theme.paper
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font { family: Theme.monoFamily; pointSize: Theme.fontSize + 1; weight: Font.DemiBold }
    }
}
