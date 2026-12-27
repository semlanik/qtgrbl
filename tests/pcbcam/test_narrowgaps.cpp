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

#include <QtTest>

#include <atomic>

#include <cmath>

using namespace PcbCam;

namespace {
Path64 box(double x, double y, double w, double h)
{
    const Nm x0 = toNm(x);
    const Nm y0 = toNm(y);
    const Nm x1 = toNm(x + w);
    const Nm y1 = toNm(y + h);
    return Path64{ point(x0, y0), point(x1, y0), point(x1, y1), point(x0, y1) };
}

IsolationOptions cut(double width)
{
    IsolationOptions options;
    options.angle = 0;
    options.tipDiameter = width;
    return options;
}
} // namespace

class TestNarrowgaps : public QObject
{
    Q_OBJECT
private slots:
    void twoPieces_data()
    {
        QTest::addColumn<double>("gap");
        QTest::addColumn<double>("width");
        QTest::addColumn<int>("count");

        QTest::newRow("0.27 at 0.127") << 0.27 << 0.127 << 0;
        QTest::newRow("0.27 at 0.3") << 0.27 << 0.3 << 1;
        QTest::newRow("0.27 at 0.25") << 0.27 << 0.25 << 0;
        QTest::newRow("0.27 at 0.265") << 0.27 << 0.265 << 1;
    }

    void twoPieces()
    {
        QFETCH(double, gap);
        QFETCH(double, width);
        QFETCH(int, count);

        const Paths64 copper{ box(0, 0, 5, 5), box(5 + gap, 0, 5, 5) };
        const QList<Diagnostic> diagnostics = narrowGaps(copper, cut(width));
        QCOMPARE(diagnostics.size(), count);

        for (const Diagnostic &diagnostic : diagnostics) {
            QCOMPARE(diagnostic.severity, Diagnostic::Severity::Warning);
            QVERIFY(diagnostic.at.has_value());
            QVERIFY(!diagnostic.message.isEmpty());

            const double x = diagnostic.at->x();
            const double y = diagnostic.at->y();
            QVERIFY(x >= 5 - width);
            QVERIFY(x <= 5 + gap + width);
            QVERIFY(y >= -width);
            QVERIFY(y <= 5 + width);
        }
    }

    void cancelled()
    {
        const Paths64 copper{ box(0, 0, 5, 5), box(5.1, 0, 5, 5) };
        std::atomic_bool cancel{ false };
        QCOMPARE(narrowGaps(copper, cut(0.3), &cancel).size(), 1);
        cancel = true;
        QVERIFY(narrowGaps(copper, cut(0.3), &cancel).isEmpty());
    }

    void threeInARow()
    {
        const Paths64 copper{ box(0, 0, 5, 5), box(5.1, 0, 5, 5), box(10.2, 0, 5, 5) };
        const QList<Diagnostic> diagnostics = narrowGaps(copper, cut(0.3));

        QCOMPARE(diagnostics.size(), 2);
        for (const Diagnostic &diagnostic : diagnostics) {
            QCOMPARE(diagnostic.severity, Diagnostic::Severity::Warning);
            QVERIFY(diagnostic.at.has_value());
            QVERIFY(!diagnostic.message.isEmpty());
        }
    }

    void enclosedOpening()
    {
        const Paths64 copper = subtract(Paths64{ box(0, 0, 10, 10) },
                                        Paths64{ box(4, 4, 0.2, 0.2) });

        const QList<Diagnostic> wide = narrowGaps(copper, cut(0.3));
        QCOMPARE(wide.size(), 1);
        QCOMPARE(wide.first().severity, Diagnostic::Severity::Warning);
        QVERIFY(wide.first().at.has_value());
        QVERIFY(!wide.first().message.isEmpty());
        QVERIFY2(std::abs(wide.first().at->x() - 4.1) < 0.2,
                 qPrintable(QString::number(wide.first().at->x(), 'f', 6)));
        QVERIFY2(std::abs(wide.first().at->y() - 4.1) < 0.2,
                 qPrintable(QString::number(wide.first().at->y(), 'f', 6)));

        const QList<Diagnostic> narrow = narrowGaps(copper, cut(0.1));
        QCOMPARE(narrow.size(), 0);
    }

    void slotInOnePiece()
    {
        const Paths64 copper = subtract(Paths64{ box(0, 0, 10, 10) }, Paths64{ box(4, 5, 0.2, 5) });

        const QList<Diagnostic> wide = narrowGaps(copper, cut(0.3));
        QCOMPARE(wide.size(), 1);
        QCOMPARE(wide.first().severity, Diagnostic::Severity::Warning);
        QVERIFY(wide.first().at.has_value());
        QVERIFY(!wide.first().message.isEmpty());
        QVERIFY(wide.first().at->x() >= 3.8);
        QVERIFY(wide.first().at->x() <= 4.4);
        QVERIFY(wide.first().at->y() >= 4.8);
        QVERIFY(wide.first().at->y() <= 10.2);

        const QList<Diagnostic> narrow = narrowGaps(copper, cut(0.1));
        QCOMPARE(narrow.size(), 0);
    }

    void channelInOnePiece()
    {
        const Paths64 copper = subtract(Paths64{ box(0, 0, 10, 10) }, Paths64{ box(3, 3, 3, 3) });
        const Paths64 withMouth = subtract(copper, Paths64{ box(4, 6, 0.2, 4) });

        const QList<Diagnostic> diagnostics = narrowGaps(withMouth, cut(0.3));
        QVERIFY(!diagnostics.isEmpty());

        for (const Diagnostic &diagnostic : diagnostics) {
            QCOMPARE(diagnostic.severity, Diagnostic::Severity::Warning);
            QVERIFY(diagnostic.at.has_value());
            QVERIFY(!diagnostic.message.isEmpty());
        }
    }

    void sharpCorner()
    {
        const Path64 triangle{ point(toNm(4.5), toNm(10)), point(toNm(5.5), toNm(10)),
                               point(toNm(5), toNm(1)) };
        const Paths64 copper = subtract(Paths64{ box(0, 0, 10, 10) }, Paths64{ triangle });

        const QList<Diagnostic> diagnostics = narrowGaps(copper, cut(0.3));
        QVERIFY(!diagnostics.isEmpty());

        for (const Diagnostic &diagnostic : diagnostics) {
            QCOMPARE(diagnostic.severity, Diagnostic::Severity::Warning);
            QVERIFY(diagnostic.at.has_value());
            QVERIFY(!diagnostic.message.isEmpty());
            QVERIFY(diagnostic.at->y() < 5);
        }
    }

    void ordinaryCorners()
    {
        const Paths64 lShape = unite(Paths64{ box(0, 0, 10, 2), box(0, 0, 2, 10) });
        const Paths64 withHole = subtract(Paths64{ box(0, 0, 10, 10) }, Paths64{ box(3, 3, 3, 3) });

        QVERIFY(narrowGaps(lShape, cut(0.3)).isEmpty());
        QVERIFY(narrowGaps(withHole, cut(0.3)).isEmpty());
    }

    // Two tracks that meet at 45 degrees, as on every board.
    void acuteTracks()
    {
        const Paths64 straight = stroke({ point(0, 0), point(toNm(10), 0) }, toNm(0.5));
        const Paths64 slanted = stroke({ point(0, 0), point(toNm(7), toNm(7)) }, toNm(0.5));
        const Paths64 copper = unite({ straight.front(), slanted.front() });
        QCOMPARE(copper.size(), 1);
        for (const double width : { 0.1, 0.127, 0.3 })
            QVERIFY(narrowGaps(copper, cut(width)).isEmpty());
    }

    void shortNotch()
    {
        const Paths64 copper = subtract(Paths64{ box(0, 0, 10, 10) },
                                        Paths64{ box(5, 9.9, 0.05, 0.1) });

        QVERIFY(narrowGaps(copper, cut(0.3)).isEmpty());
    }

    void emptyCopper() { QVERIFY(narrowGaps(Paths64{ }, cut(0.3)).isEmpty()); }
};

QTEST_APPLESS_MAIN(TestNarrowgaps)
#include "test_narrowgaps.moc"
