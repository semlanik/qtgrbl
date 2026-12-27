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

#include "geometry.h"

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Clipper2Lib;

namespace {
constexpr double Pi = 3.14159265358979323846;
// ClipperOffset rounds a corner whose cosine is not above -0.999, whichever way it opens; a little
// more here, so that rounding cannot put a corner on the other side of its limit.
constexpr double NearlyBack = -0.9989;
constexpr double RadiusMismatch = 10000; // nm

Paths64 withinBudget(Paths64 paths)
{
    if (PcbCam::pointCount(paths) > PcbCam::MaximumPoints)
        throw PcbCam::BudgetExceeded();
    return paths;
}

// Counts how many edges pass one height, from their Y ranges.
class EdgesAcross
{
public:
    void add(double from, double to)
    {
        if (from == to)
            return;
        m_begins.push_back(std::min(from, to));
        m_ends.push_back(std::max(from, to));
    }

    // Throws above MaximumEdgesAcross.
    void check()
    {
        std::sort(m_begins.begin(), m_begins.end());
        std::sort(m_ends.begin(), m_ends.end());
        size_t ended = 0;
        for (size_t begun = 0; begun < m_begins.size(); ++begun) {
            while (m_ends[ended] <= m_begins[begun])
                ++ended;
            if (begun + 1 - ended > PcbCam::MaximumEdgesAcross)
                throw PcbCam::BudgetExceeded();
        }
    }

private:
    std::vector<double> m_begins;
    std::vector<double> m_ends;
};

// Refuses, before Clipper2 runs, input where more than MaximumEdgesAcross edges pass one height.
void limitEdgesAcross(const Paths64 &a, const Paths64 &b = { })
{
    EdgesAcross across;
    for (const Paths64 *paths : { &a, &b }) {
        for (const Path64 &path : *paths) {
            for (size_t i = 0; i < path.size(); ++i)
                across.add(double(path[i].y), double(path[(i + 1) % path.size()].y));
        }
    }
    across.check();
}

// Refuses an offset whose raw outline, which ClipperOffset builds whole before cleaning it up,
// would pass MaximumRawPoints or MaximumEdgesAcross. It follows ClipperOffset: every edge moves
// along its normal; a corner opening outwards gets an arc, any other goes through its vertex.
void limitOffset(const Paths64 &paths, double delta, double tolerance)
{
    const double size = std::abs(delta);
    if (!(size > 0))
        return;
    const double stepsPerRadian = std::min(Pi / std::acos(1 - std::min(size, tolerance) / size),
                                           size * Pi)
        / (2 * Pi);
    EdgesAcross across;
    double points = 0;
    for (const Path64 &source : paths) {
        Path64 path = source;
        path.erase(std::unique(path.begin(), path.end()), path.end());
        while (path.size() > 1 && path.front() == path.back())
            path.pop_back();
        const size_t count = path.size();
        if (count < 2)
            continue;
        const auto normal = [&path, count](size_t i) {
            const double x = double(path[(i + 1) % count].x - path[i].x);
            const double y = double(path[(i + 1) % count].y - path[i].y);
            const double length = std::hypot(x, y);
            return PointD(y / length, -x / length);
        };
        PointD before = normal(count - 1);
        for (size_t i = 0; i < count; ++i) {
            const PointD after = normal(i);
            const double y = double(path[i].y);
            const double from = y + before.y * delta;
            const double to = y + after.y * delta;
            const double cross = before.x * after.y - before.y * after.x;
            const double dot = before.x * after.x + before.y * after.y;
            const double turn = std::abs(std::atan2(cross, dot));
            if (cross * delta > 0 || dot <= NearlyBack) {
                points += std::ceil(stepsPerRadian * turn) + 2;
                // The arc bulges past its ends by at most this, and then passes a height twice.
                const double bulge = size * (1 - std::cos(turn / 2));
                across.add(std::min(from, to) - bulge, std::max(from, to) + bulge);
                if (turn > 0.5)
                    across.add(std::min(from, to) - bulge, std::max(from, to) + bulge);
            } else {
                points += 3;
                across.add(from, y);
                across.add(y, to);
            }
            across.add(to, double(path[(i + 1) % count].y) + after.y * delta);
            before = after;
        }
        if (points > double(PcbCam::MaximumRawPoints))
            throw PcbCam::BudgetExceeded();
    }
    across.check();
}

// Stops the operation once it has met more crossings than MaximumPoints: each can add a point
// to the result, so memory stays bounded while it runs, not only after it.
template <typename Operation>
void limitCrossings(Operation &operation)
{
    operation.SetZCallback([crossings = size_t(0)](const Point64 &, const Point64 &,
                                                   const Point64 &, const Point64 &,
                                                   Point64 &) mutable {
        if (++crossings > PcbCam::MaximumPoints)
            throw PcbCam::BudgetExceeded();
    });
}

Paths64 combine(ClipType type, const Paths64 &subject, const Paths64 &clip)
{
    limitEdgesAcross(subject, clip);
    Clipper64 clipper;
    limitCrossings(clipper);
    clipper.AddSubject(subject);
    clipper.AddClip(clip);
    Paths64 result;
    clipper.Execute(type, FillRule::NonZero, result);
    return withinBudget(std::move(result));
}

// Steps of a full circle whose chords stay within ArcTolerance.
double stepsPerCircle(double radius)
{
    const double ratio = std::min(1.0, double(PcbCam::ArcTolerance) / radius);
    return std::max(8.0, std::ceil(Pi / std::acos(1 - ratio)));
}

Point64 onCircle(const Point64 &centre, double radius, double angle)
{
    return Point64(std::llround(double(centre.x) + radius * std::cos(angle)),
                   std::llround(double(centre.y) + radius * std::sin(angle)));
}

void collectPieces(const PolyPath64 &node, std::vector<Paths64> &result)
{
    for (const auto &outer : node) {
        Paths64 piece{ outer->Polygon() };
        for (const auto &hole : *outer)
            piece.push_back(hole->Polygon());
        result.push_back(std::move(piece));
        for (const auto &hole : *outer)
            collectPieces(*hole, result);
    }
}
} // namespace

namespace PcbCam {

Nm toNm(double mm)
{
    return std::llround(mm * double(NmPerMm));
}

double toMm(Nm nm)
{
    return double(nm) / double(NmPerMm);
}

Path64 circle(const Point64 &centre, Nm diameter)
{
    if (diameter <= 0)
        return { };
    const double radius = double(diameter) / 2;
    const int steps = int(stepsPerCircle(radius));
    Path64 result;
    result.reserve(size_t(steps));
    for (int i = 0; i < steps; ++i)
        result.push_back(onCircle(centre, radius, 2 * Pi * i / steps));
    return result;
}

std::optional<Path64> arc(const Point64 &from, const Point64 &to, const Point64 &centre,
                          bool clockwise)
{
    const double startX = double(from.x - centre.x);
    const double startY = double(from.y - centre.y);
    const double endX = double(to.x - centre.x);
    const double endY = double(to.y - centre.y);
    const double startRadius = std::hypot(startX, startY);
    const double endRadius = std::hypot(endX, endY);
    if (!(startRadius > 0) || !(endRadius > 0)
        || std::abs(startRadius - endRadius) > RadiusMismatch) {
        return std::nullopt;
    }
    const double startAngle = std::atan2(startY, startX);
    double sweep = std::atan2(endY, endX) - startAngle;
    if (from == to) {
        sweep = clockwise ? -2 * Pi : 2 * Pi;
    } else if (clockwise) {
        while (sweep >= 0)
            sweep -= 2 * Pi;
    } else {
        while (sweep <= 0)
            sweep += 2 * Pi;
    }
    const double radius = std::max(startRadius, endRadius);
    const int steps = std::max(1,
                               int(std::ceil(stepsPerCircle(radius) * std::abs(sweep) / (2 * Pi))));
    Path64 result;
    result.reserve(size_t(steps) + 1);
    result.push_back(from);
    for (int i = 1; i < steps; ++i) {
        const double part = double(i) / steps;
        result.push_back(onCircle(centre, startRadius + (endRadius - startRadius) * part,
                                  startAngle + sweep * part));
    }
    result.push_back(to);
    return result;
}

Paths64 unite(const Paths64 &paths)
{
    return combine(ClipType::Union, paths, { });
}

Paths64 subtract(const Paths64 &from, const Paths64 &paths)
{
    return combine(ClipType::Difference, from, paths);
}

Paths64 intersect(const Paths64 &a, const Paths64 &b)
{
    return combine(ClipType::Intersection, a, b);
}

Paths64 offset(const Paths64 &paths, Nm delta)
{
    if (paths.empty())
        return { };
    limitOffset(paths, double(delta), double(OffsetTolerance));
    ClipperOffset offsetter(2.0, double(OffsetTolerance));
    limitCrossings(offsetter);
    offsetter.AddPaths(paths, JoinType::Round, EndType::Polygon);
    Paths64 result;
    offsetter.Execute(double(delta), result);
    return withinBudget(std::move(result));
}

Paths64 stroke(const Path64 &path, Nm width)
{
    if (path.empty() || width <= 0)
        return { };
    const bool point = std::all_of(path.cbegin(), path.cend(),
                                   [&path](const Point64 &p) { return p == path.front(); });
    if (point)
        return { circle(path.front(), width) };
    // The outline of a stroke is that of the path there and back.
    Path64 loop = path;
    loop.insert(loop.end(), path.rbegin(), path.rend());
    limitOffset({ loop }, double(width) / 2, double(ArcTolerance));
    ClipperOffset offsetter(2.0, double(ArcTolerance));
    limitCrossings(offsetter);
    offsetter.AddPath(path, JoinType::Round, EndType::Round);
    Paths64 result;
    offsetter.Execute(double(width) / 2, result);
    return withinBudget(std::move(result));
}

std::vector<Paths64> pieces(const Paths64 &paths)
{
    limitEdgesAcross(paths);
    Clipper64 clipper;
    limitCrossings(clipper);
    clipper.AddSubject(paths);
    PolyTree64 tree;
    clipper.Execute(ClipType::Union, FillRule::NonZero, tree);
    std::vector<Paths64> result;
    collectPieces(tree, result);
    size_t points = 0;
    for (const Paths64 &piece : result)
        points += pointCount(piece);
    if (points > MaximumPoints)
        throw BudgetExceeded();
    return result;
}

Paths64 mirror(const Paths64 &paths, Nm axisX)
{
    Paths64 result = paths;
    for (Path64 &path : result) {
        for (Point64 &point : path)
            point.x = 2 * axisX - point.x;
        std::reverse(path.begin(), path.end());
    }
    return result;
}

Paths64 translate(const Paths64 &paths, Nm dx, Nm dy)
{
    return TranslatePaths(paths, dx, dy);
}

Rect64 bounds(const Paths64 &paths)
{
    return paths.empty() ? Rect64(0, 0, 0, 0) : GetBounds(paths);
}

size_t pointCount(const Paths64 &paths)
{
    size_t count = 0;
    for (const Path64 &path : paths)
        count += path.size();
    return count;
}

} // namespace PcbCam
