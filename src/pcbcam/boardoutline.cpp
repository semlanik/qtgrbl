/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "boardoutline.h"

#include "translation.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

using namespace PcbCam;

constexpr Nm Join = 10000;

OutlineResult failure(const QString &message, const Point64 &at)
{
    OutlineResult result;
    result.error = message;
    result.at = at;
    return result;
}

struct Edge
{
    Point64 a;
    Point64 b;
    size_t loop;
    size_t index;
    size_t count;
};

long double cross(const Point64 &a, const Point64 &b, const Point64 &c)
{
    return static_cast<long double>(b.x - a.x) * (c.y - a.y)
        - static_cast<long double>(b.y - a.y) * (c.x - a.x);
}

bool insideBox(const Point64 &p, const Point64 &a, const Point64 &b)
{
    const Nm minX = std::min(a.x, b.x);
    const Nm maxX = std::max(a.x, b.x);
    const Nm minY = std::min(a.y, b.y);
    const Nm maxY = std::max(a.y, b.y);
    return p.x >= minX && p.x <= maxX && p.y >= minY && p.y <= maxY;
}

bool sign(long double value)
{
    return value > 0;
}

bool segmentsMeet(const Edge &first, const Edge &second)
{
    const long double abC = cross(first.a, first.b, second.a);
    const long double abD = cross(first.a, first.b, second.b);
    const long double cdA = cross(second.a, second.b, first.a);
    const long double cdB = cross(second.a, second.b, first.b);

    if (abC == 0 && insideBox(second.a, first.a, first.b))
        return true;
    if (abD == 0 && insideBox(second.b, first.a, first.b))
        return true;
    if (cdA == 0 && insideBox(first.a, second.a, second.b))
        return true;
    if (cdB == 0 && insideBox(first.b, second.a, second.b))
        return true;

    return sign(abC) != sign(abD) && sign(cdA) != sign(cdB);
}

// Where first crosses the line of second; first.a if they are parallel.
Point64 crossingPoint(const Edge &first, const Edge &second)
{
    const long double a = cross(second.a, second.b, first.a);
    const long double b = cross(second.a, second.b, first.b);
    if (a == b)
        return first.a;
    const double t = static_cast<double>(a / (a - b));
    return point(first.a.x + static_cast<Nm>(t * double(first.b.x - first.a.x)),
                 first.a.y + static_cast<Nm>(t * double(first.b.y - first.a.y)));
}

} // namespace

namespace PcbCam {

OutlineResult boardOutline(const QList<Stroke> &strokes)
{
    try {
        if (strokes.size() > 5000)
            return failure(Tr::tr("The outline has too many lines."), point(0, 0));

        Paths64 paths;
        for (const Stroke &stroke : strokes) {
            if (stroke.path.size() < 2)
                continue;

            bool allEqual = true;
            for (const Point64 &p : stroke.path) {
                if (p != stroke.path.front()) {
                    allEqual = false;
                    break;
                }
            }
            if (allEqual)
                continue;

            bool duplicate = false;
            for (const Path64 &previous : paths) {
                if (stroke.path == previous) {
                    duplicate = true;
                    break;
                }

                Path64 reversed = stroke.path;
                std::reverse(reversed.begin(), reversed.end());
                if (reversed == previous) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate)
                paths.push_back(stroke.path);
        }

        if (paths.empty())
            return failure(Tr::tr("The outline is empty."), point(0, 0));

        const size_t pathCount = paths.size();
        std::vector<std::vector<size_t>> matches(pathCount * 2);
        for (size_t i = 0; i < pathCount; ++i) {
            for (size_t j = 0; j < pathCount; ++j) {
                for (size_t endI = 0; endI < 2; ++endI) {
                    for (size_t endJ = 0; endJ < 2; ++endJ) {
                        if (i == j && endI == endJ)
                            continue;

                        const Point64 &a = endI == 0 ? paths[i].front() : paths[i].back();
                        const Point64 &b = endJ == 0 ? paths[j].front() : paths[j].back();
                        if (std::llabs(a.x - b.x) <= Join && std::llabs(a.y - b.y) <= Join)
                            matches[2 * i + endI].push_back(2 * j + endJ);
                    }
                }
            }
        }

        for (size_t end = 0; end < matches.size(); ++end) {
            if (matches[end].empty())
                return failure(Tr::tr("The outline is not closed."),
                               end % 2 == 0 ? paths[end / 2].front() : paths[end / 2].back());
            if (matches[end].size() > 1)
                return failure(Tr::tr("More than two lines meet."),
                               end % 2 == 0 ? paths[end / 2].front() : paths[end / 2].back());
        }

        std::vector<bool> used(pathCount, false);
        Paths64 loops;
        for (size_t start = 0; start < pathCount; ++start) {
            if (used[start])
                continue;

            Path64 loop;
            size_t current = start;
            size_t enteredEnd = 0;
            bool firstPath = true;

            do {
                used[current] = true;
                if (firstPath) {
                    loop = paths[current];
                    firstPath = false;
                } else {
                    const bool reverse = enteredEnd == 1;
                    if (reverse) {
                        for (auto it = std::next(paths[current].rbegin());
                             it != paths[current].rend(); ++it)
                            loop.push_back(*it);
                    } else {
                        for (auto it = std::next(paths[current].begin());
                             it != paths[current].end(); ++it)
                            loop.push_back(*it);
                    }
                }

                const size_t farEnd = enteredEnd == 0 ? 1 : 0;
                const size_t far = 2 * current + farEnd;
                const size_t next = matches[far].front();
                current = next / 2;
                enteredEnd = next % 2;
            } while (current != start);

            // It meets the first point, if only within Join.
            loop.pop_back();

            Path64 cleaned;
            for (const Point64 &p : loop) {
                if (cleaned.empty() || p != cleaned.back())
                    cleaned.push_back(p);
            }
            loop = std::move(cleaned);
            while (loop.size() > 1 && loop.front() == loop.back())
                loop.pop_back();

            if (loop.size() < 3)
                return failure(Tr::tr("The outline has no area."), paths[start].front());

            loops.push_back(std::move(loop));
        }

        std::vector<Edge> edges;
        for (size_t loopIndex = 0; loopIndex < loops.size(); ++loopIndex) {
            const Path64 &loop = loops[loopIndex];
            for (size_t i = 0; i < loop.size(); ++i) {
                edges.push_back({ loop[i], loop[(i + 1) % loop.size()], loopIndex, i,
                                  loop.size() });
            }
        }

        std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) {
            return std::min(a.a.x, a.b.x) < std::min(b.a.x, b.b.x);
        });

        for (size_t i = 0; i < edges.size(); ++i) {
            const Edge &edge = edges[i];
            const Nm maxX = std::max(edge.a.x, edge.b.x);
            const Nm minY = std::min(edge.a.y, edge.b.y);
            const Nm maxY = std::max(edge.a.y, edge.b.y);

            for (size_t j = i + 1; j < edges.size(); ++j) {
                const Edge &other = edges[j];
                if (std::min(other.a.x, other.b.x) > maxX)
                    break;
                if (std::max(other.a.y, other.b.y) < minY || std::min(other.a.y, other.b.y) > maxY)
                    continue;

                if (edge.loop == other.loop) {
                    const size_t difference = edge.index > other.index ? edge.index - other.index
                                                                       : other.index - edge.index;
                    if (difference == 1 || (edge.index == 0 && other.index + 1 == edge.count)
                        || (other.index == 0 && edge.index + 1 == other.count))
                        continue;
                }

                if (segmentsMeet(edge, other))
                    return failure(Tr::tr("The outline crosses itself."),
                                   crossingPoint(edge, other));
            }
        }

        OutlineResult result;
        for (Path64 &loop : loops) {
            const double area = Clipper2Lib::Area(loop);
            if (area == 0)
                return failure(Tr::tr("The outline has no area."), loop.front());
            if (area < 0)
                std::reverse(loop.begin(), loop.end());
        }

        for (size_t i = 0; i < loops.size(); ++i) {
            size_t depth = 0;
            for (size_t j = 0; j < loops.size(); ++j) {
                if (i == j)
                    continue;
                if (Clipper2Lib::PointInPolygon(loops[i].front(), loops[j])
                    == Clipper2Lib::PointInPolygonResult::IsInside)
                    ++depth;
            }

            if (depth % 2 == 0)
                result.outline.outer.push_back(loops[i]);
            else
                result.outline.cutouts.push_back(loops[i]);
        }

        return result;
    } catch (const std::exception &) {
        return failure(Tr::tr("The outline could not be processed."), point(0, 0));
    }
}

} // namespace PcbCam
