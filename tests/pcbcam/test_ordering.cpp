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

#include "toolpaths.h"

#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QtTest>

#include <algorithm>

using namespace PcbCam;

class TestOrdering : public QObject
{
    Q_OBJECT
private slots:
    void points()
    {
        QList<Point64> points = { point(9 * NmPerMm, 0), point(1 * NmPerMm, 0),
                                  point(5 * NmPerMm, 0), point(2 * NmPerMm, 0) };
        QList<Point64> ordered = orderNearest(points, point(0, 0));
        QCOMPARE(ordered.size(), 4);
        QCOMPARE(ordered[0].x, 1 * NmPerMm);
        QCOMPARE(ordered[1].x, 2 * NmPerMm);
        QCOMPARE(ordered[2].x, 5 * NmPerMm);
        QCOMPARE(ordered[3].x, 9 * NmPerMm);
    }

    void pointsFromStart()
    {
        QList<Point64> points = { point(9 * NmPerMm, 0), point(1 * NmPerMm, 0),
                                  point(5 * NmPerMm, 0), point(2 * NmPerMm, 0) };
        QList<Point64> ordered = orderNearest(points, point(10 * NmPerMm, 0));
        QCOMPARE(ordered.size(), 4);
        QCOMPARE(ordered[0].x, 9 * NmPerMm);
        QCOMPARE(ordered[1].x, 5 * NmPerMm);
        QCOMPARE(ordered[2].x, 2 * NmPerMm);
        QCOMPARE(ordered[3].x, 1 * NmPerMm);
    }

    void loopsRotate()
    {
        Path64 square = { point(0, 0), point(10 * NmPerMm, 0), point(10 * NmPerMm, 10 * NmPerMm),
                          point(0, 10 * NmPerMm) };
        QList<Path64> loops = { square };
        QList<Path64> ordered = orderNearest(loops, point(11 * NmPerMm, 9 * NmPerMm));
        QCOMPARE(ordered.size(), 1);
        QCOMPARE(ordered[0].size(), 4);
        QCOMPARE(ordered[0][0].x, 10 * NmPerMm);
        QCOMPARE(ordered[0][0].y, 10 * NmPerMm);
        QCOMPARE(ordered[0][1].x, 0);
        QCOMPARE(ordered[0][1].y, 10 * NmPerMm);
        QCOMPARE(ordered[0][2].x, 0);
        QCOMPARE(ordered[0][2].y, 0);
        QCOMPARE(ordered[0][3].x, 10 * NmPerMm);
        QCOMPARE(ordered[0][3].y, 0);
    }

    void nextFromLoopStart()
    {
        Path64 squareA = { point(0, 0), point(10 * NmPerMm, 0), point(10 * NmPerMm, 10 * NmPerMm),
                           point(0, 10 * NmPerMm) };
        Path64 squareB = { point(12 * NmPerMm, 9 * NmPerMm), point(22 * NmPerMm, 9 * NmPerMm),
                           point(22 * NmPerMm, 19 * NmPerMm), point(12 * NmPerMm, 19 * NmPerMm) };
        Path64 squareC = { point(0, -3 * NmPerMm), point(10 * NmPerMm, -3 * NmPerMm),
                           point(10 * NmPerMm, 7 * NmPerMm), point(0, 7 * NmPerMm) };
        QList<Path64> loops = { squareB, squareC, squareA };
        QList<Path64> ordered = orderNearest(loops, point(0, 0));
        QCOMPARE(ordered.size(), 3);
        QCOMPARE(ordered[0].size(), 4);
        QCOMPARE(ordered[1].size(), 4);
        QCOMPARE(ordered[2].size(), 4);
        QCOMPARE(ordered[1][0].x, 0);
        QCOMPARE(ordered[1][0].y, -3 * NmPerMm);
    }

    void keepsAreas()
    {
        Path64 ccw = { point(0, 0), point(10 * NmPerMm, 0), point(10 * NmPerMm, 10 * NmPerMm),
                       point(0, 10 * NmPerMm) };
        Path64 cw = { point(20 * NmPerMm, 0), point(20 * NmPerMm, 5 * NmPerMm),
                      point(25 * NmPerMm, 5 * NmPerMm), point(25 * NmPerMm, 0) };
        QList<Path64> loops = { ccw, cw };
        QList<Path64> ordered = orderNearest(loops, point(0, 0));

        QCOMPARE(ordered.size(), 2);
        QCOMPARE(Clipper2Lib::Area(ordered[0]), Clipper2Lib::Area(loops[0]));
        QCOMPARE(Clipper2Lib::Area(ordered[1]), Clipper2Lib::Area(loops[1]));
    }

    void empty()
    {
        QList<Point64> points;
        QList<Point64> orderedPoints = orderNearest(points, point(0, 0));
        QVERIFY(orderedPoints.isEmpty());

        QList<Path64> loops;
        QList<Path64> orderedLoops = orderNearest(loops, point(0, 0));
        QVERIFY(orderedLoops.isEmpty());

        Path64 square = { point(0, 0), point(10 * NmPerMm, 0), point(10 * NmPerMm, 10 * NmPerMm),
                          point(0, 10 * NmPerMm) };
        QList<Path64> loopsWithEmpty = { Path64(), square };
        QList<Path64> orderedWithEmpty = orderNearest(loopsWithEmpty, point(0, 0));
        QCOMPARE(orderedWithEmpty.size(), 1);
    }

    void large()
    {
        QList<Point64> points;
        points.reserve(20000);

        QRandomGenerator random;
        for (int i = 0; i < 20000; ++i) {
            const Nm x = static_cast<Nm>(random.generate64() % 2000000000) - 1000000000;
            const Nm y = static_cast<Nm>(random.generate64() % 2000000000) - 1000000000;
            points.append(point(x, y));
        }

        QElapsedTimer timer;
        timer.start();
        const QList<Point64> ordered = orderNearest(points, point(0, 0));
        const qint64 elapsed = timer.elapsed();

        QCOMPARE(ordered.size(), 20000);
        QVERIFY2(elapsed < 10000, qPrintable(QString::number(elapsed)));
    }

    void nothingLost()
    {
        QRandomGenerator random(1);
        QList<Point64> points;
        for (int i = 0; i < 500; ++i) {
            points.append(point(random.bounded(1000) * 1000000, random.bounded(1000) * 1000000));
        }
        for (int i = 0; i < 20; ++i) {
            points.append(points[random.bounded(points.size())]);
        }

        auto byPosition = [](const Point64 &a, const Point64 &b) {
            if (a.x != b.x) {
                return a.x < b.x;
            }
            return a.y < b.y;
        };
        QList<Point64> sortedInput = points;
        QList<Point64> sortedOutput = orderNearest(points, point(0, 0));
        std::sort(sortedInput.begin(), sortedInput.end(), byPosition);
        std::sort(sortedOutput.begin(), sortedOutput.end(), byPosition);

        QCOMPARE(sortedOutput.size(), sortedInput.size());
        for (int i = 0; i < sortedInput.size(); ++i) {
            QCOMPARE(sortedOutput[i].x, sortedInput[i].x);
            QCOMPARE(sortedOutput[i].y, sortedInput[i].y);
        }
    }

    void loops()
    {
        auto square = [](Nm x) {
            return Path64{ point(x, 0), point(x + 2 * NmPerMm, 0),
                           point(x + 2 * NmPerMm, 2 * NmPerMm), point(x, 2 * NmPerMm) };
        };

        QList<Path64> squares;
        squares.append(square(20 * NmPerMm));
        squares.append(square(0));
        squares.append(square(10 * NmPerMm));

        QList<Path64> ordered = orderNearest(squares, point(0, 0));
        QCOMPARE(ordered.size(), 3);
        for (int i = 0; i < ordered.size(); ++i) {
            QCOMPARE(ordered[i].size(), 4);
        }
        QCOMPARE(ordered[0][0].x, 0);
        QCOMPARE(ordered[1][0].x, 10 * NmPerMm);
        QCOMPARE(ordered[2][0].x, 20 * NmPerMm);
    }
};

QTEST_APPLESS_MAIN(TestOrdering)
#include "test_ordering.moc"
