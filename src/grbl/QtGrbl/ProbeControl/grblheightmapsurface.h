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

#include "grblprobecontroller.h"
#include <QPointer>
#include <QQuick3DGeometry>

namespace QtGrbl {
class HeightMapSurface : public QQuick3DGeometry
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QtGrbl::GrblProbeController *controller READ controller WRITE setController NOTIFY
                   controllerChanged)
    Q_PROPERTY(double minimumHeight READ minimumHeight NOTIFY dataChanged)
    Q_PROPERTY(double maximumHeight READ maximumHeight NOTIFY dataChanged)
    Q_PROPERTY(double surfaceWidth READ surfaceWidth NOTIFY dataChanged)
    Q_PROPERTY(double surfaceHeight READ surfaceHeight NOTIFY dataChanged)
    Q_PROPERTY(bool hasData READ hasData NOTIFY dataChanged)
    Q_PROPERTY(bool wireframe READ wireframe WRITE setWireframe NOTIFY wireframeChanged)
public:
    HeightMapSurface() = default;
    GrblProbeController *controller() const { return m_controller; }
    void setController(GrblProbeController *controller);
    double minimumHeight() const { return m_minimumHeight; }
    double maximumHeight() const { return m_maximumHeight; }
    double surfaceWidth() const { return m_width; }
    double surfaceHeight() const { return m_height; }
    bool hasData() const { return m_hasData; }
    bool wireframe() const { return m_wireframe; }
    void setWireframe(bool wireframe);
signals:
    void controllerChanged();
    void dataChanged();
    void wireframeChanged();

private:
    void updateData();
    QPointer<GrblProbeController> m_controller;
    double m_minimumHeight = 0;
    double m_maximumHeight = 0;
    double m_width = 0;
    double m_height = 0;
    bool m_hasData = false;
    bool m_wireframe = false;
};
} // namespace QtGrbl
