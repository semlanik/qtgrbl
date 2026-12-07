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
import BlueprintTheme

T.Switch {
    id: control

    implicitWidth: Theme.snapUp(Math.max(implicitBackgroundWidth + leftInset + rightInset,
                                         implicitContentWidth + leftPadding + rightPadding))
    implicitHeight: Theme.snapUp(Math.max(implicitBackgroundHeight + topInset + bottomInset,
                             implicitContentHeight + topPadding + bottomPadding,
                             implicitIndicatorHeight + topPadding + bottomPadding))

    font.family: Theme.monoFamily
    font.pointSize: Theme.fontSize

    padding: 0
    spacing: Theme.padding
    opacity: enabled ? 1 : Theme.disabledOpacity

    indicator: DashedRect {
        implicitWidth: 3 * Theme.grid
        implicitHeight: Theme.controlHeight

        x: control.text ? (control.mirrored ? control.width - width - control.rightPadding : control.leftPadding) : control.leftPadding + (control.availableWidth - width) / 2
        y: control.topPadding + (control.availableHeight - height) / 2

        Rectangle {
            readonly property real inset: (parent.height - height) / 2
            x: inset + control.visualPosition * (parent.width - width - 2 * inset)
            y: inset
            width: Theme.grid
            height: Theme.grid
            color: control.checked ? Theme.ink : "transparent"
            border.color: control.checked ? "transparent" : Theme.faintInk
            border.width: Theme.line

            Behavior on x {
                enabled: !control.down
                SmoothedAnimation { velocity: 200 }
            }
        }
    }

    contentItem: CheckLabel {
        leftPadding: control.indicator && !control.mirrored ? control.indicator.width + control.spacing : 0
        rightPadding: control.indicator && control.mirrored ? control.indicator.width + control.spacing : 0

        text: control.text
        font.family: Theme.monoFamily
        font.pointSize: Theme.fontSize
        color: Theme.ink
    }
}
