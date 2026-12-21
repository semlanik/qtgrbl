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

#include "grblheightmap.h"

#include <QPointF>
#include <QRectF>
#include <QtNumeric>

#include <cmath>

namespace QtGrbl {

// The scan re-probes the Find Z 0 spot first and aborts if it reads further
// than this (plus report and step rounding) from work Z 0.
constexpr double ProbeZeroCheckTolerance = 0.1;

// What a successful Find Z 0 left, in machine coordinates (mm): the active
// coordinate system, the machine Z of the new work Z 0 (contact minus plate
// thickness, with G92 Z at 0) and the contact's XY.
struct ProbeZeroReference
{
    int coordinateSystem = 54;
    double machineZ = 0;
    QPointF machineXY;
};

// Whether a map made from the zero mapZero can be re-bound to the zero found (job recovery
// design 2026-12-20 §5.8): found in the same coordinate system, at a machine XY within
// ProbeZeroCheckTolerance of mapZero's. Machine Z is free: that is what re-binding changes.
inline bool probeZeroRebindable(const ProbeZeroReference &found,
                                const ProbeZeroReference &mapZero)
{
    return found.coordinateSystem == mapZero.coordinateSystem
        && std::hypot(found.machineXY.x() - mapZero.machineXY.x(),
                      found.machineXY.y() - mapZero.machineXY.y())
        <= ProbeZeroCheckTolerance;
}

// The probing configuration a session runs with: GrblProbeController's
// values, copied when the operation starts.
struct ProbeSettings
{
    QRectF rect{ 0, 0, 10, 10 };
    GridSize size{ 3, 3 };
    double safeZ = 5;
    double probeDepth = -1;
    double feedRate = 100;
    double plateThickness = 0;
    double zeroDistance = 10;
    // Find Z 0 from a saved position (GrblEngine::findZeroAtPosition()), in
    // machine mm: descend to approachZ at approachFeed (mm/min) first, as a
    // probe that stops on contact (G38.3), then probe no lower than bottomZ.
    // NaN: Find Z 0 starts at the current height, as it always did. approachXY
    // is the machine XY the descent was planned above; the snapshot must match
    // it.
    QPointF approachXY{ qQNaN(), qQNaN() };
    double approachZ = qQNaN();
    double bottomZ = qQNaN();
    double approachFeed = 0;
    // Machine Z (mm) Find Z 0 retracts no higher than, unless it started
    // higher: the top of the jog envelope (GrblJogController::zLowerLimit(),
    // off the Z-top switch) when homed with the limits known; NaN otherwise.
    // GrblEngine::findZero() sets it; from a saved position the start (that
    // top) already caps the retract.
    double ceilingZ = qQNaN();
    // A grid scan can run with these: finite bounds, 2+ points per axis, a
    // positive feed and clearance above depth.
    bool valid() const;
};

} // namespace QtGrbl
