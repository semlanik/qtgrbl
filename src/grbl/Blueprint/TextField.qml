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
import QtQuick.Controls.impl
import QtQuick.Controls.Basic.impl
import BlueprintTheme

T.TextField {
    id: control

    implicitWidth: Theme.snapUp(implicitBackgroundWidth + leftInset + rightInset
                                || Math.max(contentWidth, placeholder.implicitWidth) + leftPadding + rightPadding)
    implicitHeight: Theme.snapUp(Math.max(implicitBackgroundHeight + topInset + bottomInset,
                                          contentHeight + topPadding + bottomPadding,
                                          placeholder.implicitHeight + topPadding + bottomPadding))

    padding: 6
    leftPadding: padding + 4

    font.family: Theme.monoFamily
    font.pointSize: Theme.fontSize

    color: Theme.ink
    selectionColor: Theme.ink
    selectedTextColor: Theme.paper
    placeholderTextColor: Theme.dimInk
    verticalAlignment: TextInput.AlignVCenter
    opacity: enabled ? 1 : Theme.disabledOpacity

    ContextMenu.menu: TextEditingContextMenu {
        editor: control
    }

    PlaceholderText {
        id: placeholder
        x: control.leftPadding
        y: control.topPadding
        width: control.width - (control.leftPadding + control.rightPadding)
        height: control.height - (control.topPadding + control.bottomPadding)

        text: control.placeholderText
        font.family: Theme.monoFamily
        font.pointSize: Theme.fontSize
        color: Theme.dimInk
        verticalAlignment: control.verticalAlignment
        visible: !control.length && !control.preeditText && (!control.activeFocus || control.horizontalAlignment !== Qt.AlignHCenter)
        elide: Text.ElideRight
        renderType: control.renderType
    }

    background: DashedRect {
        implicitWidth: 13 * Theme.grid
        implicitHeight: Theme.controlHeight
        strokeColor: control.enabled ? Theme.ink : Theme.faintInk
        strokeWidth: control.activeFocus ? Theme.lineStrong : Theme.line
        dashed: !control.enabled
        fillColor: control.hovered && control.enabled ? Theme.controlHover : Theme.control
    }
}
