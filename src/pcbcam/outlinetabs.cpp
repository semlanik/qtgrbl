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

#include "outlinetabs.h"

#include <cmath>

namespace PcbCam {
namespace {

double distance(const Point64 &a, const Point64 &b)
{
    return std::hypot(toMm(b.x) - toMm(a.x), toMm(b.y) - toMm(a.y));
}

double length(const Path64 &loop)
{
    double sum = 0;
    for (size_t i = 0; i < loop.size(); ++i)
        sum += distance(loop[i], loop[(i + 1) % loop.size()]);
    return sum;
}

} // namespace

bool tabsFit(const Path64 &loop, int tabs, double tabLength, double cutter)
{
    return tabs > 0 && length(loop) / tabs >= tabLength + cutter;
}

void addLap(Cut &cut, const Path64 &loop, double z)
{
    if (loop.empty())
        return;
    for (const Point64 &point : loop)
        cut.append(Vec3{ toMm(point.x), toMm(point.y), z });
    cut.append(Vec3{ toMm(loop.front().x), toMm(loop.front().y), z });
}

void addTabbedLap(Cut &cut, const Path64 &loop, double z, double tabTop, int tabs, double tabLength)
{
    if (loop.empty())
        return;
    const double spacing = length(loop) / tabs;
    // Even boundaries begin a tab, odd ones end it.
    const auto position = [&](int boundary) {
        return (boundary / 2 + 0.5) * spacing + (boundary % 2 == 0 ? -0.5 : 0.5) * tabLength;
    };
    int boundary = 0;
    double height = z;
    double walked = 0;
    cut.append(Vec3{ toMm(loop.front().x), toMm(loop.front().y), z });
    for (size_t i = 0; i < loop.size(); ++i) {
        const Point64 &from = loop[i];
        const Point64 &to = loop[(i + 1) % loop.size()];
        const double edge = distance(from, to);
        if (edge == 0)
            continue;
        for (; boundary < 2 * tabs && position(boundary) <= walked + edge; ++boundary) {
            const double part = (position(boundary) - walked) / edge;
            const double x = toMm(from.x) + part * (toMm(to.x) - toMm(from.x));
            const double y = toMm(from.y) + part * (toMm(to.y) - toMm(from.y));
            cut.append(Vec3{ x, y, height });
            height = boundary % 2 == 0 ? tabTop : z;
            cut.append(Vec3{ x, y, height }); // straight up or down
        }
        walked += edge;
        cut.append(Vec3{ toMm(to.x), toMm(to.y), height });
    }
}

} // namespace PcbCam
