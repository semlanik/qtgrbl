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
#include "grblalarmcodemapper.h"

#include <QCoreApplication>

namespace {
struct AlarmCodeMapping
{
    std::string_view errorString;
    std::string_view details;
};

// Marked for lupdate here, translated when read.
// clang-format off: one code per entry, kept as a table.
std::array AlarmCodeMappings = {
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Hard limit triggered"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Machine position is likely lost due to sudden and immediate halt. Re-homing is highly recommended.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "G-code motion target exceeds machine travel"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Machine position safely retained. Alarm may be unlocked.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Reset while in motion"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Grbl cannot guarantee position. Lost steps are likely. Re-homing is highly recommended.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "The probe is not in the expected initial state before starting probe cycle, where G38.2 and G38.3 is not triggered and G38.4 and G38.5 is triggered.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe did not contact the workpiece within the programmed travel for G38.2 and G38.4.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Reset during active homing cycle.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Safety door was opened during active homing cycle.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Cycle failed to clear limit switch when pulling off. Try increasing pull-off setting or check wiring.")},
    AlarmCodeMapping{QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
                     QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Could not find limit switch within search distance. Defined as `1.5 * max_travel` on search and `5 * pulloff` on locate phases.")}
};
// clang-format on

constexpr size_t ErrorCodeMax = AlarmCodeMappings.size();
}
GrblAlarmCodeMapper::GrblAlarmCodeMapper(QObject *parent) : QObject(parent)
{
}

QString GrblAlarmCodeMapper::getString(int errorCode) const
{
    // Codes outside GRBL 1.1's table come from other firmware (e.g. grblHAL).
    if (errorCode < 1 || size_t(errorCode) > ErrorCodeMax)
        return QCoreApplication::translate("GrblAlarmCodeMapper", "Unknown alarm");
    return QCoreApplication::translate("GrblAlarmCodeMapper",
                                       AlarmCodeMappings[errorCode - 1].errorString.data());
}

QString GrblAlarmCodeMapper::getDetails(int errorCode) const
{
    if (errorCode < 1 || size_t(errorCode) > ErrorCodeMax) {
        return QCoreApplication::translate("GrblAlarmCodeMapper",
                                           "Alarm %1 is not described by GRBL 1.1. See the "
                                           "controller firmware documentation.")
            .arg(errorCode);
    }
    return QCoreApplication::translate("GrblAlarmCodeMapper",
                                       AlarmCodeMappings[errorCode - 1].details.data());
}

// Wave 0 stubs (contract only).

void GrblAlarmCodeMapper::setDialect(const QtGrbl::GrblDialect *) { }

void GrblAlarmCodeMapper::setDescriptions(const QtGrbl::CodeDescriptions &) { }

void GrblAlarmCodeMapper::clearDescriptions() { }
