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

#include <QColor>
#include <QQuickItem>

// The drafting grid behind BlueprintPaper, built as scene-graph geometry: it
// is rebuilt only when its size, steps or colours change, and never repainted
// by a CPU rasteriser. Every line is a one-pixel-wide quad on the pixel column
// (row) at a multiple of the step; crossing lines and major lines over minor
// ones blend their alpha as on the canvas this replaced.
class BlueprintGrid : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(int minorStep READ minorStep WRITE setMinorStep NOTIFY minorStepChanged)
    Q_PROPERTY(int majorStep READ majorStep WRITE setMajorStep NOTIFY majorStepChanged)
    Q_PROPERTY(QColor minorColor READ minorColor WRITE setMinorColor NOTIFY minorColorChanged)
    Q_PROPERTY(QColor majorColor READ majorColor WRITE setMajorColor NOTIFY majorColorChanged)

public:
    explicit BlueprintGrid(QQuickItem *parent = nullptr);

    int minorStep() const { return m_minorStep; }
    void setMinorStep(int step);
    int majorStep() const { return m_majorStep; }
    void setMajorStep(int step);
    QColor minorColor() const { return m_minorColor; }
    void setMinorColor(const QColor &color);
    QColor majorColor() const { return m_majorColor; }
    void setMajorColor(const QColor &color);

signals:
    void minorStepChanged();
    void majorStepChanged();
    void minorColorChanged();
    void majorColorChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    int m_minorStep = 16;
    int m_majorStep = 80;
    QColor m_minorColor = Qt::transparent;
    QColor m_majorColor = Qt::transparent;
    bool m_geometryDirty = true;
};
