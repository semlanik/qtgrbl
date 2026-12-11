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

struct Word
{
    char letter;
    double value;
};

// G and M numbers times ten (G38.2 is 382), or -1 for one GRBL refuses: out
// of range, or with more than one decimal (gcode.c reads the mantissa in
// hundredths and accepts only whole tenths).
int code(double value)
{
    if (!(value >= 0 && value < 1000))
        return -1;
    const double tenths = value * 10;
    const double rounded = std::round(tenths);
    return std::abs(tenths - rounded) < 1e-6 ? int(rounded) : -1;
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

// GRBL 1.1h modal group bit for a G code (gcode.c:145-240), or -1 if
// unsupported (error:20).
int gModalGroup(int g)
{
    switch (g) {
    case 40:  // G4
    case 100: // G10
    case 280: // G28
    case 281: // G28.1
    case 300: // G30
    case 301: // G30.1
    case 530: // G53
    case 920: // G92
    case 921: // G92.1
        return 0;
    case 0:   // G0
    case 10:  // G1
    case 20:  // G2
    case 30:  // G3
    case 382: // G38.2
    case 383: // G38.3
    case 384: // G38.4
    case 385: // G38.5
    case 800: // G80
        return 1;
    case 170: // G17
    case 180: // G18
    case 190: // G19
        return 2;
    case 900: // G90
    case 910: // G91
        return 3;
    case 911: // G91.1
        return 4;
    case 930: // G93
    case 940: // G94
        return 5;
    case 200: // G20
    case 210: // G21
        return 6;
    case 400: // G40
        return 7;
    case 431: // G43.1
    case 490: // G49
        return 8;
    case 540: // G54
    case 550: // G55
    case 560: // G56
    case 570: // G57
    case 580: // G58
    case 590: // G59
        return 12;
    case 610: // G61
        return 13;
    default:
        return -1;
    }
}

// GRBL 1.1h modal group bit for an M code (gcode.c:245-290), or -1 if
// unsupported (error:20). M7 is kept accepted: ENABLE_M7 is a standard
// compile-time GRBL option already supported by QtGrbl's modal state.
int mModalGroup(int m)
{
    switch (m) {
    case 0:   // M0
    case 10:  // M1
    case 20:  // M2
    case 300: // M30
        return 16;
    case 30:  // M3
    case 40:  // M4
    case 50:  // M5
        return 17;
    case 70:  // M7 (ENABLE_M7)
    case 80:  // M8
    case 90:  // M9
        return 18;
    default:
        return -1;
    }
}

// Whether GRBL accepts the word (gcode.c): one of the letters it reads; F,
// N, P, S and T not negative, T at most MAX_TOOL_NUMBER. Values must stay
// finite in millimetres.
bool valueAccepted(const Word &word)
{
    switch (word.letter) {
    case 'F':
    case 'N':
    case 'P':
    case 'S':
        return word.value >= 0 && std::isfinite(word.value * MillimetresPerInch);
    case 'T':
        return word.value >= 0 && word.value <= MaximumTool;
    case 'G':
    case 'M':
        return code(word.value) >= 0;
    case 'I':
    case 'J':
    case 'K':
    case 'L':
    case 'R':
    case 'X':
    case 'Y':
    case 'Z':
        return std::isfinite(word.value * MillimetresPerInch);
    default:
        return false; // A, B, C, D, E, H, O, Q, U, V, W: error:20.
    }
}
} // namespace

namespace QtGrbl {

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

int GCodeStatistics::lineBufferChars()
{
    return GrblLineBufferChars;
}

void GCodeStatisticsBuilder::addLine(const QByteArray &raw)
{
    ++m_statistics.lines;
    // As GrblController streams it.
    const auto line = grblLine(raw);
    if (grblJobLineSkipped(line))
        return;
    ++m_statistics.commands;
    if (grblJobLineRefused(raw, line))
        ++m_statistics.refusedLines;
    if (line.startsWith('$')) {
        ++m_statistics.systemCommands;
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

void GCodeStatisticsBuilder::addGCode(const QByteArray &line)
{
    // GRBL drops spaces and '/' and reads letters in either case (protocol.c),
    // then expects a letter and a number for every word (gcode.c). A line it
    // would refuse adds nothing but its command count.
    QVarLengthArray<Word, 16> words;
    QByteArray compact;
    compact.reserve(line.size());
    for (const char c : line) {
        if (uchar(c) > ' ' && c != '/')
            compact.append(c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c);
    }
    qsizetype index = 0;
    while (index < compact.size()) {
        const char letter = compact.at(index++);
        if (letter < 'A' || letter > 'Z') {
            ++m_statistics.unsupportedLines;
            return;
        }
        const qsizetype start = index;
        while (index < compact.size()
               && ((compact.at(index) >= '0' && compact.at(index) <= '9')
                   || compact.at(index) == '.' || compact.at(index) == '-'
                   || compact.at(index) == '+')) {
            ++index;
        }
        bool ok = false;
        const double value = QByteArrayView(compact).sliced(start, index - start).toDouble(&ok);
        if (!ok || !std::isfinite(value)) {
            ++m_statistics.unsupportedLines;
            return;
        }
        words.append({ letter, value });
    }
    auto &statistics = m_statistics;
    // GRBL refuses the whole block on unsupported words, modal-group
    // violations, or repeated non-G/M words (gcode.c). Check the whole block
    // before updating any modal state or moves. M6 is still counted in
    // toolChanges (and its T word in tools) so CAM tool-change intent stays
    // visible alongside the GRBL-rejection warning.
    bool blockRejected = false;
    bool hasM6 = false;
    int groupMask = 0;
    // The motion and plane the block would run with, and whether it has an
    // axis command other than motion (G10, G28, G30, G43.1, G92): checked
    // before any of its modes apply, as GRBL keeps its state on an error.
    int explicitMotion = -1;
    int plane = m_plane;
    bool otherAxisCommand = false;
    bool axisWords[3] = { false, false, false };
    std::array<bool, 26> seenValueWord{ };
    auto recordUnsupported = [&](const QString &label) {
        blockRejected = true;
        if (!label.isEmpty() && statistics.unsupportedCommands.size() < MaximumUnsupportedExamples
            && !statistics.unsupportedCommands.contains(label)) {
            statistics.unsupportedCommands.append(label);
        }
    };
    for (const auto &word : words) {
        if (!valueAccepted(word)) {
            blockRejected = true;
            continue;
        }
        if (word.letter == 'G') {
            const int g = code(word.value);
            const int group = gModalGroup(g);
            if (group < 0) {
                recordUnsupported(formatCode('G', g));
                continue;
            }
            if (groupMask & (1 << group))
                blockRejected = true;
            groupMask |= 1 << group;
            if (group == 1)
                explicitMotion = g;
            else if (g == 170 || g == 180 || g == 190)
                plane = (g - 170) / 10;
            else if (g == 100 || g == 280 || g == 300 || g == 431 || g == 920)
                otherAxisCommand = true;
        } else if (word.letter == 'M') {
            const int m = code(word.value);
            if (m == 60)
                hasM6 = true;
            const int group = mModalGroup(m);
            if (group < 0) {
                recordUnsupported(formatCode('M', m));
                continue;
            }
            if (groupMask & (1 << group))
                blockRejected = true;
            groupMask |= 1 << group;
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
            ++statistics.toolChanges;
            for (const auto &word : words) {
                if (word.letter == 'T' && valueAccepted(word)) {
                    const int tool = int(word.value);
                    if (!statistics.tools.contains(tool))
                        statistics.tools.append(tool);
                }
            }
        }
        return;
    }

    // Modes first: G20/G21 and G90/G91 apply to the words of their own line.
    bool axisData = false; // G10, G43.1, G92: the axis words are not a target.
    bool homeMove = false; // G28, G30
    bool machineCoordinates = false; // G53
    bool originSet = false; // G92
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
                break;
            case 382:
            case 383:
            case 384:
            case 385:
                m_motion = Motion::Probe;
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
                break;
            case 100:
            case 431: // Dynamic tool length offset: Z is the offset.
                axisData = true;
                break;
            case 920:
                axisData = true;
                originSet = true;
                break;
            case 280:
            case 300:
                homeMove = true;
                break;
            case 530:
                machineCoordinates = true;
                break;
            case 200:
                m_inches = true;
                statistics.usesInches = true;
                break;
            case 210:
                m_inches = false;
                statistics.usesMillimetres = true;
                break;
            case 900:
                m_relative = false;
                break;
            case 910:
                m_relative = true;
                break;
            case 930:
                m_inverseTime = true;
                break;
            case 940:
                m_inverseTime = false;
                break;
            default:
                break;
            }
        } else if (word.letter == 'M') {
            switch (code(word.value)) {
            case 20:
            case 300:
                statistics.programEnd = true;
                break;
            case 30:
                statistics.spindleClockwise = true;
                break;
            case 40:
                statistics.spindleCounterClockwise = true;
                break;
            case 70:
                statistics.mistCoolant = true;
                break;
            case 80:
                statistics.floodCoolant = true;
                break;
            default:
                break;
            }
        }
    }

    const double scale = m_inches ? MillimetresPerInch : 1;
    bool hasAxis = false;
    double target[3] = { m_position[0], m_position[1], m_position[2] };
    for (const auto &word : words) {
        switch (word.letter) {
        case 'T': {
            // GRBL keeps the integer part (gcode.c); valueAccepted() bounded it.
            const int tool = int(word.value);
            if (!statistics.tools.contains(tool))
                statistics.tools.append(tool);
            break;
        }
        case 'S':
            statistics.maxSpindleSpeed = std::max(statistics.maxSpindleSpeed, word.value);
            break;
        case 'F':
            // Under G93 F is an inverse time, not a feed rate.
            if (!m_inverseTime) {
                const double feed = word.value * scale;
                statistics.minFeed = statistics.hasFeed ? std::min(statistics.minFeed, feed) : feed;
                statistics.maxFeed = statistics.hasFeed ? std::max(statistics.maxFeed, feed) : feed;
                statistics.hasFeed = true;
            }
            break;
        case 'X':
        case 'Y':
        case 'Z': {
            const int axis = word.letter - 'X';
            const double value = word.value * scale;
            hasAxis = true;
            target[axis] = m_relative && !originSet ? m_position[axis] + value : value;
            break;
        }
        default:
            break;
        }
    }

    if (homeMove) {
        // To the stored G28/G30 position, through any given axes: where the
        // tool ends in work coordinates is not known here.
        ++statistics.rapidMoves;
        return;
    }
    if (axisData) {
        // G92 makes the given axes read these values where the tool is.
        if (originSet) {
            for (int axis = 0; axis < 3; ++axis)
                m_position[axis] = target[axis];
        }
        return;
    }
    // A motion word alone (G0 on a line of its own) only sets the mode.
    if (!hasAxis || m_motion == Motion::None)
        return;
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
        break;
    }
    // A probe stops at contact, somewhere before its target; G53 targets
    // are machine coordinates. Neither is a work-coordinate end point.
    if (m_motion == Motion::Probe || machineCoordinates)
        return;
    for (int axis = 0; axis < 3; ++axis) {
        m_position[axis] = target[axis];
        extend(axis, target[axis]);
    }
    statistics.hasExtents = true;
}

} // namespace QtGrbl
