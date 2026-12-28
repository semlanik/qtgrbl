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

#include <QByteArray>
#include <QByteArrayList>
#include <QByteArrayView>
#include <QCoreApplication>
#include <QString>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>

namespace QtGrbl::Numeric {
using Position = std::array<double, 3>;
constexpr double Pi = 3.141592653589793238462643383279502884;
// The arc's angular travel as GRBL computes it (mc_arc() in motion_control.c):
// from the start and end vectors (center to point), and any travel within
// ARC_ANGULAR_TRAVEL_EPSILON (config.h) of zero is a full turn. An exact
// start == end test would miss a full circle whose start carries rounding.
inline double sweepAngle(double startU, double startV, double endU, double endV, bool clockwise)
{
    constexpr double Epsilon = 5e-7;
    double sweep = std::atan2(startU * endV - startV * endU, startU * endU + startV * endV);
    if (clockwise && sweep >= -Epsilon)
        sweep -= 2 * Pi;
    if (!clockwise && sweep <= Epsilon)
        sweep += 2 * Pi;
    return sweep;
}
// A point of an arc that is outermost along a plane axis (at 0, 90, 180 or 270 degrees), and
// the angle travelled to it from the start, 0 to |sweep|.
struct ArcExtreme
{
    double u = 0;
    double v = 0;
    double travelled = 0;
};
struct ArcExtremes
{
    std::array<ArcExtreme, 4> points;
    int count = 0;
};
// Those the arc passes, at the distance `radius` from the centre. All angles are in radians.
// None for a non-finite input, a radius not above 0, or no sweep.
inline ArcExtremes arcExtremes(double centreU, double centreV, double startAngle, double sweep,
                               double radius)
{
    ArcExtremes result;
    if (!std::isfinite(centreU) || !std::isfinite(centreV)
        || !std::isfinite(startAngle) || !std::isfinite(sweep) || !std::isfinite(radius)
        || !(radius > 0) || sweep == 0)
        return { };
    for (int quadrant = 0; quadrant < 4; ++quadrant) {
        const double angle = quadrant * Pi / 2;
        double travelled = sweep < 0 ? startAngle - angle : angle - startAngle;
        travelled = std::fmod(travelled, 2 * Pi);
        if (travelled < 0)
            travelled += 2 * Pi;
        if (travelled <= std::abs(sweep) + 1e-14) {
            result.points[result.count].u = centreU + radius * std::cos(angle);
            result.points[result.count].v = centreV + radius * std::sin(angle);
            result.points[result.count].travelled = std::min(travelled, std::abs(sweep));
            ++result.count;
        }
    }
    return result;
}
// a + b, or the largest double where that overflows: sums of huge but
// accepted G-code values stay finite.
inline double saturatingSum(double a, double b)
{
    const double sum = a + b;
    return std::isfinite(sum) ? sum : std::numeric_limits<double>::max();
}
inline bool finite(const Position &p)
{
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}
// Exactly count comma-separated finite values (3 or more), of which X, Y and Z (the first
// three) go to result, scaled. The other values are checked but dropped. result is left
// unchanged on failure.
inline bool axes(const QByteArray &text, int count, Position &result, double scale = 1)
{
    if (count < 3)
        return false;
    const auto fields = text.split(',');
    if (fields.size() != count)
        return false;
    Position parsed;
    for (int i = 0; i < count; ++i) {
        bool ok = false;
        const double value = fields[i].toDouble(&ok) * scale;
        if (!ok || !std::isfinite(value))
            return false;
        if (i < 3)
            parsed[i] = value;
    }
    result = parsed;
    return true;
}
inline bool triplet(const QByteArray &text, Position &result, double scale = 1)
{
    return axes(text, 3, result, scale);
}
// All emitted coordinates use millimetres and six decimal places. Rounding is
// done only at the transport boundary; never reuse rounded output as geometry.
inline QByteArray format(double value)
{
    if (!std::isfinite(value) || std::abs(value) > 1e9)
        return { };
    if (std::abs(value) < 0.0000005)
        value = 0;
    const auto text = QByteArray::number(value, 'f', 6);
    return text == "-0.000000" ? QByteArray("0.000000") : text;
}
inline bool close(const Position &a, const Position &b, double tolerance)
{
    if (!finite(a) || !finite(b))
        return false;
    for (int i = 0; i < 3; ++i)
        if (std::abs(a[i] - b[i]) > tolerance)
            return false;
    return true;
}
// Work coordinate system words: "G54".."G59", "G59.1".."G59.3" for 54-59 and 591-593; empty
// otherwise. Here rather than in GrblParsers (which forwards to them) because MachineSnapshot
// needs them and the probe tests build it without the machine/ sources.
inline QByteArray wcsWord(int system)
{
    if (system >= 54 && system <= 59)
        return 'G' + QByteArray::number(system);
    if (system >= 591 && system <= 593)
        return "G59." + QByteArray::number(system - 590);
    return {};
}
// The inverse, for a word with or without the leading 'G'.
inline std::optional<int> wcsFromWord(QByteArrayView word)
{
    if (word.startsWith('G') || word.startsWith('g'))
        word = word.sliced(1);
    if (word.size() == 2 && word.at(0) == '5' && word.at(1) >= '4' && word.at(1) <= '9')
        return 50 + (word.at(1) - '0');
    if (word.size() == 4 && word.startsWith("59.") && word.at(3) >= '1' && word.at(3) <= '3')
        return 590 + (word.at(3) - '0');
    return std::nullopt;
}
// Find Z 0 retracts to the clearance (work Z) above a contact at work Z =
// plate thickness: it must lift off by a thousandth, with room for the
// binary rounding of a typed difference. Empty when it does; NaN fails. The
// session refuses to start without it, and the travel planner and the probe
// dialog check it first.
inline QString clearanceError(double clearance, double plateThickness)
{
    if (clearance - plateThickness > 0.0005)
        return { };
    return plateThickness > 0
            ? QCoreApplication::translate("GrblFindZero",
                                          "Clearance must be above the plate thickness")
            : QCoreApplication::translate("GrblFindZero", "Clearance must be above Z 0");
}
} // namespace QtGrbl::Numeric
