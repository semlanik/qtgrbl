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

#include "clipper2/clipper.h"

#include <cstdint>
#include <exception>
#include <optional>
#include <vector>

// Integer geometry in nanometres, Y up. A closed loop does not repeat its first point; a
// positive area is counter-clockwise. Results of the boolean functions are non-overlapping:
// outer contours counter-clockwise, holes clockwise.
namespace PcbCam {

using Clipper2Lib::Path64;
using Clipper2Lib::Paths64;
using Clipper2Lib::Point64;
using Clipper2Lib::Rect64;
using Nm = std::int64_t;

constexpr Nm NmPerMm = 1000000;
// Chord error of each input approximation. An arc stroke has two (its path and its round
// ends), so input copper is at most 2000 nm smaller than drawn.
constexpr Nm ArcTolerance = 1000;
// Chord error of the round joins of offset().
constexpr Nm OffsetTolerance = 2000;
// Added to every offset away from material that stays: 2 * ArcTolerance + OffsetTolerance
// and the output rounding (100) fit in it.
constexpr Nm Margin = 5000;
constexpr Nm MaximumCoordinate = 2000 * NmPerMm;
// The most points any stage may hold; more is an error, checked before they are added.
constexpr size_t MaximumPoints = 2000000;
// The most points of the raw outline ClipperOffset builds before cleaning it up (24 bytes each).
// Shrinking needs three per vertex, so a legitimate dense board passes MaximumPoints here.
constexpr size_t MaximumRawPoints = 8000000;
// The most edges that may pass one height (Y). Clipper2 buffers every crossing between two
// neighbouring vertex heights before reporting any: at most half this number squared.
constexpr size_t MaximumEdgesAcross = 6000;

// Thrown by the functions below that make polygons when a result would pass MaximumPoints. The
// parsers and toolpath functions catch it: no exception leaves the library.
class BudgetExceeded : public std::exception
{
public:
    const char *what() const noexcept override { return "too many points"; }
};

// Clipper2's own constructor is explicit and wants two arguments of one type.
inline Point64 point(Nm x, Nm y)
{
    return Point64(x, y);
}

Nm toNm(double mm); // |mm| must be below 1e9
double toMm(Nm nm);

Path64 circle(const Point64 &centre, Nm diameter);
// From `from` to `to`, both included; equal points are a full circle. Nothing if the two
// radii differ by more than 0.01 mm or are zero.
std::optional<Path64> arc(const Point64 &from, const Point64 &to, const Point64 &centre,
                          bool clockwise);

// Non-zero fill. These and pieces() stop as soon as they meet more than MaximumPoints crossings.
Paths64 unite(const Paths64 &paths);
Paths64 subtract(const Paths64 &from, const Paths64 &paths);
Paths64 intersect(const Paths64 &a, const Paths64 &b);
Paths64 offset(const Paths64 &paths, Nm delta); // round joins; paths as unite() returns them
Paths64 stroke(const Path64 &path, Nm width); // round ends; a single point is a circle
// One element per separate piece: its outer contour, then its holes.
std::vector<Paths64> pieces(const Paths64 &paths);

// x -> 2 * axisX - x, keeping every loop's direction.
Paths64 mirror(const Paths64 &paths, Nm axisX);
Paths64 translate(const Paths64 &paths, Nm dx, Nm dy);
Rect64 bounds(const Paths64 &paths);
size_t pointCount(const Paths64 &paths);

} // namespace PcbCam
