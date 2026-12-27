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

#include "outlinetabs.h"
#include "toolpaths.h"
#include "translation.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <utility>

namespace PcbCam {
namespace {

// Below this a height or a depth is the same (mm).
constexpr double SameHeight = 1e-9;

Diagnostic diagnostic(Diagnostic::Severity severity, const QString &message, const Rect64 &box)
{
    return Diagnostic{ severity,
                       message,
                       { },
                       0,
                       QPointF((toMm(box.left) + toMm(box.right)) / 2,
                               (toMm(box.top) + toMm(box.bottom)) / 2) };
}

CutResult failure(const QString &message, const Rect64 &box)
{
    return { { }, { diagnostic(Diagnostic::Severity::Error, message, box) } };
}

double diagonal(const Rect64 &box)
{
    return std::hypot(toMm(box.right - box.left), toMm(box.bottom - box.top));
}

// Without what is thinner than twice Margin: chords and rounding leave such slivers.
Paths64 withoutSlivers(const Paths64 &paths)
{
    return paths.empty() ? paths : offset(paths, -Margin);
}

// How many of the outline's contours enclose this one: even for outer contours, odd for cut-outs.
size_t depthOf(const Path64 &contour, const Outline &outline)
{
    size_t depth = 0;
    for (const Paths64 *contours : { &outline.outer, &outline.cutouts }) {
        for (const Path64 &other : *contours) {
            if (&other != &contour
                && Clipper2Lib::PointInPolygon(contour.front(), other)
                    == Clipper2Lib::PointInPolygonResult::IsInside)
                ++depth;
        }
    }
    return depth;
}

// What stays: every outer contour without the cut-outs right inside it. A board within a cut-out
// is one of its own.
Paths64 boardOf(const std::map<size_t, Paths64> &contours)
{
    Paths64 board;
    for (const auto &[depth, outer] : contours) {
        if (depth % 2 != 0)
            continue;
        const auto cutouts = contours.find(depth + 1);
        const Paths64 rest = cutouts == contours.end() ? outer : subtract(outer, cutouts->second);
        board.insert(board.end(), rest.begin(), rest.end());
    }
    return board;
}

// A strip of this width around every contour, on its waste side.
Paths64 swept(const Outline &outline, Nm width)
{
    Paths64 strips;
    const auto add = [&strips](const Paths64 &strip) {
        strips.insert(strips.end(), strip.begin(), strip.end());
    };
    for (const Path64 &outer : outline.outer)
        add(subtract(offset({ outer }, width), { outer }));
    for (const Path64 &cutout : outline.cutouts) {
        const Paths64 core = offset({ cutout }, -width);
        add(core.empty() ? Paths64{ cutout } : subtract({ cutout }, core));
    }
    return unite(strips);
}

} // namespace

CutResult cutOut(const Outline &outline, const OutlineOptions &options, double boardThickness,
                 const std::atomic_bool *cancel)
{
    const auto cancelled = [cancel] { return cancel && cancel->load(std::memory_order_relaxed); };
    if (cancelled() || outline.outer.empty())
        return { };

    const Nm radius = toNm(options.cutter / 2) + Margin;
    const double cutDepth = boardThickness + options.breakthrough;
    const double tabTop = -(boardThickness - options.tabHeight);
    // Longer by the cutter, so that a web of the asked width remains.
    const double tabLength = options.tabWidth + options.cutter;

    CutResult result;
    try {
        std::map<size_t, Paths64> contours; // by depth
        std::map<size_t, QList<Path64>, std::greater<>> loops; // innermost first
        for (const Path64 &cutout : outline.cutouts) {
            if (cancelled())
                return { };
            const size_t depth = depthOf(cutout, outline);
            contours[depth].push_back(cutout);
            const Paths64 path = offset({ cutout }, -radius);
            if (path.empty()) {
                return failure(Tr::tr("The cutter does not fit into a cut-out."),
                               bounds({ cutout }));
            }
            for (const Path64 &loop : path)
                loops[depth].append(loop);
            // What growing the path again does not reach stays uncut.
            const Paths64 lost = withoutSlivers(subtract({ cutout },
                                                         offset(path, radius + Margin)));
            for (const Paths64 &part : pieces(lost)) {
                const Rect64 box = bounds(part);
                if (diagonal(box) > options.cutter) {
                    result.diagnostics.append(
                        diagnostic(Diagnostic::Severity::Warning,
                                   Tr::tr("The cutter does not fit into part of a cut-out."), box));
                }
            }
        }

        for (const Path64 &outer : outline.outer) {
            if (cancelled())
                return { };
            const size_t depth = depthOf(outer, outline);
            contours[depth].push_back(outer);
            // Each on its own: together, one within another's cut-out would be lost.
            for (Path64 loop : offset({ outer }, radius)) {
                std::reverse(loop.begin(), loop.end()); // clockwise: climb milling with M3
                loops[depth].append(loop);
            }
        }
        // The cutter reaches its width and Margin from the contour; withoutSlivers() then ignores
        // the last two Margins.
        const Nm reach = toNm(options.cutter) + 3 * Margin;
        const Paths64 hit = withoutSlivers(intersect(swept(outline, reach), boardOf(contours)));
        if (!hit.empty()) {
            return failure(Tr::tr("The cutter would cut into another part of the board."),
                           bounds(hit));
        }

        QList<Path64> ordered;
        for (const auto &[depth, level] : loops)
            ordered += orderNearest(level, point(0, 0));
        size_t points = 0;
        for (const Path64 &loop : std::as_const(ordered)) {
            const bool tabbed = tabsFit(loop, options.tabs, tabLength, options.cutter);
            if (options.tabs > 0 && !tabbed) {
                result.diagnostics.append(diagnostic(Diagnostic::Severity::Warning,
                                                     Tr::tr("The contour is too short for its "
                                                            "tabs: it is cut free."),
                                                     bounds({ loop })));
            }
            Cut cut;
            double z = 0;
            for (int lap = 1; z > -cutDepth; ++lap) {
                if (cancelled())
                    return { };
                z = -lap * options.step;
                if (z <= -cutDepth + SameHeight)
                    z = -cutDepth; // the last lap, exactly
                points += loop.size() + 1 + (tabbed ? 4 * size_t(options.tabs) : 0);
                if (points > MaximumPoints) {
                    return failure(Tr::tr("The outline has too many points: use a larger depth "
                                          "step."),
                                   bounds({ loop }));
                }
                if (tabbed && z < tabTop - SameHeight)
                    addTabbedLap(cut, loop, z, tabTop, options.tabs, tabLength);
                else
                    addLap(cut, loop, z);
            }
            result.cuts.append(cut);
        }
        return result;
    } catch (const std::exception &) {
        return { { },
                 { Diagnostic{ Diagnostic::Severity::Error,
                               Tr::tr("The outline has too many points."),
                               { },
                               0,
                               std::nullopt } } };
    }
}

} // namespace PcbCam
