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

// Column of tool panels along the left or right window edge. Its position,
// width and content margins are whole grid cells; the right-hand one is
// snapped to the last full cell rather than to the (arbitrary) window edge.
Item {
    id: root
    property int maxWidth
    property int minWidth: 200
    property alias headerText: _headerText.text
    property alias content: _toolList.model
    property string position: "left" //might be left or right, better to use enum here
    x: position === "right" && parent ? Theme.snap(parent.width - width) : 0
    y: 0
    height: parent ? parent.height : 0
    width: 26 * Theme.grid

    Row {
        id: _header
        height: Theme.controlHeight
        Text {
            id: _headerText //Should display active settings name
            anchors.verticalCenter: parent.verticalCenter
            color: Theme.ink
        }

        Button {
            text: "X"
        }
    }

    Column {
        anchors {
            top: _header.bottom
            topMargin: Theme.grid
            left: parent.left
            leftMargin: Theme.grid
            right: parent.right
            rightMargin: Theme.grid
        }
        spacing: Theme.grid
        Repeater {
            id: _toolList
        }
    }
}
