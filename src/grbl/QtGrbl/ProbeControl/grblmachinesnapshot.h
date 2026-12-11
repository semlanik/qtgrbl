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

#include "grblnumeric.h"

namespace QtGrbl {
// Snapshot acquisition order: $$, $G, $#, then a fresh realtime ? response.
// This decouples report units ($13) from program units (G20/G21).
struct MachineSnapshot
{
    bool consume(const QByteArray &response, QString *error = nullptr);
    bool ready() const;
    QByteArray restoreModes() const;
    double reportTolerance() const { return reportScale == 1 ? 0.002 : 0.00508; }
    // How far a reported position may be from its commanded target on one axis
    // (0 = X): report rounding plus GRBL's rounding of targets to whole steps,
    // up to half a step ($100-$102 from the $$ report).
    double positionTolerance(int axis) const
    {
        const double steps = stepsPerMm[axis];
        return reportTolerance() + (steps > 0 ? 0.5 / steps : 0);
    }
    Numeric::Position position{ }; // Work position, always mm.
    Numeric::Position offset{ }; // WCS + G92 + tool length, always mm.
    double reportScale = 1;
    double unitScale = 1;
    double feed = 0; // mm/minute, or inverse minutes; $G uses $13 reporting units.
    double toolLengthOffset = 0;
    Numeric::Position stepsPerMm{ }; // $100-$102; 0 when not reported.
    // $20 and $130-$132: with soft limits GRBL alarms (ALARM:2, a reset) on
    // any target outside [-travel, 0] in machine coordinates, probes included.
    bool softLimits = false;
    Numeric::Position maxTravel{ }; // 0 when not reported.
    const Numeric::Position &g92Offset() const { return m_g92Value; }
    bool incremental = false;
    bool inverseTime = false;
    int motion = 0;
    int plane = 17;
    int coordinateSystem = 54;
    // From $G: M3/M4 and M7/M8. While Idle these are GRBL's outputs too: the
    // coolant toggle overrides update the modal state, and the spindle stop
    // override exists only in Hold (protocol.c).
    bool spindleOn = false;
    bool coolantOn = false;
    bool idle = false;

private:
    bool m_invalid = false;
    bool m_reporting = false;
    bool m_modal = false;
    bool m_wcs = false;
    bool m_g92 = false;
    bool m_tlo = false;
    bool m_position = false;
    Numeric::Position m_wcsValue{ };
    Numeric::Position m_g92Value{ };
    double m_tloValue = 0;
};
} // namespace QtGrbl
