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

#include "aperture.h"
#include "geometry.h"
#include "gerberparser.h"

#include <QString>

#include <optional>
#include <vector>

namespace PcbCam {

// Collects what a Gerber file draws. Polarity is applied in file order. The functions
// returning Error give a translated text, or nothing when all is well; geometry.h's
// exceptions pass through.
class GerberDrawing
{
public:
    using Error = std::optional<QString>;

    void setDark(bool dark);
    Error flash(const Aperture &aperture, const Point64 &at);
    // path: the start and the end, or the chords of an arc between them (straight false).
    Error draw(const Aperture &aperture, const Path64 &path, bool straight, int line);

    void beginRegion();
    bool inRegion() const { return m_inRegion; }
    void moveInRegion(const Point64 &to); // D02: ends the contour, starts another
    Error drawInRegion(const Path64 &path); // D01: path begins at the current point
    void endRegion();

    // The picture; copper is united here. Call once.
    GerberImage take();

private:
    Error count(size_t points);
    Error add(const Paths64 &paths); // to the layer of the current polarity, counting points
    void closeContour();
    void applyLayer(); // unites the layer with, or subtracts it from, m_image.copper

    GerberImage m_image;
    Paths64 m_layer; // what was drawn since the last change of polarity
    size_t m_points = 0; // raw points of the whole file so far
    bool m_dark = true;
    bool m_inRegion = false;
    Path64 m_contour;
    Paths64 m_region;
};

} // namespace PcbCam
