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

// Titled panel from the drawing: translucent navy, ink outline and a
// letter-spaced header with an optional right-hand note. The header is one
// grid row and the total height is rounded up to whole cells.
Item {
    id: root
    property string title
    property string note
    default property alias content: body.data
    property alias contentItem: body
    property int contentPadding: Theme.padding

    implicitHeight: Theme.snapUp(header.height + body.height + 2 * contentPadding)

    DashedRect {
        anchors.fill: parent
        fillColor: Theme.panel
    }
    Item {
        id: header
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: title.length || note.length ? Theme.grid : 0
        visible: height > 0
        Text {
            id: headerText
            objectName: "panelTitle"
            anchors { left: parent.left; leftMargin: root.contentPadding; verticalCenter: parent.verticalCenter }
            text: root.title.toUpperCase()
            color: Theme.ink
            font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
        }
        // Right-aligned in the room after the title; a longer note is elided.
        Text {
            objectName: "panelNote"
            anchors {
                left: headerText.right; leftMargin: root.contentPadding
                right: parent.right; rightMargin: root.contentPadding
                verticalCenter: parent.verticalCenter
            }
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideRight
            text: root.note
            color: Theme.dimInk
            font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
        }
        Rectangle {   // on the grid line below the header row
            anchors { left: parent.left; right: parent.right; top: parent.bottom }
            height: Theme.line
            color: Theme.ink
        }
    }
    Item {
        id: body
        anchors {
            left: parent.left; right: parent.right; top: header.bottom
            margins: root.contentPadding
        }
        height: childrenRect.height
    }
}
