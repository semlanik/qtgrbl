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

#include "boardoutline.h"
#include "geometry.h"
#include "pcbjob.h"

namespace PcbCam {

struct Vec3
{
    double x = 0;
    double y = 0;
    double z = 0;
};

// One engagement, in mm: rapid to the first X/Y at safe Z, plunge to its Z, then feed moves.
// A closed loop repeats its first point.
using Cut = QList<Vec3>;

struct CutResult
{
    QList<Cut> cuts;
    QList<Diagnostic> diagnostics;
};

// Nearest first from start, in well under quadratic time: a dense board has 100000 vertices or
// more. Loops may be rotated to begin at their nearest vertex, never
// reversed.
QList<Path64> orderNearest(QList<Path64> loops, Point64 start);
QList<Point64> orderNearest(QList<Point64> points, Point64 start);

// Pass k follows the copper grown by cutWidth/2 + Margin + k * cutWidth * (1 - overlap),
// clockwise around copper, at Z -depth. copper is as unite() returns it.
CutResult isolate(const Paths64 &copper, const IsolationOptions &options,
                  const std::atomic_bool *cancel = nullptr);
// Warnings for places the bit does not fit (design §6.4); cancel is checked per piece.
QList<Diagnostic> narrowGaps(const Paths64 &copper, const IsolationOptions &options,
                             const std::atomic_bool *cancel = nullptr);
// Innermost contours first, while what holds them is still whole: cut-outs inside and
// counter-clockwise, outer contours outside and clockwise.
// Each contour is one Cut through all its depths; every lap starts and ends at full depth,
// between two tabs. An error leaves cuts empty.
// cancel is checked per contour and depth, and MaximumPoints before adding each depth.
CutResult cutOut(const Outline &outline, const OutlineOptions &options, double boardThickness,
                 const std::atomic_bool *cancel = nullptr);

} // namespace PcbCam
