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

#include "grblgcodestatistics.h"

#include "../machine/grblparsers.h"
#include "grblnumeric.h"
#include "qtgrblcommon.h"

#include <QByteArrayView>
#include <QIODevice>
#include <QVarLengthArray>

#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr qsizetype ReadBlockSize = 64 * 1024;
constexpr double MillimetresPerInch = 25.4;
// GRBL numbers tools 0-255 (MAX_TOOL_NUMBER, gcode.h).
constexpr int MaximumTool = 255;
constexpr qsizetype MaximumUnsupportedExamples = 5;
// Group of an accepted code that takes part in no modal-group conflict.
constexpr int NoGroup = -2;
// The block keeps one bit per modal group (G and M groups share the mask).
constexpr int MaskBits = 32;

using Word = QtGrbl::GCodeWord;

int code(double value)
{
    return QtGrbl::gcodeTenths(value);
}

QString formatCode(char letter, int codeTenths)
{
    if (codeTenths % 10 == 0)
        return QStringLiteral("%1%2").arg(QLatin1Char(letter)).arg(codeTenths / 10);
    return QStringLiteral("%1%2.%3")
            .arg(QLatin1Char(letter))
            .arg(codeTenths / 10)
            .arg(codeTenths % 10);
}

// The modal group of a G or M code (times ten) under the rules (GRBL 1.1h:
// gcode.c:145-290), -1 if the controller refuses it (error:20), or NoGroup for
// an unmodelled code the rules leave out of their table.
int modalGroup(const QHash<int, int> &groups, const QSet<int> &unmodelled, int tenths)
{
    const auto group = groups.constFind(tenths);
    if (group != groups.cend())
        return group.value();
    return unmodelled.contains(tenths) ? NoGroup : -1;
}

// Whether the controller accepts the word (gcode.c): one of the rules' letters;
// F, N, P, S and T not negative, T at most MAX_TOOL_NUMBER. Values must stay
// finite in millimetres.
bool valueAccepted(const Word &word, const QtGrbl::JobRules &rules)
{
    if (word.letter == 'G' || word.letter == 'M')
        return code(word.value) >= 0;
    // On GRBL A, B, C, D, E, H, O, Q, U, V, W are error:20.
    if (!rules.valueLetters.contains(QLatin1Char(word.letter)))
        return false;
    switch (word.letter) {
    case 'F':
    case 'N':
    case 'P':
    case 'S':
        return word.value >= 0 && std::isfinite(word.value * MillimetresPerInch);
    case 'T':
        return word.value >= 0 && word.value <= MaximumTool;
    default:
        return std::isfinite(word.value * MillimetresPerInch);
    }
}
} // namespace

namespace QtGrbl {

namespace {
// Seconds of a feed move of `distance` mm at the modal feed (mm/min); 0
// without a feed, and never NaN or infinity.
double feedMoveSeconds(double distance, double feedMmPerMinute)
{
    if (!(distance > 0) || !(feedMmPerMinute > 0))
        return 0;
    const double seconds = distance / feedMmPerMinute * 60;
    return std::isfinite(seconds) ? seconds : std::numeric_limits<double>::max();
}

// GRBL's plane axes, in its order (gcode.c): G17 X Y, G18 Z X, G19 Y Z; the order sets
// which way is clockwise.
constexpr int ArcAxes[3][3] = { { 0, 1, 2 }, { 2, 0, 1 }, { 1, 2, 0 } };

// The centre of an arc as offsets (i, j) from its start along its plane's first two axes:
// I/J/K by axis, or from R as GRBL computes it (gcode.c, "Arc Radius Mode"). False for an
// R arc that cannot reach its target or ends where it starts: GRBL refuses both.
bool arcCentreOffset(const double position[3], const double target[3], const double offset[3],
                     double radius, bool hasRadius, int plane, bool clockwise, double &i,
                     double &j)
{
    const int axis0 = ArcAxes[plane][0];
    const int axis1 = ArcAxes[plane][1];
    const double x = target[axis0] - position[axis0];
    const double y = target[axis1] - position[axis1];
    i = offset[axis0];
    j = offset[axis1];
    if (!hasRadius)
        return true;
    const double chord = std::hypot(x, y);
    double h = 4 * radius * radius - x * x - y * y;
    if (!(h >= 0) || !std::isfinite(h) || !(chord > 0))
        return false;
    h = -std::sqrt(h) / chord;
    if (!clockwise)
        h = -h;
    if (radius < 0)
        h = -h;
    i = 0.5 * (x - y * h);
    j = 0.5 * (y + x * h);
    return true;
}

// Seconds of a G2/G3 move: the arc length in the active plane, combined
// with the travel along the plane's normal (a helix), over the feed. The
// centre comes from the I/J/K offsets (indexed by axis), or from R as GRBL
// computes it (gcode.c, "Arc Radius Mode"). An R arc that cannot reach its
// target, or ends where it starts, takes no time: GRBL refuses both.
double arcMoveSeconds(const double position[3], const double target[3], const double offset[3],
                      double radius, bool hasRadius, int plane, bool clockwise,
                      double feedMmPerMinute)
{
    const int axis0 = ArcAxes[plane][0];
    const int axis1 = ArcAxes[plane][1];
    const int normal = ArcAxes[plane][2];
    const double x = target[axis0] - position[axis0];
    const double y = target[axis1] - position[axis1];
    double i = 0;
    double j = 0;
    if (!arcCentreOffset(position, target, offset, radius, hasRadius, plane, clockwise, i, j))
        return 0;
    const double sweep = Numeric::sweepAngle(-i, -j, x - i, y - j, clockwise);
    const double arcLength = std::hypot(i, j) * std::abs(sweep);
    const double along = target[normal] - position[normal];
    return feedMoveSeconds(std::hypot(arcLength, along), feedMmPerMinute);
}

bool allKnown(const std::array<bool, 3> &known)
{
    return known[0] && known[1] && known[2];
}

// 54..59 and 591..593 for G54..G59.3 (tenths 540..590, 591..593); 0 for anything else.
int coordinateSystemOf(int tenths)
{
    if (tenths >= 540 && tenths <= 590 && tenths % 10 == 0)
        return tenths / 10;
    return tenths >= 591 && tenths <= 593 ? tenths : 0;
}

// Seconds of rapids covering `distance` mm per axis at GRBL's max rates
// ($110-$112, mm/min): the slowest axis sets the time. 0 unless all three
// rates are known.
double slowestAxisSeconds(const double distance[3], const double ratesMmPerMinute[3])
{
    double seconds = 0;
    for (int axis = 0; axis < 3; ++axis) {
        if (!(ratesMmPerMinute[axis] > 0))
            return 0;
        seconds = std::max(seconds, distance[axis] / ratesMmPerMinute[axis] * 60);
    }
    return std::isfinite(seconds) ? seconds : std::numeric_limits<double>::max();
}
} // namespace

GCodeLineReader::GCodeLineReader(QIODevice *device, qsizetype limit,
                                 const std::atomic_bool *cancel)
    : m_device(device), m_limit(limit), m_cancel(cancel)
{
}

bool GCodeLineReader::fill()
{
    if (m_cancel && m_cancel->load()) {
        m_cancelled = true;
        m_buffer.clear();
        m_index = 0;
        return false;
    }
    m_buffer.resize(ReadBlockSize);
    const auto read = m_device->read(m_buffer.data(), ReadBlockSize);
    m_index = 0;
    if (read <= 0) {
        m_buffer.clear();
        return false;
    }
    m_buffer.resize(read);
    return true;
}

bool GCodeLineReader::next(QByteArray &line, bool stopAfterLimit)
{
    line.clear();
    m_truncated = false;
    bool started = false;
    for (;;) {
        if (m_index >= m_buffer.size() && !fill())
            return started && !m_cancelled;
        if (m_skipLineFeed) {
            // The '\n' of a "\r\n" pair, maybe in the next block.
            m_skipLineFeed = false;
            if (m_buffer.at(m_index) == '\n') {
                ++m_index;
                ++m_position;
                continue;
            }
        }
        if (!started) {
            started = true;
            m_lineStart = m_position;
        }
        const char *begin = m_buffer.constData() + m_index;
        const char *end = m_buffer.constData() + m_buffer.size();
        const char *stop = begin;
        while (stop != end && *stop != '\n' && *stop != '\r')
            ++stop;
        const qsizetype length = stop - begin;
        const qsizetype kept = std::min(length, m_limit - line.size());
        line.append(begin, kept);
        if (kept < length)
            m_truncated = true;
        m_index += length;
        m_position += length;
        if (stop != end) {
            m_skipLineFeed = *stop == '\r';
            ++m_index;
            ++m_position;
            return true;
        }
        if (stopAfterLimit && m_truncated)
            return true;
    }
}

bool GCodeStatistics::exceedsJobLimits() const
{
    return fileSize > GrblMaximumJobFileSize || commands > GrblMaximumJobLines;
}

qint64 GCodeStatistics::maximumFileSize()
{
    return GrblMaximumJobFileSize;
}

qint64 GCodeStatistics::maximumCommands()
{
    return GrblMaximumJobLines;
}

double GCodeStatistics::rapidSeconds(const QList<double> &ratesMmPerMinute) const
{
    if (ratesMmPerMinute.size() != 3)
        return 0;
    const double rates[3] = { ratesMmPerMinute[0], ratesMmPerMinute[1], ratesMmPerMinute[2] };
    double seconds = 0;
    for (const auto &group : rapidGroups)
        seconds = Numeric::saturatingSum(seconds, slowestAxisSeconds(group.data(), rates));
    return seconds;
}

void GCodeStatisticsBuilder::setRapidRates(const Numeric::Position &mmPerMinute)
{
    m_rapidRates = mmPerMinute;
}

void GCodeStatisticsBuilder::setStart(const MachineSnapshot &snapshot)
{
    for (int axis = 0; axis < 3; ++axis)
        m_modal.position[axis] = snapshot.position[axis];
    m_modal.inches = snapshot.unitScale > 1;
    m_modal.feed = snapshot.inverseTime ? 0 : snapshot.feed;
    m_modal.relative = snapshot.incremental;
    m_modal.inverseTime = snapshot.inverseTime;
    switch (snapshot.motion) {
    case 0:
        m_motion = Motion::Rapid;
        break;
    case 1:
        m_motion = Motion::Linear;
        break;
    case 2:
    case 3:
        m_motion = Motion::Arc;
        m_clockwise = snapshot.motion == 2;
        break;
    case 382:
    case 383:
    case 384:
    case 385:
        m_motion = Motion::Probe;
        break;
    default:
        m_motion = Motion::None;
        break;
    }
    m_plane = snapshot.plane == 18 ? 1 : snapshot.plane == 19 ? 2 : 0;
    // Every axis is where the snapshot says (job recovery design §5.4).
    m_modal.known = { true, true, true };
    m_modal.motion = snapshot.motion;
    m_modal.plane = snapshot.plane;
    m_modal.coordinateSystem = snapshot.coordinateSystem;
}

void GCodeStatisticsBuilder::addLine(const QByteArray &raw)
{
    // Every line starts with no time of its own; skipped, refused and
    // non-motion lines keep it at 0.
    m_lastLineSeconds = 0;
    m_lastMove = { };
    m_lastSideEffects = { };
    ++m_statistics.lines;
    // As the backend streams it.
    const auto line = grblLine(raw);
    if (grblJobLineSkipped(line))
        return;
    ++m_statistics.commands;
    if (GrblParsers::jobLineRefused(raw, line, m_rules))
        ++m_statistics.refusedLines;
    if (line.startsWith('$')) {
        ++m_statistics.systemCommands;
        m_lastSideEffects |= GCodeSideEffect::System;
        return;
    }
    addGCode(line);
}

void GCodeStatisticsBuilder::extend(int axis, double value)
{
    auto &minimum = m_statistics.minimum[axis];
    auto &maximum = m_statistics.maximum[axis];
    if (!m_statistics.hasExtents) {
        minimum = value;
        maximum = value;
        return;
    }
    minimum = std::min(minimum, value);
    maximum = std::max(maximum, value);
}

void GCodeStatisticsBuilder::extendArea(int axis, double value)
{
    if (axis > 1 || !std::isfinite(value))
        return;
    auto &range = m_areaRanges[axis];
    if (!range) {
        range = { value, value };
    } else {
        range->first = std::min(range->first, value);
        range->second = std::max(range->second, value);
    }
    const auto &x = m_areaRanges[0];
    const auto &y = m_areaRanges[1];
    if (x && y) {
        m_statistics.area = QRectF(x->first, y->first, x->second - x->first,
                                   y->second - y->first);
        m_statistics.hasArea = true;
    }
}

int gcodeTenths(double value)
{
    if (!(value >= 0 && value < 1000))
        return -1;
    const double tenths = value * 10;
    const double rounded = std::round(tenths);
    return std::abs(tenths - rounded) < 1e-6 ? int(rounded) : -1;
}

bool splitGCodeWords(QByteArrayView line, GCodeWords &words)
{
    words.clear();
    QByteArray compact;
    compact.reserve(line.size());
    for (const char c : line) {
        if (uchar(c) > ' ' && c != '/')
            compact.append(c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c);
    }
    qsizetype index = 0;
    while (index < compact.size()) {
        const char letter = compact.at(index++);
        if (letter < 'A' || letter > 'Z')
            return false;
        const qsizetype start = index;
        while (index < compact.size()
               && ((compact.at(index) >= '0' && compact.at(index) <= '9')
                   || compact.at(index) == '.' || compact.at(index) == '-'
                   || compact.at(index) == '+')) {
            ++index;
        }
        bool ok = false;
        const double value = QByteArrayView(compact).sliced(start, index - start).toDouble(&ok);
        if (!ok || !std::isfinite(value))
            return false;
        words.append({ letter, value });
    }
    return true;
}

void GCodeStatisticsBuilder::addGCode(const QByteArray &line)
{
    // A line GRBL would refuse adds nothing but its command count.
    GCodeWords words;
    if (!splitGCodeWords(line, words)) {
        ++m_statistics.unsupportedLines;
        return;
    }
    auto &statistics = m_statistics;
    // GRBL refuses the whole block on unsupported words, modal-group
    // violations, or repeated non-G/M words (gcode.c). Check the whole block
    // before updating any modal state or moves. M6 is still counted in
    // toolChanges (and its T word in tools) so CAM tool-change intent stays
    // visible alongside the GRBL-rejection warning.
    bool blockRejected = false;
    bool hasM6 = false;
    // A code of the rules' unmodelledCodes: the line counts in unmodelledLines.
    bool unmodelledCode = false;
    quint32 groupMask = 0;
    auto claimGroup = [&](int group) {
        if (group < 0 || group >= MaskBits)
            return;
        const quint32 bit = quint32(1) << group;
        if (groupMask & bit)
            blockRejected = true;
        groupMask |= bit;
    };
    // The motion and plane the block would run with, and whether it has an
    // axis command other than motion (G10, G28, G30, G43.1, G51, G92): checked
    // before any of its modes apply, as GRBL keeps its state on an error.
    int explicitMotion = -1;
    int plane = m_plane;
    bool otherAxisCommand = false;
    bool axisWords[3] = { false, false, false };
    // Arc centre offsets (I, J, K) and radius (R) of this block, in mm;
    // hasR marks an R word, which GRBL reads instead of IJK.
    double arcIJK[3] = { 0, 0, 0 };
    double arcR = 0;
    bool hasR = false;
    // G4 P, seconds; 0 when the block has no dwell or no P.
    double dwellSeconds = 0;
    // F of this block under G93: the line takes 1/F minutes.
    double inverseFeed = 0;
    std::array<bool, 26> seenValueWord{ };
    auto recordUnsupported = [&](const QString &label) {
        blockRejected = true;
        if (!label.isEmpty() && statistics.unsupportedCommands.size() < MaximumUnsupportedExamples
            && !statistics.unsupportedCommands.contains(label)) {
            statistics.unsupportedCommands.append(label);
        }
    };
    for (const auto &word : words) {
        if (!valueAccepted(word, m_rules)) {
            blockRejected = true;
            continue;
        }
        if (word.letter == 'G') {
            const int g = code(word.value);
            const int group = modalGroup(m_rules.gModalGroups, m_rules.unmodelledCodes, g);
            if (group == -1) {
                recordUnsupported(formatCode('G', g));
                continue;
            }
            claimGroup(group);
            if (m_rules.unmodelledCodes.contains(g))
                unmodelledCode = true;
            if (group == 1)
                explicitMotion = g;
            else if (g == 170 || g == 180 || g == 190)
                plane = (g - 170) / 10;
            else if (g == 100 || g == 280 || g == 300 || g == 431 || g == 510 || g == 920)
                otherAxisCommand = true;
        } else if (word.letter == 'M') {
            const int m = code(word.value);
            if (m == 60)
                hasM6 = true;
            const int group = modalGroup(m_rules.mModalGroups, {}, m);
            if (group == -1) {
                recordUnsupported(formatCode('M', m));
                continue;
            }
            claimGroup(group);
        } else {
            const int slot = word.letter - 'A';
            if (seenValueWord[slot])
                blockRejected = true;
            seenValueWord[slot] = true;
            if (word.letter >= 'X')
                axisWords[word.letter - 'X'] = true;
        }
    }
    // Motion rules (gcode.c:640-830): an explicit G2/G3/G38.x needs axis
    // words (error:26); an arc needs one in its plane (error:26), whether
    // G2/G3 is on the line or modal and the line only has axis words.
    const bool anyAxis = axisWords[0] || axisWords[1] || axisWords[2];
    const bool arcExplicit = explicitMotion == 20 || explicitMotion == 30;
    const bool probeExplicit = explicitMotion >= 382 && explicitMotion <= 385;
    if (!blockRejected && !anyAxis && (arcExplicit || probeExplicit))
        blockRejected = true;
    const bool arc = arcExplicit || (explicitMotion < 0 && m_motion == Motion::Arc);
    if (!blockRejected && arc && anyAxis && (arcExplicit || !otherAxisCommand)) {
        const int axis0 = plane == 2 ? 1 : 0;
        const int axis1 = plane == 0 ? 1 : 2;
        if (!axisWords[axis0] && !axisWords[axis1])
            blockRejected = true;
    }
    if (blockRejected) {
        ++statistics.unsupportedLines;
        if (hasM6) {
            m_lastSideEffects |= GCodeSideEffect::ToolChange;
            ++statistics.toolChanges;
            for (const auto &word : words) {
                if (word.letter == 'T' && valueAccepted(word, m_rules)) {
                    const int tool = int(word.value);
                    if (!statistics.tools.contains(tool))
                        statistics.tools.append(tool);
                    m_modal.tool = tool;
                }
            }
        }
        return;
    }
    // A tool change the rules accept (grblHAL); its T word is recorded with the others below.
    if (hasM6) {
        ++statistics.toolChanges;
        m_lastSideEffects |= GCodeSideEffect::ToolChange;
    }

    // Modes first: G20/G21 and G90/G91 apply to the words of their own line.
    bool axisData = false; // G10, G43.1, G51, G92: the axis words are not a target.
    bool homeMove = false; // G28, G30
    bool machineCoordinates = false; // G53
    bool originSet = false; // G92
    bool dwell = false; // G4
    int toolLengthCode = 0; // 430, 431 or 490
    bool scaling = false; // G51
    bool originReset = false; // G92.1
    for (const auto &word : words) {
        if (word.letter == 'G') {
            switch (code(word.value)) {
            case 0:
                m_motion = Motion::Rapid;
                break;
            case 10:
                m_motion = Motion::Linear;
                break;
            case 20:
            case 30:
                m_motion = Motion::Arc;
                m_clockwise = code(word.value) == 20;
                break;
            case 382:
            case 383:
            case 384:
            case 385:
                m_motion = Motion::Probe;
                m_lastSideEffects |= GCodeSideEffect::Probe;
                break;
            case 800:
                m_motion = Motion::None;
                break;
            case 170:
                m_plane = 0;
                break;
            case 180:
                m_plane = 1;
                break;
            case 190:
                m_plane = 2;
                break;
            case 40:
                ++statistics.dwells;
                dwell = true;
                break;
            case 100:
                m_lastSideEffects |= GCodeSideEffect::OffsetWrite;
                axisData = true;
                break;
            case 431: // Dynamic tool length offset: Z is the offset.
                toolLengthCode = 431;
                m_lastSideEffects |= GCodeSideEffect::ToolLength;
                axisData = true;
                break;
            case 510: // Scaling (grblHAL): the axis words are the factors.
                scaling = true;
                m_lastSideEffects |= GCodeSideEffect::Scaling;
                axisData = true;
                break;
            case 920:
                m_lastSideEffects |= GCodeSideEffect::OriginSet;
                axisData = true;
                originSet = true;
                break;
            case 921:
                originReset = true;
                m_lastSideEffects |= GCodeSideEffect::OriginSet;
                break;
            case 280:
            case 300:
                m_lastSideEffects |= GCodeSideEffect::StoredMove;
                homeMove = true;
                break;
            case 281:
            case 301:
                m_lastSideEffects |= GCodeSideEffect::StoredMove;
                break;
            case 430:
            case 490:
                toolLengthCode = code(word.value);
                m_lastSideEffects |= GCodeSideEffect::ToolLength;
                break;
            case 500:
                m_lastSideEffects |= GCodeSideEffect::Scaling;
                break;
            case 530:
                m_lastSideEffects |= GCodeSideEffect::MachineMove;
                machineCoordinates = true;
                break;
            case 200:
                m_modal.inches = true;
                statistics.usesInches = true;
                break;
            case 210:
                m_modal.inches = false;
                statistics.usesMillimetres = true;
                break;
            case 900:
                m_modal.relative = false;
                break;
            case 910:
                m_modal.relative = true;
                break;
            case 930:
                // GRBL zeroes the feed in G93; back in G94 a move needs a
                // new F (gcode.c).
                m_modal.inverseTime = true;
                m_modal.feed = 0;
                break;
            case 940:
                m_modal.inverseTime = false;
                break;
            default:
                if (const int system = coordinateSystemOf(code(word.value)); system != 0) {
                    if (statistics.coordinateSystem == 0 && !m_areaRanges[0] && !m_areaRanges[1])
                        statistics.coordinateSystem = system;
                    else if (system != statistics.coordinateSystem)
                        m_workZeroChanged = true;
                    if (system != m_modal.coordinateSystem) {
                        // Another system: the file's positions are in a frame not followed here.
                        m_modal.coordinateSystem = system;
                        m_modal.known = { false, false, false };
                        m_lastSideEffects |= GCodeSideEffect::WcsChange;
                    }
                }
                // An unmodelled motion mode (a canned cycle) stays until G80 or
                // another motion, so its later axis-only lines are unmodelled too.
                if (code(word.value) == explicitMotion && unmodelledCode)
                    m_motion = Motion::Unmodelled;
                break;
            }
        } else if (word.letter == 'M') {
            switch (code(word.value)) {
            case 20:
            case 300:
                statistics.programEnd = true;
                m_modal.programEnded = true;
                break;
            case 30:
                statistics.spindleClockwise = true;
                m_modal.spindle = 3;
                break;
            case 40:
                statistics.spindleCounterClockwise = true;
                m_modal.spindle = 4;
                break;
            case 50:
                m_modal.spindle = 5;
                break;
            case 70:
                statistics.mistCoolant = true;
                m_modal.mist = true;
                break;
            case 80:
                statistics.floodCoolant = true;
                m_modal.flood = true;
                break;
            case 90:
                m_modal.mist = false;
                m_modal.flood = false;
                break;
            default:
                break;
            }
        }
    }
    m_modal.plane = 17 + m_plane;
    if (m_motion == Motion::Unmodelled)
        m_modal.motion = -1;
    else if (explicitMotion >= 0)
        m_modal.motion = explicitMotion % 10 == 0 ? explicitMotion / 10 : explicitMotion;

    const double scale = m_modal.inches ? MillimetresPerInch : 1;
    bool hasAxis = false;
    double target[3] = { m_modal.position[0], m_modal.position[1], m_modal.position[2] };
    for (const auto &word : words) {
        switch (word.letter) {
        case 'T': {
            // GRBL keeps the integer part (gcode.c); valueAccepted() bounded it.
            const int tool = int(word.value);
            if (!statistics.tools.contains(tool))
                statistics.tools.append(tool);
            m_modal.tool = tool;
            break;
        }
        case 'S':
            statistics.maxSpindleSpeed = std::max(statistics.maxSpindleSpeed, word.value);
            m_modal.spindleSpeed = word.value;
            break;
        case 'F':
            // Under G93 F is an inverse time, not a feed rate.
            if (!m_modal.inverseTime) {
                const double feed = word.value * scale;
                statistics.minFeed = statistics.hasFeed ? std::min(statistics.minFeed, feed) : feed;
                statistics.maxFeed = statistics.hasFeed ? std::max(statistics.maxFeed, feed) : feed;
                statistics.hasFeed = true;
                m_modal.feed = feed;
            } else {
                inverseFeed = word.value;
            }
            break;
        case 'I':
        case 'J':
        case 'K':
            // Arc centre offsets from the start, by axis (I = X).
            arcIJK[word.letter - 'I'] = word.value * scale;
            break;
        case 'R':
            arcR = word.value * scale;
            hasR = true;
            break;
        case 'P':
            // G4 P is seconds; G10's P is a coordinate system.
            if (dwell)
                dwellSeconds = word.value;
            break;
        case 'X':
        case 'Y':
        case 'Z': {
            const int axis = word.letter - 'X';
            const double value = word.value * scale;
            hasAxis = true;
            target[axis] = m_modal.relative && !originSet ? m_modal.position[axis] + value : value;
            break;
        }
        default:
            break;
        }
    }

    // Frame changes by the file (job recovery design §5.4).
    auto wordValue = [&](char letter) {
        for (const auto &word : words) {
            if (word.letter == letter)
                return word.value;
        }
        return 0.0;
    };
    if (toolLengthCode != 0) {
        if (toolLengthCode == 431)
            m_modal.tlo = wordValue('Z') * scale;
        else if (toolLengthCode == 490)
            m_modal.tlo = 0.0;
        else
            m_modal.frameUnknown = true; // G43: the value is in the tool table.
        m_modal.known[2] = false;
    }
    if (scaling) {
        m_modal.frameUnknown = true;
        m_workZeroChanged = true;
    }
    if (originReset) {
        m_workZeroChanged = true;
        m_modal.g92Delta = { };
        m_modal.g92Absolute = { true, true, true };
        m_modal.known = { false, false, false };
    }
    if (m_lastSideEffects.testFlag(GCodeSideEffect::OffsetWrite)) {
        const double l = wordValue('L');
        // GRBL truncates P (gcode.c); anything outside 0-9 it refuses.
        const double pWord = std::trunc(wordValue('P'));
        const int p = pWord >= 0 && pWord <= 9 ? int(pWord) : -1;
        int system = m_modal.coordinateSystem;
        if (p >= 1 && p <= 6)
            system = 53 + p;
        else if (p >= 7 && p <= 9)
            system = 584 + p;
        // Any system: which one is active before the file selects one is not known here.
        if (l == 2 || l == 20)
            m_workZeroChanged |= axisWords[0] || axisWords[1];
        if ((l == 2 || l == 20) && system == m_modal.coordinateSystem) {
            m_modal.frameUnknown = true;
            for (int axis = 0; axis < 3; ++axis) {
                if (axisWords[axis])
                    m_modal.known[axis] = false;
            }
        }
    }

    // The controller runs it, but where the tool goes and how long it takes
    // are not followed: no moves, extents or time (the position stays as it
    // was, so a relative move after a canned cycle is measured from before it).
    if (unmodelledCode) {
        ++statistics.unmodelledLines;
        m_lastSideEffects |= GCodeSideEffect::Unmodelled;
        if (m_motion == Motion::Unmodelled)
            m_modal.known = { false, false, false };
        return;
    }
    if (homeMove) {
        // To the stored G28/G30 position, through any given axes: where the
        // tool ends in work coordinates is not known here.
        ++statistics.rapidMoves;
        m_lastMove.kind = GCodeMove::Other;
        for (int axis = 0; axis < 3; ++axis) {
            if (axisWords[axis] || !hasAxis)
                m_modal.known[axis] = false;
        }
        return;
    }
    if (axisData) {
        // G92 makes the given axes read these values where the tool is.
        if (originSet) {
            m_workZeroChanged |= axisWords[0] || axisWords[1];
            for (int axis = 0; axis < 3; ++axis) {
                if (axisWords[axis]) {
                    if (m_modal.known[axis])
                        m_modal.g92Delta[axis] += m_modal.position[axis] - target[axis];
                    else
                        m_modal.frameUnknown = true;
                    m_modal.known[axis] = true;
                }
                m_modal.position[axis] = target[axis];
            }
        }
        return;
    }
    if (hasAxis && m_motion == Motion::Unmodelled) {
        ++statistics.unmodelledLines;
        m_lastSideEffects |= GCodeSideEffect::Unmodelled;
        m_modal.known = { false, false, false };
        return;
    }
    // The line's own time: feed moves, G93 lines and dwells count in
    // feedSeconds; rapids only per line, their total needs $110-$112.
    double feedTime = dwellSeconds;
    double rapidTime = 0;
    auto recordTime = [&] {
        if (!std::isfinite(feedTime))
            feedTime = 0;
        if (!std::isfinite(rapidTime))
            rapidTime = 0;
        statistics.feedSeconds = Numeric::saturatingSum(statistics.feedSeconds, feedTime);
        m_lastLineSeconds = Numeric::saturatingSum(feedTime, rapidTime);
    };
    // A motion word alone (G0 on a line of its own) only sets the mode.
    if (!hasAxis || m_motion == Motion::None) {
        recordTime();
        return;
    }
    switch (m_motion) {
    case Motion::Rapid:
        ++statistics.rapidMoves;
        break;
    case Motion::Linear:
        ++statistics.linearMoves;
        break;
    case Motion::Arc:
        ++statistics.arcMoves;
        break;
    case Motion::Probe:
        ++statistics.probeMoves;
        break;
    case Motion::None:
    case Motion::Unmodelled:
        break;
    }
    // The move as the file states it, in work mm (job recovery design §5.4).
    const bool knownBefore = allKnown(m_modal.known);
    m_lastMove.from = m_modal.position;
    m_lastMove.to = { target[0], target[1], target[2] };
    m_lastMove.centre = m_modal.position;
    m_lastMove.plane = 17 + m_plane;
    m_lastMove.clockwise = m_clockwise;
    if (machineCoordinates) {
        m_lastMove.kind = GCodeMove::Other;
    } else if (m_motion == Motion::Rapid) {
        m_lastMove.kind = GCodeMove::Rapid;
    } else if (m_motion == Motion::Linear) {
        m_lastMove.kind = GCodeMove::Linear;
    } else if (m_motion == Motion::Probe) {
        m_lastMove.kind = GCodeMove::Probe;
    } else if (m_motion == Motion::Arc) {
        m_lastMove.kind = GCodeMove::Arc;
        double i = 0;
        double j = 0;
        if (arcCentreOffset(m_modal.position.data(), target, arcIJK, arcR, hasR, m_plane,
                            m_clockwise, i, j)) {
            m_lastMove.centre[ArcAxes[m_plane][0]] += i;
            m_lastMove.centre[ArcAxes[m_plane][1]] += j;
        }
    }
    // A G53 target is in machine coordinates, so its length from the work
    // position is unknown: no time. A probe is timed to its target, though
    // it stops at contact.
    if (!machineCoordinates) {
        double delta[3];
        for (int axis = 0; axis < 3; ++axis)
            delta[axis] = std::abs(target[axis] - m_modal.position[axis]);
        // G93 sets each feed move's time to 1/F minutes (F on the line).
        const double feed = m_modal.inverseTime ? 0 : m_modal.feed;
        switch (m_motion) {
        case Motion::Rapid: {
            int mask = 0;
            int furthest = 0;
            for (int axis = 0; axis < 3; ++axis) {
                statistics.rapidDistance[axis] =
                        Numeric::saturatingSum(statistics.rapidDistance[axis], delta[axis]);
                if (delta[axis] > 0)
                    mask |= 1 << axis;
                if (delta[axis] > delta[furthest])
                    furthest = axis;
            }
            if (mask != 0) {
                auto &group = statistics.rapidGroups[(mask - 1) * 3 + furthest];
                for (int axis = 0; axis < 3; ++axis)
                    group[axis] = Numeric::saturatingSum(group[axis], delta[axis]);
            }
            rapidTime = slowestAxisSeconds(delta, m_rapidRates.data());
            break;
        }
        case Motion::Linear:
        case Motion::Probe:
            feedTime += feedMoveSeconds(std::hypot(delta[0], delta[1], delta[2]), feed);
            break;
        case Motion::Arc:
            feedTime += arcMoveSeconds(m_modal.position.data(), target, arcIJK, arcR, hasR,
                                       m_plane, m_clockwise, feed);
            break;
        case Motion::None:
        case Motion::Unmodelled:
            break;
        }
        if (m_modal.inverseTime && m_motion != Motion::Rapid && inverseFeed > 0)
            feedTime += 60 / inverseFeed;
    }
    recordTime();
    if (m_motion == Motion::Probe || machineCoordinates) {
        // A probe stops at contact; a G53 target is in machine coordinates.
        for (int axis = 0; axis < 3; ++axis) {
            if (axisWords[axis])
                m_modal.known[axis] = false;
        }
        return;
    }
    // An arc bulges in its plane, which always has X or Y.
    if (m_workZeroChanged && (axisWords[0] || axisWords[1] || m_motion == Motion::Arc))
        statistics.movesWorkZero = true;
    const auto startKnown = m_modal.known;
    for (int axis = 0; axis < 3; ++axis) {
        m_modal.position[axis] = target[axis];
        extend(axis, target[axis]);
        // An absolute word anchors its axis; a relative one keeps it as it was.
        if (axisWords[axis] && !m_modal.relative)
            m_modal.known[axis] = true;
        if (m_modal.known[axis])
            extendArea(axis, target[axis]);
        else if (axisWords[axis] && axis < 2)
            statistics.relativeStart = true;
    }
    statistics.hasExtents = true;
    if (m_motion == Motion::Arc) {
        const int axis0 = ArcAxes[m_plane][0];
        const int axis1 = ArcAxes[m_plane][1];
        const bool anchored = startKnown[axis0] && startKnown[axis1];
        if (!anchored)
            statistics.relativeStart = true;
        const double centreU = m_lastMove.centre[axis0];
        const double centreV = m_lastMove.centre[axis1];
        const double startU = m_lastMove.from[axis0] - centreU;
        const double startV = m_lastMove.from[axis1] - centreV;
        const double endU = target[axis0] - centreU;
        const double endV = target[axis1] - centreV;
        // None without a centre: the radius is 0. The larger radius, as the compensator checks it.
        const double startRadius = std::hypot(startU, startV);
        const double radius = startRadius > 0 ? std::max(startRadius, std::hypot(endU, endV)) : 0;
        const auto extremes = Numeric::arcExtremes(
                centreU, centreV, std::atan2(startV, startU),
                Numeric::sweepAngle(startU, startV, endU, endV, m_clockwise), radius);
        for (int i = 0; i < extremes.count; ++i) {
            const auto &point = extremes.points[i];
            if (!std::isfinite(point.u) || !std::isfinite(point.v))
                continue;
            extend(axis0, point.u);
            extend(axis1, point.v);
            if (anchored) {
                extendArea(axis0, point.u);
                extendArea(axis1, point.v);
            }
        }
    }
    m_lastMove.known = knownBefore && allKnown(m_modal.known);
}

void GCodeStatisticsBuilder::setJobRules(const JobRules &rules)
{
    m_rules = rules;
    // The warnings name the rules the statistics were collected with.
    m_statistics.lineBufferChars = rules.lineLimit;
    m_statistics.dialectName = rules.dialectName;
}

void GCodeStatisticsBuilder::setUnanchoredStart(int coordinateSystem)
{
    // GRBL's reset defaults (G0 G17 G21 G90 G94 M5 M9) in coordinateSystem, every axis
    // unknown until the file anchors it.
    m_modal = GCodeModalState{ };
    m_modal.coordinateSystem = coordinateSystem;
    setStartUnknown();
    m_motion = Motion::Rapid;
    m_plane = 0;
    m_clockwise = true;
}

void GCodeStatisticsBuilder::setStartUnknown()
{
    m_modal.known = { false, false, false };
}

} // namespace QtGrbl
