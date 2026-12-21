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

#include "grblmachinesnapshot.h"

#include "machine/grblparsers.h"

#include <QCoreApplication>

#include <algorithm>
#include <limits>

namespace QtGrbl {
bool MachineSnapshot::consume(const QByteArray &response, QString *error)
{
    const auto line = response.trimmed();
    auto fail = [&](const char *message) {
        m_invalid = true;
        if (error)
            *error = QCoreApplication::translate("MachineSnapshot", message);
        return false;
    };
    const auto setting = line.startsWith('$') ? GrblParsers::parseSetting(line) : std::nullopt;
    // The settings the snapshot needs; the values must be complete, as before.
    const auto number = [&](double &target, bool (*valid)(double)) {
        bool ok = false;
        const double value = setting->value.toDouble(&ok);
        if (!ok || !std::isfinite(value) || !valid(value))
            return false;
        target = value;
        return true;
    };
    const int id = setting ? setting->id : -1;
    if (id == 13) {
        if (setting->value != u"0" && setting->value != u"1")
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid $13 report-units setting"));
        reportScale = setting->value == u"1" ? 25.4 : 1;
        m_reporting = true;
    } else if (id >= 100 && id <= 102) {
        if (!number(stepsPerMm[id - 100], [](double value) { return value > 0; }))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid steps per millimetre"));
    } else if (id == 20) {
        if (setting->value != u"0" && setting->value != u"1")
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid $20 soft-limits setting"));
        softLimits = setting->value == u"1";
    } else if (id >= 130 && id <= 132) {
        if (!number(maxTravel[id - 130], [](double value) { return value >= 0; }))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid maximum travel"));
    } else if (id >= 110 && id <= 112) {
        if (!number(maxRate[id - 110], [](double value) { return value >= 0; }))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid maximum rate"));
    } else if (line.startsWith("[GC:")) {
        // Not GrblParsers::parseModalState(): it fills absent words with defaults, and a
        // restore needs each group reported.
        if (!line.endsWith(']'))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Malformed modal report"));
        m_wcs = false;
        m_g92 = false;
        m_tlo = false;
        m_position = false;
        spindleOn = false;
        coolantOn = false;
        bool units = false;
        bool distance = false;
        bool feedMode = false;
        bool wcs = false;
        bool planeFound = false;
        bool motionFound = false;
        bool feedFound = false;
        // GRBL always reports one spindle (M3-M5) and one coolant (M7-M9)
        // state: a report without them must not read as "off".
        bool spindleFound = false;
        bool coolantFound = false;
        for (const auto &token : line.mid(4, line.size() - 5).split(' ')) {
            if (token == "G20" || token == "G21") {
                unitScale = token == "G20" ? 25.4 : 1;
                units = true;
            } else if (token == "G90" || token == "G91") {
                incremental = token == "G91";
                distance = true;
            } else if (token == "G93" || token == "G94") {
                inverseTime = token == "G93";
                feedMode = true;
            } else if (token == "G17" || token == "G18" || token == "G19") {
                plane = token.mid(1).toInt();
                planeFound = true;
            } else if (token == "G0" || token == "G1" || token == "G2" || token == "G3"
                       || token == "G80") {
                motion = token.mid(1).toInt();
                motionFound = true;
            } else if (token == "G38.2" || token == "G38.3" || token == "G38.4"
                       || token == "G38.5") {
                motion = 380 + token.right(1).toInt();
                motionFound = true;
            } else if (token == "M3" || token == "M4" || token == "M5") {
                spindleOn = token != "M5";
                spindleFound = true;
            } else if (token == "M7" || token == "M8" || token == "M9") {
                coolantOn = coolantOn || token != "M9"; // M7 and M8 may both be on.
                coolantFound = true;
            } else if (token.startsWith('G')) {
                if (const auto system = Numeric::wcsFromWord(token)) {
                    coordinateSystem = *system;
                    wcs = true;
                }
            } else if (token.startsWith('F')) {
                bool ok = false;
                feed = token.mid(1).toDouble(&ok);
                if (!ok || !std::isfinite(feed) || feed < 0)
                    return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid modal feed rate"));
                feedFound = true;
            }
        }
        feed *= reportScale;
        if (!std::isfinite(feed))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Nonfinite modal feed rate"));
        m_modal = units && distance && feedMode && wcs && planeFound && motionFound && feedFound
                && spindleFound && coolantFound;
        if (!m_modal) {
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot",
                                          "Incomplete/unsupported modal report"));
        }
    } else if (line.startsWith("[G") || line.startsWith("[TLO:")) {
        if (!m_reporting || !m_modal)
            return true;
        // "[G59.1:" for 591: the line of the selected system, whatever the others say.
        const QByteArray wcsPrefix = '[' + Numeric::wcsWord(coordinateSystem) + ':';
        auto readVector = [&](const QByteArray &prefix, Numeric::Position &target, bool &flag) {
            if (!line.startsWith(prefix))
                return true;
            if (!line.endsWith(']')
                || !Numeric::axes(line.mid(prefix.size(), line.size() - prefix.size() - 1),
                                  axisCount, target, reportScale))
                return false;
            flag = true;
            return true;
        };
        // Every system's line, for withFrame() (job recovery design §6.7).
        if (const auto colon = line.indexOf(':'); line.startsWith("[G5") && colon > 1) {
            const auto system = Numeric::wcsFromWord(QByteArrayView(line).sliced(1, colon - 1));
            const int index = system ? wcsIndex(*system) : -1;
            if (index >= 0
                && !readVector(line.left(colon + 1), wcsOffsets[index], wcsKnown[index])) {
                return fail(QT_TRANSLATE_NOOP("MachineSnapshot",
                                              "Invalid work coordinate parameters"));
            }
        }
        if (!readVector(wcsPrefix, m_wcsValue, m_wcs) || !readVector("[G92:", m_g92Value, m_g92))
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid work coordinate parameters"));
        if (line.startsWith("[TLO:")) {
            // GRBL reports the Z offset alone; grblHAL may report one per axis (Z third).
            const auto value = line.mid(5, line.size() - 6);
            bool ok = false;
            if (value.contains(',')) {
                Numeric::Position offsets{ };
                ok = Numeric::axes(value, axisCount, offsets, reportScale);
                m_tloValue = offsets[2];
            } else {
                m_tloValue = value.toDouble(&ok) * reportScale;
            }
            if (!line.endsWith(']') || !ok || !std::isfinite(m_tloValue))
                return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Invalid tool length offset"));
            m_tlo = true;
            toolLengthOffset = m_tloValue;
        }
        if (m_wcs && m_g92 && m_tlo) {
            for (int i = 0; i < 3; ++i)
                offset[i] = m_wcsValue[i] + m_g92Value[i] + (i == 2 ? m_tloValue : 0);
            if (!Numeric::finite(offset))
                return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Nonfinite work offset"));
        }
    } else if (line.startsWith('<')) {
        // Not GrblParsers::parseStatus(): it takes XYZ from any count of values, the
        // snapshot exactly axisCount.
        if (!m_modal || !line.endsWith('>'))
            return true;
        const auto fields = line.mid(1, line.size() - 2).split('|');
        // Closes the window between the snapshot's $G and its ?: a reported output
        // counts as on, also in a poll answered while $# streams (the controller sends
        // A: once after a change, so the snapshot's own ? may lack it). An absent or
        // empty A: says nothing, $G stays the source.
        for (const auto &field : fields) {
            if (field.startsWith("A:")) {
                const auto outputs = GrblParsers::parseAccessories(field.mid(2)).outputs();
                spindleOn = spindleOn || outputs.spindle;
                coolantOn = coolantOn || outputs.flood || outputs.mist;
            }
        }
        if (!m_wcs || !m_g92 || !m_tlo)
            return true;
        idle = fields.first() == "Idle";
        bool found = false;
        for (const auto &field : fields) {
            if (field.startsWith("MPos:") || field.startsWith("WPos:")) {
                Numeric::Position p;
                if (found || !Numeric::axes(field.mid(5), axisCount, p, reportScale))
                    return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Malformed position report"));
                position = p;
                if (field.startsWith("MPos:")) {
                    for (int i = 0; i < 3; ++i)
                        position[i] -= offset[i];
                }
                found = true;
            }
        }
        m_position = found && Numeric::finite(position);
        if (!m_position)
            return fail(QT_TRANSLATE_NOOP("MachineSnapshot", "Missing machine position"));
    }
    return true;
}
bool probeContextMatches(const MachineSnapshot &mapContext, const MachineSnapshot &context)
{
    if (!context.ready() || context.coordinateSystem != mapContext.coordinateSystem
        || context.reportScale != mapContext.reportScale)
        return false;
    double scale = 1;
    for (int i = 0; i < 3; ++i)
        scale = std::max({ scale, std::abs(context.offset[i]), std::abs(mapContext.offset[i]) });
    // Report quantization is for validating a probe hit, not permission to hide
    // a changed work offset. Same-format parameter reports should match to ULPs.
    return Numeric::close(context.offset, mapContext.offset,
                          64 * std::numeric_limits<double>::epsilon() * scale);
}

bool MachineSnapshot::ready() const
{
    return !m_invalid && m_reporting && m_modal && m_wcs && m_g92 && m_tlo && m_position && idle;
}
QByteArray MachineSnapshot::restoreModes() const
{
    // GRBL rejects G1 without a positive feed (error:22), and F0 is no feed:
    // without one, restore G0 (the scan's own moves left GRBL in G0 anyway).
    // A feed must also format to a positive number: not empty, not zero.
    const auto feedText = Numeric::format(inverseTime ? feed : feed / unitScale);
    const bool hasFeed = feed > 0 && !feedText.isEmpty() && feedText != "0.000000";
    const int restoredMotion =
            motion == 2 || motion == 3 || motion >= 380 || (motion == 1 && !hasFeed) ? 0 : motion;
    QByteArray line = (unitScale == 1 ? QByteArray("G21") : QByteArray("G20"))
        + (incremental ? " G91" : " G90") + (inverseTime ? " G93" : " G94") + " G"
        + QByteArray::number(plane) + " G" + QByteArray::number(restoredMotion);
    if (hasFeed)
        line += " F" + feedText;
    return line;
}

int MachineSnapshot::wcsIndex(int coordinateSystem)
{
    if (coordinateSystem >= 54 && coordinateSystem <= 59)
        return coordinateSystem - 54;
    if (coordinateSystem >= 591 && coordinateSystem <= 593)
        return coordinateSystem - 591 + 6;
    return -1;
}

MachineSnapshot MachineSnapshot::withFrame(int system, const Numeric::Position &g92,
                                           double tlo) const
{
    MachineSnapshot result = *this;
    const int index = wcsIndex(system);
    if (index < 0 || !wcsKnown[index] || !Numeric::finite(g92) || !std::isfinite(tlo)) {
        result.m_invalid = true;
        return result;
    }
    for (int axis = 0; axis < 3; ++axis) {
        const double machinePosition = machine(axis);
        result.offset[axis] = wcsOffsets[index][axis] + g92[axis] + (axis == 2 ? tlo : 0);
        result.position[axis] = machinePosition - result.offset[axis];
    }
    result.coordinateSystem = system;
    result.toolLengthOffset = tlo;
    result.m_wcsValue = wcsOffsets[index];
    result.m_g92Value = g92;
    result.m_tloValue = tlo;
    if (!Numeric::finite(result.offset) || !Numeric::finite(result.position))
        result.m_invalid = true;
    return result;
}
} // namespace QtGrbl
