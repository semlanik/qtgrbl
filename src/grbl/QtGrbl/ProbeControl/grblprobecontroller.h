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
#include <QtQmlIntegration>

struct ValueGetter;

namespace QtGrbl {

class GridSize
{
    Q_GADGET
    QML_VALUE_TYPE(gridSize)
    QML_CONSTRUCTIBLE_VALUE

    Q_PROPERTY(int rows MEMBER rows)
    Q_PROPERTY(int columns MEMBER columns)

public:
    GridSize() = default;
    Q_INVOKABLE GridSize(int columns_, int rows_) : columns(columns_ > 0 ? columns_ : 0), rows(rows_ > 0 ? rows_ : 0) {}

    int columns = 0;
    int rows = 0;

    friend bool operator ==(const GridSize &lhs, const GridSize &rhs)
    {
        return lhs.columns == rhs.columns && lhs.rows == rhs.columns;
    }

    friend bool operator !=(const GridSize &lhs, const GridSize &rhs)
    {
        return !operator ==(lhs, rhs);
    }
};

class HeightMap
{
public:
    HeightMap() = default;

    qreal interpolate2D(qreal x, qreal y) const;

    void setValue(int col, int row, qreal z);
    bool isValid() const;

    void clear();

    GridSize size() const { return m_size; }
    QRectF rect() const { return m_rect; }

    void setSize(const GridSize &size);
    void setRect(const QRectF &rect) { m_rect = rect; }

private:
    friend struct ::ValueGetter;

    size_t indexOf(int col, int row) const;
    qreal value(int col, int row) const;
    qreal &value(int col, int row);

    bool isValidPoint(int col, int row) const;

    //Vertex values
    std::vector<qreal> m_values;

    // Size of Height map grid
    GridSize m_size;

    // Height map top-left corner
    QRectF m_rect{};
};

class GrblProbeController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the active GrblEngine")

    Q_PROPERTY(QRectF dimentions READ dimentions WRITE setDimentions NOTIFY dimentionsChanged FINAL)
    Q_PROPERTY(GridSize gridSize READ gridSize WRITE setGridSize NOTIFY gridSizeChanged FINAL)

public:
    GrblProbeController(QObject *parent = nullptr);

    qreal translate(qreal zCoord);

    QRectF dimentions() const;
    void setDimentions(const QRectF &dimentions);

    GridSize gridSize() const;
    void setGridSize(const GridSize &size);

signals:
    void dimentionsChanged();

    void gridSizeChanged();

private:
    HeightMap m_map;
    GridSize m_gridSize;
};

}
