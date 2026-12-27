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

#include "aperture.h"
#include "support/areas.h"

#include <QtTest>

#include <cmath>

using namespace PcbCam;

class TestAperture : public QObject
{
    Q_OBJECT
private slots:
    void standardShapes_data()
    {
        QTest::addColumn<char>("type");
        QTest::addColumn<QList<double>>("parameters");
        QTest::addColumn<double>("area");
        QTest::addColumn<double>("width");
        QTest::addColumn<double>("height");

        QTest::newRow("circle") << 'C' << QList<double>{ 1 } << 0.785398 << 1.0 << 1.0;
        QTest::newRow("circle with hole")
            << 'C' << QList<double>{ 1, 0.5 } << 0.589049 << 1.0 << 1.0;
        QTest::newRow("rectangle") << 'R' << QList<double>{ 2, 1 } << 2.0 << 2.0 << 1.0;
        QTest::newRow("rectangle with hole")
            << 'R' << QList<double>{ 2, 1, 0.5 } << 1.803650 << 2.0 << 1.0;
        QTest::newRow("oval horizontal") << 'O' << QList<double>{ 3, 1 } << 2.785398 << 3.0 << 1.0;
        QTest::newRow("oval vertical") << 'O' << QList<double>{ 1, 3 } << 2.785398 << 1.0 << 3.0;
        QTest::newRow("oval with hole")
            << 'O' << QList<double>{ 3, 1, 0.5 } << 2.589049 << 3.0 << 1.0;
        QTest::newRow("polygon with hole")
            << 'P' << QList<double>{ 2, 4, 0, 0.5 } << 1.803650 << 2.0 << 2.0;
        QTest::newRow("oval circle") << 'O' << QList<double>{ 1, 1 } << 0.785398 << 1.0 << 1.0;
        QTest::newRow("polygon square") << 'P' << QList<double>{ 2, 4 } << 2.0 << 2.0 << 2.0;
        QTest::newRow("polygon rotated")
            << 'P' << QList<double>{ 2, 4, 45 } << 2.0 << 1.414214 << 1.414214;
        QTest::newRow("polygon hexagon")
            << 'P' << QList<double>{ 2, 6 } << 2.598076 << 2.0 << 1.732051;
    }

    void standardShapes()
    {
        QFETCH(char, type);
        QFETCH(QList<double>, parameters);
        QFETCH(double, area);
        QFETCH(double, width);
        QFETCH(double, height);

        const auto result = standardAperture(type, parameters);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));
        const auto &aperture = result.value;

        const double gotArea = areaMm(aperture.shape);
        QVERIFY2(std::abs(gotArea - area) < 0.01, qPrintable(QString::number(gotArea, 'f', 6)));

        const Rect64 box = bounds(aperture.shape);
        const double gotWidth = toMm(box.right - box.left);
        const double gotHeight = toMm(box.bottom - box.top);
        QVERIFY2(std::abs(gotWidth - width) < 0.005, qPrintable(QString::number(gotWidth, 'f', 6)));
        QVERIFY2(std::abs(gotHeight - height) < 0.005,
                 qPrintable(QString::number(gotHeight, 'f', 6)));
        QVERIFY2(std::abs(toMm(box.left) + toMm(box.right)) < 0.005,
                 qPrintable(QString::number(toMm(box.left) + toMm(box.right), 'f', 6)));
        QVERIFY2(std::abs(toMm(box.top) + toMm(box.bottom)) < 0.005,
                 qPrintable(QString::number(toMm(box.top) + toMm(box.bottom), 'f', 6)));
    }

    void standardDrawingKinds()
    {
        {
            const auto result = standardAperture('C', { 1 });
            QVERIFY(!result.error);
            QVERIFY(result.value.circleDiameter);
            QCOMPARE(*result.value.circleDiameter, NmPerMm);
            QVERIFY(!result.value.rectangle);
        }
        {
            const auto result = standardAperture('C', { 1, 0.5 });
            QVERIFY(!result.error);
            QVERIFY(!result.value.circleDiameter);
            QVERIFY(!result.value.rectangle);
        }
        {
            const auto result = standardAperture('R', { 2, 1 });
            QVERIFY(!result.error);
            QVERIFY(!result.value.circleDiameter);
            QVERIFY(result.value.rectangle);
            const QPair<Nm, Nm> expectedRectangle(2000000, 1000000);
            QCOMPARE(*result.value.rectangle, expectedRectangle);
        }
        {
            const auto result = standardAperture('R', { 2, 1, 0.5 });
            QVERIFY(!result.error);
            QVERIFY(!result.value.circleDiameter);
            QVERIFY(!result.value.rectangle);
        }
        {
            const auto result = standardAperture('O', { 3, 1 });
            QVERIFY(!result.error);
            QVERIFY(!result.value.circleDiameter);
            QVERIFY(!result.value.rectangle);
        }
        {
            const auto result = standardAperture('P', { 2, 4 });
            QVERIFY(!result.error);
            QVERIFY(!result.value.circleDiameter);
            QVERIFY(!result.value.rectangle);
        }
    }

    void standardErrors_data()
    {
        QTest::addColumn<char>("type");
        QTest::addColumn<QList<double>>("parameters");

        QTest::newRow("circle no parameters") << 'C' << QList<double>{ };
        QTest::newRow("circle negative") << 'C' << QList<double>{ -1 };
        QTest::newRow("circle hole not smaller") << 'C' << QList<double>{ 1, 2 };
        QTest::newRow("rectangle too few parameters") << 'R' << QList<double>{ 1 };
        QTest::newRow("rectangle zero width") << 'R' << QList<double>{ 0, 1 };
        QTest::newRow("oval too few parameters") << 'O' << QList<double>{ 1 };
        QTest::newRow("polygon too few parameters") << 'P' << QList<double>{ 1 };
        QTest::newRow("polygon too few vertices") << 'P' << QList<double>{ 1, 2 };
        QTest::newRow("polygon too many vertices") << 'P' << QList<double>{ 1, 13 };
        QTest::newRow("polygon fractional vertices") << 'P' << QList<double>{ 1, 4.5 };
        QTest::newRow("unknown type") << 'Z' << QList<double>{ 1 };
        QTest::newRow("circle too large") << 'C' << QList<double>{ 5000 };
    }

    void standardErrors()
    {
        QFETCH(char, type);
        QFETCH(QList<double>, parameters);

        const auto result = standardAperture(type, parameters);
        QVERIFY(result.error);
        QCOMPARE(result.error->line, 0);
    }

    void standardZeroCircle()
    {
        const auto result = standardAperture('C', { 0 });
        QVERIFY(!result.error);
        QVERIFY(result.value.shape.empty());
        QVERIFY(result.value.circleDiameter);
        QCOMPARE(*result.value.circleDiameter, Nm(0));
    }

    void macroPrimitives_data()
    {
        QTest::addColumn<QByteArrayList>("blocks");
        QTest::addColumn<QList<double>>("parameters");
        QTest::addColumn<double>("area");

        QTest::newRow("circle") << QByteArrayList{ QByteArray("1,1,1,0,0") } << QList<double>{ }
                                << 0.785398;
        QTest::newRow("rotated circle")
            << QByteArrayList{ QByteArray("1,1,2,1,0,90") } << QList<double>{ } << 3.141593;
        QTest::newRow("rectangle")
            << QByteArrayList{ QByteArray("20,1,1,0,0,2,0,0") } << QList<double>{ } << 2.0;
        QTest::newRow("rotated rectangle")
            << QByteArrayList{ QByteArray("21,1,2,1,0,0,30") } << QList<double>{ } << 2.0;
        QTest::newRow("triangle repeated first point")
            << QByteArrayList{ QByteArray("4,1,3,0,0,2,0,2,2,0,0,0") } << QList<double>{ } << 2.0;
        QTest::newRow("square") << QByteArrayList{ QByteArray("5,1,4,0,0,2,0") } << QList<double>{ }
                                << 2.0;
        QTest::newRow("comment block")
            << QByteArrayList{ QByteArray("0 a comment"), QByteArray("21,1,2,1,0,0,0") }
            << QList<double>{ } << 2.0;
        QTest::newRow("exposure off cuts circle")
            << QByteArrayList{ QByteArray("21,1,2,2,0,0,0"), QByteArray("1,0,1,0,0") }
            << QList<double>{ } << 3.214602;
        QTest::newRow("exposure off removes only previous")
            << QByteArrayList{ QByteArray("1,0,1,0,0"), QByteArray("21,1,2,2,0,0,0") }
            << QList<double>{ } << 4.0;
        QTest::newRow("parameters")
            << QByteArrayList{ QByteArray("21,1,$1,$2,0,0,0") } << QList<double>{ 2, 3 } << 6.0;
        QTest::newRow("expression")
            << QByteArrayList{ QByteArray("$3=$1x2"), QByteArray("21,1,$3,1,0,0,0") }
            << QList<double>{ 1.5 } << 3.0;
    }

    void macroPrimitives()
    {
        QFETCH(QByteArrayList, blocks);
        QFETCH(QList<double>, parameters);
        QFETCH(double, area);

        const auto result = macroAperture(blocks, parameters, 1.0);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));
        const double gotArea = areaMm(result.value.shape);
        QVERIFY2(std::abs(gotArea - area) < 0.01, qPrintable(QString::number(gotArea, 'f', 6)));
    }

    void macroRotationTurnsAroundOrigin()
    {
        const auto result = macroAperture({ QByteArray("1,1,1,2,0,90") }, { }, 1.0);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));

        const Rect64 box = bounds(result.value.shape);
        QVERIFY2(std::abs(toMm((box.left + box.right) / 2) - 0.0) < 0.005,
                 qPrintable(QString::number(toMm((box.left + box.right) / 2), 'f', 6)));
        QVERIFY2(std::abs(toMm((box.top + box.bottom) / 2) - 2.0) < 0.005,
                 qPrintable(QString::number(toMm((box.top + box.bottom) / 2), 'f', 6)));
    }

    // Turned by 90 degrees about the origin, not about the shape.
    void macroRotations_data()
    {
        QTest::addColumn<QByteArray>("block");
        QTest::addColumn<QRectF>("box"); // left, lowest y, width, height

        QTest::newRow("outline") << QByteArray("4,1,3,0,0,2,0,2,1,0,0,90") << QRectF(-1, 0, 1, 2);
        QTest::newRow("polygon") << QByteArray("5,1,4,3,0,2,90") << QRectF(-1, 2, 2, 2);
        QTest::newRow("line") << QByteArray("20,1,1,0,0,2,0,90") << QRectF(-0.5, 0, 1, 2);
        QTest::newRow("rectangle") << QByteArray("21,1,2,1,3,0,90") << QRectF(-0.5, 2, 1, 2);
    }

    void macroRotations()
    {
        QFETCH(QByteArray, block);
        QFETCH(QRectF, box);
        const auto result = macroAperture({ block }, { }, 1.0);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));
        const Rect64 got = bounds(result.value.shape);
        QVERIFY(std::abs(toMm(got.left) - box.left()) < 0.005);
        QVERIFY(std::abs(toMm(got.right) - box.right()) < 0.005);
        QVERIFY(std::abs(toMm(got.top) - box.top()) < 0.005);
        QVERIFY(std::abs(toMm(got.bottom) - box.bottom()) < 0.005);
    }

    void macroRoundRect()
    {
        const QByteArrayList blocks{ QByteArray("4,1,4,$2,$3,$4,$5,$6,$7,$8,$9,$2,$3,0"),
                                     QByteArray("1,1,$1+$1,$2,$3"),
                                     QByteArray("1,1,$1+$1,$4,$5"),
                                     QByteArray("1,1,$1+$1,$6,$7"),
                                     QByteArray("1,1,$1+$1,$8,$9"),
                                     QByteArray("20,1,$1+$1,$2,$3,$4,$5,0"),
                                     QByteArray("20,1,$1+$1,$4,$5,$6,$7,0"),
                                     QByteArray("20,1,$1+$1,$6,$7,$8,$9,0"),
                                     QByteArray("20,1,$1+$1,$8,$9,$2,$3,0") };
        const QList<double> parameters{ 0.25,  -0.625,  0.3125, -0.625, -0.3125,
                                        0.625, -0.3125, 0.625,  0.3125, 0 };

        const auto result = macroAperture(blocks, parameters, 1.0);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));

        const auto &paths = result.value.shape;
        QCOMPARE(paths.size(), 1);
        if (paths.size() != 1)
            return;

        const Rect64 box = bounds(paths);
        const double gotWidth = toMm(box.right - box.left);
        const double gotHeight = toMm(box.bottom - box.top);
        QVERIFY2(std::abs(gotWidth - 1.75) < 0.005, qPrintable(QString::number(gotWidth, 'f', 6)));
        QVERIFY2(std::abs(gotHeight - 1.125) < 0.005,
                 qPrintable(QString::number(gotHeight, 'f', 6)));

        const double expectedArea = 1.75 * 1.125 - (4 - M_PI) * 0.0625;
        const double gotArea = areaMm(paths);
        QVERIFY2(std::abs(gotArea - expectedArea) < 0.01,
                 qPrintable(QString::number(gotArea, 'f', 6)));
    }

    void macroInches()
    {
        const auto result = macroAperture({ QByteArray("21,1,1,1,0,0,0") }, { }, 25.4);
        QVERIFY2(!result.error, qPrintable(result.error ? result.error->message : QString()));

        const double gotArea = areaMm(result.value.shape);
        QVERIFY2(std::abs(gotArea - 645.16) < 0.1, qPrintable(QString::number(gotArea, 'f', 6)));
    }

    void macroErrors_data()
    {
        QTest::addColumn<QByteArrayList>("blocks");
        QTest::addColumn<QList<double>>("parameters");

        QTest::newRow("thermal") << QByteArrayList{ QByteArray("7,0,0,2,1,0.2,0") }
                                 << QList<double>{ };
        QTest::newRow("unknown primitive")
            << QByteArrayList{ QByteArray("99,1") } << QList<double>{ };
        QTest::newRow("circle too few parameters")
            << QByteArrayList{ QByteArray("1,1") } << QList<double>{ };
        QTest::newRow("non-numeric parameter")
            << QByteArrayList{ QByteArray("1,1,abc,0,0") } << QList<double>{ };
        QTest::newRow("exposure not zero or one")
            << QByteArrayList{ QByteArray("1,2,1,0,0") } << QList<double>{ };
        QTest::newRow("square too few vertices")
            << QByteArrayList{ QByteArray("5,1,2,0,0,2,0") } << QList<double>{ };
        QTest::newRow("polygon missing vertices")
            << QByteArrayList{ QByteArray("4,1,100000,0,0") } << QList<double>{ };
        QTest::newRow("missing parameter")
            << QByteArrayList{ QByteArray("$1") } << QList<double>{ };
        QTest::newRow("invalid assignment")
            << QByteArrayList{ QByteArray("$0=1") } << QList<double>{ };
    }

    void macroErrors()
    {
        QFETCH(QByteArrayList, blocks);
        QFETCH(QList<double>, parameters);

        const auto result = macroAperture(blocks, parameters, 1.0);
        QVERIFY(result.error);
        QCOMPARE(result.error->line, 0);
    }
};

QTEST_APPLESS_MAIN(TestAperture)
#include "test_aperture.moc"
