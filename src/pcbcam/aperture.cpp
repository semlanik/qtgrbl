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

#include "aperture.h"

#include "translation.h"

#include <algorithm>
#include <cmath>

namespace PcbCam {
namespace {

constexpr double Pi = 3.14159265358979323846;

Parsed<Aperture> failure(const QString &message)
{
    return {
        { },
        ParseError{ message, 0 }
    };
}

bool isSize(double mm)
{
    return mm > 0 && toNm(mm) > 0;
}

Paths64 rectangle(Nm width, Nm height)
{
    const Nm x = width / 2;
    const Nm y = height / 2;
    return {
        { point(-x, -y), point(width - x, -y), point(width - x, height - y), point(-x, height - y) }
    };
}

Paths64 oval(Nm width, Nm height)
{
    if (width == height)
        return { circle(point(0, 0), width) };
    const Nm x = std::max<Nm>(0, width - height) / 2;
    const Nm y = std::max<Nm>(0, height - width) / 2;
    return stroke({ point(-x, -y), point(x, y) }, std::min(width, height));
}

Paths64 polygon(double diameter, int vertices, double rotation)
{
    Path64 path;
    for (int i = 0; i < vertices; ++i) {
        const double angle = (rotation + i * 360.0 / vertices) * Pi / 180;
        path.push_back(point(toNm(diameter / 2 * std::cos(angle)),
                             toNm(diameter / 2 * std::sin(angle))));
    }
    return { path };
}

} // namespace

Parsed<Aperture> standardAperture(char type, const QList<double> &parameters)
{
    const QString wrong = Tr::tr("Wrong parameters of an aperture of type %1.").arg(QChar(type));
    const qsizetype count = parameters.size();
    for (const double value : parameters) {
        if (!std::isfinite(value) || std::abs(value) > toMm(MaximumCoordinate))
            return failure(wrong);
    }

    Aperture aperture;
    double smallest = 0; // the hole must be smaller
    qsizetype holeIndex = 0;
    try {
        switch (type) {
        case 'C':
            if (count < 1 || count > 2 || parameters[0] < 0)
                return failure(wrong);
            holeIndex = 1;
            smallest = parameters[0];
            aperture.circleDiameter = toNm(smallest);
            if (*aperture.circleDiameter > 0)
                aperture.shape = { circle(point(0, 0), *aperture.circleDiameter) };
            break;
        case 'R':
        case 'O':
            if (count < 2 || count > 3 || !isSize(parameters[0]) || !isSize(parameters[1]))
                return failure(wrong);
            holeIndex = 2;
            smallest = std::min(parameters[0], parameters[1]);
            if (type == 'R') {
                aperture.rectangle = qMakePair(toNm(parameters[0]), toNm(parameters[1]));
                aperture.shape = rectangle(aperture.rectangle->first, aperture.rectangle->second);
            } else {
                aperture.shape = oval(toNm(parameters[0]), toNm(parameters[1]));
            }
            break;
        case 'P':
            if (count < 2 || count > 4 || !isSize(parameters[0]) || parameters[1] < 3
                || parameters[1] > 12 || parameters[1] != std::floor(parameters[1])) {
                return failure(wrong);
            }
            holeIndex = 3;
            smallest = parameters[0];
            aperture.shape = polygon(parameters[0], int(parameters[1]), parameters.value(2, 0));
            break;
        default:
            return failure(Tr::tr("Unknown aperture type %1.").arg(QChar(type)));
        }

        if (count > holeIndex) {
            const double hole = parameters[holeIndex];
            if (!isSize(hole) || hole >= smallest)
                return failure(wrong);
            aperture.shape = subtract(aperture.shape, { circle(point(0, 0), toNm(hole)) });
            aperture.circleDiameter.reset();
            aperture.rectangle.reset();
        }
    } catch (const std::exception &) {
        return failure(Tr::tr("The aperture has too many points."));
    }
    return { aperture, std::nullopt };
}

} // namespace PcbCam
