.pragma library
.import QtQml as QtQml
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

// Durations for the Operation panel's note and File statistics. The module
// exports it as Duration (import QtGrbl).

function twoDigits(value) {
    return value < 10 ? "0" + value : String(value)
}

// Seconds as h:mm:ss with at least two digits of hours: 754 is "00:12:34".
function clock(seconds) {
    const total = Math.max(0, Math.floor(seconds))
    const hours = Math.floor(total / 3600)
    return twoDigits(hours) + ":" + twoDigits(Math.floor(total / 60) % 60) + ":"
            + twoDigits(total % 60)
}

// Durations from here on are only "> 99 h", without a finish time.
var Cap = 99 * 3600 // var: a const is not exported to the importing QML.

// A rough duration, in whole minutes: "≈ 25 min", "≈ 1 h 20 min", "≈ < 1 min";
// "> 99 h" from 99 hours on (see Cap).
function approximate(seconds) {
    if (!Number.isFinite(seconds) || seconds >= Cap)
        return qsTr("> 99 h")
    if (seconds < 60)
        return qsTr("≈ < 1 min")
    const minutes = Math.round(seconds / 60)
    const hours = Math.floor(minutes / 60)
    if (hours === 0)
        return qsTr("≈ %1 min").arg(minutes)
    if (minutes % 60 === 0)
        return qsTr("≈ %1 h").arg(hours)
    return qsTr("≈ %1 h %2 min").arg(hours).arg(minutes % 60)
}

// The wall-clock time `seconds` from now, in the locale's short time format.
function finishTime(seconds) {
    return new Date(Date.now() + seconds * 1000).toLocaleTimeString(Qt.locale(),
                                                                    QtQml.Locale.ShortFormat)
}
