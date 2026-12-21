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
#include <QLocale>
#include <QtTest>

#include <algorithm>

using namespace QtGrbl;
class TestCompensation : public QObject
{
    Q_OBJECT
private slots:
    void linearAndRelative();
    void rapidAndUnits();
    void repeatedSmallMovesAndLocale();
    void curvedSurfaceRefinement();
    void arcs_data();
    void arcs();
    void inverseTime();
    void arcSurfaceErrorAndRounding();
    void blendedArcGrazingGridLine();
    void tinyNearClosedArcNoDuplicateMove();
    void reject_data();
    void reject();
    void sourceLinesMapping();
    void sourceLinesNeutral();
    void sourceLinesClearedOnFailure();
    void startInsideMapTail();
    void startModesInherited();
    void startInheritsArcPlane();
    void startOutsideMapRefused();
    void startUnknownAxisRefused();
    void tailMatchesFullRun();
};
static QByteArrayList moves(const QByteArrayList &program)
{
    QByteArrayList result;
    for (const auto &line : program)
        if ((line.startsWith("G0 ") || line.startsWith("G1 ")) && line.contains('X'))
            result.append(line);
    return result;
}
// run()'s options, for calls that pass more than run() does.
static GCodeCompensator::Options defaultOptions()
{
    GCodeCompensator::Options options;
    options.referenceZ = 0;
    options.maximumSegmentLength = 0.5;
    options.chordTolerance = 0.002;
    return options;
}
static bool run(const QByteArray &program, QByteArrayList &output, QString &error,
                const HeightMap &map = TestSupport::map(),
                const MachineSnapshot &state = TestSupport::snapshot(), double maxLength = 0.5,
                double tolerance = 0.002)
{
    GCodeCompensator::Options options;
    options.referenceZ = 0;
    options.maximumSegmentLength = maxLength;
    options.chordTolerance = tolerance;
    return GCodeCompensator::transform(program, map, state, options, output, error);
}
void TestCompensation::linearAndRelative()
{
    QByteArrayList output;
    QString error;
    QVERIFY2(run("G21G90\nG1X4Y4Z-0.1F120\n", output, error), qPrintable(error));
    const auto path = moves(output);
    QVERIFY(path.size() > 10);
    for (const auto &line : path) {
        double x = TestSupport::word(line, 'X');
        double y = TestSupport::word(line, 'Y');
        double z = TestSupport::word(line, 'Z');
        QVERIFY(TestSupport::near(x, y, 1e-6));
        QVERIFY(TestSupport::near(z,
                                  5 - (5.1 - TestSupport::plane(0, 0)) * x / 4 + 0.1 * x + 0.2 * y,
                                  1.3e-6));
        QVERIFY(line.size() + 1 <= 126);
        QVERIFY(!line.contains("-0.000000"));
    }
    QVERIFY(TestSupport::near(TestSupport::word(path.last(), 'Z'), 1.1 + TestSupport::plane(0, 0),
                              1e-6));
    QVERIFY2(run("G91G1X1Z.1F100\nX1\nG90\nG1Y1Z0\n", output, error), qPrintable(error));
    auto last = moves(output).last();
    QCOMPARE(TestSupport::word(last, 'X'), 2.0);
    QCOMPARE(TestSupport::word(last, 'Y'), 1.0);
    QVERIFY(TestSupport::near(TestSupport::word(last, 'Z'), 0.4 + TestSupport::plane(0, 0), 1e-6));
    // At a nonzero starting correction, relative Z is applied only once.
    QVERIFY2(run("G91G1Z1F100", output, error, TestSupport::map(),
                 TestSupport::snapshot({ 2, 2, 5 })),
             qPrintable(error));
    QCOMPARE(TestSupport::word(moves(output).last(), 'Z'), 6.0);
}
void TestCompensation::rapidAndUnits()
{
    QByteArrayList output;
    QString error;
    QVERIFY2(run("G0X4Y4", output, error), qPrintable(error));
    auto last = moves(output).last();
    QVERIFY(last.startsWith("G0"));
    QCOMPARE(TestSupport::word(last, 'Z'), 6.2);
    const auto map = TestSupport::map({ 0, 0, 10, 10 }, { 3, 3 });
    QVERIFY2(run("G20G91G1X.1F10\nX.1\nG21X.46\n", output, error, map), qPrintable(error));
    last = moves(output).last();
    QVERIFY(TestSupport::near(TestSupport::word(last, 'X'), 5.54, 1e-6));
    QCOMPARE(TestSupport::word(last, 'F'), 254.0); // G21 without F preserves mm/min feed.
    QVERIFY(output.last().contains("G21 G91 G94"));
    const auto inches = TestSupport::snapshot({ 0, 0, 5 }, true, "G0 G54 G17 G20 G90 G94", 254);
    QVERIFY2(run("G1X.1", output, error, map, inches), qPrintable(error));
    QCOMPARE(TestSupport::word(moves(output).last(), 'X'), 2.54);
    QCOMPARE(TestSupport::word(moves(output).last(), 'F'), 254.0);
    QVERIFY(output.last().contains("F10.000000"));
}
void TestCompensation::repeatedSmallMovesAndLocale()
{
    const auto prior = QLocale();
    QLocale::setDefault(QLocale(QLocale::German));
    QByteArray program = "G91G1F100\n";
    for (int i = 0; i < 1000; ++i)
        program += "X.001\n";
    QByteArrayList output;
    QString error;
    const bool success = run(program, output, error);
    QLocale::setDefault(prior);
    QVERIFY2(success, qPrintable(error));
    const auto path = moves(output);
    QCOMPARE(path.size(), 1000);
    QCOMPARE(TestSupport::word(path.last(), 'X'), 1.0);
    QCOMPARE(TestSupport::word(path.last(), 'Z'), 5.1);
    for (const auto &line : output)
        QVERIFY(!line.contains(','));
}
void TestCompensation::curvedSurfaceRefinement()
{
    HeightMap saddle;
    QVERIFY(saddle.setRect({ 0, 0, 1, 1 }));
    QVERIFY(saddle.setSize({ 2, 2 }));
    saddle.setVertexHeight(0, 0, 0);
    saddle.setVertexHeight(1, 0, 0);
    saddle.setVertexHeight(0, 1, 0);
    saddle.setVertexHeight(1, 1, 1);
    QByteArrayList output;
    QString error;
    QVERIFY2(run("G1X1Y1Z5F100", output, error, saddle, TestSupport::snapshot(), 10),
             qPrintable(error));
    auto path = moves(output);
    QVERIFY(path.size() >= 16);
    double x0 = 0;
    double z0 = 5;
    for (const auto &line : path) {
        double x1 = TestSupport::word(line, 'X');
        double z1 = TestSupport::word(line, 'Z');
        const double midpoint = (x0 + x1) / 2;
        QVERIFY(std::abs((z0 + z1) / 2 - (5 + midpoint * midpoint)) <= 0.001001);
        x0 = x1;
        z0 = z1;
    }
    HeightMap ridge;
    ridge.setRect({ 0, 0, 2, 1 });
    ridge.setSize({ 3, 2 });
    for (int row = 0; row < 2; ++row)
        for (int col = 0; col < 3; ++col)
            ridge.setVertexHeight(col, row, col == 1 ? 1 : 0);
    QVERIFY2(run("G1X2F100", output, error, ridge, TestSupport::snapshot(), 10), qPrintable(error));
    path = moves(output);
    bool peak = false;
    for (const auto &line : path)
        if (TestSupport::word(line, 'X') == 1) {
            peak = true;
            QCOMPARE(TestSupport::word(line, 'Z'), 6.0);
        }
    QVERIFY(peak);
}
void TestCompensation::arcs_data()
{
    QTest::addColumn<QByteArray>("program");
    QTest::addColumn<int>("plane");
    QTest::addColumn<Numeric::Position>("start");
    QTest::addColumn<Numeric::Position>("end");
    QTest::newRow("xy-ccw-offset") << QByteArray("G3X3Y2I0J1F120") << 17
                                   << Numeric::Position{ 2, 1, 5 } << Numeric::Position{ 3, 2, 5 };
    QTest::newRow("xy-cw-offset") << QByteArray("G2X2Y1I-1J0F120") << 17
                                  << Numeric::Position{ 3, 2, 5 } << Numeric::Position{ 2, 1, 5 };
    QTest::newRow("xy-cw-radius") << QByteArray("G2X2Y1R1F120") << 17
                                  << Numeric::Position{ 3, 2, 5 } << Numeric::Position{ 2, 1, 5 };
    QTest::newRow("xy-major-radius")
        << QByteArray("G2X2Y1R-1F120") << 17 << Numeric::Position{ 3, 2, 5 }
        << Numeric::Position{ 2, 1, 5 };
    QTest::newRow("xy-full-circle") << QByteArray("G2X3Y2I-1J0F120") << 17
                                    << Numeric::Position{ 3, 2, 5 } << Numeric::Position{ 3, 2, 5 };
    QTest::newRow("xy-helical") << QByteArray("G3X3Y2Z6I0J1F120") << 17
                                << Numeric::Position{ 2, 1, 5 } << Numeric::Position{ 3, 2, 6 };
    QTest::newRow("zx") << QByteArray("G18G2Z6X3K1I0F120") << 18 << Numeric::Position{ 2, 2, 5 }
                        << Numeric::Position{ 3, 2, 6 };
    QTest::newRow("yz") << QByteArray("G19G3Y3Z6J0K1F120") << 19 << Numeric::Position{ 2, 2, 5 }
                        << Numeric::Position{ 2, 3, 6 };
}
void TestCompensation::arcs()
{
    QFETCH(QByteArray, program);
    QFETCH(int, plane);
    QFETCH(Numeric::Position, start);
    QFETCH(Numeric::Position, end);
    auto state = TestSupport::snapshot(start);
    QByteArrayList output;
    QString error;
    QVERIFY2(run(program, output, error, TestSupport::map({ 0, 0, 4, 4 }, { 3, 3 }, true), state),
             qPrintable(error));
    const auto path = moves(output);
    QVERIFY(path.size() > 5);
    auto last = path.last();
    for (int i = 0; i < 3; ++i)
        QVERIFY(TestSupport::near(TestSupport::word(last, "XYZ"[i]), end[i], 1e-6));
    for (const auto &line : path)
        QVERIFY(line.startsWith("G1 "));
    QVERIFY(!output.last().contains(" G2"));
    QVERIFY(!output.last().contains(" G3"));
    if (program.contains("R-1")) {
        double length = 0;
        auto previous = start;
        for (const auto &line : path) {
            Numeric::Position point{ TestSupport::word(line, 'X'), TestSupport::word(line, 'Y'),
                                     TestSupport::word(line, 'Z') };
            length += std::hypot(point[0] - previous[0], point[1] - previous[1]);
            previous = point;
        }
        QVERIFY(std::abs(length - 1.5 * 3.141592653589793) < 0.01);
    }
    Q_UNUSED(plane);
}
void TestCompensation::inverseTime()
{
    QByteArrayList output;
    QString error;
    QVERIFY2(run("G93G1X4Z1F2", output, error), qPrintable(error));
    double duration = 0;
    for (const auto &line : moves(output))
        duration += 1 / TestSupport::word(line, 'F');
    QVERIFY(TestSupport::near(duration, 0.5, 1e-7));
}
void TestCompensation::arcSurfaceErrorAndRounding()
{
    HeightMap map;
    map.setRect({ 0, 0, 4, 4 });
    map.setSize({ 5, 5 });
    for (int row = 0; row < 5; ++row)
        for (int col = 0; col < 5; ++col)
            map.setVertexHeight(col, row, 100 * col);
    QByteArrayList output;
    QString error;
    QVERIFY2(run("G3X3Y2I0J1F120", output, error, map, TestSupport::snapshot({ 2, 1, 205 }), 10),
             qPrintable(error));
    double x0 = 2;
    double y0 = 1;
    double z0 = 205;
    for (const auto &line : moves(output)) {
        double x1 = TestSupport::word(line, 'X');
        double y1 = TestSupport::word(line, 'Y');
        double z1 = TestSupport::word(line, 'Z');
        QVERIFY(TestSupport::near(std::hypot(x1 - 2, y1 - 2), 1, 0.000002));
        const double a0 = std::atan2(y0 - 2, x0 - 2);
        const double a1 = std::atan2(y1 - 2, x1 - 2);
        const double trueX = 2 + std::cos((a0 + a1) / 2);
        QVERIFY(std::abs((z0 + z1) / 2 - (5 + 100 * trueX)) < 0.002);
        x0 = x1;
        y0 = y1;
        z0 = z1;
    }
    QCOMPARE(Numeric::format(-0.0000005), QByteArray("0.000000"));
    QCOMPARE(Numeric::format(-0.00000049), QByteArray("0.000000"));
    QVERIFY(Numeric::format(std::numeric_limits<double>::quiet_NaN()).isEmpty());
}
void TestCompensation::blendedArcGrazingGridLine()
{
    // Blended IJK arc centered at (0, 50) with radius 49.999 -> 50.002 over
    // [-0.05, +0.05] rad. It crosses the grid column at x = 50 twice around
    // angle = 0 (peaking at x = 50.0005), while both outer-circle intersections
    // still have x < 50.
    GCodeCompensator::Options options;
    options.referenceZ = 0;
    options.maximumSegmentLength = 100;
    options.chordTolerance = 0.02;
    QByteArrayList output;
    QString error;
    const double boundary = 50.0;
    HeightMap ridge;
    ridge.setRect({ 0, 0, 100, 100 });
    ridge.setSize({ 3, 2 });
    // Flat left cell (x <= 50), steep slope on the right cell (x > 50).
    for (int row = 0; row < 2; ++row) {
        ridge.setVertexHeight(0, row, 0);
        ridge.setVertexHeight(1, row, 0);
        ridge.setVertexHeight(2, row, 2000);
    }
    const auto start = Numeric::Position{ 49.936514, 47.501092, 5 };
    QVERIFY2(GCodeCompensator::transform(
                 "G21G90\nG3X49.939511Y52.499058I-49.936514J2.498908F100\n", ridge,
                 TestSupport::snapshot(start), options, output, error),
             qPrintable(error));
    double x = start[0];
    int crossings = 0;
    bool sampledRightCell = false;
    for (const auto &line : moves(output)) {
        const double next = TestSupport::word(line, 'X');
        const double z = TestSupport::word(line, 'Z');
        if ((x < boundary - 1e-6 && next > boundary + 1e-6)
            || (x > boundary + 1e-6 && next < boundary - 1e-6)) {
            QFAIL(qPrintable(QString("segment %1 -> %2 spans x = %3 | %4")
                                 .arg(x, 0, 'f', 6)
                                 .arg(next, 0, 'f', 6)
                                 .arg(boundary)
                                 .arg(output.join(" | "))));
        }
        if (std::abs(next - boundary) <= 1e-6)
            ++crossings;
        if (next > boundary + 1e-4 && z > 5.01)
            sampledRightCell = true;
        x = next;
    }
    QCOMPARE(crossings, 2);
    QVERIFY2(sampledRightCell, qPrintable(output.join(" | ")));
}
void TestCompensation::tinyNearClosedArcNoDuplicateMove()
{
    // Start (0.0000504, 0, 0) and end (0.0000496, 0, 0) both round to
    // (0.000050, 0.000000, 0.000000). The midpoint (-0.0000500, 0, 0) is > 1e-4
    // from start but < 1e-4 from end, so popping it leaves distinct empty: the
    // compensator must not then emit a zero-length move identical to start.
    QByteArrayList output;
    QString error;
    const auto start = Numeric::Position{ 0.0000504, 0, 0 };
    QVERIFY2(run("G3X0.0000496Y0I-0.0000504J0F10", output, error,
                 TestSupport::map({ -1, -1, 2, 2 }, { 3, 3 }, true), TestSupport::snapshot(start)),
             qPrintable(error));
    QByteArray previous = "X0.000050 Y0.000000 Z0.000000";
    for (const auto &line : moves(output)) {
        const int xPos = line.indexOf("X");
        const int fPos = line.indexOf(" F");
        const QByteArray coords = line.mid(xPos, fPos - xPos);
        QVERIFY2(coords != previous, qPrintable(output.join(" | ")));
        previous = coords;
    }
}
void TestCompensation::reject_data()
{
    QTest::addColumn<QByteArray>("program");
    for (const auto &program : QByteArrayList{ "G1X5F100",
                                               "G1XnanF100",
                                               "G1X1e3F100",
                                               "G1X1..2F100",
                                               "G1G2X1F100",
                                               "G92Z0",
                                               "G53G0Z0",
                                               "G10L20P1Z0",
                                               "G55",
                                               "G38.2Z-1F100",
                                               "M6",
                                               "G1X1F0",
                                               "G93G1X1",
                                               "G4P-1",
                                               "G1X1X2F100",
                                               "G1X1F100 (oops",
                                               "G1X1e309F100",
                                               "G2X2Y2R.1F100",
                                               "G2X1Y1I0J0F100",
                                               "G2X1Y1I1J1K1F100",
                                               "G1X1F100\nG92Z0",
                                               "G1X1F100\nM2\nX2",
                                               "G2F100",
                                               "G2I1F100" })
        QTest::newRow(program.constData()) << program;
}
void TestCompensation::reject()
{
    QFETCH(QByteArray, program);
    QByteArrayList output{ "previous" };
    QString error;
    QVERIFY(!run(program, output, error));
    QVERIFY(output.isEmpty());
    QVERIFY(!error.isEmpty());
}
void TestCompensation::sourceLinesMapping()
{
    const QByteArray program = "G21 G90\n(comment)\n\nG1 X4 Y0 F100\nG1 X4 Y4\n";
    const auto options = defaultOptions();
    QByteArrayList output;
    QList<int> sourceLines;
    QString error;
    QVERIFY2(GCodeCompensator::transform(program, TestSupport::map(), TestSupport::snapshot(),
                                         options, output, error, &sourceLines),
             qPrintable(error));
    QCOMPARE(sourceLines.size(), output.size());
    int splitSegments = 0;
    for (int i = 0; i < output.size(); ++i) {
        const int source = sourceLines.at(i);
        QVERIFY(source == 0 || (source >= 1 && source <= 5));
        if (i == 0)
            QCOMPARE(source, 0);
        if (output.at(i).startsWith("G0 ") || output.at(i).startsWith("G1 ")) {
            if (!output.at(i).contains('X'))
                continue;
            const double x = TestSupport::word(output.at(i), 'X');
            const double y = TestSupport::word(output.at(i), 'Y');
            if (x >= 0 && x <= 4 && y == 0) {
                QCOMPARE(source, 4);
                ++splitSegments;
            } else if (x == 4 && y > 0) {
                QCOMPARE(source, 5);
            }
        }
    }
    QVERIFY(splitSegments >= 2);
}
void TestCompensation::sourceLinesNeutral()
{
    const QByteArray program = "G21 G90\n(comment)\n\nG1 X4 Y0 F100\nG1 X4 Y4\n";
    const auto options = defaultOptions();
    QByteArrayList withSources;
    QByteArrayList withoutSources;
    QList<int> sourceLines;
    QString error;
    QVERIFY2(GCodeCompensator::transform(program, TestSupport::map(), TestSupport::snapshot(),
                                         options, withSources, error, &sourceLines),
             qPrintable(error));
    QVERIFY2(GCodeCompensator::transform(program, TestSupport::map(), TestSupport::snapshot(),
                                         options, withoutSources, error),
             qPrintable(error));
    QCOMPARE(withSources, withoutSources);
}
void TestCompensation::sourceLinesClearedOnFailure()
{
    const auto options = defaultOptions();
    QByteArrayList output;
    QList<int> sourceLines{ 7, 8 };
    QString error;
    QVERIFY(!GCodeCompensator::transform("G1X5F100", TestSupport::map(),
                                         TestSupport::snapshot(), options, output, error,
                                         &sourceLines));
    QVERIFY(sourceLines.isEmpty());
}
void TestCompensation::startInsideMapTail()
{
    const auto state = TestSupport::snapshot({ { 10, 10, 5 } });
    GCodeModalState start;
    start.position = { 1, 1, 2 };
    start.known = { true, true, true };
    start.feed = 100;
    start.motion = 1;
    auto options = defaultOptions();
    options.start = start;
    QByteArrayList output;
    QString error;
    QVERIFY2(GCodeCompensator::transform("G1 X3 Y1\n", TestSupport::map(), state, options, output,
                                         error),
             qPrintable(error));
    const auto path = moves(output);
    QVERIFY(!path.isEmpty());
    const auto last = path.last();
    QCOMPARE(TestSupport::word(last, 'X'), 3.0);
    QCOMPARE(TestSupport::word(last, 'Y'), 1.0);
    options.start.reset();
    output.clear();
    error.clear();
    QVERIFY(!GCodeCompensator::transform("G1 X3 Y1\n", TestSupport::map(), state, options, output,
                                         error));
}
void TestCompensation::startModesInherited()
{
    GCodeModalState start;
    start.position = { 1, 1, 2 };
    start.known = { true, true, true };
    start.feed = 254;
    start.motion = 1;
    start.inches = true;
    start.relative = true;
    auto options = defaultOptions();
    options.start = start;
    QByteArrayList output;
    QString error;
    QVERIFY2(GCodeCompensator::transform("G1 X0.04\n", TestSupport::map(),
                                         TestSupport::snapshot(), options, output, error),
             qPrintable(error));
    const auto path = moves(output);
    QVERIFY(!path.isEmpty());
    QVERIFY(TestSupport::near(TestSupport::word(path.last(), 'X'), 2.016, 1e-6));
}
void TestCompensation::startInheritsArcPlane()
{
    GCodeModalState start;
    start.position = { 1, 1, 2 };
    start.known = { true, true, true };
    start.feed = 100;
    start.motion = 2; // G2
    start.plane = 18; // XZ
    auto options = defaultOptions();
    options.start = start;
    QByteArrayList output;
    QString error;
    QVERIFY2(GCodeCompensator::transform("X2 Z2 I0.5 K0\n", TestSupport::map(),
                                         TestSupport::snapshot(), options, output, error),
             qPrintable(error));
    const auto path = moves(output);
    QVERIFY(!path.isEmpty());
    double minZ = TestSupport::word(path.first(), 'Z');
    double maxZ = minZ;
    const auto hasFeed = [](const QByteArray &line) { return line.contains("F100"); };
    const bool inheritedFeed = std::any_of(output.cbegin(), output.cend(), hasFeed);
    for (const auto &line : path) {
        QVERIFY(TestSupport::near(TestSupport::word(line, 'Y', 1), 1, 1e-6));
        const double z = TestSupport::word(line, 'Z');
        minZ = std::min(minZ, z);
        maxZ = std::max(maxZ, z);
    }
    QVERIFY(inheritedFeed);
    QVERIFY(maxZ - minZ > 0.35);
    QVERIFY(TestSupport::near(TestSupport::word(path.last(), 'X'), 2, 1e-6));
}
void TestCompensation::startOutsideMapRefused()
{
    GCodeModalState start;
    start.position = { 10, 10, 2 };
    start.known = { true, true, true };
    start.feed = 100;
    start.motion = 1;
    auto options = defaultOptions();
    options.start = start;
    QByteArrayList output{ "previous" };
    QString error;
    QVERIFY(!GCodeCompensator::transform("G1 X3 Y1\n", TestSupport::map(),
                                         TestSupport::snapshot(), options, output, error));
    QVERIFY(output.isEmpty());
    QVERIFY(!error.isEmpty());
}
void TestCompensation::startUnknownAxisRefused()
{
    GCodeModalState start;
    start.position = { 1, 1, 2 };
    start.known = { true, false, true };
    start.feed = 100;
    start.motion = 1;
    auto options = defaultOptions();
    options.start = start;
    QByteArrayList output{ "previous" };
    QString error;
    QVERIFY(!GCodeCompensator::transform("G1 X3 Y1\n", TestSupport::map(),
                                         TestSupport::snapshot(), options, output, error));
    QVERIFY(output.isEmpty());
    QVERIFY(!error.isEmpty());
}
void TestCompensation::tailMatchesFullRun()
{
    const QByteArray program = "G21 G90\nG0 X0 Y0 Z1\nG1 Z-0.1 F100\nG1 X4 Y0\nG1 X4 Y4\n";
    const QByteArray tail = "G1 X4 Y0\nG1 X4 Y4\n";
    auto options = defaultOptions();
    QByteArrayList full;
    QList<int> fullLines;
    QString error;
    QVERIFY2(GCodeCompensator::transform(program, TestSupport::map(), TestSupport::snapshot(),
                                         options, full, error, &fullLines),
             qPrintable(error));
    GCodeModalState start;
    start.position = { 0, 0, -0.1 };
    start.known = { true, true, true };
    start.feed = 100;
    start.motion = 1;
    options.start = start;
    QByteArrayList tailOutput;
    QList<int> tailLines;
    QVERIFY2(GCodeCompensator::transform(tail, TestSupport::map(), TestSupport::snapshot(),
                                         options, tailOutput, error, &tailLines),
             qPrintable(error));
    QByteArrayList fullTail;
    for (int i = 0; i < full.size() && i < fullLines.size(); ++i) {
        if (fullLines.at(i) >= 4)
            fullTail.append(full.at(i));
    }
    const auto expected = moves(fullTail);
    const auto actual = moves(tailOutput);
    QVERIFY(!expected.isEmpty());
    QCOMPARE(actual.size(), expected.size());
    for (int i = 0; i < actual.size() && i < expected.size(); ++i) {
        for (const char axis : { 'X', 'Y', 'Z' })
            QVERIFY(TestSupport::near(TestSupport::word(actual.at(i), axis),
                                      TestSupport::word(expected.at(i), axis), 1e-9));
    }
}
QTEST_APPLESS_MAIN(TestCompensation)
#include "test_compensation.moc"
