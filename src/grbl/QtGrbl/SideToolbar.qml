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
    property alias content: _toolList.model
    // Optional panel fixed to the bottom, under the content.
    property alias footer: _footer.sourceComponent
    property string position: "left" //might be left or right, better to use enum here
    property bool collapsed: false
    // Keeps the footer shown, inside the window, while the panel is collapsed
    // (an operation in progress, an error to read).
    property bool keepFooter: false
    readonly property bool onLeft: position !== "right"
    readonly property bool footerShown: _footer.item !== null && _footer.item.visible
                                         && _footer.item.height > 0
    readonly property int panelWidth: 26 * Theme.grid
    // Height of the content area. The panel does not scroll: the window's
    // minimum height keeps the content in it, and a section that should
    // take the rest (the work log) sizes itself from this.
    readonly property alias availableHeight: _content.height
    // Window height that shows all of the content as it is.
    readonly property int naturalHeight: heightFor(column.height)

    // Window height whose content area is contentHeight tall: the content
    // starts on the third row and ends one empty cell above the bottom edge,
    // or two cells above the footer, which ends one cell above it.
    function heightFor(contentHeight) {
        return 3 * Theme.grid + contentHeight
                + (footerShown ? 3 * Theme.grid + _footer.item.height : Theme.grid)
    }
    x: !onLeft && parent ? Theme.snap(parent.width - width) : 0
    y: 0
    // Above the drawing, so the tab overlaps the drawing frame.
    z: 1
    height: parent ? parent.height : 0
    width: collapsed ? 0 : panelWidth

    // Content from the first row below the main toolbar down to one empty
    // cell above the window's bottom edge, or two cells above a visible
    // footer.
    Item {
        id: _content
        objectName: root.objectName + "Content"
        visible: !root.collapsed
        y: 3 * Theme.grid
        width: root.panelWidth
        height: Math.max(0, (footerShown ? _footer.y - 2 * Theme.grid
                                         : Theme.snap(root.height) - Theme.grid) - y)
        clip: true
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

    Loader {
        id: _footer
        objectName: root.objectName + "Footer"
        visible: !root.collapsed || root.keepFooter
        // Collapsed on the right, the panel is a zero-width edge: lay the
        // footer over the drawing where the panel was.
        x: root.collapsed && !root.onLeft ? Theme.grid - root.panelWidth : Theme.grid
        width: root.panelWidth - 2 * Theme.grid
        // Ends one empty cell above the window's bottom edge.
        y: Theme.snap(root.height) - Theme.grid - height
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
