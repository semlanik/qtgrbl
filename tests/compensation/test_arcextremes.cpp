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

#include "grblnumeric.h"

#include <QtTest>

#include <array>

using namespace QtGrbl;

namespace {
constexpr double CentreU = 10;
constexpr double CentreV = 20;
constexpr double Radius = 5;

double radians(double degrees)
{
    return degrees * Numeric::Pi / 180;
}

Numeric::ArcExtremes arc(double startDegrees, double sweepDegrees)
{
    return Numeric::arcExtremes(CentreU, CentreV, radians(startDegrees), radians(sweepDegrees),
                                Radius);
}

bool has(const Numeric::ArcExtremes &extremes, double u, double v, double travelledDegrees)
{
    constexpr double Tolerance = 1e-9;
    for (int i = 0; i < extremes.count; ++i) {
        const auto &point = extremes.points[i];
        if (std::abs(point.u - u) < Tolerance && std::abs(point.v - v) < Tolerance
            && std::abs(point.travelled - radians(travelledDegrees)) < Tolerance) {
            return true;
        }
    }
    return false;
}
} // namespace

class ArcExtremesTest : public QObject
{
    Q_OBJECT
private slots:
    void counterClockwise();
    void clockwise();
    void fullTurnAndNone();
    void endsCount();
    void refusals();
};

void ArcExtremesTest::counterClockwise()
{
    const auto extremes = arc(45, 90);
    QCOMPARE(extremes.count, 1);
    QVERIFY(has(extremes, 10, 25, 45));
}

void ArcExtremesTest::clockwise()
{
    const auto extremes = arc(45, -90);
    QCOMPARE(extremes.count, 1);
    QVERIFY(has(extremes, 15, 20, 45));
}

void ArcExtremesTest::fullTurnAndNone()
{
    const auto left = arc(45, 360);
    QCOMPARE(left.count, 4);
    QVERIFY(has(left, 10, 25, 45));
    QVERIFY(has(left, 5, 20, 135));
    QVERIFY(has(left, 10, 15, 225));
    QVERIFY(has(left, 15, 20, 315));

    const auto right = arc(45, -360);
    QCOMPARE(right.count, 4);
    QVERIFY(has(right, 15, 20, 45));
    QVERIFY(has(right, 10, 15, 135));
    QVERIFY(has(right, 5, 20, 225));
    QVERIFY(has(right, 10, 25, 315));

    QCOMPARE(arc(10, 20).count, 0);
}

void ArcExtremesTest::endsCount()
{
    const auto extremes = arc(0, 90);
    QCOMPARE(extremes.count, 2);
    QVERIFY(has(extremes, 15, 20, 0));
    QVERIFY(has(extremes, 10, 25, 90));
}

void ArcExtremesTest::refusals()
{
    const std::array<double, 5> good = { CentreU, CentreV, 0, Numeric::Pi, Radius };
    const auto count = [](const std::array<double, 5> &a) {
        return Numeric::arcExtremes(a[0], a[1], a[2], a[3], a[4]).count;
    };
    QCOMPARE(count(good), 3);
    for (size_t argument = 0; argument < good.size(); ++argument) {
        for (const double bad : { qQNaN(), qInf(), -qInf() }) {
            auto arguments = good;
            arguments[argument] = bad;
            QCOMPARE(count(arguments), 0);
        }
    }
    QCOMPARE(count({ CentreU, CentreV, 0, Numeric::Pi, 0 }), 0);
    QCOMPARE(count({ CentreU, CentreV, 0, Numeric::Pi, -5 }), 0);
    QCOMPARE(count({ CentreU, CentreV, 0, 0, Radius }), 0);
}

QTEST_GUILESS_MAIN(ArcExtremesTest)
#include "test_arcextremes.moc"
