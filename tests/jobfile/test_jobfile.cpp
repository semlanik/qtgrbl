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
#include "grbljobfile.h"
#include "grblmachinesnapshot.h"
#include "grblnumeric.h"
#include "qtgrblcommon.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_UNIX
#include <cmath>
#include <cstdio>
#include <sys/stat.h>
#endif

using namespace QtGrbl;

namespace {
QByteArrayList readAll(const QByteArray &data, qsizetype limit = 1 << 20)
{
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    GCodeLineReader reader(&buffer, limit);
    QByteArrayList lines;
    QByteArray line;
    while (reader.next(line))
        lines.append(line);
    return lines;
}

GCodeStatistics statisticsOf(const QByteArray &program)
{
    GCodeStatisticsBuilder builder;
    for (const auto &line : readAll(program))
        builder.addLine(line);
    return builder.statistics();
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QFile::WriteOnly | QFile::Truncate) && file.write(data) == data.size();
}
} // namespace

class JobFileTest : public QObject
{
    Q_OBJECT
private slots:
    void readerSplitsLikeGrbl();
    void readerHandlesBlockBoundaries();
    void readerCutsLongLines();
    void readerStopsWhenCancelled();
    void statistics();
    void statisticsUnitsAndModes();
    void statisticsArcExtents();
    void statisticsLimits();
    void statisticsSkipsLinesGrblRefuses();
    void statisticsFollowsGrblWords();
    void statisticsFlagsUnsupportedGrblCommands();
    void estimateLinear();
    void estimateArc();
    void estimateFullCircle();
    void estimateHelix();
    void estimateInverseTime();
    void estimateDwell();
    void estimateInches();
    void estimateNoFeed();
    void estimateTinyFeed();
    void estimateRapids();
    void estimateSequentialRapids();
    void estimateHugeValuesStayFinite();
    void estimatePerLine();
    void estimateFromSnapshot();
    void estimateArcDirection();
    void estimateArcRadius();
    void estimateArcPlaneZX();
    void estimateProbeAndMachineMoves();
    void estimateRapidsOutsideFeedTime();
    void modelReadsLinesOnDemand();
    void modelCutsLongLines();
    void chunkReadBoundedOnHugeSingleLine();
    void modelRescansChangedFile();
    void modelReportsMissingFile();
    void modelClears();
    void modelRefusesNonRegularFiles();
    void modelWatchesExternalChanges();
    void hugeFileStaysOnDisk();
    void filterShowsMatchingLines();
    void filterRejectsInvalidPattern();
    void filterFollowsRescans();
    void filterErrorFollowsLoads();
    void filterCancelsPromptlyOnSlowPattern();
};

// '\r', '\n' and "\r\n" each end one line, as grblLines() splits text; a final
// line break opens no empty line.
void JobFileTest::readerSplitsLikeGrbl()
{
    const QByteArray text = "G0 X1\r\nG1 Y2\rG2\n\nM30\n";
    QCOMPARE(readAll(text), QByteArrayList({ "G0 X1", "G1 Y2", "G2", "", "M30" }));
    auto expected = grblLines(text);
    expected.removeLast();
    QCOMPARE(readAll(text), expected);
    QCOMPARE(readAll("M30"), QByteArrayList({ "M30" }));
    QCOMPARE(readAll("\r\n"), QByteArrayList({ "" }));
    QVERIFY(readAll({ }).isEmpty());
}

// A "\r\n" split between two read blocks still ends one line, and the next
// line starts after the '\n'.
void JobFileTest::readerHandlesBlockBoundaries()
{
    QByteArray text(64 * 1024 - 1, 'X');
    text += "\r\nG1\r\n";
    QBuffer buffer;
    buffer.setData(text);
    buffer.open(QIODevice::ReadOnly);
    GCodeLineReader reader(&buffer, 1 << 20);
    QByteArray line;
    QVERIFY(reader.next(line));
    QCOMPARE(line.size(), 64 * 1024 - 1);
    QVERIFY(reader.next(line));
    QCOMPARE(line, QByteArray("G1"));
    QCOMPARE(reader.lineStart(), qint64(64 * 1024 + 1));
    QVERIFY(!reader.next(line));
    QCOMPARE(reader.position(), qint64(text.size()));
}

void JobFileTest::readerCutsLongLines()
{
    QBuffer buffer;
    buffer.setData("abcdefgh\nxy\n");
    buffer.open(QIODevice::ReadOnly);
    GCodeLineReader reader(&buffer, 4);
    QByteArray line;
    QVERIFY(reader.next(line));
    QCOMPARE(line, QByteArray("abcd"));
    QVERIFY(reader.truncated());
    QVERIFY(reader.next(line));
    QCOMPARE(line, QByteArray("xy"));
    QVERIFY(!reader.truncated());
    QCOMPARE(reader.lineStart(), qint64(9));
}

void JobFileTest::statistics()
{
    const auto stats = statisticsOf("%\n"
                                    "(Header comment)\n"
                                    "$H\n"
                                    "G21 G90 G17\n"
                                    "T2 M6 ; first tool\n"
                                    "M3 S12000\n"
                                    "M8\n"
                                    "G0 X0 Y0 Z5\n"
                                    "G1 Z-1 F100\n"
                                    "X10 F600\n"
                                    "G2 X20 Y10 I5 J5\n"
                                    "y20\n" // Still G2, lower case.
                                    "G4 P0.5\n"
                                    "T5 M6\n"
                                    "T2 M6\n"
                                    "M4 S8000\n"
                                    "M7\n"
                                    "G38.2 Z-50 F50\n"
                                    "G0 Z5\n"
                                    "M5 M9\n"
                                    "M30\n"
                                    "%\n");
    QCOMPARE(stats.lines, 22LL);
    QCOMPARE(stats.commands, 19LL); // Not the comment line or the two '%'.
    QCOMPARE(stats.systemCommands, 1LL);
    QCOMPARE(stats.refusedLines, 0LL);
    QCOMPARE(stats.unsupportedLines, 3LL); // The three M6 lines.
    QCOMPARE(stats.unsupportedCommands, QStringList({ "M6" }));
    QCOMPARE(stats.tools, QList<int>({ 2, 5 }));
    QCOMPARE(stats.toolChanges, 3LL);
    QVERIFY(stats.spindleClockwise);
    QVERIFY(stats.spindleCounterClockwise);
    QCOMPARE(stats.maxSpindleSpeed, 12000.0);
    QVERIFY(stats.floodCoolant);
    QVERIFY(stats.mistCoolant);
    QVERIFY(stats.hasFeed);
    QCOMPARE(stats.minFeed, 50.0);
    QCOMPARE(stats.maxFeed, 600.0);
    QCOMPARE(stats.rapidMoves, 2LL);
    QCOMPARE(stats.linearMoves, 2LL);
    QCOMPARE(stats.arcMoves, 2LL);
    QCOMPARE(stats.probeMoves, 1LL);
    QCOMPARE(stats.dwells, 1LL);
    QVERIFY(stats.usesMillimetres);
    QVERIFY(!stats.usesInches);
    QVERIFY(stats.programEnd);
    QVERIFY(stats.hasExtents);
    QCOMPARE(stats.minimum, QList<double>({ 0, 0, -1 }));
    QCOMPARE(stats.maximum, QList<double>({ 20, 20, 5 }));
    QVERIFY(!stats.exceedsJobLimits());
}

// Inches and relative moves are followed into millimetre work coordinates;
// G53, G28 and probes are not end points, G92 renames the position, and F
// under G93 is no feed rate.
void JobFileTest::statisticsUnitsAndModes()
{
    const auto stats = statisticsOf("G20 G0 X1 F10\n"
                                    "G91 G1 X1 Y-1\n"
                                    "G90 G21 G1 Z2\n"
                                    "G53 G0 Z-100\n"
                                    "G28\n"
                                    "G92 X0\n"
                                    "G91 X-3\n"
                                    "G90 G93 G1 Z1 F2\n"
                                    "G94 G38.3 Z-200\n"
                                    "G10 L20 P1 X500\n"
                                    "G80 X900\n"
                                    "G0 X\n" // GRBL refuses a word without a number.
                                    "S-\n");
    QVERIFY(stats.usesInches);
    QVERIFY(stats.usesMillimetres);
    QCOMPARE(stats.minFeed, 254.0);
    QCOMPARE(stats.maxFeed, 254.0);
    // G0 X1, G53 G0, G28, and G91 X-3 in the G0 mode G53 G0 left.
    QCOMPARE(stats.rapidMoves, 4LL);
    QCOMPARE(stats.linearMoves, 3LL);
    QCOMPARE(stats.probeMoves, 1LL);
    QCOMPARE(stats.commands, 13LL);
    QCOMPARE(stats.minimum, QList<double>({ -3, -25.4, 0 }));
    QCOMPARE(stats.maximum, QList<double>({ 50.8, 0, 2 }));
}

void JobFileTest::statisticsLimits()
{
    GCodeStatisticsBuilder builder;
    builder.addLine("G1 X" + QByteArray(GrblLineBufferChars, '1'));
    builder.addLine("(" + QByteArray(500, 'x') + ")G0X1");
    QCOMPARE(builder.statistics().refusedLines, 1LL);
    for (qsizetype i = 2; i < GrblMaximumJobLines; ++i)
        builder.addLine("G0X1");
    QVERIFY(!builder.statistics().exceedsJobLimits());
    builder.addLine("G0X1");
    QVERIFY(builder.statistics().exceedsJobLimits());

    GCodeStatisticsBuilder large;
    large.setFileSize(GrblMaximumJobFileSize + 1);
    QVERIFY(large.statistics().exceedsJobLimits());
}

// Feed moves take their length over the modal F, in mm/min.
void JobFileTest::estimateLinear()
{
    QCOMPARE(statisticsOf("G21 G1 X60 F600\n").feedSeconds, 6.0);
}

// An arc takes its arc length: half a circle of radius 5 here.
void JobFileTest::estimateArc()
{
    const auto stats = statisticsOf("G17 G2 X10 Y0 I5 J0 F600\n");
    QVERIFY(qAbs(stats.feedSeconds - Numeric::Pi * 5 / 600 * 60) < 1e-6);
}

// IJK with the end at the start is a full turn, as mc_arc() reads it.
void JobFileTest::estimateFullCircle()
{
    const auto stats = statisticsOf("G17 G2 X0 Y0 I5 J0 F600\n");
    QVERIFY(qAbs(stats.feedSeconds - 2 * Numeric::Pi * 5 / 10) < 1e-6);
}

// A helix adds the linear axis to the arc length.
void JobFileTest::estimateHelix()
{
    const auto stats = statisticsOf("G17 G2 X10 Y0 Z3 I5 J0 F600\n");
    QVERIFY(qAbs(stats.feedSeconds - std::hypot(Numeric::Pi * 5, 3.0) / 10) < 1e-6);
}

// Under G93 a line takes 1/F minutes, whatever its length.
void JobFileTest::estimateInverseTime()
{
    QCOMPARE(statisticsOf("G93 G1 X10 F2\n").feedSeconds, 30.0);
    // GRBL zeroes the feed in G93 and does not bring the G94 one back
    // (gcode.c): a G94 move needs a new F (error:22), so it adds nothing.
    QCOMPARE(statisticsOf("G1 F600\nG93 G1 X10 F2\nG94 G1 X20\n").feedSeconds, 30.0);
}

void JobFileTest::estimateDwell()
{
    QCOMPARE(statisticsOf("G4 P2.5\n").feedSeconds, 2.5);
}

// G20 scales both the length and F: the time does not depend on units.
void JobFileTest::estimateInches()
{
    QCOMPARE(statisticsOf("G20 G1 X1 F10\n").feedSeconds, 6.0);
}

// A feed move before any F (GRBL error:22) adds no time.
void JobFileTest::estimateNoFeed()
{
    const auto stats = statisticsOf("G1 X10\n");
    QVERIFY(qIsFinite(stats.feedSeconds));
    QCOMPARE(stats.feedSeconds, 0.0);
}

void JobFileTest::estimateTinyFeed()
{
    const auto stats = statisticsOf("G1 X10 F0.0001\n");
    QVERIFY(qIsFinite(stats.feedSeconds));
    QVERIFY(stats.feedSeconds > 0);
}

// Rapids keep their distance per axis; their time needs $110-$112 and is
// set by the slowest axis.
void JobFileTest::estimateRapids()
{
    const auto stats = statisticsOf("G0 X10 Y-20\n");
    QCOMPARE(stats.rapidDistance, QList<double>({ 10, 20, 0 }));
    QCOMPARE(stats.feedSeconds, 0.0);
    QCOMPARE(stats.rapidSeconds({ 600, 600, 300 }), 2.0);
    QCOMPARE(stats.rapidSeconds({ 0, 600, 300 }), 0.0);
    QCOMPARE(stats.rapidSeconds({ 600, 600 }), 0.0);
}

// Rapids one after another add up: a Z retract is not hidden behind an XY
// transit, nor an X-leading move behind a Y-leading one.
void JobFileTest::estimateSequentialRapids()
{
    const auto axes = statisticsOf("G21 G90\nG0 X100\nG0 Y100\nG0 Z100\n");
    QCOMPARE(axes.rapidSeconds({ 600, 600, 600 }), 30.0);
    QCOMPARE(axes.rapidSeconds({ 600, 300, 600 }), 40.0);
    const auto diagonal = statisticsOf("G21 G90\nG0 X60 Y6\nG0 X66 Y66\n");
    QCOMPARE(diagonal.rapidSeconds({ 600, 600, 600 }), 12.0);
    // Per move, as the controller times each line.
    GCodeStatisticsBuilder builder;
    builder.setRapidRates(Numeric::Position{ 600, 300, 600 });
    double perLine = 0;
    for (const QByteArray line : { "G21 G90", "G0 X100", "G0 Y100", "G0 Z100" }) {
        builder.addLine(line);
        perLine += builder.lastLineSeconds();
    }
    QCOMPARE(perLine, axes.rapidSeconds({ 600, 300, 600 }));
}

// Sums of huge accepted values saturate rather than reach infinity.
void JobFileTest::estimateHugeValuesStayFinite()
{
    // G-code numbers have no exponent: 7 x 10^306, written out.
    const QByteArray huge = "7" + QByteArray(306, '0');
    QByteArray program;
    for (int i = 0; i < 100; ++i)
        program += "G4 P" + huge + "\nG0 X" + huge + "\nG0 X-" + huge + "\n";
    program += "G17 G2 X1 Y0 R1" + QByteArray(200, '0') + " F600\n";
    const auto stats = statisticsOf(program);
    QVERIFY(qIsFinite(stats.feedSeconds));
    QVERIFY(stats.feedSeconds > 0);
    QVERIFY(qIsFinite(stats.rapidDistance[0]));
    QVERIFY(qIsFinite(stats.rapidSeconds({ 1e-300, 1e-300, 1e-300 })));
}

// With the rates known, each line has its own time.
void JobFileTest::estimatePerLine()
{
    GCodeStatisticsBuilder builder;
    builder.setRapidRates(Numeric::Position{ 600, 600, 300 });
    builder.addLine("G0 X10 Y-20");
    QCOMPARE(builder.lastLineSeconds(), 2.0);
    builder.addLine("(comment)");
    QCOMPARE(builder.lastLineSeconds(), 0.0);
    builder.addLine("G1 X20 F600");
    QCOMPARE(builder.lastLineSeconds(), 1.0);
}

// Started from the machine's state, the first move is measured from where
// the tool is, at the modal feed.
void JobFileTest::estimateFromSnapshot()
{
    MachineSnapshot snapshot;
    snapshot.position = { 10, 0, 0 };
    snapshot.feed = 600;
    snapshot.motion = 1;
    GCodeStatisticsBuilder builder;
    builder.setStart(snapshot);
    builder.addLine("X20");
    QCOMPARE(builder.lastLineSeconds(), 1.0);
}

// G3 goes the other way round: from (-5,0) to (0,5) about the centre, a
// quarter turn clockwise and three quarters counter-clockwise.
void JobFileTest::estimateArcDirection()
{
    const auto clockwise = statisticsOf("G17 G2 X5 Y5 I5 J0 F600\n");
    QVERIFY(qAbs(clockwise.feedSeconds - 0.5 * Numeric::Pi * 5 / 10) < 1e-6);
    const auto counter = statisticsOf("G17 G3 X5 Y5 I5 J0 F600\n");
    QVERIFY(qAbs(counter.feedSeconds - 1.5 * Numeric::Pi * 5 / 10) < 1e-6);
}

// R as GRBL reads it: positive takes the short way, negative the long way;
// one that cannot reach the target, or ends where it starts, takes no time.
void JobFileTest::estimateArcRadius()
{
    const auto half = statisticsOf("G17 G2 X10 Y0 R5 F600\n");
    QVERIFY(qAbs(half.feedSeconds - Numeric::Pi * 5 / 10) < 1e-6);
    const auto shortWay = statisticsOf("G17 G2 X5 Y5 R5 F600\n");
    QVERIFY(qAbs(shortWay.feedSeconds - 0.5 * Numeric::Pi * 5 / 10) < 1e-6);
    const auto longWay = statisticsOf("G17 G2 X5 Y5 R-5 F600\n");
    QVERIFY(qAbs(longWay.feedSeconds - 1.5 * Numeric::Pi * 5 / 10) < 1e-6);
    QCOMPARE(statisticsOf("G17 G2 X20 Y0 R5 F600\n").feedSeconds, 0.0);
    QCOMPARE(statisticsOf("G17 G2 X0 Y0 R5 F600\n").feedSeconds, 0.0);
}

// G18 measures in GRBL's (Z, X) order, so from (Z0,X0) to (Z5,X5) about
// (Z0,X5), G2 is three quarters of a turn.
void JobFileTest::estimateArcPlaneZX()
{
    const auto stats = statisticsOf("G18 G2 X5 Z5 I5 K0 F600\n");
    QVERIFY(qAbs(stats.feedSeconds - 1.5 * Numeric::Pi * 5 / 10) < 1e-6);
}

// A probe is timed over the straight line to its target; a G53 move's
// length from the work position is unknown, so it takes no time.
void JobFileTest::estimateProbeAndMachineMoves()
{
    QCOMPARE(statisticsOf("G38.2 X3 Y4 F600\n").feedSeconds, 0.5);
    QCOMPARE(statisticsOf("G53 G1 X100 F600\n").feedSeconds, 0.0);
}

// Rapid time is per line only: feedSeconds never holds it, so the panel can
// add rapidSeconds() once the rates are known without counting them twice.
void JobFileTest::estimateRapidsOutsideFeedTime()
{
    GCodeStatisticsBuilder builder;
    builder.setRapidRates(Numeric::Position{ 600, 600, 600 });
    builder.addLine("G0 X10");
    QCOMPARE(builder.lastLineSeconds(), 1.0);
    QCOMPARE(builder.statistics().feedSeconds, 0.0);
}

// Only every IndexStride-th line's offset is kept; lines are read in chunks
// on demand, a bounded number cached, and no handle stays open.
void JobFileTest::modelReadsLinesOnDemand()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("job.nc");
    const int count = 10 * GrblJobFile::IndexStride + 7;
    QByteArray data;
    for (int i = 1; i <= count; ++i)
        data += "G1 X" + QByteArray::number(i) + (i % 2 ? "\r\n" : "\n");
    QVERIFY(writeFile(path, data));

    GrblJobFile job;
    QSignalSpy ready(&job, &GrblJobFile::statisticsChanged);
    job.load(path);
    QVERIFY(job.scanning());
    QTRY_VERIFY(!job.scanning());
    QVERIFY2(job.error().isEmpty(), qPrintable(job.error()));
    QVERIFY(job.ready());
    QCOMPARE(job.path(), path);
    QCOMPARE(job.rowCount(), count);
    QCOMPARE(job.indexSize(), qsizetype(11));
    QCOMPARE(job.statistics().linearMoves, qint64(count));
    QCOMPARE(job.statistics().fileSize, qint64(data.size()));
    QCOMPARE(job.cachedChunks(), 0);

    const auto text = [&job](int row) {
        return job.data(job.index(row), GrblJobFile::TextRole).toString();
    };
    QCOMPARE(text(0), QString("G1 X1"));
    QCOMPARE(job.data(job.index(0), GrblJobFile::LineNumberRole).toLongLong(), 1LL);
    QCOMPARE(text(GrblJobFile::IndexStride), QString("G1 X%1").arg(GrblJobFile::IndexStride + 1));
    QCOMPARE(text(count - 1), QString("G1 X%1").arg(count));
    QVERIFY(job.data(job.index(count), GrblJobFile::TextRole).isNull());
    for (int row = 0; row < count; row += GrblJobFile::IndexStride / 2)
        QCOMPARE(text(row), QString("G1 X%1").arg(row + 1));
    QCOMPARE(job.cachedChunks(), GrblJobFile::CachedChunks);
    job.releaseLines();
    QCOMPARE(job.cachedChunks(), 0);

#ifdef Q_OS_LINUX
    const auto target = QFileInfo(path).canonicalFilePath();
    for (const auto &fd : QDir("/proc/self/fd").entryInfoList(QDir::Files | QDir::System
                                                              | QDir::NoDotAndDotDot))
        QVERIFY2(fd.symLinkTarget() != target, qPrintable(fd.filePath()));
#endif
}

void JobFileTest::modelCutsLongLines()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("long.nc");
    QVERIFY(writeFile(path, "(" + QByteArray(100000, 'x') + ")\nM30\n"));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    QCOMPARE(job.rowCount(), 2);
    const auto first = job.data(job.index(0), GrblJobFile::TextRole).toString();
    QCOMPARE(first.size(), GrblJobFile::DisplayLineLimit + 1);
    QVERIFY(first.endsWith(u'…'));
    QCOMPARE(job.data(job.index(1), GrblJobFile::TextRole).toString(), QString("M30"));
    QCOMPARE(job.statistics().commands, 1LL); // The comment sends nothing.
}

// Rows of a file changed since its scan are not read by the stale index: the
// file is scanned again.
void JobFileTest::modelRescansChangedFile()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nG0 X2\n"));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    QCOMPARE(job.rowCount(), 2);
    QVERIFY(writeFile(path, "G1 X1\nG1 X2\nG1 X3\n"));
    QCOMPARE(job.data(job.index(1), GrblJobFile::TextRole).toString(), QString());
    QTRY_COMPARE(job.rowCount(), 3);
    QCOMPARE(job.data(job.index(2), GrblJobFile::TextRole).toString(), QString("G1 X3"));
}

void JobFileTest::modelReportsMissingFile()
{
    QTemporaryDir dir;
    GrblJobFile job;
    job.load(dir.filePath("missing.nc"));
    QTRY_VERIFY(!job.scanning());
    QVERIFY(!job.ready());
    QVERIFY(!job.error().isEmpty());
    QVERIFY2(!job.error().contains("Not a regular file"), qPrintable(job.error()));
    QCOMPARE(job.rowCount(), 0);
}

// A new selection replaces a scan still running; an empty one clears.
void JobFileTest::modelClears()
{
    QTemporaryDir dir;
    const auto first = dir.filePath("first.nc");
    const auto second = dir.filePath("second.nc");
    QVERIFY(writeFile(first, QByteArray("G0 X1\n").repeated(100000)));
    QVERIFY(writeFile(second, "M3\nM30\n"));
    GrblJobFile job;
    job.load(first);
    job.load(second);
    QTRY_VERIFY(job.ready());
    QCOMPARE(job.rowCount(), 2);
    QVERIFY(job.statistics().spindleClockwise);
    job.load({ });
    QVERIFY(!job.ready());
    QVERIFY(!job.scanning());
    QCOMPARE(job.rowCount(), 0);
    QCOMPARE(job.statistics().lines, 0LL);
    QVERIFY(job.path().isEmpty());
}

// A file larger than a job may be is scanned and browsed without being read
// into memory: the index takes 8 bytes per IndexStride lines.
void JobFileTest::hugeFileStaysOnDisk()
{
#ifndef Q_OS_LINUX
    QSKIP("Reads the resident set size from /proc");
#else
    const auto residentKiB = [] {
        QFile status("/proc/self/status");
        if (!status.open(QFile::ReadOnly))
            return qint64(-1);
        for (const auto &line : status.readAll().split('\n')) {
            if (line.startsWith("VmRSS:"))
                return line.mid(6).trimmed().split(' ').first().toLongLong();
        }
        return qint64(-1);
    };
    QTemporaryDir dir;
    const auto path = dir.filePath("huge.nc");
    {
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        const QByteArray block = QByteArray("G1 X12.345 Y67.890 Z-1.000 F1200 (cut)\n").repeated(4096);
        while (file.size() < 2 * GrblMaximumJobFileSize)
            QCOMPARE(file.write(block), block.size());
    }
    const qint64 fileSize = QFileInfo(path).size();
    const qint64 before = residentKiB();
    QVERIFY(before > 0);
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY_WITH_TIMEOUT(job.ready(), 60000);
    QVERIFY(job.statistics().exceedsJobLimits());
    const int rows = job.rowCount();
    QCOMPARE(job.indexSize(), (rows + GrblJobFile::IndexStride - 1) / GrblJobFile::IndexStride);
    for (int row = 0; row < rows; row += rows / 50)
        QVERIFY(job.data(job.index(row), GrblJobFile::TextRole).toString().startsWith("G1 X12.345"));
    // A pattern every line matches keeps the first MaximumFilterMatches.
    job.setFilter("X12");
    QTRY_VERIFY_WITH_TIMEOUT(job.filterActive(), 60000);
    QVERIFY(job.filterTruncated());
    QCOMPARE(job.rowCount(), GrblJobFile::MaximumFilterMatches);
    QCOMPARE(job.data(job.index(rows / 100), GrblJobFile::LineNumberRole).toLongLong(),
             qint64(rows / 100 + 1));
    job.setFilter({ });
    QCOMPARE(job.rowCount(), rows);
    const qint64 grown = residentKiB() - before;
    qDebug() << "file" << fileSize / 1024 << "KiB, rows" << rows << ", resident set grew by"
             << grown << "KiB";
    // Page cache is not resident set: a file read into memory would add its size.
    // AddressSanitizer keeps freed blocks in quarantine and maps shadow memory:
    // the resident set says nothing about the program then.
#if defined(__SANITIZE_ADDRESS__)
    QSKIP("The resident set includes AddressSanitizer's quarantine");
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer)
    QSKIP("The resident set includes AddressSanitizer's quarantine");
#  endif
#endif
    QVERIFY2(grown * 1024 < fileSize / 8, qPrintable(QString::number(grown)));
#endif
}

// Matching lines replace the rows once the pass ends, keeping their line
// numbers; an empty filter shows every line again at once.
void JobFileTest::filterShowsMatchingLines()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QByteArray data;
    for (int i = 1; i <= 1000; ++i)
        data += i % 10 == 0 ? "M3 S" + QByteArray::number(i) + "\n" : "G1 X" + QByteArray::number(i) + "\n";
    QVERIFY(writeFile(path, data));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());

    job.setFilter("^m3"); // Case is ignored.
    QCOMPARE(job.filter(), QString("^m3"));
    QVERIFY(job.filtering());
    QCOMPARE(job.rowCount(), 1000); // Unchanged until the pass ends.
    QTRY_VERIFY(job.filterActive());
    QVERIFY(!job.filtering());
    QVERIFY(!job.filterTruncated());
    QCOMPARE(job.rowCount(), 100);
    QCOMPARE(job.data(job.index(0), GrblJobFile::LineNumberRole).toLongLong(), 10LL);
    QCOMPARE(job.data(job.index(0), GrblJobFile::TextRole).toString(), QString("M3 S10"));
    QCOMPARE(job.data(job.index(99), GrblJobFile::LineNumberRole).toLongLong(), 1000LL);
    QVERIFY(job.data(job.index(100), GrblJobFile::TextRole).isNull());

    job.setFilter("no such line");
    QTRY_VERIFY(!job.filtering());
    QVERIFY(job.filterActive());
    QCOMPARE(job.rowCount(), 0);

    job.setFilter({ });
    QVERIFY(!job.filterActive());
    QCOMPARE(job.rowCount(), 1000);

    // Closing the viewer drops it.
    job.setFilter("M3");
    QTRY_VERIFY(job.filterActive());
    job.releaseLines();
    QVERIFY(job.filter().isEmpty());
    QVERIFY(!job.filterActive());
    QCOMPARE(job.rowCount(), 1000);
}

void JobFileTest::filterRejectsInvalidPattern()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nM30\n"));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    job.setFilter("M30");
    QTRY_VERIFY(job.filterActive());
    QCOMPARE(job.rowCount(), 1);
    job.setFilter("(G0");
    QVERIFY(!job.filterError().isEmpty());
    QVERIFY(!job.filtering());
    QCOMPARE(job.rowCount(), 1); // The last result stays shown.
    job.setFilter("G0");
    QVERIFY(job.filterError().isEmpty());
    QTRY_COMPARE(job.data(job.index(0), GrblJobFile::TextRole).toString(), QString("G0 X1"));
}

// A filter set while the file is scanned, or kept over a rescan, is applied
// to the lines the scan finds.
void JobFileTest::filterFollowsRescans()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nM8\nG0 X2\n"));
    GrblJobFile job;
    job.load(path);
    job.setFilter("^G0");
    QTRY_VERIFY(job.filterActive());
    QCOMPARE(job.rowCount(), 2);
    QVERIFY(writeFile(path, "G0 X1\nG0 X2\nG0 X3\nM9\n"));
    job.data(job.index(0), GrblJobFile::TextRole); // Finds the file changed.
    QTRY_COMPARE(job.rowCount(), 3);
    QVERIFY(job.filterActive());
    QCOMPARE(job.data(job.index(2), GrblJobFile::LineNumberRole).toLongLong(), 3LL);
}

void JobFileTest::readerStopsWhenCancelled()
{
    // A line that never ends: the reader stops at the next block once cancelled.
    QBuffer buffer;
    buffer.setData(QByteArray(1024 * 1024, 'G'));
    buffer.open(QIODevice::ReadOnly);
    std::atomic_bool cancel(true);
    GCodeLineReader reader(&buffer, 1024, &cancel);
    QByteArray line;
    QVERIFY(!reader.next(line));
    QVERIFY(reader.cancelled());
    QVERIFY(buffer.pos() == 0);
}

void JobFileTest::statisticsSkipsLinesGrblRefuses()
{
    // Each is a whole block GRBL answers with an error (gcode.c): it counts as
    // a command, and nothing of it counts else.
    const QByteArrayList refused = {
        "T3000000000",            // Over MAX_TOOL_NUMBER (and int).
        "T256",
        "T-0.5",                  // Negative value.
        "G1 X1 F-100",
        "M3 S-1",
        "G0.04 X5",               // Gxx.x GRBL does not take.
        "G99999999999999999999 X5",
        "G1 X1e400",              // No exponents: E is no GRBL word.
        "G1 X" + QByteArray(400, '9'), // Not finite.
    };
    for (const auto &line : refused) {
        const auto stats = statisticsOf(line + "\n");
        QVERIFY2(stats.commands == 1, line.constData());
        QVERIFY2(stats.rapidMoves == 0 && stats.linearMoves == 0, line.constData());
        QVERIFY2(stats.tools.isEmpty(), line.constData());
        QVERIFY2(!stats.hasFeed && !stats.hasExtents, line.constData());
        QVERIFY2(!stats.spindleClockwise, line.constData());
    }
    // Finite in inches, but not in millimetres under G20.
    const auto inches = statisticsOf("G20 G0 X" + QByteArray(308, '9') + "\n");
    QCOMPARE(inches.rapidMoves, 0LL);
    QVERIFY(!inches.hasExtents);
    // GRBL keeps a tool number's integer part.
    QCOMPARE(statisticsOf("T2.5\n").tools, QList<int>({ 2 }));
    QCOMPARE(statisticsOf("T255\n").tools, QList<int>({ 255 }));
}

void JobFileTest::statisticsFollowsGrblWords()
{
    // G43.1: Z is the tool length offset, not a target.
    auto stats = statisticsOf("G43.1 Z12\nG0 X1\n");
    QCOMPARE(stats.rapidMoves, 1LL);
    QCOMPARE(stats.minimum.at(2), 0.0);
    QCOMPARE(stats.maximum.at(2), 0.0);
    // GRBL refuses an arc without an axis word in its plane (error:26).
    QCOMPARE(statisticsOf("G2 I10 J0\n").arcMoves, 0LL);
    QCOMPARE(statisticsOf("G2 X0 Y0 I10 J0\n").arcMoves, 1LL);
    // A NUL byte: GrblController refuses the file, so the line is refused.
    stats = statisticsOf(QByteArray("G0 X1\0\nG0 X2\n", 13));
    QCOMPARE(stats.refusedLines, 1LL);
    QCOMPARE(stats.commands, 2LL);
    // The shared checks agree with what the job streams.
    QVERIFY(grblJobLineSkipped(grblLine("(only a comment)")));
    QVERIFY(grblJobLineSkipped(grblLine("%")));
    QVERIFY(!grblJobLineSkipped(grblLine("G0 X1")));
    QVERIFY(grblJobLineRefused(QByteArray("G0\0", 3), grblLine("G0")));
    QVERIFY(grblJobLineRefused("", "G1" + QByteArray(GrblLineBufferChars, '1')));
    QVERIFY(!grblJobLineRefused("G0 X1", "G0X1"));
}

void JobFileTest::statisticsFlagsUnsupportedGrblCommands()
{
    // GRBL 1.1h answers error:20 / modal conflict / repeated word / no-in-plane-axis
    // for all of these: none may add moves or extents, and unsupportedLines counts them.
    const auto stats = statisticsOf("G17 G21 G90\n"
                                    "T1 M6\n"
                                    "G81 X10 Y10 Z-5 R2\n"
                                    "G41 D1 X20\n"
                                    "G43 H1 Z5\n"
                                    "G64 P0.1\n"
                                    "G59.1\n"
                                    "G90.1\n"
                                    "G1.5 X30\n"
                                    "G0 G1 X40\n"
                                    "G1 X1 X2\n"
                                    "G2 Z-1 I5\n");
    QCOMPARE(stats.toolChanges, 1LL);
    QCOMPARE(stats.tools, QList<int>({ 1 }));
    QCOMPARE(stats.rapidMoves, 0LL);
    QCOMPARE(stats.linearMoves, 0LL);
    QCOMPARE(stats.arcMoves, 0LL);
    QVERIFY(!stats.hasExtents);
    QCOMPARE(stats.unsupportedLines, 11LL);
    // First 5 distinct unsupported G/M codes, in order seen.
    QCOMPARE(stats.unsupportedCommands, QStringList({ "M6", "G81", "G41", "G43", "G64" }));

    // Supported GRBL 1.1h codes (including M7 and G18 XZ-plane arcs) produce 0 warnings.
    // M7 and M8 share modal group M8 in GRBL, so they belong on separate lines.
    const auto valid = statisticsOf("G18 G21 G90 G91.1 G40 G49 G61 G54\n"
                                    "M7\n"
                                    "M8\n"
                                    "G2 X5 Z-2 I2 K0\n"
                                    "G28.1\n"
                                    "G92.1\n"
                                    "M0\n"
                                    "M1\n"
                                    "M5 M9\n"
                                    "M30\n");
    QCOMPARE(valid.unsupportedLines, 0LL);
    QVERIFY(valid.unsupportedCommands.isEmpty());
    QCOMPARE(valid.arcMoves, 1LL);
    QVERIFY(valid.mistCoolant);

    // An explicit G2/G3/G38.x needs axis words (error:26); G0/G1 alone only
    // set the mode.
    for (const char *line : { "G2 I10 J0 F100\n", "G3 R5 F100\n", "G38.2 F100\n" }) {
        const auto refused = statisticsOf(line);
        QVERIFY2(refused.unsupportedLines == 1, line);
        QVERIFY2(refused.arcMoves == 0 && refused.probeMoves == 0, line);
    }
    QCOMPARE(statisticsOf("G0\nG1 F100\n").unsupportedLines, 0LL);
    // A refused block keeps the modes: its G91 and G20 do not apply.
    auto kept = statisticsOf("G1 X1 F100\nG91 G20 G2 Z1 I1\nG1 X1\n");
    QCOMPARE(kept.unsupportedLines, 1LL);
    QCOMPARE(kept.maximum.at(0), 1.0);
    QVERIFY(!kept.usesInches);
    // A modal arc refuses an off-plane axis word too, then the mode stays G2.
    kept = statisticsOf("G2 X1 Y0 I0.5 F100\nZ-1\nX0 Y0 I-0.5\n");
    QCOMPARE(kept.unsupportedLines, 1LL);
    QCOMPARE(kept.arcMoves, 2LL);
    // G28 with axis words under a modal arc is not an arc (gcode.c: axis
    // command G28, not motion).
    kept = statisticsOf("G2 X1 Y0 I0.5 F100\nG28 Z5\n");
    QCOMPARE(kept.unsupportedLines, 0LL);
    QCOMPARE(kept.rapidMoves, 1LL);
}

void JobFileTest::chunkReadBoundedOnHugeSingleLine()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("giant_line.nc");
    {
        QFile file(path);
        QVERIFY(file.open(QFile::WriteOnly));
        QCOMPARE(file.write("G0 X1\n"), 6);
        const QByteArray block(64 * 1024, 'x');
        for (int i = 0; i < 256; ++i) // 16 MiB without a line break.
            QCOMPARE(file.write(block), block.size());
        QCOMPARE(file.write("\nM30\n"), 5);
    }
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY_WITH_TIMEOUT(job.ready(), 10000);
    QCOMPARE(job.rowCount(), 3);
    // Row 2 starts past IndexByteStride, so it gets its own index entry.
    QVERIFY(job.indexSize() >= 2);
    QElapsedTimer timer;
    timer.start();
    QCOMPARE(job.data(job.index(0), GrblJobFile::TextRole).toString(), QString("G0 X1"));
    const auto giant = job.data(job.index(1), GrblJobFile::TextRole).toString();
    QCOMPARE(giant.size(), GrblJobFile::DisplayLineLimit + 1);
    QVERIFY(giant.endsWith(u'…'));
    QCOMPARE(job.data(job.index(2), GrblJobFile::TextRole).toString(), QString("M30"));
    QVERIFY2(timer.elapsed() < 500, qPrintable(QString::number(timer.elapsed())));
}

void JobFileTest::modelRefusesNonRegularFiles()
{
#ifdef Q_OS_UNIX
    // A device never ends; a FIFO blocks open() until a writer comes. Either
    // would hold the worker, and the destructor waits for it.
    QTemporaryDir dir;
    const auto fifo = dir.filePath("job.fifo");
    QCOMPARE(::mkfifo(QFile::encodeName(fifo).constData(), 0600), 0);
    QStringList paths = { fifo, dir.path() };
    if (QFileInfo::exists("/dev/zero"))
        paths.append("/dev/zero");
    for (const auto &path : paths) {
        QElapsedTimer timer;
        timer.start();
        {
            GrblJobFile job;
            job.load(path);
            QTRY_VERIFY2(!job.scanning(), qPrintable(path));
            QVERIFY2(!job.error().isEmpty(), qPrintable(path));
            QVERIFY(!job.ready());
        }
        QVERIFY2(timer.elapsed() < 5000, qPrintable(path));
    }
#else
    QSKIP("Devices and FIFOs are checked on Unix");
#endif
}

void JobFileTest::modelWatchesExternalChanges()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nG1 X2\n"));

    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    // Cache the whole file so the watcher (not a chunk cache miss) must detect edits.
    QCOMPARE(job.data(job.index(0), GrblJobFile::TextRole).toString(), QString("G0 X1"));
    QCOMPARE(job.cachedChunks(), 1);

    // Unrelated changes in the same directory must not trigger a rescan.
    QSignalSpy statsSpy(&job, &GrblJobFile::statisticsChanged);
    QVERIFY(writeFile(dir.filePath("other.nc"), "M30\n"));
    QTest::qWait(350);
    QCOMPARE(statsSpy.count(), 0);

    // In-place edit with the exact same byte length refreshes cached rows and statistics.
    QVERIFY(writeFile(path, "G0 X9\nG1 X8\n"));
    QTRY_COMPARE(job.data(job.index(0), GrblJobFile::TextRole).toString(), QString("G0 X9"));
    QCOMPARE(job.statistics().maximum.at(0), 9.0);

    // Atomic rename-over-target (common in editors and CAM exports) is followed too.
    const auto replacement = dir.filePath("job.nc.tmp");
    QVERIFY(writeFile(replacement, "M3\nG1 X5\nM30\n"));
#ifdef Q_OS_UNIX
    QCOMPARE(std::rename(QFile::encodeName(replacement).constData(),
                         QFile::encodeName(path).constData()),
             0);
#else
    QVERIFY(QFile::remove(path));
    QVERIFY(QFile::rename(replacement, path));
#endif
    QTRY_COMPARE(job.rowCount(), 3);
    QVERIFY(job.statistics().spindleClockwise);

    // Removing the file clears readiness and reports the missing-file error
    // while keeping the selected path.
    QVERIFY(QFile::remove(path));
    QTRY_VERIFY(!job.ready());
    QTRY_VERIFY(!job.scanning());
    QVERIFY(!job.error().isEmpty());
    QVERIFY2(!job.error().contains("Not a regular file"), qPrintable(job.error()));
    QCOMPARE(job.rowCount(), 0);
    QCOMPARE(job.path(), path);

    // Re-creating the file at the same path recovers automatically.
    QVERIFY(writeFile(path, "M8\nG0 Z3\n"));
    QTRY_VERIFY(job.ready());
    QVERIFY(job.error().isEmpty());
    QCOMPARE(job.rowCount(), 2);
    QVERIFY(job.statistics().floodCoolant);

    // Clearing the path stops watching it.
    job.load({ });
    QSignalSpy clearedSpy(&job, &GrblJobFile::errorChanged);
    QVERIFY(QFile::remove(path));
    QTest::qWait(350);
    QCOMPARE(clearedSpy.count(), 0);
    QVERIFY(job.error().isEmpty());
}

void JobFileTest::filterErrorFollowsLoads()
{
    QTemporaryDir dir;
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nM30\n"));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    job.setFilter("(G0");
    QVERIFY(!job.filterError().isEmpty());
    // No file, nothing to filter: no error.
    job.load({ });
    QVERIFY(job.filterError().isEmpty());
    // The pattern stays, so the next scan reports it again.
    job.load(path);
    QTRY_VERIFY(job.ready());
    QVERIFY(!job.filterError().isEmpty());
    // A read error from the filter clears once a filter succeeds.
    job.setFilter("M30");
    QTRY_VERIFY(job.filterActive());
    QVERIFY(job.filterError().isEmpty());
    QCOMPARE(job.rowCount(), 1);
}

void JobFileTest::filterCancelsPromptlyOnSlowPattern()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("slow_filter.nc");
    QVERIFY(writeFile(path, QByteArray("G1 X12.345 Y67.890 Z-1.000 F1200\n").repeated(8192)));

    QElapsedTimer timer;
    {
        GrblJobFile job;
        job.load(path);
        QTRY_VERIFY(job.ready());
        // Pathological backtracking pattern that hits PCRE2's match limit on every line.
        job.setFilter("^(\\S+ ?)+X$");
        QTest::qWait(50);
        timer.start();
    }
    // Per-line cancel bounds destructor wait to ~one match call rather than a 64 KiB block.
    QVERIFY2(timer.elapsed() < 1500, qPrintable(QString::number(timer.elapsed())));
}

void JobFileTest::statisticsArcExtents()
{
    auto within = [](const GCodeStatistics &s, int axis, double low, double high) {
        return std::abs(s.minimum[axis] - low) < 1e-6
            && std::abs(s.maximum[axis] - high) < 1e-6;
    };

    const auto ccw = statisticsOf("G0 X10 Y0\nG3 X0 Y10 I-10 J0 F100");
    QVERIFY(within(ccw, 0, 0, 10) && within(ccw, 1, 0, 10));

    const auto cw = statisticsOf("G0 X10 Y0\nG2 X0 Y10 I-10 J0 F100");
    QVERIFY(within(cw, 0, -10, 10) && within(cw, 1, -10, 10));

    const auto full = statisticsOf("G0 X10 Y0\nG3 X10 Y0 I-10 J0 F100");
    QVERIFY(within(full, 0, -10, 10) && within(full, 1, -10, 10));
    QVERIFY(full.hasArea);
    QVERIFY(std::abs(full.area.left() + 10) < 1e-6 && std::abs(full.area.top() + 10) < 1e-6);
    QVERIFY(std::abs(full.area.width() - 20) < 1e-6 && std::abs(full.area.height() - 20) < 1e-6);

    const auto radiusCcw = statisticsOf("G0 X10 Y0\nG3 X-10 Y0 R10 F100");
    QVERIFY(within(radiusCcw, 0, -10, 10) && within(radiusCcw, 1, 0, 10));

    const auto radiusCw = statisticsOf("G0 X10 Y0\nG2 X-10 Y0 R10 F100");
    QVERIFY(within(radiusCw, 0, -10, 10) && within(radiusCw, 1, -10, 0));

    const auto zx = statisticsOf("G0 X10 Y0\nG18\nG3 X-10 Z0 I-10 K0 F100");
    QVERIFY(within(zx, 0, -10, 10) && within(zx, 1, 0, 0));
    QVERIFY(within(zx, 2, -10, 0));
    QVERIFY(std::abs(zx.area.top()) < 1e-6 && std::abs(zx.area.height()) < 1e-6);
    QVERIFY(std::abs(zx.area.left() + 10) < 1e-6 && std::abs(zx.area.width() - 20) < 1e-6);

    const auto offset = statisticsOf("G3 X0 Y0 I5 J0 F100");
    QVERIFY(within(offset, 0, 0, 10) && within(offset, 1, -5, 5));
}

QTEST_GUILESS_MAIN(JobFileTest)
#include "test_jobfile.moc"
