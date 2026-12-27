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
import QtQuick.Controls

import BlueprintTheme

// Side view of a tool with a marker per parameter (design 2026-12-27, "Drawing"). Not to scale:
// the shape follows the numbers only as far as it stays readable.
Item {
    id: root
    property string type // "vbit", "endmill", "drill" or empty
    property var values: ({ }) // numbers by code; a missing one is drawn at a typical size
    property string highlighted // the code being edited

    // Drawn on a sheet of this size, then scaled.
    readonly property size sheet: Qt.size(300, 432)
    readonly property real zoom: Math.min(width / sheet.width, height / sheet.height)
    implicitWidth: sheet.width
    implicitHeight: sheet.height

    // cx: axis; half, cut, tip: half widths of shank, cutter and tip; top and bottom of the tool.
    readonly property var shape: {
        const clamp = (value, low, high) => Math.max(low, Math.min(high, value))
        const ratio = (code, usual, low, high) => {
            const value = Number(values[code]) / Number(values["SD"])
            return isFinite(value) ? clamp(value, low, high) : usual
        }
        const angle = (usual, low, high) => {
            const value = Number(values["BA"])
            return clamp(value > 0 ? value : usual, low, high) / 2 * Math.PI / 180
        }
        const s = { cx: 155, half: 62, top: 64, bottom: 369, olX: 41, clX: 255 }
        if (type === "vbit") {
            s.angle = angle(60, 30, 130)
            s.tip = s.half * ratio("BT", 0.145, 0.08, 0.6)
            s.shoulder = s.bottom - (s.half - s.tip) / Math.tan(s.angle)
            s.apex = s.bottom + s.tip / Math.tan(s.angle)
            s.arc = Math.min(78, 0.8 * s.half / Math.sin(s.angle))
        } else if (type === "endmill") {
            s.cut = s.half * ratio("CD", 0.55, 0.25, 1.25)
            s.cutTop = 244
            s.edge = s.bottom
        } else if (type === "drill") {
            s.angle = angle(118, 60, 180)
            s.cut = s.half * ratio("CD", 0.42, 0.25, 1.25)
            s.cutTop = 224
            s.edge = s.bottom - s.cut / Math.tan(s.angle)
        }
        return s
    }
    // Where the codes stand.
    readonly property var markers: {
        const s = shape
        const middle = (s.top + s.bottom) / 2
        const shank = [{ code: "SD", x: s.cx, y: 20 }, { code: "OL", x: s.olX, y: middle }]
        if (type === "vbit")
            return shank.concat([{ code: "BA", x: s.cx, y: s.apex - s.arc - 17 },
                                 { code: "BT", x: s.cx + s.tip + 72, y: s.bottom + 38 }])
        if (type === "endmill")
            return shank.concat([{ code: "CL", x: s.clX, y: (s.cutTop + s.bottom) / 2 },
                                 { code: "CD", x: s.cx, y: s.bottom + 42 }])
        if (type === "drill")
            return shank.concat([{ code: "CL", x: s.clX, y: (s.cutTop + s.bottom) / 2 },
                                 { code: "CD", x: s.cx, y: s.bottom + 48 },
                                 { code: "BA", x: s.cx + s.cut / 2 + 72, y: s.bottom + 26 }])
        return []
    }

    onShapeChanged: canvas.requestPaint()
    onHighlightedChanged: canvas.requestPaint()
    Connections {
        target: Theme
        function onNameChanged() { canvas.requestPaint() }
    }

    Item {
        anchors.centerIn: parent
        width: root.sheet.width * root.zoom
        height: root.sheet.height * root.zoom

        Canvas {
            id: canvas
            anchors.fill: parent
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            onPaint: {
                const c = getContext("2d")
                c.reset()
                if (!root.type.length)
                    return
                c.scale(root.zoom, root.zoom)
                c.lineJoin = "round"
                const s = root.shape
                const colour = code => code === root.highlighted ? Theme.redPencilLine : Theme.ink

                function line(points, stroke, width, dash) {
                    c.setLineDash(dash ?? [])
                    c.strokeStyle = stroke
                    c.lineWidth = width ?? 1
                    c.beginPath()
                    points.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y))
                    c.stroke()
                }
                function body(points) {
                    c.setLineDash([])
                    c.beginPath()
                    points.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y))
                    c.closePath()
                    c.fillStyle = Theme.control
                    c.fill()
                    c.strokeStyle = Theme.ink
                    c.lineWidth = 2
                    c.stroke()
                }
                // Its tip at x, y, pointing along the angle.
                function arrow(x, y, angle, fill) {
                    c.beginPath()
                    c.moveTo(x, y)
                    for (const side of [0.3, -0.3])
                        c.lineTo(x - 10 * Math.cos(angle + side), y - 10 * Math.sin(angle + side))
                    c.closePath()
                    c.fillStyle = fill
                    c.fill()
                }
                // Between y1 and y2 at x, from the body's edges at from1 and from2.
                function vertical(code, x, y1, y2, from1, from2) {
                    const beyond = x < from1 ? -6 : 6
                    line([[from1, y1], [x + beyond, y1]], Theme.dimInk)
                    line([[from2, y2], [x + beyond, y2]], Theme.dimInk)
                    const middle = (y1 + y2) / 2 // the code stands there
                    line([[x, y1], [x, middle - 12]], colour(code))
                    line([[x, middle + 12], [x, y2]], colour(code))
                    arrow(x, y1, -Math.PI / 2, colour(code))
                    arrow(x, y2, Math.PI / 2, colour(code))
                }
                function horizontal(code, y, x1, x2, from) {
                    for (const x of [x1, x2])
                        line([[x, from], [x, y + (y < from ? -6 : 6)]], Theme.dimInk)
                    line([[x1, y], [x2, y]], colour(code))
                    arrow(x1, y, Math.PI, colour(code))
                    arrow(x2, y, 0, colour(code))
                }
                function leader(code, x, y, fromX, fromY) {
                    line([[fromX, fromY], [x, y]], colour(code), 1.5)
                    arrow(x, y, Math.atan2(y - fromY, x - fromX), colour(code))
                }
                // With a break: the length is not to scale.
                function shank(bottom) {
                    body([[s.cx - s.half, s.top], [s.cx + s.half, s.top],
                          [s.cx + s.half, bottom], [s.cx - s.half, bottom]])
                    const y = s.top + 45
                    const wave = d => [[s.cx - s.half - 6, y + 6 + d], [s.cx - s.half / 3, y - 4 + d],
                                       [s.cx + s.half / 3, y + 6 + d], [s.cx + s.half + 6, y - 4 + d]]
                    c.beginPath()
                    wave(0).concat(wave(9).reverse())
                           .forEach(([px, py], i) => i ? c.lineTo(px, py) : c.moveTo(px, py))
                    c.closePath()
                    c.save()
                    c.globalCompositeOperation = "destination-out"
                    c.fillStyle = "black"
                    c.fill()
                    c.restore()
                    line(wave(0), Theme.ink)
                    line(wave(9), Theme.ink)
                }
                function cutter(outline, top, bottom) {
                    body(outline)
                    c.save()
                    c.beginPath()
                    outline.forEach(([x, y], i) => i ? c.lineTo(x, y) : c.moveTo(x, y))
                    c.closePath()
                    c.clip()
                    c.strokeStyle = Theme.dimInk
                    c.lineWidth = 1.5
                    const pitch = 48
                    for (let y = top - pitch; y < bottom + pitch; y += pitch / 2) {
                        c.beginPath()
                        c.moveTo(s.cx - s.cut, y + pitch)
                        c.bezierCurveTo(s.cx - s.cut / 3, y + pitch * 0.9, s.cx + s.cut / 3,
                                        y + pitch * 0.1, s.cx + s.cut, y)
                        c.stroke()
                    }
                    c.restore()
                }

                if (root.type === "vbit") {
                    shank(s.shoulder)
                    body([[s.cx - s.half, s.shoulder], [s.cx + s.half, s.shoulder],
                          [s.cx + s.tip, s.bottom], [s.cx - s.tip, s.bottom]])
                    line([[s.cx, s.shoulder], [s.cx, s.bottom]], Theme.dimInk, 1, [7, 4, 2, 4])
                    // Where the edges would meet: the angle is measured there.
                    line([[s.cx - s.tip, s.bottom], [s.cx, s.apex], [s.cx + s.tip, s.bottom]],
                         Theme.dimInk, 1, [3, 3])
                    c.setLineDash([])
                    c.strokeStyle = colour("BA")
                    c.lineWidth = 1.5
                    c.beginPath()
                    c.arc(s.cx, s.apex, s.arc, -Math.PI / 2 - s.angle, -Math.PI / 2 + s.angle)
                    c.stroke()
                    line([[s.cx - s.tip, s.bottom], [s.cx + s.tip, s.bottom]], colour("BT"), 4)
                    leader("BT", s.cx + s.tip - 2, s.bottom + 3, s.cx + s.tip + 54, s.bottom + 36)
                } else {
                    const slope = s.cutTop - 28
                    shank(slope)
                    body([[s.cx - s.half, slope], [s.cx + s.half, slope],
                          [s.cx + s.cut, s.cutTop], [s.cx - s.cut, s.cutTop]])
                    cutter([[s.cx - s.cut, s.cutTop], [s.cx + s.cut, s.cutTop], [s.cx + s.cut, s.edge],
                            [s.cx, s.bottom], [s.cx - s.cut, s.edge]], s.cutTop, s.bottom)
                    vertical("CL", s.clX, s.cutTop, s.bottom, s.cx + s.cut,
                             root.type === "drill" ? s.cx : s.cx + s.cut)
                    horizontal("CD", s.bottom + (root.type === "drill" ? 28 : 23),
                               s.cx - s.cut, s.cx + s.cut, s.edge)
                    if (root.type === "drill")
                        leader("BA", s.cx + s.cut / 2, (s.edge + s.bottom) / 2 + 1,
                               s.cx + s.cut / 2 + 54, s.bottom + 24)
                }
                horizontal("SD", 36, s.cx - s.half, s.cx + s.half, s.top)
                vertical("OL", s.olX, s.top, s.bottom, s.cx - s.half,
                         root.type === "vbit" ? s.cx - s.tip
                                              : root.type === "drill" ? s.cx : s.cx - s.cut)
            }
        }
        Repeater {
            model: root.markers
            Label {
                required property var modelData
                readonly property bool highlighted: modelData.code === root.highlighted
                objectName: "toolMarker-" + modelData.code
                x: modelData.x * root.zoom - width / 2
                y: modelData.y * root.zoom - height / 2
                leftPadding: 4
                rightPadding: 4
                text: modelData.code
                color: highlighted ? Theme.redPencil : Theme.ink
                font { family: Theme.monoFamily; bold: true; pixelSize: Math.round(17 * root.zoom) }
                // Inside the body, over the axis.
                background: Rectangle {
                    visible: root.type === "vbit" && modelData.code === "BA"
                    color: Theme.control
                }
            }
        }
    }
}
