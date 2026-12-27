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

#include "gerberparser.h"
#include "support/areas.h"

#include <QFile>
#include <QtTest>

#include <cmath>

using namespace PcbCam;

namespace {
// A complete file in mm, coordinates in nm; the body starts on line 4.
QByteArray gerber(QByteArrayView body)
{
    return "%FSLAX46Y46*%\n%MOMM*%\n%LPD*%\n" + body + "M02*\n";
}
} // namespace

class TestGerberparser : public QObject
{
    Q_OBJECT
private slots:
    void drawFlash()
    {
        const QByteArray data = gerber("%ADD10C,1.000000*%\nD10*\nX2000000Y3000000D03*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.copper.size(), 1);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 0.785398) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        const Rect64 box = bounds(result.value.copper);
        QCOMPARE((box.left + box.right) / 2, 2 * NmPerMm);
        QCOMPARE((box.top + box.bottom) / 2, 3 * NmPerMm);
        QVERIFY(result.value.strokes.isEmpty());
        QVERIFY(!result.value.hasRegions);
    }

    void drawStroke()
    {
        const QByteArray
            data = gerber("%ADD10C,0.500000*%\nD10*\nX0Y0D02*\nG01*\nX2000000Y0D01*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 1.196350) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        QCOMPARE(result.value.strokes.size(), 1);
        const Stroke &stroke = result.value.strokes.first();
        QCOMPARE(stroke.path.size(), 2);
        QCOMPARE(stroke.path[0], point(0, 0));
        QCOMPARE(stroke.path[1], point(2000000, 0));
        QCOMPARE(stroke.width, 500000);
        QCOMPARE(stroke.line, 8);
    }

    void drawModalCoordinates()
    {
        const QByteArray
            data = gerber("%ADD10C,0.500000*%\nD10*\nX1000000Y2000000D02*\nG01*\nX3000000D01*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.strokes.size(), 1);
        const Stroke &stroke = result.value.strokes.first();
        QCOMPARE(stroke.path.size(), 2);
        QCOMPARE(stroke.path[0], point(1000000, 2000000));
        QCOMPARE(stroke.path[1], point(3000000, 2000000));
    }

    void drawRectangleAperture()
    {
        const QByteArray data = gerber("%ADD10R,1.000000X1.000000*%\nD10*\nX0Y0D02*\nG01*"
                                       "\nX2000000Y2000000D01*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 5.0) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        const Rect64 box = bounds(result.value.copper);
        QCOMPARE(box.left, -500000);
        QCOMPARE(box.right, 2500000);
        QCOMPARE(box.top, -500000);
        QCOMPARE(box.bottom, 2500000);
    }

    void drawMacroAperture()
    {
        const QByteArray data = gerber("%AMBOX*\n21,1,$1,$2,0,0,0*%\n"
                                       "%ADD10BOX,2.000000X1.000000*%\nD10*\nX0Y0D03*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 2.0) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
    }

    void drawArc()
    {
        const QByteArray data = gerber("%ADD10C,0.200000*%\nD10*\nX1000000Y0D02*\n"
                                       "G75*\nG03*\nX0Y1000000I-1000000J0D01*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 0.345575) < 0.002,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        const Rect64 box = bounds(result.value.copper);
        QVERIFY2(std::abs(box.right - 1100000) < 5000,
                 qPrintable(QString::number(toMm(box.right), 'f', 6)));
        QVERIFY2(std::abs(box.bottom - 1100000) < 5000,
                 qPrintable(QString::number(toMm(box.bottom), 'f', 6)));
        QVERIFY(box.top >= -105000);
    }

    // The same quarter as drawArc(), drawn the other way.
    void drawClockwiseArc()
    {
        const Parsed<GerberImage>
            result = parseGerber(gerber("%ADD10C,0.200000*%\nD10*\nX0Y1000000D02*"
                                        "\nG75*\nG02*\nX1000000Y0I0J-1000000D01*\n"));
        QVERIFY(!result.error);
        QVERIFY(std::abs(areaMm(result.value.copper) - 0.345575) < 0.002);
        const Rect64 box = bounds(result.value.copper);
        QVERIFY(std::abs(box.right - 1100000) < 5000);
        QVERIFY(std::abs(box.bottom - 1100000) < 5000);
        QVERIFY(box.left >= -105000 && box.top >= -105000);
    }

    void drawFullCircle()
    {
        const QByteArray data = gerber("%ADD10C,0.200000*%\nD10*\nX1000000Y0D02*\n"
                                       "G75*\nG03*\nX1000000Y0I-1000000J0D01*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.copper.size(), 2);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 1.256637) < 0.005,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
    }

    void drawInches()
    {
        const QByteArray
            data = "%FSLAX24Y24*%\n%MOIN*%\n%ADD10C,0.100000*%\nD10*\nX10000Y0D03*\nM02*\n";
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        const Rect64 box = bounds(result.value.copper);
        QCOMPARE((box.left + box.right) / 2, 25 * NmPerMm + 400000);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 5.067) < 0.02,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
    }

    void drawOldStyleSelect()
    {
        const QByteArray data = gerber("%ADD10C,1.000000*%\nG54D10*\nX2000000Y3000000D03*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.copper.size(), 1);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 0.785398) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        const Rect64 box = bounds(result.value.copper);
        QCOMPARE((box.left + box.right) / 2, 2 * NmPerMm);
        QCOMPARE((box.top + box.bottom) / 2, 3 * NmPerMm);
        QVERIFY(result.value.strokes.isEmpty());
        QVERIFY(!result.value.hasRegions);
    }

    void regionContours()
    {
        const QByteArray
            data = gerber("G36*\nX0Y0D02*\nG01*\nX4000000Y0D01*\nX4000000Y4000000D01*\n"
                          "X0Y4000000D01*\nX0Y0D01*\n"
                          "X10000000Y0D02*\nX11000000Y0D01*\nX11000000Y1000000D01*\n"
                          "X10000000Y1000000D01*\nX10000000Y0D01*\n"
                          "G37*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.copper.size(), 2);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 17.0) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        QVERIFY(result.value.hasRegions);
        QVERIFY(result.value.strokes.isEmpty());
    }

    void regionWithArc()
    {
        const QByteArray
            data = gerber("G36*\nX1000000Y0D02*\nG75*\nG03*\nX-1000000Y0I-1000000J0D01*\n"
                          "G01*\nX1000000Y0D01*\nG37*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 1.570796) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
    }

    void layerClearInOrder()
    {
        const QByteArray data = gerber("%ADD10R,4.000000X4.000000*%\nD10*\nX0Y0D03*\n"
                                       "%LPC*%\n%ADD11R,2.000000X2.000000*%\nD11*\nX0Y0D03*\n"
                                       "%LPD*%\n%ADD12R,1.000000X1.000000*%\nD12*\nX0Y0D03*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QVERIFY2(std::abs(areaMm(result.value.copper) - 13.0) < 0.01,
                 qPrintable(QString::number(areaMm(result.value.copper), 'f', 6)));
        QCOMPARE(result.value.copper.size(), 3);
    }

    void layerFileFunction()
    {
        const QByteArray data = gerber("%TF.FileFunction,Copper,L1,Top*%\n"
                                       "%TF.FilePolarity,Positive*%\n"
                                       "%TA.AperFunction,Conductor*%\n"
                                       "%TO.N,GND*%\n"
                                       "%TD*%\n"
                                       "G04 text*\n");
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(!result.error);
        QCOMPARE(result.value.fileFunction, QString("Copper,L1,Top"));
    }

    void layerReferenceBoard()
    {
        const QString copperPath = QString::fromUtf8(PCB_DATA_DIR)
            + "/rotary_sensor/rotary_sensor-F_Cu.gtl";
        QFile copperFile(copperPath);
        QVERIFY(copperFile.open(QIODevice::ReadOnly));
        const Parsed<GerberImage> copper = parseGerber(copperFile.readAll());
        QVERIFY(!copper.error);
        QVERIFY(!copper.value.copper.empty());
        QVERIFY(copper.value.hasRegions);
        QVERIFY(copper.value.fileFunction.startsWith("Copper,L1"));

        const QString outlinePath = QString::fromUtf8(PCB_DATA_DIR)
            + "/rotary_sensor/rotary_sensor-Edge_Cuts.gm1";
        QFile outlineFile(outlinePath);
        QVERIFY(outlineFile.open(QIODevice::ReadOnly));
        const Parsed<GerberImage> outline = parseGerber(outlineFile.readAll());
        QVERIFY(!outline.error);
        QCOMPARE(outline.value.strokes.size(), 7);
    }
};

QTEST_APPLESS_MAIN(TestGerberparser)
#include "test_gerberparser.moc"
