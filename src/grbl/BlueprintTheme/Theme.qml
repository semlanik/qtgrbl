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
pragma Singleton
import QtQuick

// Blueprint (cyanotype) palette and type. White ink on blue paper; a light
// orange "red pencil" is the only other hue, reserved for alarms and resets.
QtObject {
    readonly property color paper: "#1d4f91"
    readonly property color paperDark: "#163e75"
    readonly property color panel: Qt.rgba(10 / 255, 34 / 255, 72 / 255, 0.55)
    readonly property color ink: "#e8f1ff"
    readonly property color dimInk: "#b9d0ee"
    readonly property color faintInk: Qt.rgba(232 / 255, 241 / 255, 1, 0.55)
    readonly property color wash: Qt.rgba(232 / 255, 241 / 255, 1, 0.16)
    readonly property color gridMajor: Qt.rgba(232 / 255, 241 / 255, 1, 0.14)
    readonly property color gridMinor: Qt.rgba(232 / 255, 241 / 255, 1, 0.06)
    readonly property color redPencil: "#ffd2ad"
    readonly property color redPencilLine: "#ffb37a"
    readonly property color overlay: Qt.rgba(0.04, 0.13, 0.28, 0.6) // behind popups

    readonly property int line: 1
    readonly property int lineStrong: 2
    // Drafting grid. Everything with a visible edge sits on it: positions and
    // sizes are whole cells, counted from the window's top-left corner.
    readonly property int grid: 16
    readonly property int majorGrid: 5 * grid
    readonly property int controlHeight: 2 * grid
    readonly property int padding: grid / 2   // text inset inside a cell
    readonly property real disabledOpacity: 0.55

    readonly property string monoFamily: "IBM Plex Mono"
    readonly property string handFamily: "Architects Daughter"
    readonly property string lcdFamily: "DSEG14 Classic"
    readonly property int fontSize: 10        // points
    readonly property int smallFontSize: 8    // panel headers, letter-spaced
    readonly property int captionFontSize: 7  // cell captions under headers
    readonly property int iconSize: 20

    // Round a length or coordinate down / up to whole grid cells.
    function snap(value) { return Math.floor(value / grid) * grid }
    function snapUp(value) { return Math.ceil(value / grid) * grid }
}
