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

#include "shapes.h"

#include <QByteArray>
#include <QList>

// Reads the G-code PcbCam writes (absolute mm, G0/G1, X Y Z F words, comments) back into moves.
namespace GCodeSweep {

struct Move
{
    QPointF from;
    QPointF to;
    double fromZ = 0;
    double toZ = 0;
    bool rapid = false;

    double lowestZ() const { return std::min(fromZ, toZ); }
};

inline QList<Move> moves(const QByteArray &program)
{
    QList<Move> result;
    QPointF position;
    double z = std::numeric_limits<double>::infinity(); // unknown until the first Z
    bool rapid = true;
    for (QByteArray line : program.split('\n')) {
        const auto comment = line.indexOf('(');
        if (comment >= 0)
            line.truncate(comment);
        line = line.trimmed();
        Move move;
        move.from = position;
        move.fromZ = z;
        bool moved = false;
        for (qsizetype i = 0; i < line.size();) {
            const char letter = line.at(i++);
            if (letter == ' ')
                continue;
            qsizetype end = i;
            while (end < line.size()
                   && (std::isdigit(uchar(line.at(end))) || line.at(end) == '.'
                       || line.at(end) == '-')) {
                ++end;
            }
            const double value = line.mid(i, end - i).toDouble();
            i = end;
            if (letter == 'G' && (value == 0 || value == 1)) {
                rapid = value == 0;
            } else if (letter == 'X') {
                position.setX(value);
                moved = true;
            } else if (letter == 'Y') {
                position.setY(value);
                moved = true;
            } else if (letter == 'Z') {
                z = value;
                moved = true;
            }
        }
        if (!moved)
            continue;
        move.to = position;
        move.toZ = z;
        move.rapid = rapid;
        result.append(move);
    }
    return result;
}

// The smallest distance between the bit's edge and the shape over every move that goes below
// the surface; negative where it cuts into it. Within 0.0001 mm: shape distances change no
// faster than the point moves, so a step of (distance - smallest so far) misses nothing.
inline double clearance(const QList<Move> &moves, double bitDiameter, const Shapes::Distance &shape)
{
    double smallest = std::numeric_limits<double>::infinity();
    for (const Move &move : moves) {
        if (move.lowestZ() >= 0)
            continue;
        const QPointF d = move.to - move.from;
        const double length = Shapes::length(d);
        double at = 0;
        for (;;) {
            const double distance = shape(length > 0 ? move.from + d * (at / length) : move.to);
            smallest = std::min(smallest, distance);
            if (at >= length)
                break;
            at = std::min(length, at + std::max(distance - smallest, 0.0001));
        }
    }
    return smallest - bitDiameter / 2;
}

} // namespace GCodeSweep
