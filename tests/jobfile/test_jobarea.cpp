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

#include <QtTest>

#include <initializer_list>

using namespace QtGrbl;

namespace {

GCodeStatistics statisticsOf(std::initializer_list<QByteArrayView> lines)
{
    GCodeStatisticsBuilder builder;
    builder.setStartUnknown();
    for (const auto line : lines)
        builder.addLine(line.toByteArray());
    return builder.statistics();
}

bool same(const QRectF &a, const QRectF &b)
{
    const double tolerance = 1e-6;
    return qAbs(a.x() - b.x()) <= tolerance
        && qAbs(a.y() - b.y()) <= tolerance
        && qAbs(a.width() - b.width()) <= tolerance
        && qAbs(a.height() - b.height()) <= tolerance;
}

} // namespace

class JobAreaTest : public QObject
{
    Q_OBJECT
private slots:
    void fromPositionedAxes();
    void unitsAndReturn();
    void otherMoves();
    void positionLostMidFile();
    void relative();
    void arcFromUnknownStart();
    void workZeroMoved_data();
    void workZeroMoved();
    void coordinateSystem();
    void cannedCycles();
};

void JobAreaTest::fromPositionedAxes()
{
    const auto stats = statisticsOf({ "G0 Z5", "G0 X10 Y10", "G1 X30 Y20 F100" });
    QVERIFY(stats.hasArea);
    QVERIFY(same(stats.area, QRectF(10, 10, 20, 10)));
    QVERIFY(!stats.relativeStart);

    const auto otherStats = statisticsOf({ "G0 X10", "G0 X30", "G0 Y20" });
    QVERIFY(otherStats.hasArea);
    QVERIFY(same(otherStats.area, QRectF(10, 20, 20, 0)));
    QVERIFY(!otherStats.relativeStart);
}

void JobAreaTest::unitsAndReturn()
{
    const auto inchStats = statisticsOf({ "G20", "G0 X1 Y1", "G1 X2 Y3 F10" });
    QVERIFY(inchStats.hasArea);
    QVERIFY(same(inchStats.area, QRectF(25.4, 25.4, 25.4, 50.8)));

    const auto returnStats = statisticsOf({ "G0 X10 Y10", "G1 X30 Y20 F100", "G0 X0 Y0" });
    QVERIFY(returnStats.hasArea);
    QVERIFY(same(returnStats.area, QRectF(0, 0, 30, 20)));
}

void JobAreaTest::otherMoves()
{
    const auto machineStats = statisticsOf({ "G0 X10 Y10", "G53 G0 X100 Y100" });
    QVERIFY(machineStats.hasArea);
    QVERIFY(same(machineStats.area, QRectF(10, 10, 0, 0)));

    const auto probeStats = statisticsOf({ "G0 X10 Y10", "G38.2 X50 F100" });
    QVERIFY(probeStats.hasArea);
    QVERIFY(same(probeStats.area, QRectF(10, 10, 0, 0)));
}

void JobAreaTest::positionLostMidFile()
{
    // After a G53 move the work position is unknown again.
    const auto relativeStats =
            statisticsOf({ "G0 X10 Y10", "G53 G0 X0", "G91 G1 X5 F100" });
    QVERIFY(relativeStats.relativeStart);
    QVERIFY(same(relativeStats.area, QRectF(10, 10, 0, 0)));

    const auto absoluteStats = statisticsOf({ "G0 X10 Y10", "G53 G0 X0", "G90 G0 X20 Y10" });
    QVERIFY(!absoluteStats.relativeStart);
    QVERIFY(absoluteStats.hasArea);
    QVERIFY(same(absoluteStats.area, QRectF(10, 10, 10, 0)));
}

void JobAreaTest::relative()
{
    const auto relativeStats = statisticsOf({ "G91", "G0 X5 Y5" });
    QVERIFY(relativeStats.relativeStart);
    QVERIFY(!relativeStats.hasArea);

    const auto mixedStats = statisticsOf({ "G90 G0 X10 Y10", "G91 G1 X5 Y0 F100" });
    QVERIFY(mixedStats.hasArea);
    QVERIFY(same(mixedStats.area, QRectF(10, 10, 5, 0)));
    QVERIFY(!mixedStats.relativeStart);

    // A relative retract first: only X and Y matter.
    const auto retractStats = statisticsOf({ "G91 G0 Z5", "G90 G0 X10 Y10", "G1 X20 Y15 F100" });
    QVERIFY(retractStats.hasArea);
    QVERIFY(same(retractStats.area, QRectF(10, 10, 10, 5)));
    QVERIFY(!retractStats.relativeStart);

    const auto zStats = statisticsOf({ "G0 Z5", "G0 Z-1" });
    QVERIFY(!zStats.hasArea);
    QVERIFY(!zStats.relativeStart);

    const auto singleStats = statisticsOf({ "G0 X5" });
    QVERIFY(!singleStats.hasArea);
    QVERIFY(!singleStats.relativeStart);
}

void JobAreaTest::arcFromUnknownStart()
{
    const auto xyStats = statisticsOf({ "G0 X10", "G3 X0 Y10 I-10 J0 F100" });
    QVERIFY(xyStats.relativeStart);

    // Three quarters of a circle about an unknown centre: only its end points count.
    const auto longStats = statisticsOf({ "G0 X10", "G2 X0 Y10 I-10 J0 F100" });
    QVERIFY(longStats.relativeStart);
    QVERIFY(longStats.hasArea);
    QVERIFY(same(longStats.area, QRectF(0, 10, 10, 0)));

    const auto unknownZStats = statisticsOf({ "G0 X10 Y0", "G18 G3 X-10 Z0 I-10 K0 F100" });
    QVERIFY(unknownZStats.relativeStart);

    const auto knownStats = statisticsOf({ "G0 X10 Y0 Z0", "G18 G3 X-10 Z0 I-10 K0 F100" });
    QVERIFY(!knownStats.relativeStart);
    QVERIFY(knownStats.hasArea);
    QVERIFY(same(knownStats.area, QRectF(-10, 0, 20, 0)));
}

void JobAreaTest::workZeroMoved_data()
{
    QTest::addColumn<QByteArrayList>("lines");
    QTest::addColumn<bool>("moved");
    const auto row = [](const char *name, bool moved, const QByteArrayList &lines) {
        QTest::newRow(name) << lines << moved;
    };
    row("G92 first", true, { "G92 X0 Y0", "G0 X10 Y10", "G1 X50 Y50 F100" });
    row("G92 between moves", true, { "G0 X10 Y10", "G92 X0 Y0", "G1 X5 F100" });
    row("G92 of Y only", true, { "G0 X10 Y10", "G92 Y0", "G1 X5 F100" });
    row("G92.1", true, { "G92.1", "G0 X10 Y10" });
    row("G10 L20 on the active system", true, { "G0 X10 Y10", "G10 L20 P1 X0", "G0 X5 Y5" });
    row("G10 L2 P0", true, { "G10 L2 P0 X5 Y5", "G0 X5 Y5" });
    row("G10 on another system", true, { "G10 L2 P2 X5 Y5", "G55", "G0 X10 Y10" });
    row("a system between moves, none before", true, { "G0 X10 Y10", "G54", "G0 X20 Y20" });
    row("another system between moves", true, { "G54 G0 X10 Y10", "G55", "G0 X20 Y20" });
    row("an arc after G92", true, { "G0 X10 Y0", "G92 X10 Y0", "G2 X10 Y0 I-10 F100" });
    row("an arc in XZ without X", true,
        { "G0 X10 Y0 Z0", "G92 X10", "G18 G3 Z0 I-10 K0 F100" });

    row("G54 only", false, { "G54", "G0 X10 Y10" });
    row("G92 of Z only", false, { "G92 Z0", "G0 X10 Y10" });
    row("G10 of Z only", false, { "G10 L20 P1 Z0", "G0 X10 Y10" });
    row("two systems before the moves", true, { "G54", "G0 Z5", "G55 G0 X10 Y10" });
    row("another system first", false, { "G55", "G0 X10 Y10" });
    row("another system on the move's line", false, { "G55 G0 X10 Y10" });
    row("the same system for each part", false, { "G55 G0 X10 Y10", "G55", "G0 X20 Y20" });
    row("tool length", false, { "G43.1 Z5", "G0 X10 Y10", "G49" });
    row("nothing moves in X and Y after it", false,
        { "G0 X10 Y10", "G92 X0 Y0", "G0 Z5", "M2" });
}

void JobAreaTest::workZeroMoved()
{
    QFETCH(QByteArrayList, lines);
    QFETCH(bool, moved);
    GCodeStatisticsBuilder builder;
    builder.setStartUnknown();
    for (const auto &line : lines)
        builder.addLine(line);
    QCOMPARE(builder.statistics().movesWorkZero, moved);
    QVERIFY(builder.statistics().hasArea);
}

void JobAreaTest::coordinateSystem()
{
    QCOMPARE(statisticsOf({ "G0 X10 Y10" }).coordinateSystem, 0);
    QCOMPARE(statisticsOf({ "G54", "G0 X10 Y10" }).coordinateSystem, 54);
    // The first part's.
    QCOMPARE(statisticsOf({ "G55 G0 X10 Y10", "G56", "G0 X20" }).coordinateSystem, 55);
    // After moves in the active system: not where they are.
    QCOMPARE(statisticsOf({ "G0 X10 Y10", "G55" }).coordinateSystem, 0);
}

void JobAreaTest::cannedCycles()
{
    MachineIdentity identity;
    identity.dialectId = QStringLiteral("grblhal");
    identity.detectedDialectId = QStringLiteral("grblhal");
    identity.firmware = QStringLiteral("grblHAL");
    GCodeStatisticsBuilder builder;
    builder.setJobRules(grblHalJobRules(identity));
    builder.setStartUnknown();
    for (const auto *line : { "G0 X0 Y0 Z5", "G81 X10 Y10 Z-1 R1 F100", "X50 Y50", "G80", "G0 X0 Y0" })
        builder.addLine(line);
    // The holes are not in the area: the probe dialog suggests nothing for such a file.
    QCOMPARE(builder.statistics().unmodelledLines, 2);
    QVERIFY(same(builder.statistics().area, QRectF(0, 0, 0, 0)));
}

QTEST_GUILESS_MAIN(JobAreaTest)
#include "test_jobarea.moc"
