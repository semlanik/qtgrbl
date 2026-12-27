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

#include "gerberlexer.h"

#include <QtTest>

using namespace PcbCam;

class TestGerberlexer : public QObject
{
    Q_OBJECT
private slots:
    void plainBlocks()
    {
        const QByteArray data = "G04 hello*\nX1Y2D01*\nM02*\n";
        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 3);

        QCOMPARE(result.value[0].text, QByteArray("G04 hello"));
        QCOMPARE(result.value[0].line, 1);
        QVERIFY(!result.value[0].extended);
        QVERIFY(!result.value[0].first);

        QCOMPARE(result.value[1].text, QByteArray("X1Y2D01"));
        QCOMPARE(result.value[1].line, 2);
        QVERIFY(!result.value[1].extended);
        QVERIFY(!result.value[1].first);

        QCOMPARE(result.value[2].text, QByteArray("M02"));
        QCOMPARE(result.value[2].line, 3);
        QVERIFY(!result.value[2].extended);
        QVERIFY(!result.value[2].first);
    }

    void extendedBlocks()
    {
        const QByteArray data = "%FSLAX46Y46*%\n%ADD10C,1*%\n";
        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 2);

        QCOMPARE(result.value[0].text, QByteArray("FSLAX46Y46"));
        QCOMPARE(result.value[0].line, 1);
        QVERIFY(result.value[0].extended);
        QVERIFY(result.value[0].first);

        QCOMPARE(result.value[1].text, QByteArray("ADD10C,1"));
        QCOMPARE(result.value[1].line, 2);
        QVERIFY(result.value[1].extended);
        QVERIFY(result.value[1].first);
    }

    void macroOverLines()
    {
        const QByteArray data = "%AMBOX*\n0 note*\n21,1,1,1,0,0,0*%\nD10*\n";
        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 4);

        QCOMPARE(result.value[0].text, QByteArray("AMBOX"));
        QCOMPARE(result.value[0].line, 1);
        QVERIFY(result.value[0].extended);
        QVERIFY(result.value[0].first);

        QCOMPARE(result.value[1].text, QByteArray("0 note"));
        QCOMPARE(result.value[1].line, 2);
        QVERIFY(result.value[1].extended);
        QVERIFY(!result.value[1].first);

        QCOMPARE(result.value[2].text, QByteArray("21,1,1,1,0,0,0"));
        QCOMPARE(result.value[2].line, 3);
        QVERIFY(result.value[2].extended);
        QVERIFY(!result.value[2].first);

        QCOMPARE(result.value[3].text, QByteArray("D10"));
        QCOMPARE(result.value[3].line, 4);
        QVERIFY(!result.value[3].extended);
        QVERIFY(!result.value[3].first);
    }

    void twoBlocksOnOneLine()
    {
        const QByteArray data = "G01*X5D02*\n";
        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 2);

        QCOMPARE(result.value[0].text, QByteArray("G01"));
        QCOMPARE(result.value[0].line, 1);
        QVERIFY(!result.value[0].extended);
        QVERIFY(!result.value[0].first);

        QCOMPARE(result.value[1].text, QByteArray("X5D02"));
        QCOMPARE(result.value[1].line, 1);
        QVERIFY(!result.value[1].extended);
        QVERIFY(!result.value[1].first);
    }

    void lineBreaks_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<QByteArray>("text0");
        QTest::addColumn<int>("line0");
        QTest::addColumn<QByteArray>("text1");
        QTest::addColumn<int>("line1");
        QTest::addColumn<QByteArray>("text2");
        QTest::addColumn<int>("line2");

        QTest::newRow("lf") << QByteArray("G04 hello*\nX1Y2D01*\nM02*\n") << QByteArray("G04 hello")
                            << 1 << QByteArray("X1Y2D01") << 2 << QByteArray("M02") << 3;
        QTest::newRow("crlf") << QByteArray("G04 hello*\r\nX1Y2D01*\r\nM02*\r\n")
                              << QByteArray("G04 hello") << 1 << QByteArray("X1Y2D01") << 2
                              << QByteArray("M02") << 3;
        QTest::newRow("cr") << QByteArray("G04 hello*\rX1Y2D01*\rM02*\r") << QByteArray("G04 hello")
                            << 1 << QByteArray("X1Y2D01") << 2 << QByteArray("M02") << 3;
    }

    void lineBreaks()
    {
        QFETCH(QByteArray, data);
        QFETCH(QByteArray, text0);
        QFETCH(int, line0);
        QFETCH(QByteArray, text1);
        QFETCH(int, line1);
        QFETCH(QByteArray, text2);
        QFETCH(int, line2);

        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 3);

        QCOMPARE(result.value[0].text, text0);
        QCOMPARE(result.value[0].line, line0);
        QVERIFY(!result.value[0].extended);
        QVERIFY(!result.value[0].first);

        QCOMPARE(result.value[1].text, text1);
        QCOMPARE(result.value[1].line, line1);
        QVERIFY(!result.value[1].extended);
        QVERIFY(!result.value[1].first);

        QCOMPARE(result.value[2].text, text2);
        QCOMPARE(result.value[2].line, line2);
        QVERIFY(!result.value[2].extended);
        QVERIFY(!result.value[2].first);
    }

    void breakInsideBlock()
    {
        const QByteArray data = "X1\nY2D01*\nM02*";
        const auto result = gerberBlocks(data);

        QVERIFY(!result.error);
        QCOMPARE(result.value.size(), 2);

        QCOMPARE(result.value[0].text, QByteArray("X1Y2D01"));
        QCOMPARE(result.value[0].line, 1);
        QVERIFY(!result.value[0].extended);
        QVERIFY(!result.value[0].first);

        QCOMPARE(result.value[1].text, QByteArray("M02"));
        QCOMPARE(result.value[1].line, 3);
        QVERIFY(!result.value[1].extended);
        QVERIFY(!result.value[1].first);
    }

    void errors_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<int>("line");

        QTest::newRow("unterminated word") << QByteArray("G01*\nX5D02") << 2;
        QTest::newRow("unterminated extended") << QByteArray("G01*\n%FSLAX46Y46*\n") << 2;
        QTest::newRow("missing star") << QByteArray("%FSLAX46Y46%\n") << 1;
        QTest::newRow("percent inside word") << QByteArray("G0%1*") << 1;
    }

    void errors()
    {
        QFETCH(QByteArray, data);
        QFETCH(int, line);

        const auto result = gerberBlocks(data);

        QVERIFY(result.error);
        QCOMPARE(result.error->line, line);
    }

    void empty()
    {
        const auto emptyResult = gerberBlocks(QByteArray());
        QVERIFY(!emptyResult.error);
        QCOMPARE(emptyResult.value.size(), 0);

        const auto blankResult = gerberBlocks(QByteArray("\n\n"));
        QVERIFY(!blankResult.error);
        QCOMPARE(blankResult.value.size(), 0);
    }
};

QTEST_APPLESS_MAIN(TestGerberlexer)
#include "test_gerberlexer.moc"
