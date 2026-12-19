/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "grblpositiontravel.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace QtGrbl {
namespace {
QString tr(const char *text)
{
    return QCoreApplication::translate("GrblPositionTravel", text);
}

double feedFor(double rate, double fallback)
{
    return rate > 0 && std::isfinite(rate) ? rate : fallback;
}

// The least room between the approach height and the plate top, mm: the
// descent must not end on the plate (G38.2 would then raise ALARM:4).
constexpr double PlateClearance = 1;

bool within(double value, double maxTravel)
{
    return value <= 0 && value >= -maxTravel;
}
} // namespace

TravelPlan planPositionTravel(const TravelInputs &in)
{
    TravelPlan plan;
    if (!in.homed) {
        plan.error = tr("Home the machine before travelling to a saved position.");
        return plan;
    }
    if (!in.limitsKnown) {
        plan.error = tr("The machine limits are not known yet.");
        return plan;
    }
    if (in.zHomesDown) {
        plan.error = tr("Travelling to a saved position needs Z to home upward.");
        return plan;
    }
    const bool maxTravelFinite = std::isfinite(in.maxTravel[0]) && std::isfinite(in.maxTravel[1])
        && std::isfinite(in.maxTravel[2]);
    if (!Numeric::finite(in.target) || !std::isfinite(in.topZ) || !maxTravelFinite
        || !std::isfinite(in.zeroDistance) || !std::isfinite(in.plateThickness)
        || !std::isfinite(in.safeZ)) {
        plan.error = tr("The saved position or machine limits are not valid numbers.");
        return plan;
    }
    for (int axis = 0; axis < 3; ++axis) {
        if (!within(in.target[axis], in.maxTravel[axis])) {
            plan.error = tr("The saved position is outside the machine travel.");
            return plan;
        }
    }
    if (in.target[2] > in.topZ) {
        plan.error = tr("The saved position is above the safe Z height.");
        return plan;
    }
    // Find Z 0 there refuses this too (GrblProbeSession::beginFindZero()):
    // keep Go off rather than fail after the travel.
    plan.error = Numeric::clearanceError(in.safeZ, in.plateThickness);
    if (!plan.error.isEmpty())
        return plan;

    const double approach = std::min(in.topZ, in.target[2] + (in.zeroDistance - 1));
    if (approach < in.target[2] + in.plateThickness + PlateClearance) {
        plan.error = tr("Not enough room above the plate: increase the probe distance.");
        return plan;
    }

    const double zFeed = feedFor(in.zRate, in.jogFeed);
    const double xyFeed = feedFor(in.xyRate, in.jogFeed);
    // Every number must be one the backend can write (Numeric::format()).
    const auto writable = [](double value) { return !Numeric::format(value).isEmpty(); };
    if (!writable(in.topZ) || !writable(in.target[0]) || !writable(in.target[1])
        || !writable(zFeed) || !writable(xyFeed) || zFeed <= 0 || xyFeed <= 0
        || !writable(approach) || !std::isfinite(in.jogFeed)) {
        plan.error = tr("The travel could not be planned from the current settings.");
        return plan;
    }

    JogRequest raise;
    raise.kind = JogRequest::Kind::Travel;
    raise.mode = JogRequest::Mode::MachineAbsolute;
    raise.axes[2] = in.topZ;
    raise.feed = zFeed;
    JogRequest move = raise;
    move.axes = { in.target[0], in.target[1], std::nullopt };
    move.feed = xyFeed;
    plan.raise = raise;
    plan.move = move;
    plan.raiseTarget = in.current;
    plan.raiseTarget[2] = in.topZ;
    plan.moveTarget = { in.target[0], in.target[1], in.topZ };
    plan.approachZ = approach;
    plan.bottomZ = in.target[2] - 1;
    plan.approachFeed = in.jogFeed;
    return plan;
}
} // namespace QtGrbl
