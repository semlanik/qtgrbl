/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "grblpositiontravel.h"

#include <QtTest>
#include <cmath>
#include <limits>

using namespace QtGrbl;

namespace {
TravelInputs base()
{
    TravelInputs in;
    in.target = { -10, -20, -30 };
    in.current = { -5, -5, -5 };
    in.topZ = -1;
    in.maxTravel = { 300, 200, 80 };
    in.limitsKnown = true;
    in.homed = true;
    in.zHomesDown = false;
    in.xyRate = 1000;
    in.zRate = 500;
    in.jogFeed = 300;
    in.zeroDistance = 10;
    in.plateThickness = 2;
    return in;
}
} // namespace

class TestPositions : public QObject
{
    Q_OBJECT
private slots:
    void basic()
    {
        const auto plan = planPositionTravel(base());
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(plan.raise, QByteArray("$J=G21G53Z-1.000000F500.000000"));
        QCOMPARE(plan.move, QByteArray("$J=G21G53X-10.000000Y-20.000000F1000.000000"));
        QCOMPARE(plan.raiseTarget[2], -1.0);
        QCOMPARE(plan.moveTarget[0], -10.0);
        QCOMPARE(plan.moveTarget[1], -20.0);
        QCOMPARE(plan.approachZ, -21.0);
        QCOMPARE(plan.bottomZ, -31.0);
        QCOMPARE(plan.approachFeed, 300.0);
    }

    void approachCappedAtTop()
    {
        auto in = base();
        in.target = { -10, -20, -2 };
        in.plateThickness = 0.5;
        const auto plan = planPositionTravel(in);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(plan.approachZ, -1.0);
        QCOMPARE(plan.bottomZ, -3.0);
    }

    void raiseEvenAtTop()
    {
        auto in = base();
        in.current = { 0, 0, -1 };
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QVERIFY(!plan.raise.isEmpty());
    }

    void refusedNoRoomAbovePlate()
    {
        auto in = base();
        in.zeroDistance = 2;
        in.plateThickness = 2;
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.contains("probe distance"));
        QVERIFY(plan.raise.isEmpty());
        QVERIFY(plan.move.isEmpty());
    }

    void refusedNotHomed()
    {
        auto in = base();
        in.homed = false;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedLimitsUnknown()
    {
        auto in = base();
        in.limitsKnown = false;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedZHomesDown()
    {
        auto in = base();
        in.zHomesDown = true;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedOutside_data()
    {
        QTest::addColumn<int>("axis");
        QTest::addColumn<double>("value");
        QTest::newRow("x above 0") << 0 << 5.0;
        QTest::newRow("x below travel") << 0 << -300.5;
        QTest::newRow("y above 0") << 1 << 0.5;
        QTest::newRow("y below travel") << 1 << -200.5;
        QTest::newRow("z below travel") << 2 << -80.5;
        QTest::newRow("z above top") << 2 << -0.5;
    }
    void refusedOutside()
    {
        QFETCH(int, axis);
        QFETCH(double, value);
        auto in = base();
        in.target[axis] = value;
        const auto plan = planPositionTravel(in);
        QVERIFY(!plan.error.isEmpty());
        QVERIFY(plan.raise.isEmpty());
    }

    void feedFallback()
    {
        auto in = base();
        in.xyRate = 0;
        in.zRate = 0;
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QCOMPARE(plan.raise, QByteArray("$J=G21G53Z-1.000000F300.000000"));
        QVERIFY(plan.move.endsWith("F300.000000"));
    }

    void numbersFormatted()
    {
        auto in = base();
        in.target = { -10.1234567, -20.5, -30 };
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QVERIFY(plan.move.contains("X-10.123457Y-20.500000"));
        QVERIFY(!plan.move.contains("nan"));
    }

    void nanGivesError_data()
    {
        QTest::addColumn<int>("field");
        QTest::newRow("target x") << 0;
        QTest::newRow("topZ") << 1;
        QTest::newRow("maxTravel") << 2;
        QTest::newRow("jogFeed with no rates") << 3;
        QTest::newRow("zeroDistance") << 4;
    }
    void nanGivesError()
    {
        QFETCH(int, field);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        auto in = base();
        switch (field) {
        case 0:
            in.target[0] = nan;
            break;
        case 1:
            in.topZ = nan;
            break;
        case 2:
            in.maxTravel[1] = nan;
            break;
        case 3:
            in.xyRate = 0;
            in.zRate = 0;
            in.jogFeed = nan;
            break;
        default:
            in.zeroDistance = nan;
            break;
        }
        const auto plan = planPositionTravel(in);
        QVERIFY(!plan.error.isEmpty());
        QVERIFY(plan.raise.isEmpty());
        QVERIFY(plan.move.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPositions)
#include "test_positions.moc"
