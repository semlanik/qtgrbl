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

// Theme choice at the top of the right panel: one checkable button per
// palette, side by side across the panel; the current one is filled.
Row {
    id: root
    height: Theme.controlHeight
    Repeater {
        model: Theme.names
        Button {
            required property string modelData
            required property int index
            objectName: "theme_" + modelData
            // Whole cells, spare cells to the first buttons; the last button
            // takes what is left.
            readonly property int cells: Math.floor(root.width / Theme.grid)
            readonly property int count: Theme.names.length
            function cellsBefore(i) {
                return i * Math.floor(cells / count) + Math.min(i, cells % count)
            }
            width: index < count - 1 ? (cellsBefore(index + 1) - cellsBefore(index)) * Theme.grid
                                     : root.width - cellsBefore(index) * Theme.grid
            text: Theme.titles[modelData]
            checkable: true
            checked: Theme.name === modelData
            // Keep the binding: the theme, not the click, decides what is checked.
            onClicked: { Theme.setTheme(modelData); checked = Qt.binding(() => Theme.name === modelData) }
            Accessible.name: qsTr("%1 theme").arg(text)
        }
    }
}
