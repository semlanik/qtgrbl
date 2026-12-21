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

#include <cmath>

namespace QtGrbl {
// Snapshot acquisition order: $$, $G, $#, then a fresh realtime ? response.
// This decouples report units ($13) from program units (G20/G21).
struct MachineSnapshot
{
    bool consume(const QByteArray &response, QString *error = nullptr);
    bool ready() const;
    QByteArray restoreModes() const;
    // Report rounding, mm, for reports in reportScale mm per unit ($13).
    static double reportTolerance(double reportScale)
    {
        return reportScale == 1 ? 0.002 : 0.00508;
    }
    double reportTolerance() const { return reportTolerance(reportScale); }
    // How far a reported position may be from its commanded target on one
    // axis: report rounding plus GRBL's rounding of targets to whole steps, up
    // to half a step (stepsPerMm from $100-$102; 0 when not reported).
    static double positionTolerance(double reportScale, double stepsPerMm)
    {
        return reportTolerance(reportScale) + (stepsPerMm > 0 ? 0.5 / stepsPerMm : 0);
    }
    double positionTolerance(int axis) const
    {
        return positionTolerance(reportScale, stepsPerMm[axis]);
    }
    // The reported machine position on axis (0 = X), mm.
    double machine(int axis) const { return position[axis] + offset[axis]; }
    // Whether the machine is at target (mm) on axis, within positionTolerance().
    bool machineAt(int axis, double target) const
    {
        return std::abs(machine(axis) - target) <= positionTolerance(axis);
    }
    Numeric::Position position{ }; // Work position, always mm.
    Numeric::Position offset{ }; // WCS + G92 + tool length, always mm.
    double reportScale = 1;
    // Values per position, [G54:]-style and [TLO:] list report: 3 for GRBL, the identity's
    // axes for grblHAL. Exactly this many are accepted; XYZ are used.
    int axisCount = 3;
    double unitScale = 1;
    double feed = 0; // mm/minute, or inverse minutes; $G uses $13 reporting units.
    double toolLengthOffset = 0;
    Numeric::Position stepsPerMm{ }; // $100-$102; 0 when not reported.
    // $20 and $130-$132: with soft limits GRBL alarms (ALARM:2, a reset) on
    // any target outside [-travel, 0] in machine coordinates, probes included.
    bool softLimits = false;
    Numeric::Position maxTravel{ }; // 0 when not reported.
    Numeric::Position maxRate{ }; // $110-$112, mm/minute; 0 when not reported.
    const Numeric::Position &g92Offset() const { return m_g92Value; }
    // Every coordinate system's offset $# reported (job recovery design 2026-12-20 §6.7),
    // by wcsIndex(): G54..G59 are 0..5, G59.1..G59.3 are 6..8.
    static constexpr int WcsCount = 9;
    // -1 for anything but 54..59 and 591..593.
    static int wcsIndex(int coordinateSystem);
    std::array<Numeric::Position, WcsCount> wcsOffsets{ };
    std::array<bool, WcsCount> wcsKnown{ };
    // A copy in coordinateSystem (whose offset must be known) with this G92 offset and
    // TLO: offset, position (machine - offset), toolLengthOffset and coordinateSystem
    // follow; ready() as this one. Not ready when the system's offset is unknown.
    MachineSnapshot withFrame(int coordinateSystem, const Numeric::Position &g92,
                              double tlo) const;
    bool incremental = false;
    bool inverseTime = false;
    int motion = 0;
    int plane = 17;
    int coordinateSystem = 54; // 54-59, 591-593 for G59.1-G59.3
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

// Whether a map probed against mapContext applies to a machine in context:
// the same coordinate system, report units and offsets.
bool probeContextMatches(const MachineSnapshot &mapContext, const MachineSnapshot &context);
} // namespace QtGrbl
