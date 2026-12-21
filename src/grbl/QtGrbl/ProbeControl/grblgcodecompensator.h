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

#pragma once

#include "../JobControl/grblgcodestatistics.h"
#include "../machine/machinetypes.h"
#include "grblheightmap.h"
#include "grblmachinesnapshot.h"
#include "qtgrblcommon.h"
#include <QByteArrayList>

namespace QtGrbl {
class GCodeCompensator
{
public:
    struct Options
    {
        double referenceZ = 0;
        double maximumSegmentLength = 1; // mm
        double chordTolerance = 0.002; // mm, including surface approximation
        int maximumOutputLines = int(GrblMaximumJobLines);
        // Line limits (GRBL 1.1 by default); G59.1-G59.3 only if its G table has them.
        QtGrbl::JobRules rules;
        // Resume (job recovery design 2026-12-20 §5.3): the nominal (uncompensated) state
        // program starts in; its position must be inside the map, initial's need not be.
        // Unset: initial is the start, as for a whole job.
        std::optional<GCodeModalState> start;
    };
    // Transactional: on failure output is empty and no serial commands are sent.
    // sourceLines, when given, receives the 1-based line of program each output line comes
    // from (0 for generated lines such as the G21 G90 G94 header).
    static bool transform(const QByteArray &program, const HeightMap &map,
                          const MachineSnapshot &initial, const Options &options,
                          QByteArrayList &output, QString &error,
                          QList<int> *sourceLines = nullptr);
};
} // namespace QtGrbl
