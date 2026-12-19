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
#include "grblerrorcodemapper.h"

#include <QCoreApplication>

namespace {
struct ErrorCodeMapping
{
    std::string_view errorString;
    std::string_view details;
};

// Marked for lupdate here, translated when read.
// clang-format off: one code per entry, kept as a table.
std::array ErrorCodeMappings = {
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Expected command letter"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code words consist of a letter and a value. Letter was not found.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Bad number format"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Missing the expected G-code word value or numeric value format is not valid.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid statement"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' system command was not recognized or supported.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Value < 0"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Negative value received for an expected positive value.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Setting disabled"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Homing cycle failure. Homing is not enabled via settings.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Value < 3 usec"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Minimum step pulse time must be greater than 3usec.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "EEPROM read fail. Using defaults"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "An EEPROM read failed. Auto-restoring affected EEPROM to default values.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Not idle"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' command cannot be used unless Grbl is IDLE. Ensures smooth operation during a job.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code lock"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code commands are locked out during alarm or jog state.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Homing not enabled"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Soft limits cannot be enabled without homing also enabled.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line overflow"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Max characters per line exceeded. Received command line was not executed.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Step rate > 30kHz"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' setting value cause the step rate to exceed the maximum supported.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Check Door"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Safety door detected as opened and door state initiated.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line length exceeded"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Build info or startup line exceeded EEPROM line length limit. Line not stored.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Travel exceeded"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Jog target exceeds machine travel. Jog command has been ignored.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid jog command"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Jog command has no '=' or contains prohibited g-code.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Setting disabled"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Laser mode requires PWM output.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unknown"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unknown")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unknown"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unknown")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unsupported command"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unsupported or invalid g-code command found in block.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Modal group violation"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "More than one g-code command from same modal group found in block.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Undefined feed rate"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Feed rate has not yet been set or is undefined.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:23"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code command in block requires an integer value.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:24"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "More than one g-code command that requires axis words found in block.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:25"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Repeated g-code word found in block.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:26"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "No axis words found in block for g-code command or current modal state which requires them.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:27"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line number value is invalid.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:28"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code command is missing a required value word.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:29"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G59.x work coordinate systems are not supported.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:30"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G53 only allowed with G0 and G1 motion modes.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:31"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Axis words found in block when no command or current modal state uses them.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:32"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G2 and G3 arcs require at least one in-plane axis word.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:33"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Motion command target is invalid.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:34"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Arc radius value is invalid.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:35"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G2 and G3 arcs require at least one in-plane offset word.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:36"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unused value words found in block.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:37"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G43.1 dynamic tool length offset is not assigned to configured tool length axis.")},
    ErrorCodeMapping{QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:38"),
                     QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Tool number greater than max supported value.")},
};
// clang-format on

constexpr size_t ErrorCodeMax = ErrorCodeMappings.size();
}
GrblErrorCodeMapper::GrblErrorCodeMapper(QObject *parent) : QObject(parent)
{
}

QString GrblErrorCodeMapper::getString(int errorCode) const
{
    // Codes outside GRBL 1.1's table come from other firmware (e.g. grblHAL).
    if (errorCode < 1 || size_t(errorCode) > ErrorCodeMax)
        return QCoreApplication::translate("GrblErrorCodeMapper", "Unknown error");
    return QCoreApplication::translate("GrblErrorCodeMapper",
                                       ErrorCodeMappings[errorCode - 1].errorString.data());
}

QString GrblErrorCodeMapper::getDetails(int errorCode) const
{
    if (errorCode < 1 || size_t(errorCode) > ErrorCodeMax) {
        return QCoreApplication::translate("GrblErrorCodeMapper",
                                           "Error %1 is not described by GRBL 1.1. See the "
                                           "controller firmware documentation.")
            .arg(errorCode);
    }
    return QCoreApplication::translate("GrblErrorCodeMapper",
                                       ErrorCodeMappings[errorCode - 1].details.data());
}

// Wave 0 stubs (contract only).

void GrblErrorCodeMapper::setDialect(const QtGrbl::GrblDialect *) { }

void GrblErrorCodeMapper::setDescriptions(const QtGrbl::CodeDescriptions &) { }

void GrblErrorCodeMapper::clearDescriptions() { }
