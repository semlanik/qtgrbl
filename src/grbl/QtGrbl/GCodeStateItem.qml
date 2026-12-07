/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

import BlueprintTheme

// One label/value row of the G-code state panel: one grid row high, label
// dim, value in ink.
Item {
    id: root
    property string label
    property string value
    width: parent ? parent.width : 0
    height: Theme.grid
    Text {
        anchors.verticalCenter: parent.verticalCenter
        width: 7 * Theme.grid
        text: root.label
        color: Theme.dimInk
        font { family: Theme.monoFamily; pointSize: Theme.smallFontSize + 1 }
    }
    Text {
        anchors.verticalCenter: parent.verticalCenter
        x: 7 * Theme.grid
        width: root.width - x
        elide: Text.ElideRight
        text: root.value
        color: Theme.ink
        font { family: Theme.monoFamily; pointSize: Theme.fontSize - 1 }
    }
}
