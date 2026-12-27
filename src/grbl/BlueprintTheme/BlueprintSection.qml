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

// Heading for a group of loose controls, matching the BlueprintPanel header
// (letter-spaced caption, ink rule) but without the panel box: the caption
// takes one grid row, the rule lies on the grid line under it, and the
// content starts one empty cell below the rule.
Item {
    id: root
    property string title
    property string note
    default property alias content: body.data
    // Where the content starts, below the heading.
    readonly property alias bodyY: body.y
    // A click on the heading asks for the other state (toggled); the owner
    // keeps it and names the click for screen readers.
    property bool collapsible: false
    property bool collapsed: false
    property string toggleName

    signal toggled()

    implicitHeight: collapsed ? header.height : body.y + body.height

    Item {
        id: header
        width: root.width
        height: Theme.grid
        Text {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter }
            text: root.title.toUpperCase()
            color: Theme.ink
            font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
            Accessible.role: Accessible.Heading
            Accessible.name: root.title
        }
        Text {
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            text: root.note
            color: Theme.dimInk
            font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
        }
        Rectangle {
            y: parent.height
            width: parent.width
            height: Theme.line
            color: Theme.ink
        }
    }
    Item {
        id: body
        y: header.height + Theme.grid
        width: root.width
        height: childrenRect.height
        visible: !root.collapsed
    }
    T.AbstractButton {
        objectName: root.objectName + "Toggle"
        width: root.width
        height: header.height
        visible: root.collapsible
        Accessible.name: root.toggleName
        onClicked: root.toggled()
    }
}
