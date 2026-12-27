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

#include <QPointF>
#include <QRectF>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <vector>

// Exact shapes in mm, independent of the library's polygons. A distance is positive outside,
// zero on the edge and negative inside, and never changes faster than the point moves.
namespace Shapes {

using Distance = std::function<double(QPointF)>;

inline double length(QPointF p)
{
    return std::hypot(p.x(), p.y());
}

inline Distance circle(QPointF centre, double diameter)
{
    return [=](QPointF p) { return length(p - centre) - diameter / 2; };
}

inline Distance roundedRectangle(QRectF rect, double radius)
{
    return [=](QPointF p) {
        const double x = std::abs(p.x() - rect.center().x()) - rect.width() / 2 + radius;
        const double y = std::abs(p.y() - rect.center().y()) - rect.height() / 2 + radius;
        return std::hypot(std::max(x, 0.0), std::max(y, 0.0)) + std::min(std::max(x, y), 0.0)
            - radius;
    };
}

inline Distance rectangle(QRectF rect)
{
    return roundedRectangle(rect, 0);
}

// A straight track with round ends.
inline Distance track(QPointF from, QPointF to, double width)
{
    return [=](QPointF p) {
        const QPointF d = to - from;
        const double square = QPointF::dotProduct(d, d);
        const double t = square > 0
            ? std::clamp(QPointF::dotProduct(p - from, d) / square, 0.0, 1.0)
            : 0.0;
        return length(p - from - d * t) - width / 2;
    };
}

// A track along a counter-clockwise arc with round ends; angles in radians, sweep in (0, 2 pi).
inline Distance arcTrack(QPointF centre, double radius, double start, double sweep, double width)
{
    return [=](QPointF p) {
        const QPointF d = p - centre;
        double angle = std::fmod(std::atan2(d.y(), d.x()) - start, 2 * M_PI);
        if (angle < 0)
            angle += 2 * M_PI;
        if (angle <= sweep)
            return std::abs(length(d) - radius) - width / 2;
        const auto end = [=](double a) {
            return centre + QPointF(std::cos(a), std::sin(a)) * radius;
        };
        return std::min(length(p - end(start)), length(p - end(start + sweep))) - width / 2;
    };
}

inline Distance any(std::vector<Distance> shapes)
{
    return [shapes = std::move(shapes)](QPointF p) {
        double nearest = std::numeric_limits<double>::infinity();
        for (const Distance &shape : shapes)
            nearest = std::min(nearest, shape(p));
        return nearest;
    };
}

} // namespace Shapes
