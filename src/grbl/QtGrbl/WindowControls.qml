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
import QtQuick.Controls

import BlueprintTheme

// Minimize, maximize/restore and close for the frameless main window, drawn
// as a toolbar of one-by-two-cell tool buttons with glyphs in the theme's ink.
ToolBar {
    id: root
    required property Window window
    readonly property bool maximized: window.visibility === Window.Maximized
                                      || window.visibility === Window.FullScreen

    // The style pads each side separately; the buttons fill the bar.
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0
    width: controls.width
    height: Theme.controlHeight

    component WindowButton: ToolButton {
        id: button
        width: Theme.controlHeight
        height: Theme.controlHeight
        padding: 0
        focusPolicy: Qt.TabFocus
        ToolTip.visible: hovered
        ToolTip.delay: 600
        ToolTip.text: Accessible.name
        // Glyph box: 10 px, centred, drawn in the button's text colour.
        default property alias glyph: glyphBox.data
        contentItem: Item {
            Item {
                id: glyphBox
                width: 10
                height: 10
                anchors.centerIn: parent
            }
        }
        readonly property color ink: button.icon.color
    }

    Row {
        id: controls
        WindowButton {
            id: minimizeButton
            objectName: "minimizeButton"
            Accessible.name: qsTr("Minimize")
            onClicked: root.window.showMinimized()
            Rectangle {
                y: parent.height - height
                width: parent.width
                height: Theme.lineStrong
                color: minimizeButton.ink
            }
        }
        WindowButton {
            id: maximizeButton
            objectName: "maximizeButton"
            Accessible.name: root.maximized ? qsTr("Restore") : qsTr("Maximize")
            onClicked: root.maximized ? root.window.showNormal() : root.window.showMaximized()
            // Maximize: one frame. Restore: a smaller frame with the top and
            // right edges of a second one showing behind it.
            Rectangle {
                x: 0
                y: root.maximized ? 3 : 0
                width: root.maximized ? parent.width - 3 : parent.width
                height: root.maximized ? parent.height - 3 : parent.height
                color: "transparent"
                border.color: maximizeButton.ink
                border.width: Theme.line
            }
            Rectangle {   // back frame, top edge
                visible: root.maximized
                x: 3; y: 0
                width: parent.width - 3; height: Theme.line
                color: maximizeButton.ink
            }
            Rectangle {   // back frame, right edge
                visible: root.maximized
                x: parent.width - width; y: 0
                width: Theme.line; height: parent.height - 3
                color: maximizeButton.ink
            }
        }
        WindowButton {
            id: closeButton
            objectName: "closeButton"
            Accessible.name: qsTr("Close")
            onClicked: root.window.close()
            Repeater {
                model: [45, -45]
                Rectangle {
                    required property int modelData
                    anchors.centerIn: parent
                    width: Math.SQRT2 * parent.width
                    height: Theme.lineStrong
                    rotation: modelData
                    antialiasing: true
                    color: closeButton.ink
                }
            }
        }
    }
}
