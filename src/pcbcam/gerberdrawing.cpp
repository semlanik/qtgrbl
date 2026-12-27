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

#include "gerberdrawing.h"

#include "translation.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

using PcbCam::Nm;
using PcbCam::Path64;
using PcbCam::Paths64;
using PcbCam::Point64;

long double cross(const Point64 &a, const Point64 &b, const Point64 &c)
{
    return static_cast<long double>(b.x - a.x) * (c.y - a.y)
        - static_cast<long double>(b.y - a.y) * (c.x - a.x);
}

Path64 hull(const Path64 &points)
{
    Path64 sorted = points;
    std::sort(sorted.begin(), sorted.end(), [](const Point64 &a, const Point64 &b) {
        if (a.x != b.x) {
            return a.x < b.x;
        }
        return a.y < b.y;
    });
    sorted.erase(std::unique(sorted.begin(), sorted.end(),
                             [](const Point64 &a, const Point64 &b) {
                                 return a.x == b.x && a.y == b.y;
                             }),
                 sorted.end());

    Path64 result;
    for (const Point64 &p : sorted) {
        while (result.size() >= 2 && cross(result[result.size() - 2], result.back(), p) <= 0) {
            result.pop_back();
        }
        result.push_back(p);
    }
    const size_t lower = result.size();
    for (auto it = sorted.rbegin(); it != sorted.rend(); ++it) {
        while (result.size() > lower && cross(result[result.size() - 2], result.back(), *it) <= 0) {
            result.pop_back();
        }
        result.push_back(*it);
    }
    if (result.size() > 1) {
        result.pop_back();
    }
    return result;
}

} // namespace

namespace PcbCam {

void GerberDrawing::setDark(bool dark)
{
    if (m_dark != dark) {
        applyLayer();
        m_dark = dark;
    }
}

GerberDrawing::Error GerberDrawing::flash(const Aperture &aperture, const Point64 &at)
{
    if (aperture.shape.empty()) {
        return std::nullopt;
    }
    return add(translate(aperture.shape, at.x, at.y));
}

GerberDrawing::Error GerberDrawing::draw(const Aperture &aperture, const Path64 &path,
                                         bool straight, int line)
{
    if (aperture.circleDiameter) {
        const Nm width = *aperture.circleDiameter;
        if (width > 0) {
            const Error error = add(stroke(path, width));
            if (error) {
                return error;
            }
        } else if (const Error error = count(path.size())) {
            return error;
        }
        if (m_dark) {
            m_image.strokes.push_back(Stroke{ path, width, line });
        }
        return std::nullopt;
    }

    if (aperture.rectangle) {
        if (!straight) {
            return Tr::tr("Arcs need a round aperture.");
        }
        const auto [width, height] = *aperture.rectangle;
        const Nm halfWidth = width / 2;
        const Nm halfHeight = height / 2;
        Path64 corners;
        for (const Point64 &p : { path.front(), path.back() }) {
            corners.push_back(point(p.x - halfWidth, p.y - halfHeight));
            corners.push_back(point(p.x - halfWidth, p.y + halfHeight));
            corners.push_back(point(p.x + halfWidth, p.y - halfHeight));
            corners.push_back(point(p.x + halfWidth, p.y + halfHeight));
        }
        const Error error = add({ hull(corners) });
        if (error) {
            return error;
        }
        if (m_dark) {
            m_image.strokes.push_back(Stroke{ path, std::min(width, height), line });
        }
        return std::nullopt;
    }

    return Tr::tr("Only round and rectangular apertures can draw lines.");
}

void GerberDrawing::beginRegion()
{
    m_inRegion = true;
    m_image.hasRegions = true;
    m_contour.clear();
    m_region.clear();
}

void GerberDrawing::moveInRegion(const Point64 &to)
{
    closeContour();
    m_contour = { to };
}

GerberDrawing::Error GerberDrawing::drawInRegion(const Path64 &path)
{
    // Now, not when the region ends: it may never do.
    if (const Error error = count(path.size())) {
        return error;
    }
    if (m_contour.empty()) {
        m_contour.push_back(path.front());
    }
    m_contour.insert(m_contour.end(), path.begin() + 1, path.end());
    return std::nullopt;
}

void GerberDrawing::endRegion()
{
    closeContour();
    m_inRegion = false;
    m_layer.insert(m_layer.end(), m_region.begin(), m_region.end());
    m_region.clear();
}

GerberImage GerberDrawing::take()
{
    applyLayer();
    return std::move(m_image);
}

GerberDrawing::Error GerberDrawing::count(size_t points)
{
    if (m_points + points > MaximumPoints) {
        return Tr::tr("The file has too many points.");
    }
    m_points += points;
    return std::nullopt;
}

GerberDrawing::Error GerberDrawing::add(const Paths64 &paths)
{
    if (const Error error = count(pointCount(paths))) {
        return error;
    }
    m_layer.insert(m_layer.end(), paths.begin(), paths.end());
    return std::nullopt;
}

void GerberDrawing::closeContour()
{
    if (m_contour.size() >= 3) {
        if (m_contour.back().x == m_contour.front().x
            && m_contour.back().y == m_contour.front().y) {
            m_contour.pop_back();
        }
        if (Clipper2Lib::Area(m_contour) < 0) {
            std::reverse(m_contour.begin(), m_contour.end());
        }
        m_region.push_back(m_contour);
    }
    m_contour.clear();
}

void GerberDrawing::applyLayer()
{
    if (m_layer.empty()) {
        return;
    }
    if (m_dark) {
        m_image.copper.insert(m_image.copper.end(), m_layer.begin(), m_layer.end());
        m_image.copper = unite(m_image.copper);
    } else if (!m_image.copper.empty()) {
        m_image.copper = subtract(m_image.copper, m_layer);
    }
    m_layer.clear();
}

} // namespace PcbCam
