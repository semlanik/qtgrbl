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

#include "grblheightmap.h"

#include <QRectF>
#include <QtQmlIntegration>

namespace QtGrbl {

constexpr double ProbeFitMargin = 1; // mm, each side
constexpr double ProbeFitSpacing = 10; // mm, at most
constexpr int ProbeFitMinimumPoints = 3;
constexpr int ProbeFitMaximumPoints = 1000; // The dialog's field limit.
static_assert(size_t(ProbeFitMaximumPoints) * ProbeFitMaximumPoints <= HeightMap::MaximumVertices);

// A probe area and grid suggested for the area a job file needs.
struct ProbeFit
{
    Q_GADGET
    QML_VALUE_TYPE(probeFit)
    Q_PROPERTY(bool valid MEMBER valid)
    Q_PROPERTY(QRectF rect MEMBER rect)
    Q_PROPERTY(QtGrbl::GridSize gridSize MEMBER gridSize)
public:
    bool valid = false;
    QRectF rect;
    GridSize gridSize;
};

// The area with a margin on each side, at most ProbeFitSpacing between points where the point
// limit allows. Not valid for an area that cannot be probed.
ProbeFit fitProbeGrid(const QRectF &area);
// With HeightMap::contains(), as the compensator checks a move.
bool probeAreaCovers(const QRectF &outer, const QRectF &inner);

} // namespace QtGrbl
