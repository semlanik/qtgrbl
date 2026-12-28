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

#include "grblprobefit.h"

#include <algorithm>
#include <cmath>

namespace QtGrbl {

namespace {

bool usable(const QRectF &rect)
{
    return std::isfinite(rect.x()) && std::isfinite(rect.y())
        && std::isfinite(rect.width()) && std::isfinite(rect.height())
        && rect.width() >= 0 && rect.height() >= 0;
}

struct Side
{
    double start;
    double length;
};

// At least 1 mm about its centre, with the margin.
Side widened(double start, double length)
{
    constexpr double MinimumSide = 1;
    if (length < MinimumSide) {
        const double centre = start + length / 2;
        start = centre - MinimumSide / 2;
        length = MinimumSide;
    }
    return { start - ProbeFitMargin, length + 2 * ProbeFitMargin };
}

int points(double length)
{
    // The 1e-9 keeps rounding from adding a point.
    const double count = std::ceil(length / ProbeFitSpacing - 1e-9) + 1;
    return int(std::clamp(count, double(ProbeFitMinimumPoints), double(ProbeFitMaximumPoints)));
}

} // namespace

ProbeFit fitProbeGrid(const QRectF &area)
{
    if (!usable(area)) {
        return { };
    }
    const Side horizontal = widened(area.left(), area.width());
    const Side vertical = widened(area.top(), area.height());
    const QRectF rect(horizontal.start, vertical.start, horizontal.length, vertical.length);
    constexpr double MaximumCoordinate = 1e9; // The most Numeric::format() writes.
    const double edges[] = { rect.left(), rect.right(), rect.top(), rect.bottom() };
    for (const double edge : edges) {
        if (!std::isfinite(edge) || std::abs(edge) > MaximumCoordinate) {
            return { };
        }
    }
    HeightMap map;
    if (!map.setRect(rect)) {
        return { };
    }
    return { true, rect, GridSize(points(rect.width()), points(rect.height())) };
}

bool probeAreaCovers(const QRectF &outer, const QRectF &inner)
{
    if (!usable(inner)) {
        return false;
    }
    HeightMap map;
    if (!map.setRect(outer)) {
        return false;
    }
    return map.contains(inner.left(), inner.top())
        && map.contains(inner.right(), inner.bottom());
}

} // namespace QtGrbl
