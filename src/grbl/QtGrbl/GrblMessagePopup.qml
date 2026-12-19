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
import QtQuick.Controls

import QtGrbl
import BlueprintTheme

// The one popup for controller alarms and errors. A second condition never
// opens a second popup: the content is replaced by whichever was raised last,
// and the button acts on what is shown. When the shown condition clears and
// the other is still active (an error:9 is GRBL refusing commands during an
// alarm), the popup falls back to it; it closes when neither is active.
GrblPopup {
    id: root
    objectName: "messagePopup"
    // The serial transport; a property so tests can supply their own.
    property var serial: GrblSerial
    // "alarm", "error" or "" (closed).
    property string shown: ""

    accent: Theme.redPencil
    onClicked: shown === "alarm" ? serial.clearAlarm() : serial.clearError()

    function show(kind) {
        shown = kind
        if (kind === "alarm") {
            headerText = qsTr("Alarm(%1): %2").arg(serial.alarmCode).arg(GrblAlarmCodeMapper.getString(serial.alarmCode))
            detailsText = GrblAlarmCodeMapper.getDetails(serial.alarmCode)
            buttonText = qsTr("Clear alarm and reset")
            open()
        } else if (kind === "error") {
            headerText = qsTr("Error(%1): %2").arg(serial.errorCode).arg(GrblErrorCodeMapper.getString(serial.errorCode))
            detailsText = GrblErrorCodeMapper.getDetails(serial.errorCode)
            buttonText = qsTr("Clear error")
            open()
        } else {
            close()
        }
    }

    // The texts are set when shown: show them again when they change (a new language, the
    // controller's dialect or its enumerated texts arriving late).
    Connections {
        target: GrblAlarmCodeMapper
        function onChanged() {
            if (root.shown === "alarm")
                root.show(root.shown)
        }
    }
    Connections {
        target: GrblErrorCodeMapper
        function onChanged() {
            if (root.shown === "error")
                root.show(root.shown)
        }
    }

    Connections {
        target: root.serial
        function onAlarmCodeChanged() {
            if (root.serial.alarmCode !== 0)
                root.show("alarm")
            else if (root.shown === "alarm")
                root.show(root.serial.errorCode !== 0 ? "error" : "")
        }
        function onErrorCodeChanged() {
            if (root.serial.errorCode !== 0)
                root.show("error")
            else if (root.shown === "error")
                root.show(root.serial.alarmCode !== 0 ? "alarm" : "")
        }
    }
}
