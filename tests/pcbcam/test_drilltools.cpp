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

#include "support/jobs.h"

#include <QtTest>

#include <array>
#include <atomic>
#include <cmath>
#include <limits>

using namespace PcbCam;

namespace {

// One hole of each size, 5 mm apart.
QByteArray excellon(const QStringList &sizes)
{
    QByteArray head = "M48\nMETRIC\n";
    QByteArray holes;
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        const QByteArray number = QByteArray::number(i + 1);
        head += 'T' + number + 'C' + sizes.at(i).toLatin1() + '\n';
        holes += 'T' + number + "\nX" + QByteArray::number(5 * (i + 1)) + ".0Y5.0\n";
    }
    return head + "%\nG90\nG05\n" + holes + "M30\n";
}

DrillTool tool(double hole, double diameter, double cuttingLength = 0)
{
    DrillTool result;
    result.hole = hole;
    result.diameter = diameter;
    result.cuttingLength = cuttingLength;
    return result;
}

} // namespace

class TestDrilltools : public QObject
{
    Q_OBJECT
private slots:
    void sizes();
    void chosenTool();
    void withoutTools();
    void description();
    void diameterWarning();
    void lengthWarning();
    void outlineLength();
    void isolationLength();
    void missingTool();
    void badTools_data();
    void badTools();
    void sameHoleTwice();
    void cuttingLengths();
    void cappedWidth();
    void previewOnly();
};

void TestDrilltools::sizes()
{
    const QList<double> sizes = holeSizes(reference().drills, nullptr);
    QCOMPARE(sizes.size(), 1);
    QVERIFY(std::abs(sizes.first() - 0.65) < 0.00001);

    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString path = write(folder, "sizes.drl", excellon({ "0.65004", "0.8", "0.3" }));
    QVERIFY(!path.isEmpty());
    const QList<double> written = holeSizes({ path }, nullptr);
    QCOMPARE(written.size(), 3);
    QCOMPARE(written.at(0), 0.3);
    QCOMPARE(written.at(1), 0.65);
    QCOMPARE(written.at(2), 0.8);

    QVERIFY(holeSizes({ }, nullptr).isEmpty());
    const QString missing = folder.filePath("missing.drl");
    const QString broken = write(folder, "broken.drl", "M48\nMETRIC\nT1C0.5\nT2Cx\n");
    QVERIFY(holeSizes({ missing }, nullptr).isEmpty());
    // The others count all the same.
    QCOMPARE(holeSizes({ missing, broken, path }, nullptr), written);

    std::atomic_bool cancel{ true };
    QVERIFY(holeSizes(reference().drills, &cancel).isEmpty());
}

void TestDrilltools::chosenTool()
{
    Options options;
    options.drill.tools = { tool(0.65, 0.7) };
    const Result result = generate(reference(), options, nullptr);
    QCOMPARE(errors(result), 0);
    const OutputFile *drill = nullptr;
    for (const OutputFile &file : result.files) {
        if (file.name.contains("drill"))
            drill = &file;
    }
    QVERIFY(drill);
    QCOMPARE(drill->name, "rotary_sensor-F_Cu-drill-0.65mm.nc");
    QCOMPARE(drill->toolDiameter, 0.7);
    QVERIFY(drill->gcode.contains("Tool: 0.7 mm"));
    QVERIFY(drill->gcode.contains("Hole: 0.65 mm"));
}

void TestDrilltools::withoutTools()
{
    const Result result = generate(reference(), Options(), nullptr);
    QCOMPARE(errors(result), 0);
    const OutputFile *drill = nullptr;
    for (const OutputFile &file : result.files) {
        if (file.name.contains("drill"))
            drill = &file;
    }
    QVERIFY(drill);
    QVERIFY(drill->gcode.contains("Tool: 0.65 mm"));
    QVERIFY(!drill->gcode.contains("Hole:"));
}

void TestDrilltools::description()
{
    DrillTool selected = tool(0.65, 0.7);
    selected.description = "0.1 mm, 60 deg";
    Options options;
    options.drill.tools = { selected };
    const Result result = generate(reference(), options, nullptr);
    QCOMPARE(errors(result), 0);
    const OutputFile *drill = nullptr;
    for (const OutputFile &file : result.files) {
        if (file.name.contains("drill"))
            drill = &file;
    }
    QVERIFY(drill);
    QVERIFY(drill->gcode.contains("Tool: 0.1 mm, 60 deg"));
}

void TestDrilltools::diameterWarning()
{
    for (const auto &[diameter, expected] : std::array{
             std::pair{ 0.66, 0 }, std::pair{ 0.64, 0 }, std::pair{ 0.661, 1 }, std::pair{ 0.639, 1 } }) {
        Options options;
        options.drill.tools = { tool(0.65, diameter) };
        const Result result = generate(reference(), options, nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(warnings(result), expected);
        QVERIFY(!result.files.isEmpty());
    }
}

void TestDrilltools::lengthWarning()
{
    for (const auto &[length, expected] : std::array{
             std::pair{ 1.9, 0 },
             std::pair{ 1.8, 1 },
             std::pair{ 0.0, 0 }
    }) {
        Options options;
        options.drill.tools = { tool(0.65, 0.65, length) };
        const Result result = generate(reference(), options, nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(warnings(result), expected);
        QVERIFY(!result.files.isEmpty());
    }
}

void TestDrilltools::outlineLength()
{
    Options options;
    options.outline.cuttingLength = 1.6 + options.outline.breakthrough;
    Result result = generate(reference(), options, nullptr);
    QCOMPARE(warnings(result), 0);

    options.outline.cuttingLength -= 0.1;
    result = generate(reference(), options, nullptr);
    QCOMPARE(errors(result), 0);
    QCOMPARE(warnings(result), 1);
    QVERIFY(!result.files.isEmpty());
}

void TestDrilltools::isolationLength()
{
    Options options;
    options.isolation.cuttingLength = options.isolation.depth;
    Result result = generate(reference(), options, nullptr);
    QCOMPARE(warnings(result), 0);

    options.isolation.cuttingLength = options.isolation.depth / 2;
    result = generate(reference(), options, nullptr);
    QCOMPARE(errors(result), 0);
    QCOMPARE(warnings(result), 1);
    QVERIFY(!result.files.isEmpty());
}

void TestDrilltools::missingTool()
{
    Options options;
    options.drill.tools = { tool(0.8, 0.8) };
    const Result result = generate(reference(), options, nullptr);
    QVERIFY(errors(result) >= 1);
    QVERIFY(result.files.isEmpty());
}

void TestDrilltools::badTools_data()
{
    QTest::addColumn<double>("hole");
    QTest::addColumn<double>("diameter");
    QTest::addColumn<double>("length");

    QTest::newRow("hole zero") << 0.0 << 0.7 << 0.0;
    QTest::newRow("diameter zero") << 0.65 << 0.0 << 0.0;
    QTest::newRow("diameter negative") << 0.65 << -1.0 << 0.0;
    QTest::newRow("diameter NaN") << 0.65 << std::numeric_limits<double>::quiet_NaN() << 0.0;
    QTest::newRow("length negative") << 0.65 << 0.7 << -1.0;
    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    constexpr double Infinity = std::numeric_limits<double>::infinity();
    QTest::newRow("hole negative") << -0.65 << 0.7 << 0.0;
    QTest::newRow("hole NaN") << NaN << 0.7 << 0.0;
    QTest::newRow("hole infinity") << Infinity << 0.7 << 0.0;
    QTest::newRow("diameter infinity") << 0.65 << Infinity << 0.0;
    QTest::newRow("length NaN") << 0.65 << 0.7 << NaN;
    QTest::newRow("length infinity") << 0.65 << 0.7 << Infinity;
}

void TestDrilltools::badTools()
{
    QFETCH(double, hole);
    QFETCH(double, diameter);
    QFETCH(double, length);
    Options options;
    options.drill.tools = { tool(hole, diameter, length) };
    QVERIFY(!validate(options).isEmpty());
}

void TestDrilltools::sameHoleTwice()
{
    // The same step of 0.0001 mm.
    Options options;
    options.drill.tools = { tool(0.65, 0.7), tool(0.65004, 0.7) };
    QVERIFY(!validate(options).isEmpty());
}

void TestDrilltools::cuttingLengths()
{
    const auto valid = [](double isolation, double outline) {
        Options options;
        options.isolation.cuttingLength = isolation;
        options.outline.cuttingLength = outline;
        return validate(options).isEmpty();
    };
    QVERIFY(valid(0, 0));
    QVERIFY(valid(3, 4));
    for (const double bad : { -1.0, std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity() }) {
        QVERIFY(!valid(bad, 0));
        QVERIFY(!valid(0, bad));
    }
}

void TestDrilltools::cappedWidth()
{
    IsolationOptions options;
    options.tipDiameter = 0.1;
    options.angle = 60;
    options.depth = 1;
    QVERIFY(std::abs(cutWidth(options) - 1.2547) < 0.001);

    options.cuttingLength = 2;
    QVERIFY(std::abs(cutWidth(options) - 1.2547) < 0.001);
    options.cuttingLength = 0.5;
    const double expected = 0.1 + 2 * 0.5 * std::tan(30 * M_PI / 180);
    QVERIFY(std::abs(cutWidth(options) - expected) < 0.001);
    QVERIFY(std::abs(cutWidth(options) - 0.6774) < 0.001);
}

void TestDrilltools::previewOnly()
{
    Options options;
    options.previewOnly = true;
    options.isolation.tipDiameter = -1;
    const Result result = generate(reference(), options, nullptr);
    QCOMPARE(errors(result), 0);
    QVERIFY(result.files.isEmpty());
    QVERIFY(!result.preview.copper.isEmpty());
    QVERIFY(!result.preview.holes.isEmpty());
    QVERIFY(result.board.width() > 0);
    QVERIFY(result.preview.isolation.isEmpty());
}

QTEST_GUILESS_MAIN(TestDrilltools)
#include "test_drilltools.moc"
