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

#include "pcbimportcontroller.h"

#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>

namespace QtGrbl {

// The board as it will be cut, fitted into the item: copper, tool paths, holes and a ring
// around every place a diagnostic names.
class PcbPreview : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QtGrbl::PcbImportController *controller READ controller WRITE setController NOTIFY
                   controllerChanged)
    Q_PROPERTY(QColor copperColor MEMBER m_copperColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor pathColor MEMBER m_pathColor NOTIFY colorsChanged)
    Q_PROPERTY(QColor warningColor MEMBER m_warningColor NOTIFY colorsChanged)
public:
    explicit PcbPreview(QQuickItem *parent = nullptr);

    PcbImportController *controller() const { return m_controller; }
    void setController(PcbImportController *controller);
    void paint(QPainter *painter) override;

signals:
    void controllerChanged();
    void colorsChanged();

private:
    QPointer<PcbImportController> m_controller;
    QColor m_copperColor = Qt::gray;
    QColor m_pathColor = Qt::black;
    QColor m_warningColor = Qt::red;
};

} // namespace QtGrbl
