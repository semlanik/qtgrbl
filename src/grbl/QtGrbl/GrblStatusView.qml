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

import BlueprintTheme

// Work position (large) over machine position (small) per axis. Rows are whole
// grid cells: a caption row, then three cells for WPos and one for MPos.
BlueprintPanel {
    id: root
    title: qsTr("Position")
    note: qsTr("STATUS: %1").arg(GrblEngine.grblStatus.isValid ? GrblEngine.grblStatus.grblStateString.toUpperCase() : "—")
    width: parent ? parent.width : 0

    Column {
        width: parent.width
        Row {
            anchors.right: parent.right
            height: Theme.grid
            spacing: Theme.padding
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("WPOS")
                color: Theme.ink
                font { family: Theme.monoFamily; pointSize: Theme.smallFontSize; letterSpacing: 1.5 }
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("/ MPOS")
                color: Theme.dimInk
                font { family: Theme.monoFamily; pointSize: Theme.captionFontSize; letterSpacing: 1.5 }
            }
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: 3 * Theme.grid
            pointSize: 24
            color: Theme.ink
            value: GrblEngine.grblStatus.wPos.x
            labelText: "X"
            displayLabel: true
            isValid: GrblEngine.grblStatus.wPosKnown
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: Theme.grid
            pointSize: 12
            color: Theme.dimInk
            value: GrblEngine.grblStatus.mPos.x
            isValid: GrblEngine.grblStatus.mPosKnown
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: 3 * Theme.grid
            pointSize: 24
            color: Theme.ink
            value: GrblEngine.grblStatus.wPos.y
            labelText: "Y"
            displayLabel: true
            isValid: GrblEngine.grblStatus.wPosKnown
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: Theme.grid
            pointSize: 12
            color: Theme.dimInk
            value: GrblEngine.grblStatus.mPos.y
            isValid: GrblEngine.grblStatus.mPosKnown
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: 3 * Theme.grid
            pointSize: 24
            color: Theme.ink
            value: GrblEngine.grblStatus.wPos.z
            labelText: "Z"
            displayLabel: true
            isValid: GrblEngine.grblStatus.wPosKnown
        }
        DigitalNumberDisplay {
            // Up to ±9999.999: positions past 999 mm are values, not "no data".
            digitsBefore: 4
            width: parent.width
            height: Theme.grid
            pointSize: 12
            color: Theme.dimInk
            value: GrblEngine.grblStatus.mPos.z
            isValid: GrblEngine.grblStatus.mPosKnown
        }
    }
}
