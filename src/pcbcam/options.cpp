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

#include "pcbjob.h"
#include "translation.h"

#include <QSet>

#include <algorithm>
#include <cmath>

namespace PcbCam {
namespace {

constexpr double Rounding = 1e-9;
constexpr double MaximumHole = 1000; // mm; far above any board's

class Checker
{
public:
    // Whether low <= value <= high; if not, a diagnostic with the translated name.
    bool range(const QString &name, double value, double low, double high,
               const QString &unit = { })
    {
        if (std::isfinite(value) && value >= low - Rounding && value <= high + Rounding)
            return true;
        QString message = Tr::tr("%1 must be %2 to %3").arg(name).arg(low).arg(high);
        if (!unit.isEmpty())
            message += u' ' + unit;
        fail(message + u'.');
        return false;
    }
    // 0: the length is not known.
    void cuttingLength(const QString &operation, double value)
    {
        if (!std::isfinite(value) || value < 0)
            fail(Tr::tr("%1: the cutting length must not be negative.").arg(operation));
    }
    void fail(const QString &message)
    {
        diagnostics
            .append(Diagnostic{ Diagnostic::Severity::Error, message, { }, 0, std::nullopt });
    }

    QList<Diagnostic> diagnostics;
};

void checkIsolation(Checker &check, const IsolationOptions &options)
{
    const QString mm = Tr::tr("mm");
    const QString feed = Tr::tr("mm/min");
    const bool tip = check.range(Tr::tr("Isolation: tip diameter"), options.tipDiameter, 0, 5, mm);
    const bool straight = options.angle == 0;
    const bool angle = straight
        || check.range(Tr::tr("Isolation: angle (or 0 for a straight cutter)"), options.angle, 5,
                       150, Tr::tr("degrees"));
    const bool depth = check.range(Tr::tr("Isolation: depth"), options.depth, 0.001, 1, mm);
    check.cuttingLength(Tr::tr("Isolation"), options.cuttingLength);
    check.range(Tr::tr("Isolation: passes"), options.passes, 1, 20);
    check.range(Tr::tr("Isolation: overlap"), options.overlap, 0, 0.9);
    check.range(Tr::tr("Isolation: feed"), options.feed, 1, 10000, feed);
    check.range(Tr::tr("Isolation: plunge feed"), options.plungeFeed, 1, 10000, feed);
    check.range(Tr::tr("Isolation: spindle speed"), options.spindle, 0, 100000);

    // Only when its parts are right: one wrong value is one diagnostic.
    if (tip && straight && options.tipDiameter <= 0)
        check.fail(Tr::tr("Isolation: a straight cutter needs a diameter."));
    else if (tip && angle && depth)
        check.range(Tr::tr("Isolation: width of the cut at its depth"), cutWidth(options), 0.01, 5,
                    mm);
}

void checkDrill(Checker &check, const DrillOptions &options)
{
    const QString mm = Tr::tr("mm");
    check.range(Tr::tr("Drilling: breakthrough"), options.breakthrough, 0, 3, mm);
    check.range(Tr::tr("Drilling: peck depth"), options.peck, 0.01, 10, mm);
    check.range(Tr::tr("Drilling: feed"), options.feed, 1, 10000, Tr::tr("mm/min"));
    check.range(Tr::tr("Drilling: spindle speed"), options.spindle, 0, 100000);
    QSet<qint64> holes;
    for (const DrillTool &tool : options.tools) {
        check.cuttingLength(Tr::tr("Drilling"), tool.cuttingLength);
        if (!std::isfinite(tool.diameter) || tool.diameter <= 0 || !std::isfinite(tool.hole)
            || tool.hole <= 0 || tool.hole > MaximumHole) {
            check.fail(Tr::tr("Drilling: a tool needs a diameter and a hole size."));
            continue;
        }
        const qint64 key = std::llround(tool.hole * 10000); // steps of holeSizes()
        if (holes.contains(key))
            check.fail(Tr::tr("Drilling: %1 mm holes have two tools.").arg(tool.hole));
        holes.insert(key);
    }
}

void checkOutline(Checker &check, const OutlineOptions &options)
{
    const QString mm = Tr::tr("mm");
    const QString feed = Tr::tr("mm/min");
    check.range(Tr::tr("Outline: cutter diameter"), options.cutter, 0.1, 10, mm);
    check.cuttingLength(Tr::tr("Outline"), options.cuttingLength);
    check.range(Tr::tr("Outline: breakthrough"), options.breakthrough, 0, 3, mm);
    check.range(Tr::tr("Outline: depth step"), options.step, 0.01, 10, mm);
    check.range(Tr::tr("Outline: tabs"), options.tabs, 0, 50);
    check.range(Tr::tr("Outline: tab width"), options.tabWidth, 0.1, 50, mm);
    check.range(Tr::tr("Outline: feed"), options.feed, 1, 10000, feed);
    check.range(Tr::tr("Outline: plunge feed"), options.plungeFeed, 1, 10000, feed);
    check.range(Tr::tr("Outline: spindle speed"), options.spindle, 0, 100000);
}

} // namespace

QList<Diagnostic> validate(const Options &options)
{
    Checker check;
    checkIsolation(check, options.isolation);
    checkDrill(check, options.drill);
    checkOutline(check, options.outline);

    const QString mm = Tr::tr("mm");
    const bool thickness = check.range(Tr::tr("Board thickness"), options.boardThickness, 0.1, 10,
                                       mm);
    const double tab = options.outline.tabHeight;
    if (!std::isfinite(tab) || tab <= 0 || (thickness && tab > options.boardThickness + Rounding)) {
        check.fail(Tr::tr("Outline: tab height must be above 0 and at most the board thickness."));
    }
    check.range(Tr::tr("Safe Z"), options.safeZ, 0.1, 50, mm);
    check.range(Tr::tr("Spindle start delay"), options.spinUpSeconds, 0, 60, Tr::tr("s"));
    return check.diagnostics;
}

double cutWidth(const IsolationOptions &options)
{
    constexpr double HalfDegree = 3.14159265358979323846 / 360;
    const double depth = options.cuttingLength > 0 ? std::min(options.depth, options.cuttingLength)
                                                   : options.depth;
    return options.tipDiameter + 2 * depth * std::tan(options.angle * HalfDegree);
}

} // namespace PcbCam
