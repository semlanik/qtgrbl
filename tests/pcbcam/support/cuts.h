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

#include "gcodesweep.h"
#include "gcodewriter.h"
#include "toolpaths.h"

// The moves of the G-code written for the cuts: what the machine gets, not the cuts themselves.
inline QList<GCodeSweep::Move> movesOf(const QList<PcbCam::Cut> &cuts)
{
    PcbCam::ProgramSettings settings;
    settings.feed = 100;
    settings.plungeFeed = 50;
    return GCodeSweep::moves(PcbCam::writeCuts(cuts, settings));
}

// The same without the rapids.
inline QList<GCodeSweep::Move> feedMovesOf(const QList<PcbCam::Cut> &cuts)
{
    QList<GCodeSweep::Move> moves = movesOf(cuts);
    moves.removeIf([](const GCodeSweep::Move &move) { return move.rapid; });
    return moves;
}

// Signed, in mm2: positive when the cut runs counter-clockwise.
inline double loopArea(const PcbCam::Cut &cut)
{
    double area = 0;
    for (qsizetype i = 0; i < cut.size(); ++i) {
        const PcbCam::Vec3 &a = cut.at(i);
        const PcbCam::Vec3 &b = cut.at((i + 1) % cut.size());
        area += a.x * b.y - b.x * a.y;
    }
    return area / 2;
}
