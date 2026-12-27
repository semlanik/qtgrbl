/*
 * MIT License
 *
 * Copyright (c) 2026 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "toolpaths.h"

#include "translation.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace PcbCam {
namespace {

bool isCancelled(const std::atomic_bool *cancel)
{
    return cancel && cancel->load(std::memory_order_relaxed);
}

Diagnostic warning(const QString &message, const Rect64 &box)
{
    return Diagnostic{ Diagnostic::Severity::Warning,
                       message,
                       { },
                       0,
                       QPointF((toMm(box.left) + toMm(box.right)) / 2,
                               (toMm(box.top) + toMm(box.bottom)) / 2) };
}

double diagonal(const Rect64 &box)
{
    return std::hypot(toMm(box.right - box.left), toMm(box.bottom - box.top));
}

// Two pieces that overlap once each is grown alone: no pass goes between them.
void checkBetween(const std::vector<Paths64> &pieces, Nm distance, const std::atomic_bool *cancel,
                  QList<Diagnostic> &diagnostics)
{
    struct Grown
    {
        Paths64 paths;
        Rect64 box;
    };
    std::vector<Grown> grown;
    for (const Paths64 &piece : pieces) {
        if (isCancelled(cancel))
            return;
        Paths64 paths = offset(piece, distance);
        const Rect64 box = bounds(paths);
        grown.push_back({ std::move(paths), box });
    }
    std::sort(grown.begin(), grown.end(),
              [](const Grown &a, const Grown &b) { return a.box.left < b.box.left; });
    for (size_t i = 0; i < grown.size(); ++i) {
        if (isCancelled(cancel))
            return;
        const Rect64 &box = grown[i].box;
        for (size_t j = i + 1; j < grown.size() && grown[j].box.left <= box.right; ++j) {
            if (grown[j].box.top > box.bottom || grown[j].box.bottom < box.top)
                continue;
            const Paths64 common = intersect(grown[i].paths, grown[j].paths);
            if (common.empty())
                continue;
            const Path64 &largest = *std::max_element(common.begin(), common.end(),
                                                      [](const Path64 &a, const Path64 &b) {
                                                          return std::abs(Clipper2Lib::Area(a))
                                                              < std::abs(Clipper2Lib::Area(b));
                                                      });
            diagnostics.append(warning(Tr::tr("The bit does not fit between two "
                                              "copper areas: they stay joined."),
                                       bounds({ largest })));
        }
    }
}

// Openings that vanish, then the slots and notches that growing closes.
void checkWithin(const Paths64 &piece, Nm distance, double width, QList<Diagnostic> &diagnostics)
{
    Paths64 rest = { piece.front() };
    for (auto hole = piece.begin() + 1; hole != piece.end(); ++hole) {
        const Path64 opening(hole->rbegin(), hole->rend());
        if (offset({ opening }, -distance).empty()) {
            diagnostics
                .append(warning(Tr::tr("The bit does not fit into an opening in the copper."),
                                bounds({ opening })));
        } else {
            rest.push_back(*hole);
        }
    }
    const Paths64 closed = offset(offset(rest, distance), -distance);
    // Shrinking by Margin drops the slivers that rounding leaves.
    const Paths64 left = offset(subtract(closed, rest), -Margin);
    for (const Paths64 &part : pieces(left)) {
        const Rect64 box = bounds(part);
        // Twice the width: where tracks meet at 45 degrees a wedge of 1.3 widths stays, on every
        // board and harmless, since both sides are one conductor.
        if (diagonal(box) > 2 * width) {
            diagnostics.append(warning(Tr::tr("The bit does not fit into a slot in the copper."),
                                       box));
        }
    }
}

} // namespace

QList<Diagnostic> narrowGaps(const Paths64 &copper, const IsolationOptions &options,
                             const std::atomic_bool *cancel)
{
    const double width = cutWidth(options);
    const Nm distance = toNm(width / 2) + Margin;
    try {
        QList<Diagnostic> diagnostics;
        const std::vector<Paths64> all = pieces(copper);
        checkBetween(all, distance, cancel, diagnostics);
        for (const Paths64 &piece : all) {
            if (isCancelled(cancel))
                return { };
            checkWithin(piece, distance, width, diagnostics);
        }
        return diagnostics;
    } catch (const std::exception &) {
        return {
            Diagnostic{ Diagnostic::Severity::Warning,
                       Tr::tr("The gaps could not be checked: too many points."),
                       { },
                       0, std::nullopt }
        };
    }
}

} // namespace PcbCam
