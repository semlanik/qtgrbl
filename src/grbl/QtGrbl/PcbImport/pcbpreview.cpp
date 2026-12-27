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

#include "pcbpreview.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QTransform>

#include <algorithm>

namespace QtGrbl {
namespace {

constexpr double RingRadius = 7; // pixels

QRectF extents(const PcbCam::Result &result)
{
    QRectF box = result.board;
    for (const PcbCam::OutputFile &file : result.files)
        box = box.united(file.extents);
    return box;
}

} // namespace

PcbPreview::PcbPreview(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &PcbPreview::colorsChanged, this, [this] { update(); });
}

void PcbPreview::setController(PcbImportController *controller)
{
    if (controller == m_controller)
        return;
    if (m_controller)
        disconnect(m_controller, nullptr, this, nullptr);
    m_controller = controller;
    if (m_controller) {
        connect(m_controller, &PcbImportController::resultChanged, this, [this] { update(); });
    }
    emit controllerChanged();
    update();
}

void PcbPreview::paint(QPainter *painter)
{
    if (!m_controller)
        return;
    const PcbCam::Result &result = m_controller->result();
    const QRectF box = extents(result);
    if (box.width() <= 0 || box.height() <= 0)
        return;
    const QRectF room = boundingRect().adjusted(RingRadius, RingRadius, -RingRadius, -RingRadius);
    const double scale = std::min(room.width() / box.width(), room.height() / box.height());
    if (scale <= 0)
        return;
    // Y points up on the board.
    QTransform toItem;
    toItem.translate(room.center().x(), room.center().y());
    toItem.scale(scale, -scale);
    toItem.translate(-box.center().x(), -box.center().y());
    painter->setTransform(toItem, true);

    QPainterPath copper; // odd-even: the openings are contours of their own
    for (const PcbCam::Polyline &line : result.preview.copper)
        copper.addPolygon(QPolygonF(line));
    painter->fillPath(copper, m_copperColor);

    QPen pen(m_pathColor, 1);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    for (const QList<PcbCam::Polyline> *lines :
         { &result.preview.isolation, &result.preview.outline }) {
        for (const PcbCam::Polyline &line : *lines)
            painter->drawPolyline(QPolygonF(line));
    }
    for (const auto &[centre, diameter] : result.preview.holes)
        painter->drawEllipse(centre, diameter / 2, diameter / 2);

    pen.setColor(m_warningColor);
    pen.setWidth(2);
    painter->setPen(pen);
    for (const PcbCam::Diagnostic &diagnostic : result.diagnostics) {
        if (diagnostic.at)
            painter->drawEllipse(*diagnostic.at, RingRadius / scale, RingRadius / scale);
    }
}

} // namespace QtGrbl
