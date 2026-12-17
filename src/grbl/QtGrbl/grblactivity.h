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

#pragma once

#include <QObject>
#include <QtQmlIntegration>

namespace QtGrbl {

// What GrblController is running, for the Operation panel and the dialogs:
// None while idle. Reported by GrblController::activityChanged() and shown by
// GrblEngine::activity (GrblEngine.busy is activity != None).
namespace GrblActivity {
Q_NAMESPACE
QML_NAMED_ELEMENT(GrblActivity)

enum Activity : quint8 {
    None,
    Job,       // Streaming the selected file (compensated or not).
    ProbeGrid, // The height-map scan.
    FindZero,  // Find Z 0.
    GoToPosition, // Travel to a saved position: Z to the top, then XY.
};
Q_ENUM_NS(Activity)
} // namespace GrblActivity

} // namespace QtGrbl
