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

#include "support/cuts.h"
#include "toolpaths.h"

#include <QtTest>

#include <algorithm>
#include <atomic>
#include <cmath>

using namespace PcbCam;

namespace {
Path64 square(double x, double y, double size)
{
    const Nm left = toNm(x);
    const Nm bottom = toNm(y);
    const Nm right = toNm(x + size);
    const Nm top = toNm(y + size);
    return { point(left, bottom), point(right, bottom), point(right, top), point(left, top) };
}

Path64 squareHole(double x, double y, double size)
{
    Path64 hole = square(x, y, size);
    std::reverse(hole.begin(), hole.end());
    return hole;
}
} // namespace

class TestIsolation : public QObject
{
    Q_OBJECT
private slots:
    void passes()
    {
        const double w = 0.126795;
        const double overlap = 0.25;
        const double step = 2 * w * (1 - overlap);

        IsolationOptions options;
        options.passes = 1;
        CutResult result = isolate({ square(0, 0, 10) }, options);
        QCOMPARE(result.cuts.size(), 1);

        options.passes = 3;
        result = isolate({ square(0, 0, 10) }, options);
        QCOMPARE(result.cuts.size(), 3);

        QList<QRectF> boxes;
        for (const Cut &cut : result.cuts) {
            double left = cut.first().x;
            double right = left;
            double top = cut.first().y;
            double bottom = top;
            for (const Vec3 &p : cut) {
                left = std::min(left, p.x);
                right = std::max(right, p.x);
                top = std::min(top, p.y);
                bottom = std::max(bottom, p.y);
            }
            boxes.append(QRectF(QPointF(left, top), QPointF(right, bottom)));
        }
        std::sort(boxes.begin(), boxes.end(),
                  [](const QRectF &a, const QRectF &b) { return a.width() < b.width(); });

        QCOMPARE(boxes.size(), 3);
        QVERIFY2(std::abs(boxes.first().width() - (10 + w + 0.01)) < 0.0005,
                 qPrintable(QString::number(boxes.first().width(), 'f', 6)));
        for (qsizetype i = 1; i < boxes.size(); ++i) {
            QVERIFY2(std::abs(boxes.at(i).width() - boxes.at(i - 1).width() - step) < 0.001,
                     qPrintable(QString::number(boxes.at(i).width(), 'f', 6)));
            QVERIFY2(std::abs(boxes.at(i).height() - boxes.at(i - 1).height() - step) < 0.001,
                     qPrintable(QString::number(boxes.at(i).height(), 'f', 6)));
        }
    }

    void direction()
    {
        IsolationOptions options;
        CutResult result = isolate({ square(0, 0, 10) }, options);
        QCOMPARE(result.cuts.size(), 1);
        QVERIFY(loopArea(result.cuts.first()) < 0);

        result = isolate({ square(0, 0, 10), squareHole(3, 3, 4) }, options);
        QCOMPARE(result.cuts.size(), 2);
        QList<double> areas;
        for (const Cut &cut : result.cuts)
            areas.append(loopArea(cut));
        std::sort(areas.begin(), areas.end());
        QVERIFY(areas.first() < 0);
        QVERIFY(areas.last() > 0);
    }

    void narrowHoleIsLeft()
    {
        IsolationOptions options;
        CutResult result = isolate({ square(0, 0, 10), squareHole(4, 4, 0.1) }, options);
        QCOMPARE(result.cuts.size(), 1);
        QVERIFY(result.diagnostics.isEmpty());
    }

    void overlappingPassesMerge()
    {
        IsolationOptions options;
        options.passes = 5;
        CutResult result = isolate({ square(0, 0, 1), square(1.5, 0, 1) }, options);
        QVERIFY(result.diagnostics.isEmpty());
        QVERIFY(!result.cuts.isEmpty());

        const QList<GCodeSweep::Move> moves = movesOf(result.cuts);
        const Shapes::Distance first = Shapes::rectangle(QRectF(0, 0, 1, 1));
        const Shapes::Distance second = Shapes::rectangle(QRectF(1.5, 0, 1, 1));
        for (const Shapes::Distance &copper : { first, second }) {
            const double gap = GCodeSweep::clearance(moves, cutWidth(options), copper);
            QVERIFY2(gap >= 0, qPrintable(QString::number(gap, 'f', 6)));
        }
    }

    void emptyCopper()
    {
        IsolationOptions options;
        CutResult result = isolate(Paths64{ }, options);
        QVERIFY(result.cuts.isEmpty());
        QVERIFY(result.diagnostics.isEmpty());
    }

    void cancelled()
    {
        std::atomic_bool cancel{ true };
        IsolationOptions options;
        CutResult result = isolate({ square(0, 0, 10) }, options, &cancel);
        QVERIFY(result.cuts.isEmpty());
        QVERIFY(result.diagnostics.isEmpty());
    }

    void pointBudget()
    {
        IsolationOptions options;
        options.passes = 4;
        Paths64 copper;
        for (int i = 0; i < 1100; ++i)
            copper.push_back(circle(point(0, i * 501 * NmPerMm), 500 * NmPerMm));
        CutResult result = isolate(copper, options);
        QVERIFY(result.cuts.isEmpty());
        QCOMPARE(result.diagnostics.size(), 1);
        QCOMPARE(result.diagnostics.first().severity, Diagnostic::Severity::Error);
    }

    void clearsAnalyticCopper()
    {
        Paths64 parts{ circle(point(0, 0), 2000000) };
        for (const Path64 &path : stroke({ point(3000000, 0), point(6000000, 2000000) }, 300000))
            parts.push_back(path);
        const std::optional<Path64> curved = arc(point(12000000, 0), point(10000000, 2000000),
                                                 point(10000000, 0), false);
        QVERIFY(curved);
        for (const Path64 &path : stroke(*curved, 400000))
            parts.push_back(path);
        // A 1 mm pad with 0.25 mm corners around (0, 5).
        for (const Path64 &path : offset({ square(-0.25, 4.75, 0.5) }, 250000))
            parts.push_back(path);
        const Paths64 copper = unite(parts);

        const Shapes::Distance
            exact = Shapes::any({ Shapes::circle({ 0, 0 }, 2),
                                  Shapes::track({ 3, 0 }, { 6, 2 }, 0.3),
                                  Shapes::roundedRectangle(QRectF(-0.5, 4.5, 1, 1), 0.25),
                                  Shapes::arcTrack({ 10, 0 }, 2, 0, M_PI / 2, 0.4) });

        for (int passes : { 1, 3 }) {
            IsolationOptions options;
            options.passes = passes;
            const CutResult result = isolate(copper, options);
            QVERIFY(!result.cuts.isEmpty());
            const double gap = GCodeSweep::clearance(movesOf(result.cuts), cutWidth(options),
                                                     exact);
            QVERIFY2(gap >= 0, qPrintable(QString::number(gap, 'f', 6)));
            QVERIFY2(gap < 0.011, qPrintable(QString::number(gap, 'f', 6)));
        }
    }

    void closedAtDepth()
    {
        IsolationOptions options;
        const CutResult result = isolate({ square(0, 0, 10) }, options);
        QVERIFY(!result.cuts.isEmpty());
        for (const Cut &cut : result.cuts) {
            QVERIFY(cut.size() > 3);
            QCOMPARE(cut.first().x, cut.last().x);
            QCOMPARE(cut.first().y, cut.last().y);
            QCOMPARE(cut.first().z, cut.last().z);
            for (const Vec3 &p : cut)
                QCOMPARE(p.z, -0.05);
        }
    }
};

QTEST_APPLESS_MAIN(TestIsolation)
#include "test_isolation.moc"
