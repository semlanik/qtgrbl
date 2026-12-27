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

#include "aperture.h"

#include "macroexpression.h"
#include "translation.h"

#include <QPointF>

#include <algorithm>
#include <cmath>
#include <utility>

namespace PcbCam {
namespace {

using Error = std::optional<QString>;

constexpr double Pi = 3.14159265358979323846;

class Macro
{
public:
    Macro(const QList<double> &parameters, double millimetresPerUnit) : m_unitMm(millimetresPerUnit)
    {
        for (qsizetype i = 0; i < parameters.size(); ++i)
            m_variables.insert(int(i) + 1, parameters.at(i));
    }

    Error block(const QByteArray &text)
    {
        if (text.isEmpty() || isComment(text))
            return std::nullopt;
        if (text.startsWith('$'))
            return assignment(text);
        QList<double> values;
        for (const QByteArray &field : text.split(',')) {
            const std::optional<double> value = evaluate(field, m_variables);
            if (!value)
                return wrong(text);
            values.append(*value);
        }
        const double code = values.takeFirst();
        const std::optional<Path64> shape = primitive(code, values);
        if (!shape)
            return code == 7 ? Tr::tr("Thermal macros are not supported.") : wrong(text);
        // The exposure cuts from what is there already, not from what follows.
        if (!shape->empty())
            m_shape = values.first() == 1 ? unite(joined(*shape)) : subtract(m_shape, { *shape });
        return std::nullopt;
    }

    Paths64 takeShape() { return std::move(m_shape); }

private:
    Paths64 joined(const Path64 &path) const
    {
        Paths64 paths = m_shape;
        paths.push_back(path);
        return paths;
    }

    static QString wrong(const QByteArray &text)
    {
        return Tr::tr("Wrong or unsupported part of an aperture macro: %1")
            .arg(QString::fromLatin1(text.left(40)));
    }

    // "0 text"; "0,1" would be a primitive.
    static bool isComment(const QByteArray &text)
    {
        return text.startsWith('0')
            && (text.size() == 1 || (text.at(1) != ',' && (text.at(1) < '0' || text.at(1) > '9')));
    }

    Error assignment(const QByteArray &text)
    {
        const qsizetype equals = text.indexOf('=');
        bool ok = equals > 1 && equals <= 10;
        const QByteArray name = ok ? text.sliced(1, equals - 1) : QByteArray();
        ok = ok
            && std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; })
            && name.toInt() > 0;
        const std::optional<double> value = ok ? evaluate(text.sliced(equals + 1), m_variables)
                                               : std::nullopt;
        if (!value)
            return wrong(text);
        m_variables.insert(name.toInt(), *value);
        return std::nullopt;
    }

    // The outline, empty if it covers nothing; no value if v does not fit the
    // primitive. v begins with the exposure and ends with the rotation.
    std::optional<Path64> primitive(double code, const QList<double> &v) const
    {
        const qsizetype count = v.size();
        if (count < 4 || (v[0] != 0 && v[0] != 1))
            return std::nullopt;
        const double turn = v.last();
        if (code == 1 && (count == 4 || count == 5) && v[1] >= 0) {
            const std::optional<Path64> centre = path(
                {
                    { v[2], v[3] }
            },
                count == 5 ? turn : 0);
            const double diameter = v[1] * m_unitMm;
            if (!centre || diameter > toMm(MaximumCoordinate))
                return std::nullopt;
            return toNm(diameter) > 0 ? circle(centre->front(), toNm(diameter)) : Path64();
        }
        if (code == 20 && count == 7 && v[1] >= 0) {
            // Square ends: the corners lie half a width beside the segment.
            const double dx = v[4] - v[2];
            const double dy = v[5] - v[3];
            const double length = std::hypot(dx, dy);
            if (length == 0)
                return Path64();
            const double x = -dy / length * v[1] / 2;
            const double y = dx / length * v[1] / 2;
            return polygon(
                {
                    { v[2] - x, v[3] - y },
                    { v[4] - x, v[5] - y },
                    { v[4] + x, v[5] + y },
                    { v[2] + x, v[3] + y }
            },
                turn);
        }
        if (code == 21 && count == 6 && v[1] >= 0 && v[2] >= 0) {
            const double x = v[1] / 2;
            const double y = v[2] / 2;
            return polygon(
                {
                    { v[3] - x, v[4] - y },
                    { v[3] + x, v[4] - y },
                    { v[3] + x, v[4] + y },
                    { v[3] - x, v[4] + y }
            },
                turn);
        }
        if (code == 4 && isWhole(v[1], 1, 5000) && count == 2 * (qsizetype(v[1]) + 1) + 3) {
            QList<QPointF> points;
            for (qsizetype i = 2; i + 1 < count; i += 2)
                points.append({ v[i], v[i + 1] });
            const QPointF gap = points.takeLast() - points.first();
            if (std::abs(gap.x()) > 1e-6 || std::abs(gap.y()) > 1e-6)
                return std::nullopt;
            return polygon(points, turn);
        }
        if (code == 5 && count == 6 && isWhole(v[1], 3, 12) && v[4] > 0) {
            QList<QPointF> points;
            for (int i = 0; i < int(v[1]); ++i) {
                const double angle = 2 * Pi * i / v[1];
                points.append({ v[2] + v[4] / 2 * std::cos(angle),
                                v[3] + v[4] / 2 * std::sin(angle) });
            }
            return polygon(points, turn);
        }
        return std::nullopt;
    }

    static bool isWhole(double value, int low, int high)
    {
        return value >= low && value <= high && value == std::floor(value);
    }

    std::optional<Path64> polygon(const QList<QPointF> &points, double turn) const
    {
        std::optional<Path64> result = path(points, turn);
        if (result) {
            const double area = Clipper2Lib::Area(*result);
            if (area == 0)
                result->clear();
            else if (area < 0)
                std::reverse(result->begin(), result->end());
        }
        return result;
    }

    // From the file's units, turned about the origin by degrees; nothing if out
    // of range.
    std::optional<Path64> path(const QList<QPointF> &points, double degrees) const
    {
        const double sine = std::sin(degrees * Pi / 180);
        const double cosine = std::cos(degrees * Pi / 180);
        const double limit = toMm(MaximumCoordinate);
        Path64 result;
        for (const QPointF &p : points) {
            const double x = (p.x() * cosine - p.y() * sine) * m_unitMm;
            const double y = (p.x() * sine + p.y() * cosine) * m_unitMm;
            if (!(std::abs(x) <= limit && std::abs(y) <= limit)) // NaN is refused too
                return std::nullopt;
            result.push_back(point(toNm(x), toNm(y)));
        }
        return result;
    }

    QHash<int, double> m_variables;
    double m_unitMm;
    Paths64 m_shape;
};

} // namespace

Parsed<Aperture> macroAperture(const QByteArrayList &blocks, const QList<double> &parameters,
                               double millimetresPerUnit)
{
    try {
        Macro macro(parameters, millimetresPerUnit);
        for (const QByteArray &block : blocks) {
            if (const Error error = macro.block(block.trimmed()))
                return {
                    { },
                    ParseError{ *error, 0 }
                };
        }
        Aperture aperture;
        aperture.shape = macro.takeShape();
        return { aperture, std::nullopt };
    } catch (const std::exception &) {
        return {
            { },
            ParseError{ Tr::tr("The aperture has too many points."), 0 }
        };
    }
}

} // namespace PcbCam
