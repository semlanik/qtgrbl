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

BlueprintPanel {
    title: qsTr("G-code state")
    note: GrblEngine.gcodeState.isValid ? "$G" : qsTr("NOT READ")
    width: parent ? parent.width : 0

    Column {
        width: parent.width
        GCodeStateItem { label: qsTr("MOTION"); value: GrblEngine.gcodeState.motionModeString }
        GCodeStateItem { label: qsTr("PLANE"); value: GrblEngine.gcodeState.planeSelectString }
        GCodeStateItem { label: qsTr("DISTANCE"); value: GrblEngine.gcodeState.distanceModeString }
        GCodeStateItem { label: qsTr("FEED MODE"); value: GrblEngine.gcodeState.feedRateModeString }
        GCodeStateItem { label: qsTr("UNITS"); value: GrblEngine.gcodeState.unitsModeString }
        GCodeStateItem { label: qsTr("TOOL OFFSET"); value: GrblEngine.gcodeState.toolLengthOffsetString }
        GCodeStateItem { label: qsTr("PROGRAM"); value: GrblEngine.gcodeState.programModeString }
        GCodeStateItem { label: qsTr("SPINDLE"); value: GrblEngine.gcodeState.spindleStateString }
        GCodeStateItem { label: qsTr("COOLANT"); value: GrblEngine.gcodeState.coolantStateString }
    }
}
