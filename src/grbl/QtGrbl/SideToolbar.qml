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
// A bookmark tab on the inner edge hides the panel; while hidden the panel
// takes no width and the tab stays on the window edge to bring it back.
Item {
    id: root
    property int maxWidth
    property int minWidth: 200
    property alias content: _toolList.model
    property string position: "left" //might be left or right, better to use enum here
    property bool collapsed: false
    readonly property bool onLeft: position !== "right"
    readonly property int panelWidth: 26 * Theme.grid
    x: !onLeft && parent ? Theme.snap(parent.width - width) : 0
    y: 0
    // Above the drawing, so the tab overlaps the drawing frame.
    z: 1
    height: parent ? parent.height : 0
    width: collapsed ? 0 : panelWidth

    // Content from the first row below the main toolbar down to one empty
    // cell above the window's bottom edge; it scrolls if it is taller.
    Flickable {
        objectName: root.objectName + "Content"
        visible: !root.collapsed
        y: 3 * Theme.grid
        width: root.panelWidth
        height: Math.max(0, Theme.snap(root.height) - Theme.grid - y)
        contentWidth: width
        contentHeight: column.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        ScrollBar.vertical: ScrollBar {}
        Column {
            id: column
            x: Theme.grid
            width: root.panelWidth - 2 * Theme.grid
            // Two empty cells between sections.
            spacing: 2 * Theme.grid
            Repeater {
                id: _toolList
            }
        }
    }

    BookmarkTab {
        objectName: root.objectName + "Tab"
        // Hangs off the inner edge: right edge of the left panel, left edge of
        // the right one. With the panel collapsed that edge is the window's.
        x: root.onLeft ? root.width : -width
        y: 3 * Theme.grid
        attachedLeft: root.onLeft
        glyph: root.onLeft === root.collapsed ? ">" : "<"
        text: root.collapsed ? qsTr("Show panel") : qsTr("Hide panel")
        onClicked: root.collapsed = !root.collapsed
    }
}
