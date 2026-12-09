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

// The last connection or operation error, framed like the other panels. It
// stays until the next operation replaces or clears it. Always shown: without
// an error, dashes fill the note and the text.
BlueprintPanel {
    id: root
    property string connectionError
    readonly property string message: connectionError.length ? connectionError : GrblEngine.error
    readonly property string placeholder: "-----"
    objectName: "errorPanel"
    title: qsTr("Last error")
    note: connectionError.length ? qsTr("CONNECTION")
                                 : message.length ? qsTr("OPERATION") : placeholder

    Label {
        objectName: "operationMessage"
        width: parent.width
        wrapMode: Text.WordWrap
        color: root.message.length ? Theme.redPencil : Theme.dimInk
        text: root.message.length ? root.message : root.placeholder
    }
}
