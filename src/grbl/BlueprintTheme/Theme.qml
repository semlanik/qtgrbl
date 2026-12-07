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
import QtCore

// Palette and type of the drafting look. Three palettes share the same grid,
// fonts and shapes:
//   blueprint  white ink on blue paper (cyanotype), the default;
//   dark       light ink on graphite;
//   light      dark blue ink on off-white paper (a whiteprint).
// The colour names are roles, not hues: "ink" draws lines and text, "paper" is
// the ground and the text on ink-filled controls, "red pencil" marks alarms.
QtObject {
    id: theme

    // Current palette name; change it with setTheme(). Saved between runs.
    readonly property string name: palettes[store.theme] ? store.theme : "blueprint"
    readonly property var names: ["blueprint", "dark", "light"]
    readonly property var titles: ({ blueprint: qsTr("Blueprint"), dark: qsTr("Dark"), light: qsTr("Light") })
    function setTheme(newName) {
        if (palettes[newName])
            store.theme = newName
    }

    readonly property var palettes: ({
        blueprint: {
            paper: "#1d4f91", paperDark: "#163e75", panel: Qt.rgba(10 / 255, 34 / 255, 72 / 255, 0.55),
            control: "#174380",
            ink: "#e8f1ff", dimInk: "#b9d0ee",
            redPencil: "#ffd2ad", redPencilLine: "#ffb37a",
            overlay: Qt.rgba(0.04, 0.13, 0.28, 0.6),
            wash: 0.16, gridMajor: 0.085, gridMinor: 0.035
        },
        dark: {
            paper: "#1b1e23", paperDark: "#14161a", panel: Qt.rgba(1, 1, 1, 0.035),
            control: "#24282e",
            ink: "#e4e7eb", dimInk: "#a7afba",
            redPencil: "#ffab8a", redPencilLine: "#ff8a5c",
            overlay: Qt.rgba(0, 0, 0, 0.6),
            wash: 0.12, gridMajor: 0.06, gridMinor: 0.027
        },
        light: {
            paper: "#f6f4ee", paperDark: "#ebe7dd", panel: Qt.rgba(1, 1, 1, 0.65),
            control: "#fdfcf9",
            ink: "#1d3a5f", dimInk: "#4b5f7a",
            redPencil: "#b33a12", redPencilLine: "#d4541f",
            overlay: Qt.rgba(29 / 255, 58 / 255, 95 / 255, 0.35),
            wash: 0.08, gridMajor: 0.10, gridMinor: 0.042
        }
    })
    readonly property var current: palettes[name]

    readonly property color paper: current.paper
    readonly property color paperDark: current.paperDark
    readonly property color panel: current.panel
    // Opaque fill of buttons, fields and switches: the grid stops at their edge.
    readonly property color control: current.control
    readonly property color controlHover: Qt.tint(control, wash)
    readonly property color ink: current.ink
    readonly property color dimInk: current.dimInk
    // Derived from ink, so every palette keeps the same hierarchy of lines.
    readonly property color faintInk: Qt.alpha(ink, 0.55)
    readonly property color wash: Qt.alpha(ink, current.wash)
    readonly property color gridMajor: Qt.alpha(ink, current.gridMajor)
    readonly property color gridMinor: Qt.alpha(ink, current.gridMinor)
    readonly property color redPencil: current.redPencil
    readonly property color redPencilLine: current.redPencilLine
    readonly property color overlay: current.overlay // behind popups

    // The choice lives in its own file in the app's config folder; the app sets
    // no organization name, so the default Settings location is not usable.
    property Settings store: Settings {
        location: StandardPaths.writableLocation(StandardPaths.AppConfigLocation) + "/appearance.ini"
        category: "appearance"
        property string theme: "blueprint"
    }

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
