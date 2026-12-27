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

#include "toolpaths.h"

#include "translation.h"

#include <algorithm>
#include <cmath>

namespace PcbCam {

CutResult isolate(const Paths64 &copper, const IsolationOptions &options,
                  const std::atomic_bool *cancel)
{
    if (copper.empty())
        return { };

    try {
        const double width = cutWidth(options);
        QList<Cut> cuts;
        QList<Path64> loops;

        for (int k = 0; k < options.passes; ++k) {
            if (cancel && cancel->load())
                return { };

            const double delta = width / 2 + Margin / double(NmPerMm)
                + k * width * (1 - options.overlap);
            const Paths64 grown = offset(copper, toNm(delta));

            for (Path64 path : grown) {
                std::reverse(path.begin(), path.end());
                loops.append(path);
            }

            size_t count = 0;
            for (const Path64 &loop : loops)
                count += loop.size();

            if (count > MaximumPoints) {
                return { { },
                         { { Diagnostic::Severity::Error,
                             Tr::tr("The isolation paths have too many points.") } } };
            }
        }

        if (cancel && cancel->load())
            return { };

        loops = orderNearest(loops, point(0, 0));

        for (Path64 loop : loops) {
            Cut cut;
            cut.reserve(loop.size() + 1);

            for (const Point64 &p : loop)
                cut.append({ toMm(p.x), toMm(p.y), -options.depth });

            if (!loop.empty())
                cut.append(cut.first());

            cuts.append(cut);
        }

        return { cuts, { } };
    } catch (const std::exception &) {
        return { { },
                 { { Diagnostic::Severity::Error,
                     Tr::tr("The isolation paths have too many points.") } } };
    }
}

} // namespace PcbCam
