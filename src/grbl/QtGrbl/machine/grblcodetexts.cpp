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

#include "grblcodetexts.h"

#include <QCoreApplication>

#include <array>
#include <string_view>

namespace QtGrbl {

namespace {

struct CodeEntry
{
    std::string_view message; // empty: GRBL 1.1 does not define the code
    std::string_view details;
};

// Marked for lupdate here, translated when read. The contexts stay the mappers' names, so the
// existing translations apply.
// clang-format off: one code per entry, kept as a table.
constexpr std::array ErrorTexts = {
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Expected command letter"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code words consist of a letter and a value. Letter was not found.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Bad number format"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Missing the expected G-code word value or numeric value format is not valid.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid statement"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' system command was not recognized or supported.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Value < 0"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Negative value received for an expected positive value.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Setting disabled"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Homing cycle failure. Homing is not enabled via settings.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Value < 3 usec"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Minimum step pulse time must be greater than 3usec.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "EEPROM read fail. Using defaults"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "An EEPROM read failed. Auto-restoring affected EEPROM to default values.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Not idle"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' command cannot be used unless Grbl is IDLE. Ensures smooth operation during a job.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code lock"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code commands are locked out during alarm or jog state.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Homing not enabled"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Soft limits cannot be enabled without homing also enabled.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line overflow"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Max characters per line exceeded. Received command line was not executed.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Step rate > 30kHz"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Grbl '$' setting value cause the step rate to exceed the maximum supported.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Check Door"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Safety door detected as opened and door state initiated.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line length exceeded"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Build info or startup line exceeded EEPROM line length limit. Line not stored.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Travel exceeded"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Jog target exceeds machine travel. Jog command has been ignored.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid jog command"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Jog command has no '=' or contains prohibited g-code.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Setting disabled"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Laser mode requires PWM output.") },
    CodeEntry{ }, // 18: not defined by GRBL 1.1 (report.h)
    CodeEntry{ }, // 19: not defined by GRBL 1.1 (report.h)
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unsupported command"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unsupported or invalid g-code command found in block.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Modal group violation"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "More than one g-code command from same modal group found in block.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Undefined feed rate"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Feed rate has not yet been set or is undefined.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:23"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code command in block requires an integer value.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:24"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "More than one g-code command that requires axis words found in block.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:25"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Repeated g-code word found in block.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:26"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "No axis words found in block for g-code command or current modal state which requires them.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:27"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Line number value is invalid.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:28"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G-code command is missing a required value word.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:29"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G59.x work coordinate systems are not supported.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:30"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G53 only allowed with G0 and G1 motion modes.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:31"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Axis words found in block when no command or current modal state uses them.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:32"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G2 and G3 arcs require at least one in-plane axis word.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:33"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Motion command target is invalid.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:34"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Arc radius value is invalid.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:35"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G2 and G3 arcs require at least one in-plane offset word.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:36"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Unused value words found in block.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:37"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "G43.1 dynamic tool length offset is not assigned to configured tool length axis.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Invalid gcode ID:38"),
               QT_TRANSLATE_NOOP("GrblErrorCodeMapper", "Tool number greater than max supported value.") },
};

constexpr std::array AlarmTexts = {
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Hard limit triggered"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Machine position is likely lost due to sudden and immediate halt. Re-homing is highly recommended.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "G-code motion target exceeds machine travel"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Machine position safely retained. Alarm may be unlocked.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Reset while in motion"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Grbl cannot guarantee position. Lost steps are likely. Re-homing is highly recommended.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "The probe is not in the expected initial state before starting probe cycle, where G38.2 and G38.3 is not triggered and G38.4 and G38.5 is triggered.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Probe did not contact the workpiece within the programmed travel for G38.2 and G38.4.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Reset during active homing cycle.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Safety door was opened during active homing cycle.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Cycle failed to clear limit switch when pulling off. Try increasing pull-off setting or check wiring.") },
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Could not find limit switch within search distance. Defined as `1.5 * max_travel` on search and `5 * pulloff` on locate phases.") },
    // EXEC_ALARM_HOMING_FAIL_DUAL_APPROACH (grbl/system.h, doc/csv/alarm_codes_en_US.csv).
    CodeEntry{ QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Homing fail"),
               QT_TRANSLATE_NOOP("GrblAlarmCodeMapper", "Second dual axis limit switch failed to trigger within configured search distance after first. Try increasing trigger fail distance or check wiring.") },
};
// clang-format on

template <size_t Size>
std::optional<CodeText> lookup(const std::array<CodeEntry, Size> &table, int code,
                               const char *context)
{
    if (code < 1 || size_t(code) > Size)
        return std::nullopt;
    const CodeEntry &entry = table[size_t(code) - 1];
    if (entry.message.empty())
        return std::nullopt;
    return CodeText{ QCoreApplication::translate(context, entry.message.data()),
                     QCoreApplication::translate(context, entry.details.data()) };
}

} // namespace

std::optional<CodeText> grblErrorText(int code)
{
    return lookup(ErrorTexts, code, "GrblErrorCodeMapper");
}

std::optional<CodeText> grblAlarmText(int code)
{
    return lookup(AlarmTexts, code, "GrblAlarmCodeMapper");
}

} // namespace QtGrbl
