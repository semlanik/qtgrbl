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

#include "grbljobresume.h"

#include "../machine/grblparsers.h"
#include "../qtgrblcommon.h"

#include <QCoreApplication>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace QtGrbl {

namespace {

QString tr(const char *text)
{
    return QCoreApplication::translate("GCodeResume", text);
}

// Frame values compare equal within this, mm (reports have three decimals).
constexpr double FrameTolerance = 1e-6;

// A side effect of a line before the entry, for the warnings.
struct LineEffect
{
    int line = 0;
    GCodeSideEffects effects;
};

// ---- Step S1 ------------------------------------------------------------------------------
// The first 1-based line at or after line that holds a command (grblLine() of it is not
// grblJobLineSkipped()); 0 when line < 1, past the last line, or no command follows.
int firstCommand(const QList<QByteArray> &lines, int line)
{
    if (line < 1 || line > lines.size())
        return 0;
    for (int n = line; n <= lines.size(); ++n) {
        if (!grblJobLineSkipped(grblLine(lines.at(n - 1))))
            return n;
    }
    return 0;
}

// Feeds lines 1 .. plan.startLine - 1 into a GCodeStatisticsBuilder (setJobRules(rules),
// setUnanchoredStart(startWcs)) and fills plan.entry, plan.defaultSafeZ,
// plan.previousRetractLine and effects. An error: cancelled, or M2/M30 before the entry.
QString scanToEntry(const QList<QByteArray> &lines, const JobRules &rules, int startWcs,
                    const std::atomic_bool *cancel, ResumePlan &plan,
                    QList<LineEffect> &effects)
{
    GCodeStatisticsBuilder builder;
    builder.setJobRules(rules);
    builder.setUnanchoredStart(startWcs);
    for (int n = 1; n < plan.startLine; ++n) {
        if (cancel && cancel->load())
            return tr("Cancelled.");
        const bool zKnown = builder.modal().known[2];
        const double z = builder.modal().position[2];
        builder.addLine(lines.at(n - 1));
        if (builder.lastSideEffects() != GCodeSideEffects{})
            effects.append(LineEffect{ n, builder.lastSideEffects() });
        const GCodeMove &move = builder.lastMove();
        if (move.kind == GCodeMove::Rapid && builder.modal().known[2]) {
            const double target = builder.modal().position[2];
            if (!std::isfinite(plan.defaultSafeZ) || target > plan.defaultSafeZ)
                plan.defaultSafeZ = target;
            if (!zKnown || target > z + 1e-9)
                plan.previousRetractLine = n;
        }
        if (builder.modal().programEnded) {
            return tr("The file ends (M2/M30) at line %1, before line %2.")
                .arg(n)
                .arg(plan.startLine);
        }
    }
    plan.entry = builder.modal();
    return { };
}

// ---- Step S2 ------------------------------------------------------------------------------
// The plunge target: entry Z, plus map(entry XY) - referenceZ for a compensated job; NaN
// when the entry XY is outside the map.
double entryHeight(const GCodeModalState &entry, const ResumeContext &context)
{
    if (context.map == nullptr)
        return entry.position[2];
    const double surface = context.map->interpolateBilinear(entry.position[0],
                                                            entry.position[1]);
    if (!std::isfinite(surface))
        return qQNaN();
    return entry.position[2] + surface - context.referenceZ;
}

// Design rules 3-5: the entry, safe Z and the JobStart values.
QString entryRefusal(const ResumePlan &plan, const JobStart &start, double safeZ)
{
    for (int axis = 0; axis < 3; ++axis) {
        if (!plan.entry.known[axis]) {
            return tr("The file reaches line %1 by relative, G28/G53 or probing moves: its "
                      "position there is unknown.")
                .arg(plan.startLine);
        }
    }
    if (plan.entry.motion == -1 || plan.entry.motion >= 382)
        return tr("Line %1 continues a probing or unsupported motion.").arg(plan.startLine);
    if (plan.entry.frameUnknown) {
        return tr("The file changes its coordinate frame (G10, G92 on an unknown axis, G43, "
                  "G51) before line %1.")
            .arg(plan.startLine);
    }
    if (!std::isfinite(plan.entryZ))
        return tr("Line %1 starts outside the height map.").arg(plan.startLine);
    if (!std::isfinite(safeZ)) {
        return tr("Set a safe Z: the file has no rapid move before line %1.")
            .arg(plan.startLine);
    }
    if (safeZ <= plan.entryZ + start.approachMargin)
        return tr("The safe Z must be above the entry Z plus the approach margin.");
    // As sent: a feed that rounds to F0.000000 is refused by GRBL (error:22).
    if (!(Numeric::format(start.plungeFeed).toDouble() > 0))
        return tr("The plunge feed must be above 0.");
    if (!(start.spinupSeconds >= 0 && start.spinupSeconds <= 30))
        return tr("The spindle spin-up must be 0 to 30 s.");
    if (!(start.approachMargin >= 0))
        return tr("The approach margin must not be negative.");
    return { };
}

// ---- Step S3 ------------------------------------------------------------------------------
// Preamble lines 1-3 (design 6.6) and plan.lineOneG92, lineOneTlo, entrySnapshot.
QString planFrame(const JobStart &start, const ResumeContext &context, int startWcs,
                  ResumePlan &plan)
{
    Q_UNUSED(startWcs);
    const MachineSnapshot &now = context.snapshot;
    Numeric::Position g92Start{ };
    for (int axis = 0; axis < 3; ++axis) {
        const bool restored = start.restoreAxes & (1 << axis);
        g92Start[axis] = restored ? start.startG92[axis] : now.g92Offset()[axis];
    }
    const double tloStart = (start.restoreAxes & 4) ? start.startTlo
                                                    : now.toolLengthOffset;
    plan.lineOneG92 = g92Start;
    plan.lineOneTlo = tloStart;

    Numeric::Position g92{ };
    for (int axis = 0; axis < 3; ++axis) {
        g92[axis] = plan.entry.g92Absolute[axis]
                        ? plan.entry.g92Delta[axis]
                        : g92Start[axis] + plan.entry.g92Delta[axis];
    }
    const double tlo = plan.entry.tlo.value_or(tloStart);

    constexpr QByteArrayView framePrefix = "G21 G90 G94 G";
    QByteArray line(framePrefix);
    line += QByteArray::number(plan.entry.plane);
    line += ' ';
    line += GrblParsers::wcsWord(plan.entry.coordinateSystem);
    plan.preamble << line;

    const int index = MachineSnapshot::wcsIndex(plan.entry.coordinateSystem);
    if (context.machineKnown && (index < 0 || !now.wcsKnown[index])) {
        return tr("The offset of %1 is unknown.")
            .arg(QString::fromLatin1(
                GrblParsers::wcsWord(plan.entry.coordinateSystem)));
    }

    if (std::abs(tlo - now.toolLengthOffset) > FrameTolerance) {
        constexpr QByteArrayView tloPrefix = "G43.1 Z";
        QByteArray tloLine(tloPrefix);
        tloLine += Numeric::format(tlo);
        plan.preamble << tloLine;
    }

    constexpr QByteArrayView g92Prefix = "G92";
    QByteArray g92Line(g92Prefix);
    bool hasG92 = false;
    constexpr QByteArrayView axisNames[] = { " X", " Y", " Z" };
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(g92[axis] - now.g92Offset()[axis]) <= FrameTolerance)
            continue;
        hasG92 = true;
        g92Line += axisNames[axis];
        if (context.machineKnown) {
            const double value = now.machine(axis) - now.wcsOffsets[index][axis]
                                 - (axis == 2 ? tlo : 0) - g92[axis];
            g92Line += Numeric::format(value);
        }
    }
    if (hasG92)
        plan.preamble << g92Line;

    if (context.machineKnown)
        plan.entrySnapshot = now.withFrame(plan.entry.coordinateSystem, g92, tlo);
    return { };
}

// ---- Step S4 ------------------------------------------------------------------------------
// Design rule 7, machineKnown only: homing, the work zero X/Y, spindle and coolant, soft
// limits. resume: false for a line-1 recovery (no entry moves to check).
QString machineRefusal(const JobStart &start, const ResumeContext &context, int startWcs,
                       double safeZ, bool resume, const ResumePlan &plan)
{
    const MachineSnapshot &now = context.snapshot;
    const double tol = now.reportTolerance();
    if (start.restoreAxes != 0 && !context.homed)
        return tr("Restoring the job's start frame needs a homed machine: home it first.");
    if (start.expectedWcsOffset) {
        const int index = MachineSnapshot::wcsIndex(startWcs);
        if (index < 0 || !now.wcsKnown[index]) {
            return tr("The offset of %1 is unknown.")
                .arg(QString::fromLatin1(GrblParsers::wcsWord(startWcs)));
        }
        for (int axis = 0; axis < 2; ++axis) {
            if (std::abs(now.wcsOffsets[index][axis]
                         - (*start.expectedWcsOffset)[axis]) > tol) {
                return tr("The work zero X/Y of %1 changed since the job started.")
                    .arg(QString::fromLatin1(GrblParsers::wcsWord(startWcs)));
            }
        }
    }
    if (now.spindleOn || now.coolantOn)
        return tr("Stop the spindle and coolant first.");
    if (resume && now.softLimits) {
        const Numeric::Position &o = plan.entrySnapshot.offset;
        const auto outside = [&now, tol](int axis, double machine) {
            return now.maxTravel[axis] > 0
                && (machine < -now.maxTravel[axis] - tol || machine > tol);
        };
        // The retract, the travel to the entry and the plunge target, in machine mm.
        if (outside(2, safeZ + o[2]) || outside(0, plan.entry.position[0] + o[0])
            || outside(1, plan.entry.position[1] + o[1]) || outside(2, plan.entryZ + o[2])) {
            return tr("Line %1 is outside the machine's travel (soft limits).")
                .arg(plan.startLine);
        }
    }
    return { };
}

// ---- Step S5 ------------------------------------------------------------------------------
// Preamble lines 4-10: retract, travel, pause, spindle, coolant, approach, plunge.
void appendApproach(const JobStart &start, const ResumeContext &context, double safeZ,
                    ResumePlan &plan)
{
    if (!(context.machineKnown
          && plan.entrySnapshot.position[2] >= safeZ - FrameTolerance)) {
        QByteArray line("G0 Z");
        line += Numeric::format(safeZ);
        plan.preamble << line;
    }

    QByteArray travel("G0 X");
    travel += Numeric::format(plan.entry.position[0]);
    travel += " Y";
    travel += Numeric::format(plan.entry.position[1]);
    plan.preamble << travel;

    if (start.pauseBeforePlunge)
        plan.preamble << "M0";

    if (plan.entry.spindle == 3 || plan.entry.spindle == 4) {
        QByteArray spindle(plan.entry.spindle == 3 ? "M3 S" : "M4 S");
        spindle += Numeric::format(plan.entry.spindleSpeed);
        plan.preamble << spindle;

        QByteArray spinup("G4 P");
        spinup += Numeric::format(start.spinupSeconds);
        plan.preamble << spinup;
    }

    if (plan.entry.mist)
        plan.preamble << "M7";
    if (plan.entry.flood)
        plan.preamble << "M8";

    QByteArray approach("G0 Z");
    approach += Numeric::format(plan.entryZ + start.approachMargin);
    plan.preamble << approach;

    QByteArray plunge("G1 Z");
    plunge += Numeric::format(plan.entryZ);
    plunge += " F";
    plunge += Numeric::format(start.plungeFeed);
    plan.preamble << plunge;
}

// ---- Step S6 ------------------------------------------------------------------------------
// Preamble line 11; empty when nothing is to be restored. A compensated tail carries its own
// modes and mm/min feeds (GCodeCompensator), so only S and T are restored before it.
QByteArray modalRestore(const GCodeModalState &entry, bool compensated)
{
    QByteArrayList words;
    bool feed = false;
    if (!compensated) {
        words << (entry.inches ? "G20" : "G21") << (entry.relative ? "G91" : "G90")
              << (entry.inverseTime ? "G93" : "G94");
        // Under G93 every move line carries its own F (gcode.c), so none is restored.
        const QByteArray value = Numeric::format(entry.inches ? entry.feed / 25.4 : entry.feed);
        if (!entry.inverseTime && !value.isEmpty() && value.toDouble() > 0) {
            words << "F" + value;
            feed = true;
        }
    }
    if (entry.spindle == 5 && entry.spindleSpeed > 0)
        words << "S" + Numeric::format(entry.spindleSpeed);
    if (entry.tool >= 0)
        words << "T" + QByteArray::number(entry.tool);
    if (!compensated) {
        // G2/G3 get no word: a bare G2 is an error (gcode.c); findArcPrefix() handles them.
        if (entry.motion == 0)
            words << "G0";
        else if (entry.motion == 80)
            words << "G80";
        else if (entry.motion == 1 && feed)
            words << "G1";
    }
    return words.join(' ');
}

// Entry G2/G3, uncompensated: the source line that gets "G2 "/"G3 " (plan.prefixedLine,
// plan.prefix); none when a line with its own motion word, M2/M30 or the end comes first.
void findArcPrefix(const QList<QByteArray> &lines, const JobRules &rules, ResumePlan &plan)
{
    if (plan.entry.motion != 2 && plan.entry.motion != 3)
        return;
    constexpr double Tolerance = 1e-6;
    // The rules' motion group (gcode.c MODAL_GROUP_G1): G0-G3, G38.x, G80 and grblHAL's
    // canned cycles, which carry their own motion.
    constexpr int MotionGroup = 1;
    constexpr double ProgramEnds[] = { 2, 30 };
    // Commands that take axis words without moving along them as G2/G3 would.
    constexpr double AxisCommands[] = { 10, 28, 28.1, 30, 30.1, 43.1, 49, 51, 53, 92, 92.1 };
    const auto among = [](double value, const auto &list) {
        return std::any_of(std::begin(list), std::end(list),
                           [value](double code) { return std::abs(value - code) < Tolerance; });
    };
    for (int n = plan.startLine; n <= lines.size(); ++n) {
        bool axisCommand = false;
        bool axisWord = false;
        GCodeWords words;
        // A refused line moves nothing: GRBL stops the job at it with an error.
        if (!splitGCodeWords(grblLine(lines.at(n - 1)), words))
            continue;
        for (const auto &[letter, value] : words) {
            if (letter == 'M' && among(value, ProgramEnds))
                return;
            if (letter == 'G'
                && rules.gModalGroups.value(gcodeTenths(value), -1) == MotionGroup) {
                return;
            }
            axisCommand = axisCommand || (letter == 'G' && among(value, AxisCommands));
            axisWord = axisWord || letter == 'X' || letter == 'Y' || letter == 'Z';
        }
        if (axisWord && !axisCommand) {
            plan.prefixedLine = n;
            plan.prefix = plan.entry.motion == 2 ? "G2 " : "G3 ";
            return;
        }
    }
}

// ---- Step S7 ------------------------------------------------------------------------------
// Design rule 6: a preamble line or the prefixed line the backend would refuse.
QString lineLimitRefusal(const QList<QByteArray> &lines, const JobRules &rules,
                         const ResumePlan &plan, bool machineKnown)
{
    for (const QByteArray &line : plan.preamble) {
        // A number Numeric::format() could not write (over 1e9, not finite) leaves a bare
        // letter: GRBL refuses the line. Previews show unknown frame values that way.
        GCodeWords words;
        if (machineKnown && !splitGCodeWords(line, words)) {
            return tr("The resume line \"%1\" has a value out of range.")
                .arg(QString::fromLatin1(line));
        }
        if (GrblParsers::jobLineRefused(line, grblLine(line), rules)) {
            return tr("The resume line \"%1\" is too long for the controller.")
                .arg(QString::fromLatin1(line));
        }
    }
    if (plan.prefixedLine > 0) {
        const QByteArray raw = plan.prefix + lines.at(plan.prefixedLine - 1);
        if (GrblParsers::jobLineRefused(raw, grblLine(raw), rules)) {
            return tr("Line %1 is too long for the controller once %2 is added.")
                .arg(plan.prefixedLine)
                .arg(QString::fromLatin1(plan.prefix.trimmed()));
        }
    }
    return { };
}

// The side effects a warning names, in this order.
constexpr std::pair<GCodeSideEffect, const char *> EffectNames[] = {
    { GCodeSideEffect::OriginSet, QT_TRANSLATE_NOOP("GCodeResume", "G92 origin") },
    { GCodeSideEffect::OffsetWrite, QT_TRANSLATE_NOOP("GCodeResume", "G10 offset write") },
    { GCodeSideEffect::ToolLength, QT_TRANSLATE_NOOP("GCodeResume", "tool length change") },
    { GCodeSideEffect::StoredMove, QT_TRANSLATE_NOOP("GCodeResume", "G28/G30 move") },
    { GCodeSideEffect::MachineMove, QT_TRANSLATE_NOOP("GCodeResume", "G53 move") },
    { GCodeSideEffect::Probe, QT_TRANSLATE_NOOP("GCodeResume", "probing") },
    { GCodeSideEffect::System, QT_TRANSLATE_NOOP("GCodeResume", "$ command") },
    { GCodeSideEffect::ToolChange, QT_TRANSLATE_NOOP("GCodeResume", "tool change") },
    { GCodeSideEffect::WcsChange, QT_TRANSLATE_NOOP("GCodeResume", "coordinate system change") },
    { GCodeSideEffect::Unmodelled, QT_TRANSLATE_NOOP("GCodeResume", "unsupported command") },
    { GCodeSideEffect::Scaling, QT_TRANSLATE_NOOP("GCodeResume", "scaling") },
};

// Design rule 8 (without $22, which the dialog handles).
void addWarnings(const QList<LineEffect> &effects, ResumePlan &plan)
{
    for (const LineEffect &effect : effects) {
        QStringList names;
        for (const auto &[flag, name] : EffectNames) {
            if (effect.effects.testFlag(flag))
                names << tr(name);
        }
        if (!names.isEmpty()) {
            plan.warnings.append(
                { effect.line,
                  tr("Line %1: %2 before the resumed line; check the machine is as the file "
                     "expects.")
                      .arg(effect.line)
                      .arg(names.join(", ")) });
        }
    }
    if (plan.entry.tool >= 0) {
        plan.warnings.append(
            { plan.startLine, tr("Verify that tool T%1 is in the spindle.").arg(plan.entry.tool) });
    }
    if (plan.entry.spindle == 5) {
        plan.warnings.append(
            { plan.startLine, tr("The file does not run the spindle here: make sure it runs.") });
    }
}

constexpr double Pi = 3.14159265358979323846;

double distanceBetween(const Numeric::Position &a, const Numeric::Position &b)
{
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

// The closest point on a segment to point, with the projection clamped to the segment.
Numeric::Position closestOnSegment(const Numeric::Position &from, const Numeric::Position &to,
                                   const Numeric::Position &point)
{
    Numeric::Position delta{ };
    double lengthSquared = 0;
    for (int axis = 0; axis < 3; ++axis) {
        delta[axis] = to[axis] - from[axis];
        lengthSquared += delta[axis] * delta[axis];
    }
    if (!(lengthSquared > 0 && std::isfinite(lengthSquared)))
        return from;

    double projection = 0;
    for (int axis = 0; axis < 3; ++axis)
        projection += (point[axis] - from[axis]) * delta[axis];
    projection = std::clamp(projection / lengthSquared, 0.0, 1.0);

    Numeric::Position closest{ };
    for (int axis = 0; axis < 3; ++axis)
        closest[axis] = from[axis] + projection * delta[axis];
    return closest;
}

// The closest point on the polyline approximation of an arc move.
Numeric::Position closestOnArc(const GCodeMove &move, const Numeric::Position &point)
{
    int first = 0;
    int second = 1;
    int third = 2;
    if (move.plane == 18) {
        first = 2;
        second = 0;
        third = 1;
    } else if (move.plane == 19) {
        first = 1;
        second = 2;
        third = 0;
    }

    const double startFirst = move.from[first] - move.centre[first];
    const double startSecond = move.from[second] - move.centre[second];
    const double endFirst = move.to[first] - move.centre[first];
    const double endSecond = move.to[second] - move.centre[second];
    const double startAngle = std::atan2(startSecond, startFirst);
    const double endAngle = std::atan2(endSecond, endFirst);
    const bool fullCircle = startAngle == endAngle;

    double sweep = move.clockwise ? startAngle - endAngle : endAngle - startAngle;
    if (sweep <= 0)
        sweep += 2 * Pi;
    if (fullCircle)
        sweep = 2 * Pi;

    const double radius = std::hypot(startFirst, startSecond);
    if (!std::isfinite(radius))
        return closestOnSegment(move.from, move.to, point);
    // 0.01 mm chords, at most MaxArcSegments: a huge radius gets coarser chords instead of
    // an unbounded (or, once maxStep rounds to 0, undefined) count.
    constexpr int MaxArcSegments = 4096;
    int segments = 1;
    if (radius > 0.01) {
        const double maxStep = 2 * std::acos(1 - 0.01 / radius);
        const double count = maxStep > 0 ? std::ceil(sweep / maxStep) : qInf();
        if (!(count < MaxArcSegments))
            segments = MaxArcSegments;
        else
            segments = std::max(1, static_cast<int>(count));
    }

    Numeric::Position previous = move.from;
    Numeric::Position closest = previous;
    double bestDistance = -1;
    for (int i = 1; i <= segments; ++i) {
        const double fraction = static_cast<double>(i) / segments;
        Numeric::Position current = move.from;
        if (i == segments) {
            current = move.to;
        } else {
            const double angle = startAngle
                                 + (move.clockwise ? -sweep : sweep) * fraction;
            current[first] = move.centre[first] + radius * std::cos(angle);
            current[second] = move.centre[second] + radius * std::sin(angle);
            current[third] = move.from[third]
                             + (move.to[third] - move.from[third]) * fraction;
        }

        const Numeric::Position candidate = closestOnSegment(previous, current, point);
        const double distance = distanceBetween(candidate, point);
        if (bestDistance < 0 || distance < bestDistance) {
            bestDistance = distance;
            closest = candidate;
        }
        previous = current;
    }
    return closest;
}

ResumePlan refused(ResumePlan plan, const QString &error)
{
    plan.valid = false;
    plan.error = error;
    return plan;
}

} // namespace

ResumePlan planResume(const QByteArray &source, const JobRules &rules, const JobStart &start,
                      const ResumeContext &context, const std::atomic_bool *cancel)
{
    ResumePlan plan;
    const QList<QByteArray> lines = grblLines(source);
    plan.startLine = firstCommand(lines, start.startLine);
    if (plan.startLine == 0) {
        return refused(plan, tr("Line %1 is not in the file, or no command follows it.")
                                     .arg(start.startLine));
    }
    int startWcs = 54;
    if (start.coordinateSystem != 0)
        startWcs = start.coordinateSystem;
    else if (context.machineKnown)
        startWcs = context.snapshot.coordinateSystem;

    QList<LineEffect> effects;
    QString error = scanToEntry(lines, rules, startWcs, cancel, plan, effects);
    if (!error.isEmpty())
        return refused(plan, error);

    // Rule 0: a recovery from line 1 restores the frame and checks the machine; the file
    // makes its own way in.
    const bool resume = start.startLine > 1;
    const double safeZ = std::isfinite(start.safeZ) ? start.safeZ : plan.defaultSafeZ;
    if (resume) {
        plan.entryZ = entryHeight(plan.entry, context);
        error = entryRefusal(plan, start, safeZ);
        if (!error.isEmpty())
            return refused(plan, error);
    }
    error = planFrame(start, context, startWcs, plan);
    if (error.isEmpty() && context.machineKnown)
        error = machineRefusal(start, context, startWcs, safeZ, resume, plan);
    if (!error.isEmpty())
        return refused(plan, error);
    if (resume) {
        appendApproach(start, context, safeZ, plan);
        const QByteArray restore = modalRestore(plan.entry, context.map != nullptr);
        if (!restore.isEmpty())
            plan.preamble << restore;
        if (context.map == nullptr)
            findArcPrefix(lines, rules, plan);
    }
    error = lineLimitRefusal(lines, rules, plan, context.machineKnown);
    if (!error.isEmpty())
        return refused(plan, error);
    if (resume)
        addWarnings(effects, plan);
    plan.valid = true;
    return plan;
}

// ---- Step S8 ------------------------------------------------------------------------------
QList<NearestMove> findNearestMoves(const QByteArray &source, const JobRules &rules,
                                    int coordinateSystem, const Numeric::Position &point,
                                    int maxResults, const std::atomic_bool *cancel,
                                    int frameLine)
{
    if (maxResults <= 0)
        return { };
    GCodeStatisticsBuilder builder;
    builder.setJobRules(rules);
    builder.setUnanchoredStart(coordinateSystem);

    // Work coordinates compare only within one frame: every line that may move the origin
    // (G92, G10, tool length, another WCS, scaling) starts a new one.
    constexpr GCodeSideEffects FrameChanges = GCodeSideEffect::OriginSet
            | GCodeSideEffect::OffsetWrite | GCodeSideEffect::ToolLength
            | GCodeSideEffect::WcsChange | GCodeSideEffect::Scaling;
    const QList<QByteArray> lines = grblLines(source);
    if (frameLine < 0 || frameLine > lines.size())
        return { }; // Not a line of this file (it changed): no known frame.
    int frame = 0;
    int pointFrame = 0;
    // GRBL may report the next line's frame before acknowledging it: a G92 waits for the
    // planner to empty (FORCE_BUFFER_SYNC_DURING_WCO_CHANGE) and answers status meanwhile.
    bool nextCommandPending = false;
    QList<QPair<int, NearestMove>> candidates; // (frame, move)
    for (int n = 1; n <= lines.size(); ++n) {
        if (cancel && cancel->load())
            return { };
        builder.addLine(lines.at(n - 1));
        const bool frameChange = bool(builder.lastSideEffects() & FrameChanges);
        if (frameChange)
            ++frame;
        if (n == frameLine)
            pointFrame = frame;
        if (nextCommandPending && !grblJobLineSkipped(grblLine(lines.at(n - 1)))) {
            nextCommandPending = false;
            if (frameChange)
                return { }; // Either frame: no comparable candidate.
        }
        if (n == frameLine)
            nextCommandPending = true;
        const GCodeMove &move = builder.lastMove();
        if (!move.known || (move.kind != GCodeMove::Rapid && move.kind != GCodeMove::Linear
                            && move.kind != GCodeMove::Arc)) {
            continue;
        }

        const Numeric::Position closest = move.kind == GCodeMove::Arc
                ? closestOnArc(move, point)
                : closestOnSegment(move.from, move.to, point);
        const double distance = distanceBetween(closest, point);
        if (!std::isfinite(distance))
            continue; // Out of any range a machine travels: no candidate.
        candidates.append({ frame,
                            { n, distance,
                              std::hypot(closest[0] - point[0], closest[1] - point[1]),
                              closest[2], move.kind } });
    }
    QList<NearestMove> nearest;
    for (const auto &[moveFrame, move] : std::as_const(candidates)) {
        if (moveFrame == pointFrame)
            nearest.append(move);
    }

    std::sort(nearest.begin(), nearest.end(), [](const NearestMove &a, const NearestMove &b) {
        if (a.distance != b.distance)
            return a.distance < b.distance;
        return a.line < b.line;
    });

    // One per Z level: a move within 0.01 mm of a kept one's Z is the same pass.
    constexpr double ZLevel = 0.01 + 1e-9;
    QList<NearestMove> result;
    for (const NearestMove &move : nearest) {
        const auto sameLevel = [&move](const NearestMove &kept) {
            return std::abs(kept.z - move.z) <= ZLevel;
        };
        if (std::any_of(result.cbegin(), result.cend(), sameLevel))
            continue;
        result.append(move);
        if (result.size() >= maxResults)
            break;
    }
    return result;
}

} // namespace QtGrbl
