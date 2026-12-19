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

#include "../testsupport.h"
#include "grblgcodecompensator.h"
#include "grblgcodestatistics.h"
#include "grblheightmapstore.h"
#include "grbljobfile.h"
#include "grbljobrules.h"
#include "grblparsers.h"
#include "qtgrblcommon.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

using namespace QtGrbl;

namespace {
// GRBL 1.1h modal groups as gModalGroup() in grblgcodestatistics.cpp assigns
// them today (G code x 10 -> group; gcode.c:145-240).
QHash<int, int> grblGGroups()
{
    QHash<int, int> groups;
    for (const int g : { 40, 100, 280, 281, 300, 301, 530, 920, 921 })
        groups.insert(g, 0);
    for (const int g : { 0, 10, 20, 30, 382, 383, 384, 385, 800 })
        groups.insert(g, 1);
    for (const int g : { 170, 180, 190 })
        groups.insert(g, 2);
    for (const int g : { 900, 910 })
        groups.insert(g, 3);
    groups.insert(911, 4);
    for (const int g : { 930, 940 })
        groups.insert(g, 5);
    for (const int g : { 200, 210 })
        groups.insert(g, 6);
    groups.insert(400, 7);
    for (const int g : { 431, 490 })
        groups.insert(g, 8);
    for (const int g : { 540, 550, 560, 570, 580, 590 })
        groups.insert(g, 12);
    groups.insert(610, 13);
    return groups;
}

// As mModalGroup() in grblgcodestatistics.cpp (gcode.c:245-290, M7 with ENABLE_M7).
QHash<int, int> grblMGroups()
{
    QHash<int, int> groups;
    for (const int m : { 0, 10, 20, 300 })
        groups.insert(m, 16);
    for (const int m : { 30, 40, 50 })
        groups.insert(m, 17);
    for (const int m : { 70, 80, 90 })
        groups.insert(m, 18);
    return groups;
}

QString sortedLetters(const QString &letters)
{
    QString result = letters;
    std::sort(result.begin(), result.end());
    return result;
}

MachineIdentity halIdentity(const QString &axes = QStringLiteral("XYZ"))
{
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grblhal");
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    identity.version = QStringLiteral("1.1f");
    identity.build = QStringLiteral("20250101");
    identity.axes = axes;
    return identity;
}

GCodeStatistics statisticsOf(const QByteArray &program, const JobRules &rules)
{
    GCodeStatisticsBuilder builder;
    builder.setJobRules(rules);
    for (const auto &line : grblLines(program))
        builder.addLine(line);
    return builder.statistics();
}

// A valid G-code line of exactly `length` effective characters: "G1X1." and zeros.
QByteArray lineOfLength(int length)
{
    QByteArray line = "G1X1.";
    line.append(QByteArray(length - line.size(), '0'));
    return line;
}

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    return file.open(QFile::WriteOnly | QFile::Truncate) && file.write(data) == data.size();
}

bool rewriteCoordinateSystem(const QString &path, int system)
{
    QFile file(path);
    if (!file.open(QFile::ReadOnly))
        return false;
    auto data = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    if (!data.contains("coordinateSystem"))
        return false;
    data.insert("coordinateSystem", system);
    return writeFile(path, QJsonDocument(data).toJson());
}
} // namespace

class TestJobRules : public QObject
{
    Q_OBJECT
private slots:
    void grblRulesMatchToday();
    void grblRulesRefuseLikeToday();
    void grblRulesReproduceStatistics();
    void grblRulesRefuseExtendedCodes();
    void grblHalRulesContent();
    void grblHalLineLimits();
    void grblHalAcceptsExtendedCodes();
    void grblHalCountsUnmodelledLines();
    void grblHalValueLetters();
    void grblHalAxisLetters();
    void statisticsReportRules();
    void jobFileRescansOnRules();
    void compensatorRefusesByRules();
    void compensatorAcceptsExtendedWcs();
    void heightMapExtendedWcs();
};

// grbl11JobRules() is today's whitelist: gModalGroup()/mModalGroup(), the
// letters valueAccepted() reads, GrblLineBufferChars and GrblMaxCommandLineSize.
void TestJobRules::grblRulesMatchToday()
{
    const auto rules = grbl11JobRules();
    QCOMPARE(rules.dialectName, QStringLiteral("GRBL 1.1"));
    QCOMPARE(rules.lineLimit, GrblLineBufferChars);
    QCOMPARE(rules.commandLimit, int(GrblMaxCommandLineSize));
    QCOMPARE(rules.gModalGroups, grblGGroups());
    QCOMPARE(rules.mModalGroups, grblMGroups());
    QVERIFY(rules.unmodelledCodes.isEmpty());
    QCOMPARE(sortedLetters(rules.valueLetters), QStringLiteral("FIJKLNPRSTXYZ"));
}

// jobLineRefused() under the GRBL rules decides as grblJobLineRefused().
void TestJobRules::grblRulesRefuseLikeToday()
{
    const auto rules = grbl11JobRules();
    const QByteArrayList lines{
        "G0X1",
        lineOfLength(GrblLineBufferChars),
        lineOfLength(GrblLineBufferChars + 1),
        "G1 X" + QByteArray(GrblLineBufferChars, '1'),
        "(" + QByteArray(500, 'x') + ")G0X1",
        "G1 " + QByteArray(60, ' ') + "X1" + QByteArray(70, ' ') + "Y1",
        QByteArray("G0X1\0", 5),
    };
    for (const auto &raw : lines) {
        const auto cleaned = grblLine(raw);
        QCOMPARE(GrblParsers::jobLineRefused(raw, cleaned, rules),
                 grblJobLineRefused(raw, cleaned));
    }
}

// The GRBL rules give the statistics of today (inputs copied from
// tests/jobfile statistics(), statisticsUnitsAndModes() and statisticsLimits()).
void TestJobRules::grblRulesReproduceStatistics()
{
    const auto rules = grbl11JobRules();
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
                                    "y20\n"
                                    "G4 P0.5\n"
                                    "T5 M6\n"
                                    "T2 M6\n"
                                    "M4 S8000\n"
                                    "M7\n"
                                    "G38.2 Z-50 F50\n"
                                    "G0 Z5\n"
                                    "M5 M9\n"
                                    "M30\n"
                                    "%\n",
                                    rules);
    QCOMPARE(stats.commands, 19LL);
    QCOMPARE(stats.systemCommands, 1LL);
    QCOMPARE(stats.refusedLines, 0LL);
    QCOMPARE(stats.unsupportedLines, 3LL);
    QCOMPARE(stats.unsupportedCommands, QStringList({ "M6" }));
    QCOMPARE(stats.unmodelledLines, 0LL);
    QCOMPARE(stats.tools, QList<int>({ 2, 5 }));
    QCOMPARE(stats.toolChanges, 3LL);
    QCOMPARE(stats.maxSpindleSpeed, 12000.0);
    QCOMPARE(stats.minFeed, 50.0);
    QCOMPARE(stats.maxFeed, 600.0);
    QCOMPARE(stats.rapidMoves, 2LL);
    QCOMPARE(stats.linearMoves, 2LL);
    QCOMPARE(stats.arcMoves, 2LL);
    QCOMPARE(stats.probeMoves, 1LL);
    QCOMPARE(stats.dwells, 1LL);
    QVERIFY(stats.programEnd);
    QCOMPARE(stats.minimum, QList<double>({ 0, 0, -1 }));
    QCOMPARE(stats.maximum, QList<double>({ 20, 20, 5 }));

    const auto modes = statisticsOf("G20 G0 X1 F10\n"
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
                                    "G0 X\n"
                                    "S-\n",
                                    rules);
    QCOMPARE(modes.rapidMoves, 4LL);
    QCOMPARE(modes.linearMoves, 3LL);
    QCOMPARE(modes.probeMoves, 1LL);
    QCOMPARE(modes.commands, 13LL);
    QCOMPARE(modes.minimum, QList<double>({ -3, -25.4, 0 }));
    QCOMPARE(modes.maximum, QList<double>({ 50.8, 0, 2 }));

    GCodeStatisticsBuilder builder;
    builder.setJobRules(rules);
    builder.addLine("G1 X" + QByteArray(GrblLineBufferChars, '1'));
    builder.addLine("(" + QByteArray(500, 'x') + ")G0X1");
    QCOMPARE(builder.statistics().refusedLines, 1LL);
}

// What grblHAL accepts stays unsupported under the GRBL rules (today's behaviour).
void TestJobRules::grblRulesRefuseExtendedCodes()
{
    const auto rules = grbl11JobRules();
    const QByteArrayList lines{ "G59.1", "G61.1",         "G64",    "G43 H1",
                                "M62 P1", "G98",          "G0 A10", "G1 X1 E1 F100",
                                "G81 X1 Y1 Z-1 R1 F100" };
    for (const auto &line : lines) {
        const auto stats = statisticsOf(line, rules);
        QVERIFY2(stats.unsupportedLines == 1, line.constData());
        QVERIFY2(stats.unmodelledLines == 0, line.constData());
    }
    QCOMPARE(statisticsOf(lineOfLength(100), rules).refusedLines, 1LL);
}

// Design §6 Job rules: grblHAL = GRBL's groups + G59.1-3 (12), G61.1/G64 (13),
// G43 (8), G98/G99 (10), G50/G51 (11), M56 (19), M62-M68; unmodelled G5, G5.1,
// G33, G73, G76, G81-G89; letters + E H Q; line limit = command limit = 126 (D12).
void TestJobRules::grblHalRulesContent()
{
    const auto rules = grblHalJobRules(halIdentity());
    QCOMPARE(rules.dialectName, QStringLiteral("grblHAL"));
    QCOMPARE(rules.lineLimit, 126);
    QCOMPARE(rules.commandLimit, 126);

    auto groups = grblGGroups();
    for (const int g : { 591, 592, 593 })
        groups.insert(g, 12);
    for (const int g : { 611, 640 })
        groups.insert(g, 13);
    groups.insert(430, 8);
    for (const int g : { 980, 990 })
        groups.insert(g, 10);
    for (const int g : { 500, 510 })
        groups.insert(g, 11);
    for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
        QVERIFY2(rules.gModalGroups.contains(it.key()), qPrintable(QString::number(it.key())));
        QCOMPARE(rules.gModalGroups.value(it.key()), it.value());
    }
    auto mGroups = grblMGroups();
    mGroups.insert(560, 19);
    for (auto it = mGroups.cbegin(); it != mGroups.cend(); ++it) {
        QVERIFY2(rules.mModalGroups.contains(it.key()), qPrintable(QString::number(it.key())));
        QCOMPARE(rules.mModalGroups.value(it.key()), it.value());
    }
    // M62-M68: accepted; the design does not pin their group number.
    for (int m = 620; m <= 680; m += 10)
        QVERIFY2(rules.mModalGroups.contains(m), qPrintable(QString::number(m)));
    const QSet<int> unmodelled{ 50,  51,  330, 730, 760, 810, 820,
                                830, 840, 850, 860, 870, 880, 890 };
    QCOMPARE(rules.unmodelledCodes, unmodelled);
    QCOMPARE(sortedLetters(rules.valueLetters), QStringLiteral("EFHIJKLNPQRSTXYZ"));
}

// D12: one limit of 126 for grblHAL; a 100-character line runs, 127 do not.
void TestJobRules::grblHalLineLimits()
{
    const auto rules = grblHalJobRules(halIdentity());
    const auto accepted = statisticsOf(lineOfLength(100), rules);
    QCOMPARE(accepted.refusedLines, 0LL);
    QCOMPARE(accepted.unsupportedLines, 0LL);
    QCOMPARE(accepted.linearMoves, 1LL);
    QCOMPARE(statisticsOf(lineOfLength(127), rules).refusedLines, 1LL);
    QVERIFY(!GrblParsers::jobLineRefused(lineOfLength(100), lineOfLength(100), rules));
    QVERIFY(GrblParsers::jobLineRefused(lineOfLength(127), lineOfLength(127), rules));
}

void TestJobRules::grblHalAcceptsExtendedCodes()
{
    const auto rules = grblHalJobRules(halIdentity());
    const QByteArrayList lines{ "G59.1",  "G59.2",  "G59.3", "G61.1", "G64",
                                "G43 H1", "M62 P1", "G98",   "G99", "T2 M6" };
    for (const auto &line : lines) {
        const auto stats = statisticsOf(line, rules);
        QVERIFY2(stats.unsupportedLines == 0, line.constData());
        QVERIFY2(stats.unsupportedCommands.isEmpty(), line.constData());
        QVERIFY2(stats.refusedLines == 0, line.constData());
    }
    // Groups still conflict: two systems on one line are one error.
    QCOMPARE(statisticsOf("G54 G59.1", rules).unsupportedLines, 1LL);
    // grblHAL changes tools: M6 is counted as a tool change, not as unsupported.
    QCOMPARE(statisticsOf("T2 M6", rules).toolChanges, 1LL);
}

// Canned cycles are accepted, counted as unmodelled, not as unsupported, and
// add nothing to the extents or moves.
void TestJobRules::grblHalCountsUnmodelledLines()
{
    const auto rules = grblHalJobRules(halIdentity());
    const auto stats = statisticsOf("G0 X0 Y0 Z5\n"
                                    "G81 X10 Y10 Z-1 R1 F100\n"
                                    "G83 X20 Y20 Z-2 R1 Q0.5 F100\n",
                                    rules);
    QCOMPARE(stats.commands, 3LL);
    QCOMPARE(stats.unmodelledLines, 2LL);
    QCOMPARE(stats.unsupportedLines, 0LL);
    QVERIFY(stats.unsupportedCommands.isEmpty());
    QCOMPARE(stats.rapidMoves, 1LL);
    QCOMPARE(stats.linearMoves, 0LL);
    QCOMPARE(stats.feedSeconds, 0.0);
    QCOMPARE(stats.minimum, QList<double>({ 0, 0, 5 }));
    QCOMPARE(stats.maximum, QList<double>({ 0, 0, 5 }));
}

void TestJobRules::grblHalValueLetters()
{
    const auto rules = grblHalJobRules(halIdentity());
    const QByteArrayList lines{ "G1 X1 E1 F100", "G43 H2", "G64 P0.01 Q0.01" };
    for (const auto &line : lines) {
        const auto stats = statisticsOf(line, rules);
        QVERIFY2(stats.unsupportedLines == 0, line.constData());
    }
    // Letters outside the rules stay refused.
    QCOMPARE(statisticsOf("G0 X1 U1", rules).unsupportedLines, 1LL);
}

// A words only when the identity has an A axis.
void TestJobRules::grblHalAxisLetters()
{
    const auto threeAxes = grblHalJobRules(halIdentity());
    QVERIFY(!threeAxes.valueLetters.contains(u'A'));
    QCOMPARE(statisticsOf("G0 A10", threeAxes).unsupportedLines, 1LL);

    const auto fourAxes = grblHalJobRules(halIdentity(QStringLiteral("XYZA")));
    QVERIFY(fourAxes.valueLetters.contains(u'A'));
    QVERIFY(!fourAxes.valueLetters.contains(u'B'));
    const auto stats = statisticsOf("G0 A10\nG1 X1 A20 F100", fourAxes);
    QCOMPARE(stats.unsupportedLines, 0LL);
    QCOMPARE(statisticsOf("G0 B10", fourAxes).unsupportedLines, 1LL);
}

// lineBufferChars and dialectName come from the rules of the scan.
void TestJobRules::statisticsReportRules()
{
    const auto grbl = statisticsOf("G0 X1", grbl11JobRules());
    QCOMPARE(grbl.lineBufferChars, 79);
    QCOMPARE(grbl.dialectName, QStringLiteral("GRBL 1.1"));

    const auto hal = statisticsOf("G0 X1", grblHalJobRules(halIdentity()));
    QCOMPARE(hal.lineBufferChars, 126);
    QCOMPARE(hal.dialectName, QStringLiteral("grblHAL"));

    JobRules custom;
    custom.dialectName = QStringLiteral("Custom");
    custom.lineLimit = 5;
    const auto small = statisticsOf("G0 X1\nG0 X1.2345", custom);
    QCOMPARE(small.lineBufferChars, 5);
    QCOMPARE(small.dialectName, QStringLiteral("Custom"));
    QCOMPARE(small.refusedLines, 1LL);
}

// Setting the rules scans the selected file again with them.
void TestJobRules::jobFileRescansOnRules()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("job.nc");
    QVERIFY(writeFile(path, "G0 X1\nG0 X1.2345\n"));
    GrblJobFile job;
    job.load(path);
    QTRY_VERIFY(job.ready());
    QCOMPARE(job.statistics().refusedLines, 0LL);
    QCOMPARE(job.statistics().lineBufferChars, 79);

    JobRules custom;
    custom.dialectName = QStringLiteral("Custom");
    custom.lineLimit = 5;
    QSignalSpy changed(&job, &GrblJobFile::statisticsChanged);
    job.setJobRules(custom);
    QCOMPARE(job.jobRules().dialectName, QStringLiteral("Custom"));
    QCOMPARE(job.jobRules().lineLimit, 5);
    QTRY_COMPARE(job.statistics().refusedLines, 1LL);
    QTRY_VERIFY(job.ready());
    QVERIFY(changed.count() > 0);
    QCOMPARE(job.statistics().lineBufferChars, 5);
    QCOMPARE(job.statistics().dialectName, QStringLiteral("Custom"));
    QCOMPARE(job.statistics().lines, 2LL);

    // Without a file the rules are kept for the next one.
    GrblJobFile empty;
    empty.setJobRules(custom);
    QVERIFY(!empty.ready());
    empty.load(path);
    QTRY_VERIFY(empty.ready());
    QCOMPARE(empty.statistics().refusedLines, 1LL);
}

// The compensator refuses its output lines by Options::rules.
void TestJobRules::compensatorRefusesByRules()
{
    const auto map = TestSupport::map();
    const auto state = TestSupport::snapshot();
    QVERIFY(state.ready());
    QByteArrayList output;
    QString error;
    GCodeCompensator::Options options;
    QVERIFY2(GCodeCompensator::transform("G1 X1 F100", map, state, options, output, error),
             qPrintable(error));
    QVERIFY(!output.isEmpty());

    // "G21 G90 G94", the first line it writes, keeps 9 characters (11 bytes).
    options.rules.lineLimit = 8;
    QVERIFY(!GCodeCompensator::transform("G1 X1 F100", map, state, options, output, error));
    QVERIFY(output.isEmpty());
    QVERIFY(!error.isEmpty());

    options.rules = JobRules();
    options.rules.commandLimit = 10;
    QVERIFY(!GCodeCompensator::transform("G1 X1 F100", map, state, options, output, error));
    QVERIFY(output.isEmpty());
}

// G59.1-G59.3 select a system like G54-G59: accepted when it is the active one.
void TestJobRules::compensatorAcceptsExtendedWcs()
{
    const auto map = TestSupport::map();
    auto state = TestSupport::snapshot();
    QVERIFY(state.ready());
    GCodeCompensator::Options options;
    options.rules = grblHalJobRules(halIdentity());
    QByteArrayList output;
    QString error;

    state.coordinateSystem = 591;
    QVERIFY2(GCodeCompensator::transform("G59.1\nG1 X1 F100", map, state, options, output,
                                         error),
             qPrintable(error));
    QVERIFY(!output.isEmpty());
    QVERIFY(!GCodeCompensator::transform("G59.2\nG1 X1 F100", map, state, options, output,
                                         error));
    QVERIFY(!GCodeCompensator::transform("G54\nG1 X1 F100", map, state, options, output, error));

    state.coordinateSystem = 593;
    QVERIFY2(GCodeCompensator::transform("G59.3 G1 X1 F100", map, state, options, output, error),
             qPrintable(error));

    state.coordinateSystem = 54;
    QVERIFY(!GCodeCompensator::transform("G59.1\nG1 X1 F100", map, state, options, output,
                                         error));
    QVERIFY2(GCodeCompensator::transform("G54\nG1 X1 F100", map, state, options, output, error),
             qPrintable(error));
}

// Height maps keep the WCS encoding 54-59 and 591-593 (design D15).
void TestJobRules::heightMapExtendedWcs()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    StoredHeightMap stored;
    stored.map = TestSupport::map();
    stored.context.offset = { 1, 2, 3 };
    stored.referenceZ = 0.5;
    QString error;

    for (const int system : { 54, 59, 591, 592, 593 }) {
        const auto path = dir.filePath(QStringLiteral("map%1.json").arg(system));
        stored.context.coordinateSystem = system;
        QVERIFY2(saveHeightMap(path, stored, &error), qPrintable(error));
        StoredHeightMap loaded;
        QVERIFY2(loadHeightMap(path, &loaded, &error),
                 qPrintable(QString::number(system) + QStringLiteral(": ") + error));
        QCOMPARE(loaded.context.coordinateSystem, system);
        QCOMPARE(loaded.referenceZ, 0.5);
    }

    for (const int system : { 53, 60, 590, 594 }) {
        const auto path = dir.filePath(QStringLiteral("bad%1.json").arg(system));
        stored.context.coordinateSystem = 54;
        QVERIFY2(saveHeightMap(path, stored, &error), qPrintable(error));
        QVERIFY(rewriteCoordinateSystem(path, system));
        StoredHeightMap loaded;
        loaded.referenceZ = -7;
        error.clear();
        QVERIFY2(!loadHeightMap(path, &loaded, &error), qPrintable(QString::number(system)));
        QVERIFY(!error.isEmpty());
        QCOMPARE(loaded.referenceZ, -7.0);
    }
}

QTEST_GUILESS_MAIN(TestJobRules)
#include "test_jobrules.moc"
