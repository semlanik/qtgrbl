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

#include "excellonparser.h"

#include <QFile>
#include <QtTest>

#include <atomic>

using namespace PcbCam;

class TestExcellonparser : public QObject
{
    Q_OBJECT
private slots:
    void noHoles()
    {
        const QByteArray data("M48\nFMAT,2\nMETRIC\n%\nG90\nG05\nM30\n");
        const auto result = parseExcellon(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 0);
    }

    void referenceBoard()
    {
        QFile file(QByteArray(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-PTH.drl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        const auto result = parseExcellon(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 10);
        for (const Hole &hole : result.value) {
            QCOMPARE(hole.diameter, 650000);
        }

        QFile npthFile(QByteArray(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-NPTH.drl"));
        QVERIFY(npthFile.open(QIODevice::ReadOnly));
        const QByteArray npthData = npthFile.readAll();
        const auto npthResult = parseExcellon(npthData);

        QVERIFY(!npthResult.error);
        QCOMPARE(npthResult.value.size(), 0);
    }

    void lineBreaks()
    {
        const QByteArray data = "M48\n; DRILL file\nFMAT,2\nMETRIC\n"
                                "; #@! TA.AperFunction,Plated,PTH,ComponentDrill\n"
                                "T1C0.650\nT2C1.000\n%\nG90\nG05\nT1\nX135.87Y-44.4\n"
                                "X135.87Y-45.67\nT2\nX1.5Y2.0\nM30\n";
        const auto result = parseExcellon(data);
        const auto crlf = parseExcellon(QByteArray(data).replace("\n", "\r\n"));

        QVERIFY(!result.error);
        QVERIFY(!crlf.error);
        QCOMPARE(result.value.size(), 3);
        QCOMPARE(crlf.value.size(), 3);
        for (qsizetype i = 0; i < 3; ++i) {
            QCOMPARE(crlf.value[i].at, result.value[i].at);
            QCOMPARE(crlf.value[i].diameter, result.value[i].diameter);
            QCOMPARE(crlf.value[i].line, result.value[i].line);
        }
    }

    void refused_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<int>("line");

        const QByteArray Head = "M48\nMETRIC\nT1C0.8\n%\nT1\n";
        QTest::newRow("slot") << Head + QByteArray("X1.0Y1.0G85X2.0Y1.0\n") + "M30\n" << 6;
        QTest::newRow("routed slot") << Head + QByteArray("G00X1.0Y1.0\nM15\nG01X2.0Y1.0\nM16\n")
                + "M30\n" << 6;
        QTest::newRow("undefined tool") << Head + QByteArray("T7\n") + "M30\n" << 6;
        QTest::newRow("integers but no format") << Head + QByteArray("X1500Y2000\n") + "M30\n" << 6;
        QTest::newRow("bad coordinate") << Head + QByteArray("X1.0Yabc\n") + "M30\n" << 6;
        QTest::newRow("text after a coordinate") << Head + QByteArray("X1.0Y1.0Z5\n") + "M30\n"
                                                 << 6;
        QTest::newRow("text inside a coordinate") << Head + QByteArray("X1.0 Y1.0\n") + "M30\n"
                                                  << 6;
        QTest::newRow("two points") << Head + QByteArray("X1.0.5Y1.0\n") + "M30\n" << 6;
        QTest::newRow("hole in the header")
            << QByteArray("M48\nMETRIC\nT1C0.8\nX1.0Y1.0\n%\nM30\n") << 4;
        QTest::newRow("incremental mode") << Head + QByteArray("G91\n") + "M30\n" << 6;
        QTest::newRow("rout") << Head + QByteArray("R5X1.0\n") + "M30\n" << 6;
        QTest::newRow("over 2 m") << Head + QByteArray("X2000.1Y0.0\n") + "M30\n" << 6;
        QTest::newRow("exponent") << Head + QByteArray("X1e30Y0.0\n") + "M30\n" << 6;
        QTest::newRow("overflow") << Head + QByteArray("X99999999999999999999.0Y0.0\n") + "M30\n"
                                  << 6;
        QTest::newRow("unknown command") << Head + QByteArray("HELLO\n") + "M30\n" << 6;
        QTest::newRow("M72 in a metric file") << Head + QByteArray("M72\nX1.0Y1.0\n") + "M30\n"
                                              << 6;
        QTest::newRow("M71 in an inch file")
            << QByteArray("M48\nINCH\nT1C0.03\n%\nM71\nT1\nX1.0Y1.0\nM30\n") << 5;
        QTest::newRow("two units") << QByteArray("M48\nMETRIC\nT1C0.8\nINCH\n%\nM30\n") << 4;
        QTest::newRow("very long line") << Head + QByteArray("T1A") + QByteArray(2000000, '1')
                + "!\nM30\n" << 6;
        QTest::newRow("no unit") << QByteArray("M48\nT1C0.8\n%\nT1\nX1.0Y1.0\nM30\n") << 0;
        QTest::newRow("zero diameter") << QByteArray("M48\nMETRIC\nT1C0\n%\nM30\n") << 3;
        QTest::newRow("no tool selected")
            << QByteArray("M48\nMETRIC\nT1C0.8\n%\nX1.0Y1.0\nM30\n") << 5;
        QTest::newRow("no M30") << QByteArray("M48\nMETRIC\nT1C0.8\n%\nT1\nX1.0Y1.0\n") << 0;
        QTest::newRow("empty") << QByteArray() << 0;
    }

    void refused()
    {
        QFETCH(QByteArray, data);
        QFETCH(int, line);

        const auto result = parseExcellon(data);

        QVERIFY(result.error);
        QVERIFY(!result.error->message.isEmpty());
        if (line != 0) {
            if (QTest::currentDataTag() == QByteArray("routed slot")) {
                QVERIFY(result.error->line >= 6 && result.error->line <= 8);
            } else {
                QCOMPARE(result.error->line, line);
            }
        }
    }

    void kicadMetric()
    {
        const QByteArray data("M48\n; DRILL file\nFMAT,2\nMETRIC\n"
                              "; #@! TA.AperFunction,Plated,PTH,ComponentDrill\n"
                              "T1C0.650\nT2C1.000\n%\nG90\nG05\nT1\n"
                              "X135.87Y-44.4\nX135.87Y-45.67\nT2\nX1.5Y2.0\nM30\n");
        const auto result = parseExcellon(data);
        QVERIFY(!result.error);
        const auto &holes = result.value;
        QCOMPARE(holes.size(), 3);
        QVERIFY(holes[0].at == point(135870000, -44400000));
        QCOMPARE(holes[0].diameter, 650000);
        QCOMPARE(holes[0].line, 12);
        QCOMPARE(holes[2].diameter, 1000000);
    }

    void kicadInch()
    {
        const QByteArray data("M48\nFMAT,2\nINCH\nT1C0.0394\n%\nG90\nG05\nT1\n"
                              "X1.0Y-0.5\nM30\n");
        const auto result = parseExcellon(data);
        QVERIFY(!result.error);
        const auto &holes = result.value;
        QCOMPARE(holes.size(), 1);
        QVERIFY(holes[0].at == point(25400000, -12700000));
        QCOMPARE(holes[0].diameter, 1000760);
    }

    void integerFormat()
    {
        const QByteArray tz("M48\n;FILE_FORMAT=3:3\nMETRIC,TZ\nT1C0.8\n%\nT1\nX1500Y-2000\nM30\n");
        const auto tzResult = parseExcellon(tz);

        QVERIFY(!tzResult.error);
        QCOMPARE(tzResult.value.size(), 1);
        QVERIFY(tzResult.value[0].at == point(1500000, -2000000));

        const QByteArray lz("M48\n;FILE_FORMAT=3:3\nMETRIC,LZ\nT1C0.8\n%\nT1\nX0015Y-002\nM30\n");
        const auto lzResult = parseExcellon(lz);

        QVERIFY(!lzResult.error);
        QCOMPARE(lzResult.value.size(), 1);
        QVERIFY(lzResult.value[0].at == point(1500000, -2000000));
    }

    void integerInches()
    {
        const auto result = parseExcellon("M48\n;FILE_FORMAT=2:4\nINCH,TZ\nT1C0.0394\n%\nT1\n"
                                          "X10000Y-5000\nY5000\nM30\n");
        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 2);
        QCOMPARE(result.value[0].at, point(25400000, -12700000));
        QCOMPARE(result.value[1].at, point(25400000, 12700000));
    }

    // The unit may also come as M71 (mm) or M72 (inches).
    void unitCommands()
    {
        const auto metric = parseExcellon("M48\nMETRIC\nM71\nT1C0.8\n%\nM71\nT1\nX1.0Y2.0\nM30\n");
        QVERIFY(!metric.error);
        QCOMPARE(metric.value.size(), 1);
        QCOMPARE(metric.value[0].at, point(1000000, 2000000));
        const auto inch = parseExcellon("M48\nM72\nT1C0.1\n%\nT1\nX1.0Y2.0\nM30\n");
        QVERIFY(!inch.error);
        QCOMPARE(inch.value.size(), 1);
        QCOMPARE(inch.value[0].at, point(25400000, 50800000));
        QCOMPARE(inch.value[0].diameter, 2540000);
    }

    void tooManyHoles()
    {
        QByteArray data = "M48\nMETRIC\nT1C0.8\n%\nT1\n";
        for (int i = 0; i < 200001; ++i)
            data += "X1.0\n";
        const auto result = parseExcellon(data + "M30\n");
        QVERIFY(result.error);
        QCOMPARE(result.error->line, 200006);
    }

    void cancelled()
    {
        std::atomic_bool cancel{ true };
        const auto result = parseExcellon("M48\nMETRIC\nT1C0.8\n%\nT1\nX1.0Y1.0\nM30\n", &cancel);
        QVERIFY(!result.error);
        QVERIFY(result.value.isEmpty());
    }

    // As KiCad ends its files: T0 puts the tool away.
    void toolZero()
    {
        const auto result = parseExcellon("M48\nMETRIC\nT1C0.8\n%\nT1\nX1.0Y1.0\nT0\nM30\n");
        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 1);
        QVERIFY(parseExcellon("M48\nMETRIC\nT1C0.8\n%\nT1\nT0\nX1.0Y1.0\nM30\n").error);
    }

    void modalCoordinates()
    {
        const QByteArray data("M48\nMETRIC\nT1C0.8\n%\nT1\nX1.0Y2.0\nX3.0\nY5.0\nM30\n");
        const auto result = parseExcellon(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 3);
        QVERIFY(result.value[0].at == point(1000000, 2000000));
        QVERIFY(result.value[1].at == point(3000000, 2000000));
        QVERIFY(result.value[2].at == point(3000000, 5000000));
    }
};

QTEST_APPLESS_MAIN(TestExcellonparser)
#include "test_excellonparser.moc"
