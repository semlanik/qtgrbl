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

#include "grbljobrules.h"

#include "qtgrblcommon.h"

#include <initializer_list>

namespace QtGrbl {

namespace {
// The statistics keep one bit per group, so groups stay below 32. GRBL's numbers where
// GRBL has the group (gcode.h MODAL_GROUP_*); grblHAL's extra groups follow the design.
constexpr int NonModalGroup = 0;
constexpr int MotionGroup = 1;
// M6: grblHAL changes tools (it reports M6 in [GC:], research.md); GRBL 1.1 has no M6.
constexpr int ToolChangeGroup = 6;
constexpr int ToolLengthGroup = 8;
constexpr int ReturnModeGroup = 10;
constexpr int ScalingGroup = 11;
constexpr int CoordinateSystemGroup = 12;
constexpr int ControlModeGroup = 13;
constexpr int OverrideGroup = 19;
// M62-M68 change no modal state (non-modal, design §6), yet grblHAL takes one of them per
// block (its user-defined M group), so they get a group of their own. Group 0 (the
// non-modal G codes, sharing the statistics' bit mask) would make "G53 G0 Z0 M62 P1" a
// conflict, which it is not.
constexpr int OutputControlGroup = 20;

void insert(QHash<int, int> &groups, std::initializer_list<int> codes, int group)
{
    for (const int code : codes)
        groups.insert(code, group);
}
} // namespace

// GRBL 1.1h (gcode.c:145-290). M7 stays accepted: ENABLE_M7 is a standard compile option
// and QtGrbl's modal state already shows mist coolant.
JobRules grbl11JobRules()
{
    JobRules rules;
    rules.dialectName = QStringLiteral("GRBL 1.1");
    rules.lineLimit = GrblLineBufferChars;
    rules.commandLimit = int(GrblMaxCommandLineSize);
    auto &g = rules.gModalGroups;
    insert(g, { 40, 100, 280, 281, 300, 301, 530, 920, 921 }, NonModalGroup);
    insert(g, { 0, 10, 20, 30, 382, 383, 384, 385, 800 }, MotionGroup);
    insert(g, { 170, 180, 190 }, 2); // Plane
    insert(g, { 900, 910 }, 3); // Distance
    insert(g, { 911 }, 4); // Arc IJK distance
    insert(g, { 930, 940 }, 5); // Feed rate mode
    insert(g, { 200, 210 }, 6); // Units
    insert(g, { 400 }, 7); // Cutter compensation off
    insert(g, { 431, 490 }, ToolLengthGroup);
    insert(g, { 540, 550, 560, 570, 580, 590 }, CoordinateSystemGroup);
    insert(g, { 610 }, ControlModeGroup);
    auto &m = rules.mModalGroups;
    insert(m, { 0, 10, 20, 300 }, 16); // Stopping
    insert(m, { 30, 40, 50 }, 17); // Spindle
    insert(m, { 70, 80, 90 }, 18); // Coolant
    rules.valueLetters = QStringLiteral("FIJKLNPRSTXYZ");
    return rules;
}

// Design §6 Job rules. The unmodelled codes are motion modes on grblHAL, so they are in
// gModalGroups too (group 1): a canned cycle and G0 on one line conflict, as they do on
// the controller; unmodelledCodes only tells the statistics not to measure them.
JobRules grblHalJobRules(const MachineIdentity &identity)
{
    JobRules rules = grbl11JobRules();
    rules.dialectName = QStringLiteral("grblHAL");
    // D12: the transport cap is the limit until grblHAL's line buffer is verified.
    rules.lineLimit = int(GrblMaxCommandLineSize);
    rules.commandLimit = int(GrblMaxCommandLineSize);
    auto &g = rules.gModalGroups;
    insert(g, { 591, 592, 593 }, CoordinateSystemGroup);
    insert(g, { 611, 640 }, ControlModeGroup);
    insert(g, { 430 }, ToolLengthGroup);
    insert(g, { 980, 990 }, ReturnModeGroup);
    insert(g, { 500, 510 }, ScalingGroup);
    const std::initializer_list<int> unmodelled{ 50,  51,  330, 730, 760, 810, 820,
                                                 830, 840, 850, 860, 870, 880, 890 };
    insert(g, unmodelled, MotionGroup);
    for (const int code : unmodelled)
        rules.unmodelledCodes.insert(code);
    auto &m = rules.mModalGroups;
    insert(m, { 60 }, ToolChangeGroup);
    insert(m, { 560 }, OverrideGroup);
    insert(m, { 620, 630, 640, 650, 660, 670, 680 }, OutputControlGroup);
    // E (M67/M68 value), H (G43 tool), Q (G64 tolerance, peck depth) and the extra axes.
    rules.valueLetters += QStringLiteral("EHQ");
    for (const QChar axis : identity.axes) {
        const QChar letter = axis.toUpper();
        if (letter >= u'A' && letter <= u'Z' && letter != u'G' && letter != u'M'
            && !rules.valueLetters.contains(letter)) {
            rules.valueLetters += letter;
        }
    }
    return rules;
}

} // namespace QtGrbl
