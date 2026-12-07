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
import QtQuick.Templates as T
import BlueprintTheme

// Outline shared by the button-like controls: solid ink when enabled, a dashed
// "hidden line" when disabled, ink fill when pressed/checked, wash on hover,
// and a dashed ring outside the control for keyboard focus.
Item {
    id: root
    required property T.AbstractButton button
    property bool outlined: true
    property bool filled: button.down || button.checked

    implicitWidth: 64
    implicitHeight: Theme.controlHeight

    DashedRect {
        anchors.fill: parent
        visible: root.outlined || root.filled || root.button.hovered
        dashed: !root.button.enabled
        strokeColor: root.button.enabled ? Theme.ink : Theme.faintInk
        // Outlined buttons sit on an opaque control fill; flat ones stay clear.
        fillColor: root.filled ? Theme.ink
                   : root.outlined ? (root.button.hovered ? Theme.controlHover : Theme.control)
                   : root.button.hovered ? Theme.wash : "transparent"
    }
    DashedRect {
        anchors { fill: parent; margins: -3 }
        visible: root.button.visualFocus
        dashed: true
    }
}
