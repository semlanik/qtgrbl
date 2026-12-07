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

    // Pill switch (option B of the toggle sheet): a fully rounded 3 x 2-cell
    // track with a round knob. Off: outlined track, ink knob, an "O" mark in
    // the free part. On: ink track, paper knob, an "I" mark. The marks give
    // the state without relying on the knob's position. Disabled: dashed.
    indicator: Item {
        id: indicator
        implicitWidth: 3 * Theme.grid
        implicitHeight: Theme.controlHeight

        x: control.text ? (control.mirrored ? control.width - width - control.rightPadding : control.leftPadding) : control.leftPadding + (control.availableWidth - width) / 2
        y: control.topPadding + (control.availableHeight - height) / 2

        readonly property real knobInset: 4
        // The I/O mark sits in the free space beside the knob, 12 px in from
        // the track's end (the knob covers 4-28 of the 48 px track).
        readonly property bool markOnLeft: control.checked !== control.mirrored
        readonly property real markCentre: markOnLeft ? 12 : width - 12

        Shape {
            anchors.fill: parent
            // The default (geometry) renderer draws curves without
            // antialiasing: the pill's ends come out stair-stepped on screen.
            // The curve renderer antialiases solid and dashed strokes.
            preferredRendererType: Shape.CurveRenderer
            // Outline on the box edges, like DashedRect.
            ShapePath {
                strokeColor: control.enabled ? Theme.ink : Theme.faintInk
                strokeWidth: Theme.line
                strokeStyle: control.enabled ? ShapePath.SolidLine : ShapePath.DashLine
                dashPattern: [4, 3]
                fillColor: control.checked ? (control.enabled ? Theme.ink : Theme.faintInk)
                                           : control.hovered ? Theme.controlHover : Theme.control
                PathRectangle {
                    x: Theme.line / 2; y: Theme.line / 2
                    width: indicator.width; height: indicator.height
                    radius: indicator.height / 2
                }
            }
            // Keyboard focus: a dashed ring outside the track, as on buttons.
            ShapePath {
                strokeColor: control.visualFocus ? Theme.ink : "transparent"
                strokeWidth: Theme.line
                strokeStyle: ShapePath.DashLine
                dashPattern: [4, 3]
                fillColor: "transparent"
                PathRectangle {
                    x: -2.5; y: -2.5
                    width: indicator.width + 6; height: indicator.height + 6
                    radius: indicator.height / 2 + 3
                }
            }
        }

        // "I" (on) and "O" (off), the IEC power marks.
        Rectangle {
            // Hidden while pressed: the stretched knob would cover it.
            visible: control.checked && !control.down
            x: indicator.markCentre - width / 2
            y: (indicator.height - height) / 2
            width: 2
            height: 12
            color: Theme.paper
        }
        Rectangle {
            visible: !control.checked && !control.down
            x: indicator.markCentre - width / 2
            y: (indicator.height - height) / 2
            width: 11
            height: 11
            radius: width / 2
            color: "transparent"
            border.color: control.enabled ? Theme.ink : Theme.faintInk
            border.width: 1.5
        }

        Rectangle {
            id: knob
            // Rest position of a 24 px knob. Only this is animated: its target
            // depends on the state alone, so the slide never re-aims mid-way
            // (animating x against a changing width made it bounce).
            readonly property real restWidth: 24
            property real restX: indicator.knobInset + control.visualPosition
                                 * (indicator.width - restWidth - 2 * indicator.knobInset)
            Behavior on restX {
                enabled: !control.down
                SmoothedAnimation { velocity: 200 }
            }
            // While pressed the knob stretches toward the middle of the track,
            // like a finger pushing it; released, it is its rest size at once.
            readonly property real stretch: control.down ? 4 : 0
            readonly property bool onRight: restX > (indicator.width - restWidth) / 2
            width: restWidth + stretch
            x: onRight ? restX - stretch : restX
            height: indicator.height - 2 * indicator.knobInset
            radius: height / 2
            y: indicator.knobInset
            color: control.checked ? Theme.paper : (control.enabled ? Theme.ink : Theme.faintInk)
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
