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

#include "geometry.h"
#include "support/gcodesweep.h"

#include <QtTest>

using namespace PcbCam;

namespace {
Path64 square(Nm x, Nm y, Nm size)
{
    return { point(x, y), point(x + size, y), point(x + size, y + size), point(x, y + size) };
}

double areaMm(const Paths64 &paths)
{
    return Clipper2Lib::Area(paths) / 1e12;
}

// The largest distance of a loop's or line's edges from the circle, both ways.
double chordError(const Path64 &path, double radiusMm, bool closed)
{
    double worst = 0;
    for (size_t i = 0; i + (closed ? 0 : 1) < path.size(); ++i) {
        const Point64 a = path[i];
        const Point64 b = path[(i + 1) % path.size()];
        const double middle = std::hypot(toMm(a.x + b.x) / 2, toMm(a.y + b.y) / 2);
        worst = std::max({ worst, radiusMm - middle,
                           std::abs(std::hypot(toMm(a.x), toMm(a.y)) - radiusMm) });
    }
    return worst;
}
} // namespace

class TestGeometry : public QObject
{
    Q_OBJECT
private slots:
    void units()
    {
        QCOMPARE(toNm(1.5), 1500000);
        QCOMPARE(toNm(-0.0000005), -1);
        QCOMPARE(toMm(-250000), -0.25);
    }

    void circles_data()
    {
        QTest::addColumn<double>("diameter");
        for (double diameter : { 0.01, 0.1, 1.0, 10.0, 500.0 })
            QTest::addRow("%g", diameter) << diameter;
    }

    void circles()
    {
        QFETCH(double, diameter);
        const Path64 path = circle(point(0, 0), toNm(diameter));
        QVERIFY(path.size() >= 8);
        QVERIFY(Clipper2Lib::Area(path) > 0);
        QVERIFY(chordError(path, diameter / 2, true) <= toMm(ArcTolerance) + 2e-6);
        QVERIFY(circle(point(0, 0), 0).empty());
    }

    void arcs()
    {
        const Nm r = NmPerMm;
        const auto quarter = arc(point(r, 0), point(0, r), point(0, 0), false);
        QVERIFY(quarter);
        QCOMPARE(quarter->front(), point(r, 0));
        QCOMPARE(quarter->back(), point(0, r));
        QVERIFY(chordError(*quarter, 1, false) <= toMm(ArcTolerance) + 2e-6);
        for (const Point64 &p : *quarter)
            QVERIFY(p.x >= 0 && p.y >= 0);
        // The other way round, and a full circle.
        const auto rest = arc(point(r, 0), point(0, r), point(0, 0), true);
        QVERIFY(rest && rest->size() > 2 * quarter->size());
        const auto full = arc(point(r, 0), point(r, 0), point(0, 0), true);
        QVERIFY(full);
        QCOMPARE(bounds({ *full }).Width() > 1990000, true);
        QVERIFY(Clipper2Lib::Area(*full) < 0);
    }

    void badArcs()
    {
        QVERIFY(!arc(point(1000000, 0), point(0, 1020000), point(0, 0), false));
        QVERIFY(arc(point(1000000, 0), point(0, 1005000), point(0, 0), false));
        QVERIFY(!arc(point(0, 0), point(0, 0), point(0, 0), false));
    }

    void booleans()
    {
        const Paths64 a{ square(0, 0, 2000000) };
        const Paths64 b{ square(1000000, 0, 2000000) };
        QCOMPARE(areaMm(unite({ a[0], b[0] })), 6.0);
        QCOMPARE(areaMm(subtract(a, b)), 2.0);
        QCOMPARE(areaMm(intersect(a, b)), 2.0);
        QVERIFY(unite({ }).empty());
    }

    void crossingsStayWithinBudget()
    {
        // 9600 points in; the grid between the strips would have millions.
        const auto strips = [](int count, bool horizontal) {
            Paths64 result;
            const Nm end = count * 200000;
            for (int i = 0; i < count; ++i) {
                const Nm at = i * 200000;
                const Nm next = at + 100000;
                if (horizontal)
                    result.push_back({ point(0, at), point(end, at), point(end, next),
                                       point(0, next) });
                else
                    result.push_back({ point(at, 0), point(next, 0), point(next, end),
                                       point(at, end) });
            }
            return result;
        };
        const auto both = [&strips](int count) {
            Paths64 result = strips(count, true);
            const Paths64 other = strips(count, false);
            result.insert(result.end(), other.begin(), other.end());
            return result;
        };
        QCOMPARE(unite(both(20)).size(), size_t(1 + 19 * 19));
        QCOMPARE(intersect(strips(20, true), strips(20, false)).size(), size_t(400));
        QCOMPARE(pieces(both(20)).size(), size_t(1));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, unite(both(1200)));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded,
                                 intersect(strips(1200, true), strips(1200, false)));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, subtract(strips(1200, true), strips(1200, false)));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, pieces(both(1200)));
    }

    void crossingsInOneBandStayWithinBudget()
    {
        // Diagonal strips whose ends share two heights all cross in one of Clipper2's bands.
        const auto strips = [](int count, bool rising) {
            Paths64 result;
            const Nm run = rising ? count * 200000 : -count * 200000;
            for (int i = 0; i < count; ++i) {
                const Nm x = i * 200000 - (rising ? run : 0);
                result.push_back({ point(x, 0), point(x + 100000, 0),
                                   point(x + 100000 + run, 1000000000),
                                   point(x + run, 1000000000) });
            }
            return result;
        };
        const Paths64 a = strips(2000, true);
        const Paths64 b = strips(2000, false);
        Paths64 all = a;
        all.insert(all.end(), b.begin(), b.end());
        QElapsedTimer timer;
        timer.start();
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, unite(all));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, intersect(a, b));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, subtract(a, b));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, pieces(all));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, offset(all, 1000));
        QVERIFY(timer.elapsed() < 2000); // refused before the work, not after
        QVERIFY(!unite(strips(100, true)).empty());
    }

    void offsetsRefuseGrowthBeforehand()
    {
        QElapsedTimer timer;
        timer.start();
        // Few points and two edges across any height, but 40 million points once rounded.
        Paths64 column;
        for (int i = 0; i < 500000; ++i)
            column.push_back(square(0, Nm(i) * 2000, 1000));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, offset(column, 2500000));
        // Within the point budget, but grown squares pile up over one height.
        column.resize(20000);
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, offset(column, 2500000));
        // A dense zigzag as one wide stroke.
        Path64 zigzag;
        for (int i = 0; i < 20000; ++i)
            zigzag.push_back(point(Nm(i % 2) * 1000, Nm(i) * 1000));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, stroke(zigzag, 5000000));
        // Turns just short of a half circle are rounded on both sides: 11 million points.
        Path64 folded;
        for (int i = 0; i < 100000; ++i)
            folded.push_back(point(Nm(i % 2) * 1000000, Nm(i) * 10000));
        QVERIFY_THROWS_EXCEPTION(BudgetExceeded, stroke(folded, 5000000));
        QVERIFY2(timer.elapsed() < 5000, qPrintable(QString::number(timer.elapsed())));
    }

    void offsetsOfDenseBoardsAreAccepted()
    {
        // 100 x 100 round pads at 1.27 mm: as dense as a real board gets.
        Paths64 pads;
        for (int i = 0; i < 10000; ++i)
            pads.push_back(circle(point(Nm(i % 100) * 1270000, Nm(i / 100) * 1270000), 1000000));
        QCOMPARE(offset(pads, 70000).size(), size_t(10000));
        QCOMPARE(offset(pads, 300000).size() > 0, true);
        QCOMPARE(offset(offset(pads, 70000), -70000).size(), size_t(10000));
    }

    void holesSurviveManyPaths()
    {
        // An outer contour, many squares, then its hole, in any order: the hole stays open.
        Path64 hole = square(2000000, 2000000, 1000000);
        std::reverse(hole.begin(), hole.end());
        Paths64 paths{ square(0, 0, 10000000) };
        for (int i = 0; i < 3000; ++i)
            paths.push_back(square(20000000 + Nm(i % 60) * 2000000, Nm(i / 60) * 2000000, 1000000));
        paths.push_back(hole);
        for (int turn = 0; turn < 2; ++turn) {
            const Paths64 united = unite(paths);
            QCOMPARE(united.size(), size_t(3002));
            QCOMPARE(areaMm(united), 3099.0);
            std::reverse(paths.begin(), paths.end());
        }
    }

    void piecesKeepTheirHoles()
    {
        // A ring with an island in its hole, and a square beside it.
        const Paths64 ring = subtract({ square(0, 0, 10000000) },
                                      { square(2000000, 2000000, 6000000) });
        Paths64 all = ring;
        all.push_back(square(4000000, 4000000, 2000000));
        all.push_back(square(20000000, 0, 1000000));
        const auto found = pieces(all);
        QCOMPARE(found.size(), size_t(3));
        QList<double> areas;
        for (const Paths64 &piece : found) {
            QVERIFY(Clipper2Lib::Area(piece.front()) > 0);
            areas.append(areaMm(piece));
        }
        std::sort(areas.begin(), areas.end());
        QCOMPARE(areas, QList<double>({ 1, 4, 64 }));
    }

    void offsetsStayWithinTolerance()
    {
        const Paths64 grown = offset({ square(0, 0, 1000000) }, 200000);
        QCOMPARE(grown.size(), size_t(1));
        const auto edge = Shapes::rectangle(QRectF(0, 0, 1, 1));
        const Path64 &path = grown.front();
        for (size_t i = 0; i < path.size(); ++i) {
            const Point64 a = path[i];
            const Point64 b = path[(i + 1) % path.size()];
            for (double t : { 0.0, 0.25, 0.5 }) {
                const double distance = edge(QPointF(toMm(a.x) + t * toMm(b.x - a.x),
                                                     toMm(a.y) + t * toMm(b.y - a.y)));
                QVERIFY2(distance >= 0.2 - toMm(OffsetTolerance) - 2e-6 && distance <= 0.2 + 2e-6,
                         qPrintable(QString::number(distance, 'f', 7)));
            }
        }
        QVERIFY(offset(grown, -toNm(5)).empty());
        QVERIFY(offset({ }, 1000).empty());
    }

    void strokes()
    {
        const double expected = 2 * 0.5 + M_PI * 0.25 * 0.25;
        const Paths64 line = stroke({ point(0, 0), point(2000000, 0) }, 500000);
        QVERIFY(std::abs(areaMm(line) - expected) < 0.002);
        const Paths64 dot = stroke({ point(0, 0), point(0, 0) }, 500000);
        QCOMPARE(dot.size(), size_t(1));
        QVERIFY(std::abs(areaMm(dot) - M_PI * 0.0625) < 0.002);
    }

    void mirrorKeepsDirection()
    {
        const Paths64 path{ square(1000000, 0, 1000000) };
        const Paths64 turned = mirror(path, 5000000);
        QCOMPARE(areaMm(turned), 1.0);
        QCOMPARE(bounds(turned).left, 8000000);
        QCOMPARE(bounds(turned).right, 9000000);
        QCOMPARE(bounds(translate(path, -1000000, 5)).left, 0);
    }

    void sweepMeasuresClearance()
    {
        // The checker itself: a bit of 0.2 mm passing 0.15 mm from a circle's edge.
        const auto moves = GCodeSweep::moves("G21 G90\nG0 Z2\nG0 X-5 Y0.65\nG1 Z-0.05 F50\n"
                                             "G1 X5 F100 (past it)\nG0 Z2\nG0 X0 Y0\n");
        QCOMPARE(moves.size(), 6);
        const double gap = GCodeSweep::clearance(moves, 0.2, Shapes::circle({ 0, 0 }, 1));
        QVERIFY2(std::abs(gap - 0.05) < 0.0002, qPrintable(QString::number(gap, 'f', 6)));
        const double cut = GCodeSweep::clearance(moves, 0.4, Shapes::circle({ 0, 0 }, 1));
        QVERIFY(cut < -0.049);
        const auto bent = Shapes::arcTrack({ 0, 0 }, 1, 0, M_PI / 2, 0.2);
        QVERIFY(std::abs(bent({ 0, 1.2 }) - 0.1) < 1e-9);
        QVERIFY(std::abs(bent({ 1, -0.5 }) - 0.4) < 1e-9);
    }
};

QTEST_APPLESS_MAIN(TestGeometry)
#include "test_geometry.moc"
