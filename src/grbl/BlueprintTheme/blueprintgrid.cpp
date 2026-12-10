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

#include "blueprintgrid.h"

#include <QSGFlatColorMaterial>
#include <QSGGeometryNode>

namespace {

// One node per colour; the root holds the minor node first so the major
// lines are drawn on top.
QSGGeometryNode *createLinesNode()
{
    auto *node = new QSGGeometryNode;
    auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
    geometry->setDrawingMode(QSGGeometry::DrawTriangles);
    node->setGeometry(geometry);
    node->setFlag(QSGNode::OwnsGeometry);
    node->setMaterial(new QSGFlatColorMaterial);
    node->setFlag(QSGNode::OwnsMaterial);
    return node;
}

void setColor(QSGGeometryNode *node, const QColor &color)
{
    auto *material = static_cast<QSGFlatColorMaterial *>(node->material());
    if (material->color() != color) {
        material->setColor(color);
        node->markDirty(QSGNode::DirtyMaterial);
    }
}

// Quads one logical pixel wide at 0, step, 2 * step, ... in both directions:
// the same pixels a canvas fills when stroking 1-wide lines at 0.5 + n * step.
// Crossings are blended twice, as the canvas did: a slightly darker dot where
// lines meet.
void setLines(QSGGeometryNode *node, int step, float width, float height)
{
    QSGGeometry *geometry = node->geometry();
    if (step <= 0 || width < 1 || height < 1) {
        geometry->allocate(0);
        node->markDirty(QSGNode::DirtyGeometry);
        return;
    }
    const int columns = int((width - 1) / step) + 1;
    const int rows = int((height - 1) / step) + 1;
    geometry->allocate(6 * (columns + rows));
    auto *vertex = geometry->vertexDataAsPoint2D();
    const auto quad = [&vertex](float x0, float y0, float x1, float y1) {
        vertex[0].set(x0, y0);
        vertex[1].set(x1, y0);
        vertex[2].set(x0, y1);
        vertex[3].set(x1, y0);
        vertex[4].set(x1, y1);
        vertex[5].set(x0, y1);
        vertex += 6;
    };
    for (int i = 0; i < columns; ++i) {
        const float x = float(i * step);
        quad(x, 0, x + 1, height);
    }
    for (int i = 0; i < rows; ++i) {
        const float y = float(i * step);
        quad(0, y, width, y + 1);
    }
    node->markDirty(QSGNode::DirtyGeometry);
}

} // namespace

BlueprintGrid::BlueprintGrid(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
}

void BlueprintGrid::setMinorStep(int step)
{
    if (m_minorStep == step)
        return;
    m_minorStep = step;
    m_geometryDirty = true;
    update();
    emit minorStepChanged();
}

void BlueprintGrid::setMajorStep(int step)
{
    if (m_majorStep == step)
        return;
    m_majorStep = step;
    m_geometryDirty = true;
    update();
    emit majorStepChanged();
}

void BlueprintGrid::setMinorColor(const QColor &color)
{
    if (m_minorColor == color)
        return;
    m_minorColor = color;
    update();
    emit minorColorChanged();
}

void BlueprintGrid::setMajorColor(const QColor &color)
{
    if (m_majorColor == color)
        return;
    m_majorColor = color;
    update();
    emit majorColorChanged();
}

void BlueprintGrid::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        m_geometryDirty = true;
        update();
    }
}

QSGNode *BlueprintGrid::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    QSGNode *root = oldNode;
    if (!root) {
        root = new QSGNode;
        root->appendChildNode(createLinesNode());
        root->appendChildNode(createLinesNode());
        m_geometryDirty = true;
    }
    auto *minor = static_cast<QSGGeometryNode *>(root->firstChild());
    auto *major = static_cast<QSGGeometryNode *>(root->lastChild());
    if (m_geometryDirty) {
        const auto w = float(width());
        const auto h = float(height());
        setLines(minor, m_minorStep, w, h);
        setLines(major, m_majorStep, w, h);
        m_geometryDirty = false;
    }
    setColor(minor, m_minorColor);
    setColor(major, m_majorColor);
    return root;
}
