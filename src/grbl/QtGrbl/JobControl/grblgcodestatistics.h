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

#include "../machine/grbljobrules.h"
#include "../machine/machinetypes.h"
#include "grblmachinesnapshot.h"
#include "grblnumeric.h"
#include "qtgrblcommon.h"

#include <QByteArray>
#include <QFlags>
#include <QList>
#include <QRectF>
#include <QStringList>
#include <QVarLengthArray>
#include <QtQmlIntegration>

#include <array>
#include <atomic>
#include <optional>
#include <utility>

class QIODevice;

namespace QtGrbl {

// Reads a device line by line as grblLines() splits text: '\r', '\n' and
// "\r\n" each end one line, so line numbers match an editor's. A file that
// ends with a line break has no empty last line. At most `limit` bytes of a
// line are kept; the rest of a longer line is skipped. Memory stays bounded
// by the read buffer and the limit, whatever the file size. A set cancel flag
// ends reading at the next block (64 KiB), even inside a line.
class GCodeLineReader
{
public:
    GCodeLineReader(QIODevice *device, qsizetype limit,
                    const std::atomic_bool *cancel = nullptr);

    // The next line, without its line break; false at the end of the device
    // or once cancelled. With stopAfterLimit, returns as soon as a line passes
    // `limit` bytes without scanning to the line break (so one giant line does
    // not block the caller).
    bool next(QByteArray &line, bool stopAfterLimit = false);
    bool cancelled() const { return m_cancelled; }
    // Whether the last line was longer than the limit.
    bool truncated() const { return m_truncated; }
    // Offset of the last line's first byte from where reading started.
    qint64 lineStart() const { return m_lineStart; }
    // Bytes consumed so far.
    qint64 position() const { return m_position; }

private:
    bool fill();

    QIODevice *m_device;
    qsizetype m_limit;
    const std::atomic_bool *m_cancel;
    bool m_cancelled = false;
    QByteArray m_buffer;
    qsizetype m_index = 0;
    qint64 m_position = 0;
    qint64 m_lineStart = 0;
    bool m_skipLineFeed = false;
    bool m_truncated = false;
};

// What a G-code file asks of the machine, collected in one pass over its
// lines. Commands are counted as the backend streams them: comments,
// realtime bytes and empty lines removed (grblJobLineSkipped()). A line GRBL
// refuses as a whole (a word without a number, an unsupported Gxx.x, a
// negative F/N/P/S/T, T over 255) counts as a command and adds nothing else.
// Moves and extents follow the modal
// motion, distance and unit modes; extents are in work coordinates and
// millimetres, from work zero (a relative program is measured from where it
// starts); arcs follow their sweep between the programmed end points.
struct GCodeStatistics
{
    Q_GADGET
    QML_VALUE_TYPE(gcodeStatistics)
    Q_PROPERTY(qint64 fileSize MEMBER fileSize)
    Q_PROPERTY(qint64 lines MEMBER lines)
    Q_PROPERTY(qint64 commands MEMBER commands)
    Q_PROPERTY(qint64 systemCommands MEMBER systemCommands)
    Q_PROPERTY(qint64 refusedLines MEMBER refusedLines)
    Q_PROPERTY(qint64 unsupportedLines MEMBER unsupportedLines)
    Q_PROPERTY(QStringList unsupportedCommands MEMBER unsupportedCommands)
    Q_PROPERTY(qint64 rapidMoves MEMBER rapidMoves)
    Q_PROPERTY(qint64 linearMoves MEMBER linearMoves)
    Q_PROPERTY(qint64 arcMoves MEMBER arcMoves)
    Q_PROPERTY(qint64 probeMoves MEMBER probeMoves)
    Q_PROPERTY(qint64 dwells MEMBER dwells)
    Q_PROPERTY(qint64 toolChanges MEMBER toolChanges)
    Q_PROPERTY(QList<int> tools MEMBER tools)
    Q_PROPERTY(bool spindleClockwise MEMBER spindleClockwise)
    Q_PROPERTY(bool spindleCounterClockwise MEMBER spindleCounterClockwise)
    Q_PROPERTY(double maxSpindleSpeed MEMBER maxSpindleSpeed)
    Q_PROPERTY(bool mistCoolant MEMBER mistCoolant)
    Q_PROPERTY(bool floodCoolant MEMBER floodCoolant)
    Q_PROPERTY(bool hasFeed MEMBER hasFeed)
    Q_PROPERTY(double minFeed MEMBER minFeed)
    Q_PROPERTY(double maxFeed MEMBER maxFeed)
    Q_PROPERTY(double feedSeconds MEMBER feedSeconds)
    Q_PROPERTY(QList<double> rapidDistance MEMBER rapidDistance)
    Q_PROPERTY(bool usesMillimetres MEMBER usesMillimetres)
    Q_PROPERTY(bool usesInches MEMBER usesInches)
    Q_PROPERTY(bool programEnd MEMBER programEnd)
    Q_PROPERTY(bool hasExtents MEMBER hasExtents)
    Q_PROPERTY(QList<double> minimum MEMBER minimum)
    Q_PROPERTY(QList<double> maximum MEMBER maximum)
    Q_PROPERTY(QRectF area MEMBER area)
    Q_PROPERTY(bool hasArea MEMBER hasArea)
    Q_PROPERTY(bool relativeStart MEMBER relativeStart)
    Q_PROPERTY(bool movesWorkZero MEMBER movesWorkZero)
    Q_PROPERTY(int coordinateSystem MEMBER coordinateSystem)
    Q_PROPERTY(bool exceedsJobLimits READ exceedsJobLimits)
    // The limits, for the job panel's warnings.
    Q_PROPERTY(qint64 maximumFileSize READ maximumFileSize CONSTANT)
    Q_PROPERTY(qint64 maximumCommands READ maximumCommands CONSTANT)
    Q_PROPERTY(int lineBufferChars MEMBER lineBufferChars)
    // The dialect whose rules the statistics follow, for the warnings.
    Q_PROPERTY(QString dialectName MEMBER dialectName)
    // Lines the controller accepts that the statistics do not model (e.g. grblHAL canned cycles).
    Q_PROPERTY(qint64 unmodelledLines MEMBER unmodelledLines)

public:
    qint64 fileSize = 0;
    qint64 lines = 0;
    // Lines GRBL receives, $ lines included.
    qint64 commands = 0;
    qint64 systemCommands = 0;
    // Lines the backend refuses to stream (jobLineRefused()): too long
    // for the controller's line buffer, or holding a NUL byte. Start refuses the file.
    qint64 refusedLines = 0;
    // Lines the controller rejects with an error under the rules (on GRBL 1.1:
    // M6, canned cycles G81-G89, G41/G42, modal conflicts, repeated words).
    qint64 unsupportedLines = 0;
    // First few distinct unsupported G/M codes seen, for the job warning.
    QStringList unsupportedCommands;
    qint64 rapidMoves = 0; // G0
    qint64 linearMoves = 0; // G1
    qint64 arcMoves = 0; // G2, G3
    qint64 probeMoves = 0; // G38.2-G38.5
    qint64 dwells = 0; // G4
    qint64 toolChanges = 0; // M6
    // T numbers in the order first used.
    QList<int> tools;
    bool spindleClockwise = false; // M3
    bool spindleCounterClockwise = false; // M4
    double maxSpindleSpeed = 0; // Largest S
    bool mistCoolant = false; // M7
    bool floodCoolant = false; // M8
    // F words, in mm/min.
    bool hasFeed = false;
    double minFeed = 0;
    double maxFeed = 0;
    // Time of the feed moves (G1/G2/G3/G38.x, G93 lines, G4 dwells), seconds.
    double feedSeconds = 0;
    // Sum of |delta| per axis of the G0 moves, mm.
    QList<double> rapidDistance{ 0, 0, 0 };
    // The same per group of G0 moves: by the axes that move and the one that
    // moves furthest (index (mask - 1) * 3 + axis, mask bit 0 = X). A group's
    // time is its slowest axis's, which is exact for single-axis moves and
    // whenever the moving axes share a rate; otherwise a lower bound.
    static constexpr int RapidGroups = 21;
    std::array<Numeric::Position, RapidGroups> rapidGroups{ };
    bool usesMillimetres = false; // G21
    bool usesInches = false; // G20
    bool programEnd = false; // M2 or M30
    // X, Y, Z in mm.
    bool hasExtents = false;
    QList<double> minimum{ 0, 0, 0 };
    QList<double> maximum{ 0, 0, 0 };
    // Work XY (mm) that G0-G3 moves reach, arcs with their sweep. An axis counts from the first
    // time the file positions it. Zero-sized for a single point.
    QRectF area;
    bool hasArea = false; // Both X and Y are positioned.
    // A move in X or Y depends on where the tool stood before the file started.
    bool relativeStart = false;
    // It moves in X or Y after changing their work zero itself (G92, G92.1, G10, a second
    // system, G51): the area is not in one frame known before the job.
    bool movesWorkZero = false;
    // The system the file selects before it positions X or Y (54-59, 591-593); 0: the active one.
    int coordinateSystem = 0;
    // From the JobRules of the scan, for the warnings.
    int lineBufferChars = GrblLineBufferChars;
    QString dialectName = QStringLiteral("GRBL 1.1");
    qint64 unmodelledLines = 0;

    // More than the backend streams in one job (size or lines).
    bool exceedsJobLimits() const;
    // Time of the rapids at the given rates (mm/min per axis), summed over
    // rapidGroups; 0 unless the list holds three positive rates.
    Q_INVOKABLE double rapidSeconds(const QList<double> &ratesMmPerMinute) const;
    static qint64 maximumFileSize();
    static qint64 maximumCommands();
};

// The modal state after the lines added so far, as GRBL would hold it (job recovery
// design 2026-12-20 §5.4). Positions are work mm in coordinateSystem.
struct GCodeModalState
{
    int motion = 0; // 0, 1, 2, 3, 80, 382..385 (tenths for G38.x); -1 unmodelled
    int plane = 17;
    bool inches = false;
    bool relative = false;
    bool inverseTime = false;
    double feed = 0; // mm/min under G94; 0 none yet
    int coordinateSystem = 54; // 54..59, 591..593
    int spindle = 5; // 3, 4 or 5
    double spindleSpeed = 0; // The last S, kept across M5.
    bool mist = false;
    bool flood = false;
    int tool = -1; // The last T; -1 none.
    Numeric::Position position{ };
    // Whether position[axis] is anchored: see setUnanchoredStart().
    std::array<bool, 3> known{ true, true, true };
    // The file's own frame changes, relative to the frame the job started with:
    Numeric::Position g92Delta{ }; // Added to the start G92 (G92 on known axes).
    std::array<bool, 3> g92Absolute{ }; // G92.1 or G92 made the axis's G92 g92Delta itself.
    std::optional<double> tlo; // G43.1 Z / G49 seen: the TLO is this (mm).
    bool frameUnknown = false; // G10 on the active WCS, G92 on an unknown axis, G43, G51.
    bool programEnded = false; // M2 or M30 seen.
};

// The move of the last line passed to GCodeStatisticsBuilder::addLine().
struct GCodeMove
{
    enum Kind : uint8_t { None, Rapid, Linear, Arc, Probe, Other };
    Kind kind = None;
    Numeric::Position from{ };
    Numeric::Position to{ };
    Numeric::Position centre{ }; // Arcs: work mm.
    int plane = 17;
    bool clockwise = true;
    bool known = false; // from and to are anchored on every axis.
};

// Frame, tool or machine changes of the last line, which a resumed job would skip.
enum class GCodeSideEffect : quint16 {
    None = 0,
    OriginSet = 1, // G92, G92.1
    OffsetWrite = 2, // G10
    ToolLength = 4, // G43.1, G49; grblHAL G43
    StoredMove = 8, // G28, G30, G28.1, G30.1
    MachineMove = 16, // G53
    Probe = 32, // G38.x
    System = 64, // $ lines
    ToolChange = 128, // M6
    WcsChange = 256, // G54..G59.3 selecting another system
    Unmodelled = 512, // grblHAL canned cycles
    Scaling = 1024, // grblHAL G51
};
Q_DECLARE_FLAGS(GCodeSideEffects, GCodeSideEffect)
Q_DECLARE_OPERATORS_FOR_FLAGS(GCodeSideEffects)

struct GCodeWord
{
    char letter = 0; // 'A'-'Z'
    double value = 0;
};
using GCodeWords = QVarLengthArray<GCodeWord, 16>;
// GRBL's split of a line into words: protocol.c drops spaces, control characters and '/'
// and upper-cases letters; gcode.c wants a letter and a finite number for every word.
// False when GRBL would refuse the line for that (words then holds those before it).
bool splitGCodeWords(QByteArrayView line, GCodeWords &words);
// A G or M number times ten (G38.2 is 382), or -1 for one GRBL refuses: out of range, or
// with more than one decimal (gcode.c reads the mantissa in hundredths, whole tenths only).
int gcodeTenths(double value);

// Collects GCodeStatistics from raw lines, one at a time.
class GCodeStatisticsBuilder
{
public:
    // What the controller accepts; GRBL 1.1's rules by default. Call before addLine().
    void setJobRules(const QtGrbl::JobRules &rules);
    void addLine(const QByteArray &raw);
    // Bytes in the file; the line reader does not count them.
    void setFileSize(qint64 size) { m_statistics.fileSize = size; }
    // Rapid rates (mm/min per axis) for the G0 line times; 0 keeps them at 0.
    void setRapidRates(const Numeric::Position &mmPerMinute);
    // Start from the machine's modal state (work position, mm; feed mm/min or
    // inverse minutes under G93) so the first move is measured from it.
    void setStart(const MachineSnapshot &snapshot);
    // Time of the line last passed to addLine(): 0 for skipped, refused, $ or
    // non-motion lines. Reset at the start of every addLine().
    double lastLineSeconds() const { return m_lastLineSeconds; }
    const GCodeStatistics &statistics() const { return m_statistics; }
    // Job recovery (design 2026-12-20 §5.4).
    const GCodeModalState &modal() const { return m_modal; }
    // Reset at the start of every addLine().
    const GCodeMove &lastMove() const { return m_lastMove; }
    GCodeSideEffects lastSideEffects() const { return m_lastSideEffects; }
    // Starts from GRBL's reset defaults in coordinateSystem with every axis unknown, as a
    // resumed job must (setStart() marks all axes known).
    void setUnanchoredStart(int coordinateSystem);
    // Every axis is unknown until the file positions it; the modes stay.
    void setStartUnknown();

private:
    // Unmodelled: a motion mode the rules accept but the statistics do not follow
    // (grblHAL canned cycles); its moves count as unmodelledLines.
    enum class Motion { None, Rapid, Linear, Arc, Probe, Unmodelled };

    void addGCode(const QByteArray &line);
    void extend(int axis, double value);
    // The same for the area: X and Y only, each from the first value given.
    void extendArea(int axis, double value);

    GCodeStatistics m_statistics;
    Motion m_motion = Motion::Rapid; // GRBL starts in G0.
    int m_plane = 0; // 0 = G17 (XY), 1 = G18 (XZ), 2 = G19 (YZ).
    bool m_clockwise = true; // G2, or G3 when false.
    Numeric::Position m_rapidRates{ }; // mm/min per axis; 0 keeps rapids at 0 s.
    double m_lastLineSeconds = 0;
    QtGrbl::JobRules m_rules = grbl11JobRules();
    GCodeModalState m_modal;
    GCodeMove m_lastMove;
    GCodeSideEffects m_lastSideEffects;
    // X and Y ranges of the area; empty until the file positions the axis.
    std::array<std::optional<std::pair<double, double>>, 2> m_areaRanges;
    // The file has changed its X/Y work zero: later X/Y moves set movesWorkZero.
    bool m_workZeroChanged = false;
};

} // namespace QtGrbl
