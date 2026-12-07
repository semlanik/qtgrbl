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

#include "grblheightmap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace {
constexpr double missing = std::numeric_limits<double>::quiet_NaN();
bool validRect(const QRectF &rect)
{
    return std::isfinite(rect.x()) && std::isfinite(rect.y()) && std::isfinite(rect.width())
        && std::isfinite(rect.height()) && std::isfinite(rect.right())
        && std::isfinite(rect.bottom()) && rect.width() > 0 && rect.height() > 0
        && rect.right() > rect.left() && rect.bottom() > rect.top();
}
double tolerance(double a, double b)
{
    return 16 * std::numeric_limits<double>::epsilon()
        * std::max({ 1.0, std::abs(a), std::abs(b) });
}
double cubic(const std::array<double, 4> &p, double t)
{
    return p[1]
        + 0.5 * t
        * (p[2] - p[0]
           + t * (2 * p[0] - 5 * p[1] + 4 * p[2] - p[3] + t * (3 * (p[1] - p[2]) + p[3] - p[0])));
}
double blend(double a, double b, double t)
{
    if (t == 0)
        return a;
    if (t == 1)
        return b;
    return (1 - t) * a + t * b;
}
} // namespace

namespace QtGrbl {

bool HeightMap::setSize(const GridSize &size)
{
    if (size.columns < 2 || size.rows < 2
        || size_t(size.columns) > MaximumVertices / size_t(size.rows)) {
        clear();
        return false;
    }
    m_size = size;
    m_values.assign(size_t(size.columns) * size_t(size.rows), missing);
    m_filled = 0;
    return true;
}

bool HeightMap::setRect(const QRectF &rect)
{
    if (!validRect(rect))
        return false;
    m_rect = rect;
    return true;
}

void HeightMap::clear()
{
    m_values.clear();
    m_size = { };
    m_filled = 0;
}

bool HeightMap::isValid() const
{
    return m_size.columns >= 2 && m_size.rows >= 2 && validRect(m_rect)
        && m_values.size() == size_t(m_size.columns) * size_t(m_size.rows)
        && m_filled == m_values.size();
}

size_t HeightMap::indexOf(int column, int row) const
{
    return size_t(row) * size_t(m_size.columns) + size_t(column);
}

bool HeightMap::validPoint(int column, int row) const
{
    return column >= 0 && row >= 0 && column < m_size.columns && row < m_size.rows
        && indexOf(column, row) < m_values.size();
}

bool HeightMap::setVertexHeight(int column, int row, double z)
{
    if (!validPoint(column, row) || !std::isfinite(z))
        return false;
    auto &sample = m_values[indexOf(column, row)];
    if (!std::isfinite(sample))
        ++m_filled;
    sample = z;
    return true;
}

double HeightMap::value(int column, int row) const
{
    return validPoint(column, row) ? m_values[indexOf(column, row)] : missing;
}

QPointF HeightMap::position(int column, int row) const
{
    if (!validPoint(column, row) || !validRect(m_rect))
        return { missing, missing };
    return { m_rect.x() + m_rect.width() * (double(column) / (m_size.columns - 1)),
             m_rect.y() + m_rect.height() * (double(row) / (m_size.rows - 1)) };
}

bool HeightMap::contains(double x, double y) const
{
    return std::isfinite(x) && std::isfinite(y) && validRect(m_rect)
        && x >= m_rect.left() - tolerance(m_rect.left(), m_rect.right())
        && x <= m_rect.right() + tolerance(m_rect.left(), m_rect.right())
        && y >= m_rect.top() - tolerance(m_rect.top(), m_rect.bottom())
        && y <= m_rect.bottom() + tolerance(m_rect.top(), m_rect.bottom());
}

bool HeightMap::cell(double x, double y, int &column, int &row, double &tx, double &ty) const
{
    if (!isValid() || !contains(x, y))
        return false;
    const double gx = std::clamp((x - m_rect.x()) / m_rect.width(), 0.0, 1.0)
        * (m_size.columns - 1);
    const double gy = std::clamp((y - m_rect.y()) / m_rect.height(), 0.0, 1.0) * (m_size.rows - 1);
    column = std::min(int(std::floor(gx)), m_size.columns - 2);
    row = std::min(int(std::floor(gy)), m_size.rows - 2);
    tx = std::clamp(gx - column, 0.0, 1.0);
    ty = std::clamp(gy - row, 0.0, 1.0);
    return true;
}

double HeightMap::interpolateBilinear(double x, double y) const
{
    int column, row;
    double tx, ty;
    if (!cell(x, y, column, row, tx, ty))
        return missing;
    const double result = blend(blend(value(column, row), value(column + 1, row), tx),
                                blend(value(column, row + 1), value(column + 1, row + 1), tx), ty);
    return std::isfinite(result) ? result : missing;
}

double HeightMap::interpolate2D(double x, double y) const
{
    int column, row;
    double tx, ty;
    if (!cell(x, y, column, row, tx, ty))
        return missing;
    std::array<double, 4> rows;
    for (int j = 0; j < 4; ++j) {
        std::array<double, 4> samples;
        for (int i = 0; i < 4; ++i)
            samples[i] = value(std::clamp(column + i - 1, 0, m_size.columns - 1),
                               std::clamp(row + j - 1, 0, m_size.rows - 1));
        rows[j] = cubic(samples, tx);
    }
    const double result = cubic(rows, ty);
    return std::isfinite(result) ? result : missing;
}
} // namespace QtGrbl
