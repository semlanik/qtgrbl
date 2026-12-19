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

#pragma once

#include "../machine/machinetypes.h"
#include "grblnumeric.h"

#include <QByteArray>
#include <QString>
#include <array>
#include <optional>

namespace QtGrbl {
struct TravelInputs
{
    Numeric::Position target; // entry MPos, mm
    Numeric::Position current; // current MPos, mm
    double topZ = 0; // GrblJogController::zLowerLimit() (= -margin; limits are named by magnitude)
    std::array<double, 3> maxTravel{}; // $130-$132 (positive)
    bool limitsKnown = false;
    bool homed = false;
    bool zHomesDown = false; // $23 bit 2
    double xyRate = 0; // $110/$111, 0 if unknown
    double zRate = 0; // $112, 0 if unknown
    double jogFeed = 0; // GrblJogController::feedRate()
    double zeroDistance = 0; // GrblProbeController
    double plateThickness = 0; // GrblProbeController
    double safeZ = 0; // GrblProbeController: the clearance Find Z 0 retracts to (work Z)
};

struct TravelPlan
{
    QString error; // empty when valid
    // Travel jogs in machine coordinates; empty when refused.
    std::optional<JogRequest> raise; // Z to the top at the Z rate
    std::optional<JogRequest> move; // XY there at the slower XY rate
    Numeric::Position raiseTarget{};
    Numeric::Position moveTarget{};
    double approachZ = 0; // machine Z where Find Z 0 starts
    double bottomZ = 0; // target Z - 1
    double approachFeed = 0; // jogFeed
};

TravelPlan planPositionTravel(const TravelInputs &in);
} // namespace QtGrbl
