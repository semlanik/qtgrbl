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

#include "grblheightmapsurface.h"
#include <QVector2D>
#include <QVector3D>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace QtGrbl {
namespace {
bool renderable(double value)
{
    return std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max();
}
}
void HeightMapSurface::setController(GrblProbeController *controller)
{
    if (m_controller == controller)
        return;
    if (m_controller)
        disconnect(m_controller, nullptr, this, nullptr);
    m_controller = controller;
    if (controller) {
        connect(controller, &GrblProbeController::mapChanged, this, &HeightMapSurface::updateData);
        connect(controller, &QObject::destroyed, this, [this] {
            m_controller = nullptr;
            updateData();
            emit controllerChanged();
        });
    }
    updateData();
    emit controllerChanged();
}
void HeightMapSurface::setWireframe(bool wireframe)
{
    if (m_wireframe == wireframe)
        return;
    m_wireframe = wireframe;
    updateData();
    emit wireframeChanged();
}
void HeightMapSurface::updateData()
{
    clear();
    setBounds({ }, { });
    m_hasData = false;
    m_minimumHeight = 0;
    m_maximumHeight = 0;
    m_width = 0;
    m_height = 0;
    auto finish = [this] {
        update();
        emit dataChanged();
    };
    if (!m_controller || !m_controller->hasMap()) {
        finish();
        return;
    }
    const auto &map = m_controller->map();
    const auto size = map.size();
    const double width = map.rect().width();
    const double height = map.rect().height();
    double minimum = std::numeric_limits<double>::infinity();
    double maximum = -minimum;
    for (int row = 0; row < size.rows; ++row)
        for (int col = 0; col < size.columns; ++col) {
            const double z = map.value(col, row) - m_controller->referenceZ();
            if (!std::isfinite(z)) {
                finish();
                return;
            }
            minimum = std::min(minimum, z);
            maximum = std::max(maximum, z);
        }
    const double range = maximum - minimum;
    if (!renderable(width) || !renderable(height) || !renderable(range) || float(width) <= 0
        || float(height) <= 0) {
        finish();
        return;
    }
    const double middle = minimum / 2 + maximum / 2;
    struct Vertex
    {
        QVector3D position;
        QVector3D normal;
        QVector2D heightCoordinate;
        QVector2D gridCoordinate;
    };
    struct Normal
    {
        double x = 0;
        double y = 0;
        double z = 0;
    };
    QVector<Vertex> vertices(size.columns * size.rows);
    QVector<Normal> normals(vertices.size());
    QVector<quint32> indices;
    indices.reserve(m_wireframe
                        ? 2 * (size.rows * (size.columns - 1) + size.columns * (size.rows - 1))
                        : (size.columns - 1) * (size.rows - 1) * 6);
    for (int row = 0; row < size.rows; ++row)
        for (int col = 0; col < size.columns; ++col) {
            const double z = map.value(col, row) - m_controller->referenceZ();
            auto &vertex = vertices[row * size.columns + col];
            // Center before converting to display floats: large work offsets must
            // never erase the local grid spacing or its small height differences.
            vertex.position = { float(width * (double(col) / (size.columns - 1) - 0.5)),
                                float(height * (double(row) / (size.rows - 1) - 0.5)),
                                float(z - middle) };
            vertex.heightCoordinate = { float(range > 0 ? (z - minimum) / range : 0.5), 0 };
            vertex.gridCoordinate = { float(col), float(row) };
        }
    auto triangle = [&](quint32 a, quint32 b, quint32 c) {
        if (!m_wireframe)
            indices << a << b << c;
        const auto &p = vertices[a].position;
        const auto &q = vertices[b].position;
        const auto &r = vertices[c].position;
        // Cross products and normalization use double to avoid float overflow
        // or underflow on very large or very small display extents.
        const double ux = double(q.x()) - p.x();
        const double uy = double(q.y()) - p.y();
        const double uz = double(q.z()) - p.z();
        const double vx = double(r.x()) - p.x();
        const double vy = double(r.y()) - p.y();
        const double vz = double(r.z()) - p.z();
        const Normal n{ uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx };
        for (auto index : { a, b, c }) {
            normals[index].x += n.x;
            normals[index].y += n.y;
            normals[index].z += n.z;
        }
    };
    for (int row = 0; row < size.rows - 1; ++row)
        for (int col = 0; col < size.columns - 1; ++col) {
            const quint32 a = row * size.columns + col;
            const quint32 b = a + 1;
            const quint32 c = a + size.columns;
            const quint32 d = c + 1;
            triangle(a, b, c);
            triangle(b, d, c);
        }
    if (m_wireframe) {
        for (int row = 0; row < size.rows; ++row)
            for (int col = 0; col < size.columns; ++col) {
                const quint32 a = row * size.columns + col;
                if (col + 1 < size.columns)
                    indices << a << a + 1;
                if (row + 1 < size.rows)
                    indices << a << a + size.columns;
            }
    }
    for (qsizetype i = 0; i < vertices.size(); ++i) {
        const auto &n = normals[i];
        const double length = std::hypot(n.x, n.y, n.z);
        vertices[i].normal = length > 0
            ? QVector3D(float(n.x / length), float(n.y / length), float(n.z / length))
            : QVector3D(0, 0, 1);
    }
    setVertexData(QByteArray(reinterpret_cast<const char *>(vertices.constData()),
                             vertices.size() * sizeof(Vertex)));
    setIndexData(QByteArray(reinterpret_cast<const char *>(indices.constData()),
                            indices.size() * sizeof(quint32)));
    setStride(sizeof(Vertex));
    setPrimitiveType(m_wireframe ? PrimitiveType::Lines : PrimitiveType::Triangles);
    addAttribute(Attribute::PositionSemantic, offsetof(Vertex, position), Attribute::F32Type);
    addAttribute(Attribute::NormalSemantic, offsetof(Vertex, normal), Attribute::F32Type);
    addAttribute(Attribute::TexCoord0Semantic, offsetof(Vertex, heightCoordinate),
                 Attribute::F32Type);
    addAttribute(Attribute::TexCoord1Semantic, offsetof(Vertex, gridCoordinate),
                 Attribute::F32Type);
    addAttribute(Attribute::IndexSemantic, 0, Attribute::U32Type);
    setBounds({ float(-width / 2), float(-height / 2), float(minimum - middle) },
              { float(width / 2), float(height / 2), float(maximum - middle) });
    m_minimumHeight = minimum;
    m_maximumHeight = maximum;
    m_width = width;
    m_height = height;
    m_hasData = true;
    finish();
}
} // namespace QtGrbl
