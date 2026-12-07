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

#pragma once

#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QtQmlIntegration>
#include <limits>
#include <vector>

namespace QtGrbl {
static_assert(std::numeric_limits<qreal>::digits >= 53,
              "Height maps require double-precision Qt coordinates");

class GridSize
{
    Q_GADGET
    QML_VALUE_TYPE(gridSize)
    QML_CONSTRUCTIBLE_VALUE
    Q_PROPERTY(int rows MEMBER rows)
    Q_PROPERTY(int columns MEMBER columns)
public:
    GridSize() = default;
    Q_INVOKABLE GridSize(int columns_, int rows_) : columns(columns_), rows(rows_) { }
    int columns = 0;
    int rows = 0;
    friend bool operator==(const GridSize &a, const GridSize &b)
    {
        return a.columns == b.columns && a.rows == b.rows;
    }
    friend bool operator!=(const GridSize &a, const GridSize &b) { return !(a == b); }
};

class HeightMap
{
public:
    static constexpr size_t MaximumVertices = 1000000;
    // Legacy Catmull-Rom interpolation; NaN for invalid/uncovered queries.
    double interpolate2D(double x, double y) const;
    // Bounded interpolation for machining: no cubic overshoot between samples.
    double interpolateBilinear(double x, double y) const;
    bool setVertexHeight(int column, int row, double z);
    bool isValid() const;
    bool contains(double x, double y) const;
    void clear();
    GridSize size() const { return m_size; }
    QRectF rect() const { return m_rect; }
    bool setSize(const GridSize &size);
    bool setRect(const QRectF &rect);
    double value(int column, int row) const;
    QPointF position(int column, int row) const;

private:
    bool validPoint(int column, int row) const;
    size_t indexOf(int column, int row) const;
    bool cell(double x, double y, int &column, int &row, double &tx, double &ty) const;
    std::vector<double> m_values;
    GridSize m_size;
    QRectF m_rect;
    size_t m_filled = 0;
};
} // namespace QtGrbl
