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

#include "../ProbeControl/grblheightmap.h"
#include "../ProbeControl/grblmachinesnapshot.h"
#include "../machine/grbljobrules.h"
#include "../machine/machinetypes.h"
#include "grblgcodestatistics.h"

#include <QByteArray>
#include <QByteArrayList>
#include <QList>
#include <QPair>
#include <QString>

#include <atomic>

namespace QtGrbl {

// Job recovery (design: docs/superpowers/orchestrator/2026-12-20-job-recovery, §5.5): where a
// resumed job enters the file and what is sent before it. Pure functions, any thread.

// What the planner knows of the machine.
struct ResumeContext
{
    // False for the GUI's previews: no machine checks (soft limits, current Z, spindle,
    // homing, work zero), the frame lines show the axes without values.
    bool machineKnown = false;
    // The fresh snapshot as read, every WCS offset included (wcsOffsets).
    MachineSnapshot snapshot;
    bool homed = false; // Restoring the start frame needs it.
    // Compensated jobs: the map and its reference Z; nullptr otherwise.
    const HeightMap *map = nullptr;
    double referenceZ = 0;
};

struct ResumePlan
{
    bool valid = false;
    QString error; // The first refusal, translated; empty when valid.
    QList<QPair<int, QString>> warnings; // (source line, translated text)
    int startLine = 1; // The line resumed, after skipping blank/comment lines forward.
    int previousRetractLine = 0; // The last rapid Z-up line before startLine; 0 none.
    double defaultSafeZ = qQNaN(); // The highest rapid Z before startLine (work mm).
    GCodeModalState entry; // The state before startLine (nominal).
    double entryZ = qQNaN(); // The plunge target: entry Z, compensated when a map is given.
    QByteArrayList preamble; // Exactly what is sent first, in order.
    int prefixedLine = 0; // The source line that gets prefix; 0 none.
    QByteArray prefix; // "G2 " or "G3 ".
    // machineKnown only: the snapshot as it is once the preamble's frame lines ran (entry
    // WCS, its offset, the expected G92 and TLO), for compensationMatches() and
    // GCodeCompensator::transform(); and the frame at line 1 for JobStartReport.
    MachineSnapshot entrySnapshot;
    Numeric::Position lineOneG92{ };
    double lineOneTlo = 0;
};

// source: the file as read (grblLines() numbering). start: JobStart; isRecovery() from line
// 1 only checks the machine and restores the frame (design rule 0).
ResumePlan planResume(const QByteArray &source, const JobRules &rules, const JobStart &start,
                      const ResumeContext &context, const std::atomic_bool *cancel = nullptr);

struct NearestMove
{
    int line = 0;
    double distance = 0; // 3-D, mm
    double xyDistance = 0;
    double z = 0; // The move's Z nearest the point, work mm.
    GCodeMove::Kind kind = GCodeMove::None;
};

// Up to maxResults lines whose move passes nearest to point (work mm), ranked by 3-D
// distance, at most one per Z level (0.01 mm) so step-downs stay distinct; arcs on a
// polyline within 0.01 mm; moves with unknown ends skipped. The file starts in
// coordinateSystem; point is in the frame (WCS, G92, tool length) the file has at
// frameLine (a stop's acknowledged line; 0: the start frame), and only moves in that same
// frame are candidates: a line that may change the frame starts a new one. None when the
// command after frameLine changes the frame (GRBL may already report in its frame).
QList<NearestMove> findNearestMoves(const QByteArray &source, const JobRules &rules,
                                    int coordinateSystem, const Numeric::Position &point,
                                    int maxResults = 10,
                                    const std::atomic_bool *cancel = nullptr,
                                    int frameLine = 0);

} // namespace QtGrbl
