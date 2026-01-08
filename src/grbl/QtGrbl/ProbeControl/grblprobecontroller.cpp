/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "grblprobecontroller.h"

#include <limits>

namespace {
inline int indexOfImpl(int col, int row, int numColum)
{
    return numColum * row + col;
}

double interpolateImpl(const double (&p)[4], double x)
{
    return p[1] + 0.5 * x * (p[2] - p[0] + x * (2.0 * p[0] - 5.0 * p[1] + 4.0 * p[2] - p[3] + x * (3.0 * (p[1] - p[2]) + p[3] - p[0])));
}

double interpolate2DImpl(const double (&p)[16], double x, double y)
{
    return interpolateImpl(
        (double[4]) {
            interpolateImpl((double[4]){p[0], p[1], p[2], p[3]}, y),
            interpolateImpl((double[4]){p[4], p[5], p[6], p[7]}, y),
            interpolateImpl((double[4]){p[8], p[9], p[10], p[11]}, y),
            interpolateImpl((double[4]){p[12], p[13], p[14], p[15]}, y),
        }, x);
}

struct PGetter
{
    PGetter(int p1_, int size_) : p1(p1_), size(size_) {}

    template<int i>
    int p();
    int size;
    int p1;
};

template<>
int PGetter::p<0>() { return p1 == 0 ? 0 : p1 - 1; }
template<>
int PGetter::p<1>() { return p1; }
template<>
int PGetter::p<2>() { return p1 + 1; }
template<>
int PGetter::p<3>() { return p1 + 2 == size ? p1 + 1 : p1 + 2; }
}

struct ValueGetter
{
    ValueGetter(const QtGrbl::HeightMap &map_, qreal x, qreal y) : map(map_),
        xg(map.m_size.columns, p1X(x)),
        yg(map.m_size.rows, p1Y(y)) {}

    template<int x, int y>
    double v()
    {
        return map.m_values[indexOfImpl(xg.p<x>(), yg.p<y>(), map.size().columns)];
    }

    int p1X(qreal x) const
    {
        return int((x - map.m_rect.x()) * map.m_size.columns / map.m_rect.width());
    };

    int p1Y(qreal y) const
    {
        return int((y - map.m_rect.y()) * map.m_size.rows / map.m_rect.height());
    };

private:
    const QtGrbl::HeightMap &map;
    PGetter xg;
    PGetter yg;
};

namespace QtGrbl {

qreal HeightMap::interpolate2D(qreal x, qreal y) const
{

    if (m_rect.contains(x, y)) {
        qCritical() << "Unable to interpolate value at (" << x << "," << y
                    << "). Position is out of height map rect " << m_rect;
        return 0.0;
    }

    ValueGetter vg(*this, x, y);

    return interpolate2DImpl(
        (double[16]){
            vg.v<0,0>(), vg.v<1,0>(), vg.v<2,0>(), vg.v<3,0>(),
            vg.v<0,1>(), vg.v<1,1>(), vg.v<2,1>(), vg.v<3,1>(),
            vg.v<0,2>(), vg.v<1,2>(), vg.v<2,2>(), vg.v<3,2>(),
            vg.v<0,3>(), vg.v<1,3>(), vg.v<2,3>(), vg.v<3,3>(),
        },
        x, y);

    // // 0.5 *(   	(2 * P1) +
    // //        (-P0 + P2) * t +
    // //        (2*P0 - 5*P1 + 4*P2 - P3) * t2 +
    // //        (-P0 + 3*P1- 3*P2 + P3) * t3)


    // p.value(0, 0) = value(nearestCol - 1, nearestRow - 1);
    // p.value(1, 1) = value(nearestCol, nearestRow);

    return 0.0;
}

void HeightMap::setValue(int col, int row, qreal z)
{
    if (!isValidPoint(col, row))
        return;

    m_values[indexOf(col, row)] = z;
}

void HeightMap::setSize(const GridSize &size)
{
    if (std::numeric_limits<size_t>::max() / size.rows > size.columns) {
        qCritical("Requested HeigtMap size is out of bound: %d x %d", size.columns, size.rows);
        clear();
        return;
    }

    if (size.columns < 2 || size.rows < 2)
    {
        qCritical("Requested HeigtMap %d x %d is not suitable for bicubic interpolation."
                  " Reduce the probe interval to have at least 2 x 2 heigt map", size.columns, size.rows);
        clear();
        return;
    }

    m_size = size;
    m_values.resize(m_size.rows * m_size.columns);
}

bool HeightMap::isValid() const
{
    return m_size.rows > 0 && m_size.columns > 0
           && m_values.size() == (m_size.rows * m_size.columns)
           && m_rect.width() > 0 && m_rect.height() > 0;
}

void HeightMap::clear()
{
    m_size.rows = 0;
    m_size.columns = 0;
    m_values.clear();
}

size_t HeightMap::indexOf(int col, int row) const
{
    return indexOfImpl(col, row, m_size.columns);
}

qreal HeightMap::value(int col, int row) const
{
    if (!isValidPoint(col, row))
        return std::numeric_limits<qreal>::quiet_NaN();

    return m_values[indexOf(col, row)];
}

qreal &HeightMap::value(int col, int row)
{
    Q_ASSERT_X(isValidPoint(col, row), "HeightMap::value", "Point is out of range");
    return m_values[indexOf(col, row)];
}

bool HeightMap::isValidPoint(int col, int row) const
{
    if (col > m_size.columns || row > m_size.rows || col < 0 || row < 0) {
        qCritical("Point is out of range: %d > %d || %d > %d", col, m_size.columns, row, m_size.rows);
        return false;
    }

    return true;
}

GrblProbeController::GrblProbeController(QObject *parent) : QObject(parent) {}

QRectF GrblProbeController::dimentions() const
{
    return m_map.rect();
}

void GrblProbeController::setDimentions(const QRectF &dimentions)
{
    if (m_map.rect() == dimentions)
        return;
    m_map.setRect(dimentions);
    emit dimentionsChanged();
}

GridSize GrblProbeController::gridSize() const
{
    return m_map.size();
}

void GrblProbeController::setGridSize(const GridSize &size)
{
    if (m_map.size() != size)
        return;

    m_map.setSize(size);
    emit gridSizeChanged();
}

}
