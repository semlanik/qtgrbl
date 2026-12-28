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

#include "grblprobefit.h"

#include <QtTest>

using namespace QtGrbl;

namespace {

bool same(const QRectF &a, const QRectF &b)
{
    constexpr double tolerance = 1e-9;
    return qAbs(a.x() - b.x()) <= tolerance
        && qAbs(a.y() - b.y()) <= tolerance
        && qAbs(a.width() - b.width()) <= tolerance
        && qAbs(a.height() - b.height()) <= tolerance;
}

} // namespace

class ProbeFitTest : public QObject
{
    Q_OBJECT
private slots:
    void normal();
    void small();
    void limits();
    void notFinite();
    void covers();
};

void ProbeFitTest::normal()
{
    const ProbeFit fit = fitProbeGrid(QRectF(0, 0, 82.4, 51));
    QVERIFY(fit.valid);
    QVERIFY(same(fit.rect, QRectF(-1, -1, 84.4, 53)));
    QCOMPARE(fit.gridSize.columns, 10);
    QCOMPARE(fit.gridSize.rows, 7);

    const ProbeFit square = fitProbeGrid(QRectF(0, 0, 18, 18));
    QVERIFY(square.valid);
    QCOMPARE(square.gridSize.columns, 3);
    QCOMPARE(square.gridSize.rows, 3);

    const ProbeFit larger = fitProbeGrid(QRectF(0, 0, 18.1, 18.1));
    QVERIFY(larger.valid);
    QCOMPARE(larger.gridSize.columns, 4);
    QCOMPARE(larger.gridSize.rows, 4);
}

void ProbeFitTest::small()
{
    const ProbeFit point = fitProbeGrid(QRectF(5, 5, 0, 0));
    QVERIFY(point.valid);
    QVERIFY(same(point.rect, QRectF(3.5, 3.5, 3, 3)));
    QCOMPARE(point.gridSize.columns, 3);
    QCOMPARE(point.gridSize.rows, 3);

    // Widened about its centre.
    const ProbeFit narrow = fitProbeGrid(QRectF(5, 5, 0.4, 0.6));
    QVERIFY(narrow.valid);
    QVERIFY(same(narrow.rect, QRectF(3.7, 3.8, 3, 3)));
    QCOMPARE(narrow.gridSize.columns, 3);
    QCOMPARE(narrow.gridSize.rows, 3);

    const ProbeFit line = fitProbeGrid(QRectF(0, 0, 100, 0));
    QVERIFY(line.valid);
    QVERIFY(same(line.rect, QRectF(-1, -1.5, 102, 3)));
    QCOMPARE(line.gridSize.columns, 12);
    QCOMPARE(line.gridSize.rows, 3);
}

void ProbeFitTest::limits()
{
    const ProbeFit wide = fitProbeGrid(QRectF(0, 0, 1e6, 10));
    QVERIFY(wide.valid);
    QCOMPARE(wide.gridSize.columns, 1000);
    QCOMPARE(wide.gridSize.rows, 3);

    QVERIFY(!fitProbeGrid(QRectF(1e9, 0, 0, 0)).valid);
    QVERIFY(!fitProbeGrid(QRectF(0, 0, 1e9, 10)).valid);
    // More points than an int holds.
    QVERIFY(!fitProbeGrid(QRectF(0, 0, 1e12, 10)).valid);
    QVERIFY(!fitProbeGrid(QRectF(-1e9, 0, 10, 10)).valid);
    QVERIFY(!fitProbeGrid(QRectF(0, 2e9, 10, 10)).valid);
    QVERIFY(!fitProbeGrid(QRectF(0, 0, -1, 10)).valid);
    QVERIFY(!fitProbeGrid(QRectF(0, 0, 10, -1)).valid);
}

void ProbeFitTest::notFinite()
{
    for (const double value : { qQNaN(), qInf(), -qInf() }) {
        QVERIFY(!fitProbeGrid(QRectF(value, 0, 10, 10)).valid);
        QVERIFY(!fitProbeGrid(QRectF(0, value, 10, 10)).valid);
        QVERIFY(!fitProbeGrid(QRectF(0, 0, value, 10)).valid);
        QVERIFY(!fitProbeGrid(QRectF(0, 0, 10, value)).valid);
    }
}

void ProbeFitTest::covers()
{
    const QRectF outer(0, 0, 10, 10);
    QVERIFY(probeAreaCovers(outer, outer));
    QVERIFY(probeAreaCovers(outer, QRectF(2, 2, 3, 3)));
    QVERIFY(probeAreaCovers(outer, QRectF(5, 5, 0, 0)));
    QVERIFY(!probeAreaCovers(outer, QRectF(-0.01, 0, 10, 10)));
    QVERIFY(!probeAreaCovers(outer, QRectF(0, -0.01, 10, 10)));
    QVERIFY(!probeAreaCovers(outer, QRectF(0, 0, 10.01, 10)));
    QVERIFY(!probeAreaCovers(outer, QRectF(0, 0, 10, 10.01)));
    QVERIFY(!probeAreaCovers(outer, QRectF(5, 5, -1, 1)));
    QVERIFY(!probeAreaCovers(outer, QRectF(5, 5, 1, -1)));
    QVERIFY(!probeAreaCovers(outer, QRectF(qQNaN(), 0, 1, 1)));
    QVERIFY(!probeAreaCovers(outer, QRectF(0, 0, qInf(), 1)));
    QVERIFY(!probeAreaCovers(QRectF(0, 0, 0, 10), QRectF(0, 0, 0, 0)));
    QVERIFY(!probeAreaCovers(QRectF(), QRectF(0, 0, 0, 0)));
}

QTEST_GUILESS_MAIN(ProbeFitTest)
#include "test_probefit.moc"
