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

#include "boardoutline.h"
#include "support/areas.h"

#include <QtTest>

#include <algorithm>
#include <cmath>

using namespace PcbCam;

namespace {
Stroke line(Nm x1, Nm y1, Nm x2, Nm y2)
{
    Stroke stroke;
    stroke.path = { point(x1, y1), point(x2, y2) };
    stroke.width = 100000;
    stroke.line = 1;
    return stroke;
}

QList<Stroke> box(Nm x, Nm y, Nm size)
{
    QList<Stroke> strokes;
    strokes << line(x, y, x + size, y);
    strokes << line(x + size, y, x + size, y + size);
    strokes << line(x + size, y + size, x, y + size);
    strokes << line(x, y + size, x, y);
    return strokes;
}
} // namespace

class TestBoardoutline : public QObject
{
    Q_OBJECT
private slots:
    void arcs()
    {
        QList<Stroke> strokes;
        strokes << line(0, 0, 10 * NmPerMm, 0);
        strokes << line(10 * NmPerMm, 4 * NmPerMm, 0, 4 * NmPerMm);

        auto right = arc(point(10000000, 0), point(10000000, 4000000), point(10000000, 2000000),
                         false);
        auto left = arc(point(0, 4000000), point(0, 0), point(0, 2000000), false);
        QVERIFY(right);
        QVERIFY(left);

        Stroke rightStroke;
        rightStroke.path = *right;
        rightStroke.width = 100000;
        rightStroke.line = 1;
        strokes << rightStroke;

        Stroke leftStroke;
        leftStroke.path = *left;
        leftStroke.width = 100000;
        leftStroke.line = 1;
        strokes << leftStroke;

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        double got = areaMm(result.outline.outer);
        QVERIFY2(std::abs(got - 52.566371) < 0.02, qPrintable(QString::number(got, 'f', 6)));
    }

    void fullCircle()
    {
        auto circlePath = arc(point(5000000, 5000000), point(5000000, 5000000), point(5000000, 0),
                              false);
        QVERIFY(circlePath);

        Stroke stroke;
        stroke.path = *circlePath;
        stroke.width = 100000;
        stroke.line = 1;

        OutlineResult result = boardOutline(QList<Stroke>{ stroke });
        QVERIFY(!result.error);

        double got = areaMm(result.outline.outer);
        QVERIFY2(std::abs(got - 78.5398) < 0.03, qPrintable(QString::number(got, 'f', 6)));
    }

    void cutouts()
    {
        QList<Stroke> strokes = box(0, 0, 20 * NmPerMm);
        strokes << box(2 * NmPerMm, 2 * NmPerMm, 4 * NmPerMm);
        strokes << box(10 * NmPerMm, 10 * NmPerMm, 4 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.cutouts.size(), 2);

        for (const Path64 &contour : result.outline.outer)
            QVERIFY(Clipper2Lib::Area(contour) > 0);
        for (const Path64 &contour : result.outline.cutouts)
            QVERIFY(Clipper2Lib::Area(contour) > 0);
    }

    void islandInCutout()
    {
        QList<Stroke> strokes = box(0, 0, 20 * NmPerMm);
        strokes << box(5 * NmPerMm, 5 * NmPerMm, 10 * NmPerMm);
        strokes << box(8 * NmPerMm, 8 * NmPerMm, 2 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 2);
        QCOMPARE(result.outline.cutouts.size(), 1);

        double outerArea = areaMm(result.outline.outer);
        QVERIFY2(std::abs(outerArea - 404) < 0.01, qPrintable(QString::number(outerArea, 'f', 6)));

        for (const Path64 &contour : result.outline.outer)
            QVERIFY(Clipper2Lib::Area(contour) > 0);
        QVERIFY(Clipper2Lib::Area(result.outline.cutouts.front()) > 0);
    }

    void twoBoards()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        strokes << box(30 * NmPerMm, 0, 10 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 2);
        QCOMPARE(result.outline.cutouts.size(), 0);
    }

    void smallJointsClose()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        strokes.last().path.back() = point(0, 9000);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.cutouts.size(), 0);
    }

    void openOutline()
    {
        QList<Stroke> strokes;
        strokes << line(0, 0, 10 * NmPerMm, 0);
        strokes << line(10 * NmPerMm, 0, 10 * NmPerMm, 10 * NmPerMm);
        strokes << line(10 * NmPerMm, 10 * NmPerMm, 0, 10 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(result.error);

        const Point64 &at = result.at;
        const bool nearFirst = std::abs(toMm(at.x)) < 0.02 && std::abs(toMm(at.y)) < 0.02;
        const bool nearSecond = std::abs(toMm(at.x)) < 0.02 && std::abs(toMm(at.y) - 10) < 0.02;
        QVERIFY(nearFirst || nearSecond);

        strokes = box(0, 0, 10 * NmPerMm);
        strokes.last().path.back() = point(0, 50000);

        result = boardOutline(strokes);
        QVERIFY(result.error);
    }

    // The last line overshoots the first one's start, within the joining distance.
    void overshoot()
    {
        const QList<Stroke> strokes = { line(0, 0, 10 * NmPerMm, 0),
                                        line(10 * NmPerMm, 0, 10 * NmPerMm, 10 * NmPerMm),
                                        line(10 * NmPerMm, 10 * NmPerMm, 0, 10 * NmPerMm),
                                        line(0, 10 * NmPerMm, 5000, -8000) };
        const OutlineResult result = boardOutline(strokes);
        QVERIFY2(!result.error, qPrintable(result.error.value_or(QString())));
        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.outer.front().size(), 4);
    }

    void selfCrossing()
    {
        QList<Stroke> strokes;
        strokes << line(0, 0, 10 * NmPerMm, 10 * NmPerMm);
        strokes << line(10 * NmPerMm, 10 * NmPerMm, 10 * NmPerMm, 0);
        strokes << line(10 * NmPerMm, 0, 0, 10 * NmPerMm);
        strokes << line(0, 10 * NmPerMm, 0, 0);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(result.error);

        QVERIFY(std::abs(toMm(result.at.x) - 5) < 0.1);
        QVERIFY(std::abs(toMm(result.at.y) - 5) < 0.1);
    }

    void crossingContours()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        strokes << box(5 * NmPerMm, 5 * NmPerMm, 10 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(result.error);
    }

    void branch()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        strokes << line(0, 0, 5 * NmPerMm, 5 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(result.error);
    }

    void duplicateStroke()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        strokes << strokes.first();

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.cutouts.size(), 0);

        double got = areaMm(result.outline.outer);
        QVERIFY2(std::abs(got - 100) < 0.01, qPrintable(QString::number(got, 'f', 6)));
    }

    void emptyInput()
    {
        OutlineResult result = boardOutline(QList<Stroke>{ });
        QVERIFY(result.error);
    }

    void rectangle()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);

        OutlineResult result = boardOutline(strokes);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.cutouts.size(), 0);

        double got = areaMm(result.outline.outer);
        QVERIFY2(std::abs(got - 100) < 0.01, qPrintable(QString::number(got, 'f', 6)));
    }

    void anyOrderAndDirection()
    {
        QList<Stroke> strokes = box(0, 0, 10 * NmPerMm);
        std::reverse(strokes[0].path.begin(), strokes[0].path.end());
        std::reverse(strokes[3].path.begin(), strokes[3].path.end());

        QList<Stroke> reordered;
        reordered << strokes[2] << strokes[0] << strokes[3] << strokes[1];

        OutlineResult result = boardOutline(reordered);
        QVERIFY(!result.error);

        QCOMPARE(result.outline.outer.size(), 1);
        QCOMPARE(result.outline.cutouts.size(), 0);

        double got = areaMm(result.outline.outer);
        QVERIFY2(std::abs(got - 100) < 0.01, qPrintable(QString::number(got, 'f', 6)));
    }
};

QTEST_APPLESS_MAIN(TestBoardoutline)
#include "test_boardoutline.moc"
