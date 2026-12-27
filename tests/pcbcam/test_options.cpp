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

#include "pcbjob.h"

#include <QtTest>

#include <limits>

#include <cmath>
#include <functional>

using namespace PcbCam;

namespace {
using Setter = std::function<void(Options &, double)>;
} // namespace

class TestOptions : public QObject
{
    Q_OBJECT
private slots:
    void defaultsAreValid() { QVERIFY(validate(Options()).isEmpty()); }

    void counts_data()
    {
        QTest::addColumn<int>("passes");
        QTest::addColumn<bool>("passesValid");
        QTest::addColumn<int>("tabs");
        QTest::addColumn<bool>("tabsValid");

        QTest::newRow("passes 1") << 1 << true << 0 << true;
        QTest::newRow("passes 20") << 20 << true << 0 << true;
        QTest::newRow("passes 0") << 0 << false << 0 << true;
        QTest::newRow("passes 21") << 21 << false << 0 << true;
        QTest::newRow("passes -1") << -1 << false << 0 << true;
        QTest::newRow("tabs 0") << 1 << true << 0 << true;
        QTest::newRow("tabs 50") << 1 << true << 50 << true;
        QTest::newRow("tabs -1") << 1 << true << -1 << false;
        QTest::newRow("tabs 51") << 1 << true << 51 << false;
    }

    void counts()
    {
        QFETCH(int, passes);
        QFETCH(bool, passesValid);
        QFETCH(int, tabs);
        QFETCH(bool, tabsValid);

        Options options;
        options.isolation.passes = passes;
        options.outline.tabs = tabs;

        const QList<Diagnostic> diagnostics = validate(options);
        QCOMPARE(diagnostics.isEmpty(), passesValid && tabsValid);
    }

    void straightCutter_data()
    {
        QTest::addColumn<double>("tipDiameter");
        QTest::addColumn<double>("angle");
        QTest::addColumn<bool>("valid");

        QTest::newRow("angle 0 tip 0.2") << 0.2 << 0.0 << true;
        QTest::newRow("angle 0 tip 0") << 0.0 << 0.0 << false;
        QTest::newRow("angle 3") << 0.2 << 3.0 << false;
        QTest::newRow("tip 0 angle 30") << 0.0 << 30.0 << true;
    }

    void straightCutter()
    {
        QFETCH(double, tipDiameter);
        QFETCH(double, angle);
        QFETCH(bool, valid);

        Options options;
        options.isolation.tipDiameter = tipDiameter;
        options.isolation.angle = angle;

        const QList<Diagnostic> diagnostics = validate(options);
        QCOMPARE(diagnostics.isEmpty(), valid);
    }

    void cutWidthLimits_data()
    {
        QTest::addColumn<double>("tip");
        QTest::addColumn<double>("depth");
        QTest::addColumn<bool>("valid");

        // At 90 degrees the cut is tip + 2 * depth wide, less a rounding error.
        QTest::newRow("0.0101 mm") << 0.0 << 0.00505 << true;
        QTest::newRow("0.0099 mm") << 0.0 << 0.00495 << false;
        QTest::newRow("5 mm") << 4.9 << 0.05 << true;
        QTest::newRow("5.001 mm") << 4.9 << 0.0505 << false;
        QTest::newRow("negative tip") << -0.001 << 0.05 << false;
    }

    void cutWidthLimits()
    {
        QFETCH(double, tip);
        QFETCH(double, depth);
        QFETCH(bool, valid);
        Options options;
        options.isolation.angle = 90;
        options.isolation.tipDiameter = tip;
        options.isolation.depth = depth;
        QCOMPARE(validate(options).isEmpty(), valid);
    }

    void tabHeight()
    {
        Options options;
        options.outline.tabHeight = 0;
        QVERIFY(!validate(options).isEmpty());

        options.outline.tabHeight = 1.6;
        options.boardThickness = 1.6;
        QVERIFY(validate(options).isEmpty());

        options.outline.tabHeight = 1.7;
        QVERIFY(!validate(options).isEmpty());

        for (const double height : { -0.1, std::numeric_limits<double>::quiet_NaN(),
                                     std::numeric_limits<double>::infinity(),
                                     -std::numeric_limits<double>::infinity() }) {
            options.outline.tabHeight = height;
            QVERIFY(!validate(options).isEmpty());
        }
    }

    void severalProblems()
    {
        Options options;
        options.isolation.feed = 0;
        options.drill.feed = 0;
        options.safeZ = 0;

        QCOMPARE(validate(options).size(), 3);
    }

    void widths()
    {
        const IsolationOptions defaults;
        const double expected = 0.1 + 0.1 * std::tan(15.0 * M_PI / 180.0);
        QVERIFY2(std::abs(cutWidth(defaults) - expected) < 1e-6,
                 qPrintable(QString::number(cutWidth(defaults), 'f', 6)));

        IsolationOptions options;
        options.angle = 0;
        options.tipDiameter = 0.2;
        QVERIFY2(std::abs(cutWidth(options) - 0.2) < 1e-6,
                 qPrintable(QString::number(cutWidth(options), 'f', 6)));
    }

    void limits_data()
    {
        QTest::addColumn<Setter>("set");
        QTest::addColumn<double>("low");
        QTest::addColumn<double>("high");

        // A straight cutter, whose tip is its cut width: 0.01 is the least of that.
        QTest::newRow("isolation.tipDiameter") << Setter([](Options &o, double v) {
            o.isolation.angle = 0;
            o.isolation.tipDiameter = v;
        }) << 0.01 << 5.0;
        QTest::newRow("isolation.angle")
            << Setter([](Options &o, double v) { o.isolation.angle = v; }) << 5.0 << 150.0;
        QTest::newRow("isolation.depth")
            << Setter([](Options &o, double v) { o.isolation.depth = v; }) << 0.001 << 1.0;
        QTest::newRow("isolation.overlap")
            << Setter([](Options &o, double v) { o.isolation.overlap = v; }) << 0.0 << 0.9;
        QTest::newRow("isolation.feed")
            << Setter([](Options &o, double v) { o.isolation.feed = v; }) << 1.0 << 10000.0;
        QTest::newRow("isolation.plungeFeed")
            << Setter([](Options &o, double v) { o.isolation.plungeFeed = v; }) << 1.0 << 10000.0;
        QTest::newRow("isolation.spindle")
            << Setter([](Options &o, double v) { o.isolation.spindle = v; }) << 0.0 << 100000.0;
        QTest::newRow("drill.breakthrough")
            << Setter([](Options &o, double v) { o.drill.breakthrough = v; }) << 0.0 << 3.0;
        QTest::newRow("drill.peck")
            << Setter([](Options &o, double v) { o.drill.peck = v; }) << 0.01 << 10.0;
        QTest::newRow("drill.feed")
            << Setter([](Options &o, double v) { o.drill.feed = v; }) << 1.0 << 10000.0;
        QTest::newRow("drill.spindle")
            << Setter([](Options &o, double v) { o.drill.spindle = v; }) << 0.0 << 100000.0;
        QTest::newRow("outline.cutter")
            << Setter([](Options &o, double v) { o.outline.cutter = v; }) << 0.1 << 10.0;
        QTest::newRow("outline.breakthrough")
            << Setter([](Options &o, double v) { o.outline.breakthrough = v; }) << 0.0 << 3.0;
        QTest::newRow("outline.step")
            << Setter([](Options &o, double v) { o.outline.step = v; }) << 0.01 << 10.0;
        QTest::newRow("outline.tabWidth")
            << Setter([](Options &o, double v) { o.outline.tabWidth = v; }) << 0.1 << 50.0;
        QTest::newRow("outline.feed")
            << Setter([](Options &o, double v) { o.outline.feed = v; }) << 1.0 << 10000.0;
        QTest::newRow("outline.plungeFeed")
            << Setter([](Options &o, double v) { o.outline.plungeFeed = v; }) << 1.0 << 10000.0;
        QTest::newRow("outline.spindle")
            << Setter([](Options &o, double v) { o.outline.spindle = v; }) << 0.0 << 100000.0;
        QTest::newRow("safeZ") << Setter([](Options &o, double v) { o.safeZ = v; }) << 0.1 << 50.0;
        QTest::newRow("spinUpSeconds")
            << Setter([](Options &o, double v) { o.spinUpSeconds = v; }) << 0.0 << 60.0;
        QTest::newRow("boardThickness") << Setter([](Options &o, double v) {
            o.outline.tabHeight = 0.1;
            o.boardThickness = v;
        }) << 0.1 << 10.0;
    }

    void limits()
    {
        QFETCH(Setter, set);
        QFETCH(double, low);
        QFETCH(double, high);

        const auto check = [&set](double value) {
            Options options;
            set(options, value);
            return validate(options);
        };

        QVERIFY(check(low).isEmpty());
        QVERIFY(check(high).isEmpty());

        const double invalid[] = { low - 0.001, high + 0.001,
                                   std::numeric_limits<double>::quiet_NaN(),
                                   std::numeric_limits<double>::infinity(),
                                   -std::numeric_limits<double>::infinity() };
        for (double value : invalid) {
            const QList<Diagnostic> diagnostics = check(value);
            QVERIFY2(!diagnostics.isEmpty(), qPrintable(QString::number(value)));
            for (const Diagnostic &diagnostic : diagnostics) {
                QCOMPARE(diagnostic.severity, Diagnostic::Severity::Error);
                QVERIFY(!diagnostic.message.isEmpty());
            }
        }
    }
};

QTEST_APPLESS_MAIN(TestOptions)
#include "test_options.moc"
