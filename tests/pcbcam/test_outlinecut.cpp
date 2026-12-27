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

#include "gcodewriter.h"
#include "support/cuts.h"
#include "toolpaths.h"

#include <QtTest>

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace PcbCam;

namespace {
Path64 box(double x, double y, double w, double h)
{
    return Path64{ point(toNm(x), toNm(y)), point(toNm(x + w), toNm(y)),
                   point(toNm(x + w), toNm(y + h)), point(toNm(x), toNm(y + h)) };
}

Outline board(Paths64 outer, Paths64 cutouts = { })
{
    Outline result;
    result.outer = std::move(outer);
    result.cutouts = std::move(cutouts);
    return result;
}

bool same(double a, double b)
{
    return std::abs(a - b) < 0.0001;
}

// The depths at which a cut moves sideways, in the order it reaches them.
QList<double> depthsOf(const Cut &cut)
{
    QList<double> depths;
    for (const GCodeSweep::Move &move : feedMovesOf({ cut })) {
        if (move.from != move.to && (depths.isEmpty() || !same(depths.last(), move.toZ)))
            depths.append(move.toZ);
    }
    return depths;
}
} // namespace

class TestOutlinecut : public QObject
{
    Q_OBJECT
private slots:
    void contourClearsRoundBoard()
    {
        OutlineOptions options;
        const CutResult result = cutOut(board(Paths64{ circle(point(0, 0), 40000000) }), options,
                                        1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QVERIFY(!result.cuts.isEmpty());
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0,
                                                       Shapes::circle({ 0, 0 }, 40));
        QVERIFY2(clearance >= 0 && clearance < 0.011,
                 qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourClearsRoundedBoard()
    {
        const Paths64 outer = offset({ box(3, 3, 24, 14) }, 3 * NmPerMm);
        const Path64 opening = circle(point(15000000, 10000000), 6000000);
        OutlineOptions options;
        options.tabs = 3; // four are too many for the opening
        const CutResult result = cutOut(board(outer, { opening }), options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 2);
        const auto rounded = Shapes::roundedRectangle(QRectF(0, 0, 30, 20), 3);
        const auto hole = Shapes::circle({ 15, 10 }, 6);
        const auto exactBoard = [=](QPointF p) { return std::max(rounded(p), -hole(p)); };
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0, exactBoard);
        QVERIFY2(clearance >= 0 && clearance < 0.011,
                 qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourClearsCutout()
    {
        OutlineOptions options;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 30, 30) },
                                              Paths64{
                                                  circle(point(15000000, 15000000), 10000000) }),
                                        options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QVERIFY(!result.cuts.isEmpty());
        const auto rectangle = Shapes::rectangle(QRectF(0, 0, 30, 30));
        const auto circle = Shapes::circle({ 15, 15 }, 10);
        const auto exactBoard = [=](QPointF p) { return std::max(rectangle(p), -circle(p)); };
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0, exactBoard);
        QVERIFY2(clearance >= 0 && clearance < 0.011,
                 qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourOrderAndDirection()
    {
        OutlineOptions options;
        options.tabs = 0;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 30, 30) },
                                              Paths64{
                                                  circle(point(15000000, 15000000), 10000000) }),
                                        options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 2);
        QVERIFY2(loopArea(result.cuts.at(0)) > 0,
                 qPrintable(QString::number(loopArea(result.cuts.at(0)), 'f', 6)));
        QVERIFY2(loopArea(result.cuts.at(1)) < 0,
                 qPrintable(QString::number(loopArea(result.cuts.at(1)), 'f', 6)));
    }

    // A board in the cut-out of another: cut free first, while it is still held.
    void contourIsland()
    {
        OutlineOptions options;
        options.tabs = 0;
        options.step = 2; // one lap
        const CutResult result = cutOut(board({ box(0, 0, 60, 60), box(20, 20, 20, 20) },
                                              { box(10, 10, 40, 40), box(25, 25, 10, 10) }),
                                        options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 4);
        // Areas inside each path: the cutter runs 0.505 mm beside the contour.
        const double expected[] = { 8.99 * 8.99, -21.01 * 21.01, 38.99 * 38.99, -61.01 * 61.01 };
        for (int i = 0; i < 4; ++i) {
            const double area = loopArea(result.cuts.at(i));
            QVERIFY2(std::abs(area - expected[i]) < 0.3, qPrintable(QString::number(area)));
        }
        const auto ring = [](double size, double hole) {
            const auto outer = Shapes::rectangle(QRectF(30 - size / 2, 30 - size / 2, size, size));
            const auto inner = Shapes::rectangle(QRectF(30 - hole / 2, 30 - hole / 2, hole, hole));
            return [=](QPointF p) { return std::max(outer(p), -inner(p)); };
        };
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0,
                                                       Shapes::any({ ring(60, 40), ring(20, 10) }));
        QVERIFY2(clearance >= 0 && clearance < 0.011,
                 qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourIslandTooClose()
    {
        const CutResult result = cutOut(board({ box(0, 0, 60, 60), box(10.8, 20, 20, 20) },
                                              { box(10, 10, 40, 40) }),
                                        OutlineOptions(), 1.6);
        QVERIFY(result.cuts.isEmpty());
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Error);
    }

    // Neighbours need the cutter's width and Margin between them.
    void contourNeighbours_data()
    {
        QTest::addColumn<double>("gap");
        QTest::addColumn<bool>("fits");
        QTest::newRow("0.991") << 0.991 << false;
        QTest::newRow("the cutter") << 1.0 << false;
        QTest::newRow("1.004") << 1.004 << false;
        QTest::newRow("1.006") << 1.006 << true;
    }

    void contourNeighbours()
    {
        QFETCH(double, gap);
        QFETCH(bool, fits);
        OutlineOptions options;
        options.tabs = 0;
        const CutResult result = cutOut(board({ box(0, 0, 20, 20), box(20 + gap, 0, 20, 20) }),
                                        options, 1.6);
        QCOMPARE(result.cuts.isEmpty(), !fits);
        QCOMPARE(result.diagnostics.isEmpty(), fits);
        if (!fits)
            return;
        const auto boards = Shapes::any({ Shapes::rectangle(QRectF(0, 0, 20, 20)),
                                          Shapes::rectangle(QRectF(20 + gap, 0, 20, 20)) });
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0, boards);
        QVERIFY2(clearance >= 0, qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourDepths()
    {
        OutlineOptions options;
        options.tabs = 0;
        const CutResult result = cutOut(board({ box(0, 0, 30, 30) },
                                              { circle(point(15000000, 15000000), 10000000) }),
                                        options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 2);
        const QList<double> expected = { -0.4, -0.8, -1.2, -1.6, -1.8 };
        for (const Cut &cut : result.cuts) {
            const QList<double> depths = depthsOf(cut);
            QCOMPARE(depths.size(), expected.size());
            for (qsizetype i = 0; i < expected.size(); ++i) {
                QVERIFY2(same(depths.at(i), expected.at(i)),
                         qPrintable(QString::number(depths.at(i), 'f', 6)));
                // One lap at each depth, ending where it began.
                QList<Vec3> lap;
                for (const Vec3 &p : cut) {
                    if (same(p.z, expected.at(i)))
                        lap.append(p);
                }
                QVERIFY(lap.size() > 3);
                QVERIFY(same(lap.first().x, lap.last().x));
                QVERIFY(same(lap.first().y, lap.last().y));
            }
        }
    }

    void contourTooSmallCutout()
    {
        OutlineOptions options;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 30, 30) },
                                              Paths64{ box(10, 10, 0.8, 0.8) }),
                                        options, 1.6);
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Error);
        QVERIFY(result.diagnostics.first().at.has_value());
        QVERIFY(result.cuts.isEmpty());
    }

    void contourLostBranch()
    {
        OutlineOptions options;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 30, 30) },
                                              Paths64{ unite(Paths64{ box(5, 5, 8, 8),
                                                                      box(13, 8, 6, 0.5) }) }),
                                        options, 1.6);
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Warning);
        QVERIFY(result.diagnostics.first().at.has_value());
        const QPointF at = result.diagnostics.first().at.value();
        QVERIFY2(at.x() > 12.5 && at.x() < 19.5, qPrintable(QString::number(at.x(), 'f', 6)));
        QVERIFY2(at.y() > 7.5 && at.y() < 9, qPrintable(QString::number(at.y(), 'f', 6)));
        QCOMPARE(result.cuts.size(), 2);
        // The board as the rectangles around the cut-out: distances to a union are exact
        // outside it, where the bit is.
        const auto exactBoard = Shapes::any({ Shapes::rectangle(QRectF(0, 0, 30, 5)),
                                              Shapes::rectangle(QRectF(0, 13, 30, 17)),
                                              Shapes::rectangle(QRectF(0, 0, 5, 30)),
                                              Shapes::rectangle(QRectF(13, 0, 17, 8)),
                                              Shapes::rectangle(QRectF(13, 8.5, 17, 21.5)),
                                              Shapes::rectangle(QRectF(19, 0, 11, 30)) });
        const double clearance = GCodeSweep::clearance(movesOf(result.cuts), 1.0, exactBoard);
        QVERIFY2(clearance >= 0 && clearance < 0.011,
                 qPrintable(QString::number(clearance, 'f', 6)));
    }

    void contourCancelled()
    {
        OutlineOptions options;
        std::atomic_bool cancel = true;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 30, 30) }), options, 1.6, &cancel);
        QVERIFY(result.cuts.isEmpty());
        QVERIFY(result.diagnostics.isEmpty());
    }

    void contourPointBudget()
    {
        OutlineOptions options;
        options.step = 0.01;
        options.breakthrough = 3;
        options.tabs = 0;
        const CutResult result = cutOut(board(Paths64{ circle(point(0, 0), 1000000000) }), options,
                                        10);
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Error);
        QVERIFY(result.cuts.isEmpty());
    }

    void tabsLeaveMaterial_data()
    {
        QTest::addColumn<double>("breakthrough");
        QTest::newRow("0") << 0.0;
        QTest::newRow("0.2") << 0.2;
        QTest::newRow("1") << 1.0;
    }

    void tabsLeaveMaterial()
    {
        QFETCH(double, breakthrough);
        OutlineOptions options;
        options.breakthrough = breakthrough;
        const CutResult result = cutOut(board({ box(0, 0, 40, 40) }), options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 1);

        // The last lap is what follows the first arrival at the full depth.
        const double full = -(1.6 + breakthrough);
        const QList<GCodeSweep::Move> moves = feedMovesOf(result.cuts);
        qsizetype start = 0;
        while (start < moves.size() && !same(moves.at(start).toZ, full))
            ++start;
        QVERIFY(start < moves.size());

        int stretches = 0;
        double stretch = 0;
        const auto endStretch = [&]() {
            const double length = stretch;
            stretch = 0;
            if (length > 0)
                ++stretches;
            return length == 0 || (length >= 2.99 && length <= 3.01);
        };
        for (qsizetype i = start + 1; i < moves.size(); ++i) {
            const GCodeSweep::Move &move = moves.at(i);
            QVERIFY2(move.toZ < -1.1 + 0.0001, qPrintable(QString::number(move.toZ, 'f', 6)));
            if (same(move.fromZ, -1.1) && same(move.toZ, -1.1)) {
                stretch += Shapes::length(move.to - move.from);
                continue;
            }
            // Away from the tabs, sideways moves are at the full depth.
            QVERIFY(move.from == move.to || (same(move.fromZ, full) && same(move.toZ, full)));
            QVERIFY(endStretch());
        }
        QVERIFY(endStretch());
        QCOMPARE(stretches, 4);
    }

    void tabsOnlyWhereNeeded()
    {
        const CutResult result = cutOut(board({ box(0, 0, 40, 40) }), OutlineOptions(), 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QCOMPARE(result.cuts.size(), 1);

        // The laps above the tab tops are flat: one at -0.4, one at -0.8, then the first with tabs.
        const QList<double> depths = depthsOf(result.cuts.first());
        QVERIFY(depths.size() > 3);
        QVERIFY(same(depths.at(0), -0.4));
        QVERIFY(same(depths.at(1), -0.8));
        for (qsizetype i = 2; i < depths.size(); ++i)
            QVERIFY(depths.at(i) < -1.1 + 0.0001);
    }

    void tabsOff()
    {
        OutlineOptions options;
        options.tabs = 0;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 40, 40) }), options, 1.6);
        QVERIFY2(result.diagnostics.isEmpty(), qPrintable(result.diagnostics.value(0).message));
        QVERIFY(!result.cuts.isEmpty());

        const QList<GCodeSweep::Move> moves = feedMovesOf(result.cuts);
        QVERIFY(!moves.isEmpty());
        for (const GCodeSweep::Move &move : moves) {
            QVERIFY2(std::abs(move.fromZ - -1.1) >= 0.0001 && std::abs(move.toZ - -1.1) >= 0.0001,
                     qPrintable(QString::number(move.toZ, 'f', 6)));
        }
    }

    void tabsDoNotFit()
    {
        // Ten stretches of 3 mm are longer than the whole contour (15.2 mm).
        OutlineOptions options;
        options.tabs = 10;
        const CutResult result = cutOut(board(Paths64{ box(0, 0, 3, 3) }), options, 1.6);
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Warning);
        QCOMPARE(result.cuts.size(), 1);
        const Cut &cut = result.cuts.first();
        QVERIFY(!cut.isEmpty());

        const QList<GCodeSweep::Move> moves = feedMovesOf(result.cuts);
        QVERIFY(!moves.isEmpty());
        for (const GCodeSweep::Move &move : moves) {
            QVERIFY2(std::abs(move.fromZ - -1.1) >= 0.0001 && std::abs(move.toZ - -1.1) >= 0.0001,
                     qPrintable(QString::number(move.toZ, 'f', 6)));
        }
    }
};

QTEST_APPLESS_MAIN(TestOutlinecut)
#include "test_outlinecut.moc"
