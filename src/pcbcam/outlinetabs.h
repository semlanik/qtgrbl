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

#include "geometry.h"
#include "toolpaths.h"

namespace PcbCam {

// Laps of the outline cut around a closed loop (its first point is not repeated).

// Whether the loop is long enough for its tabs: between two of them at least one cutter
// diameter is cut to the full depth. Lengths in mm.
bool tabsFit(const Path64 &loop, int tabs, double tabLength, double cutter);
// One lap at z, from the first point back to it.
void addLap(Cut &cut, const Path64 &loop, double z);
// The same, lifted to tabTop (above z) over evenly spaced stretches of tabLength. The first
// point is never inside a stretch if tabsFit().
void addTabbedLap(Cut &cut, const Path64 &loop, double z, double tabTop, int tabs,
                  double tabLength);

} // namespace PcbCam
