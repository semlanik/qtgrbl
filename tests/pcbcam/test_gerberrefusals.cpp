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

#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QtTest>

#include <array>

#include <atomic>

using namespace PcbCam;

class TestGerberrefusals : public QObject
{
    Q_OBJECT
private slots:
    void refused_data()
    {
        QTest::addColumn<QByteArray>("data");
        QTest::addColumn<int>("line");

        const QByteArray header = "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,1.000000*%\nD10*\n";
        const QByteArray trailer = "M02*\n";

        auto add = [&](const QByteArray &body, int line = 5) {
            QTest::newRow(body.constData()) << header + body + trailer << line;
        };

        add("G91*\n");
        add("%SRX2Y2I1J1*%\n");
        add("%ABD11*%\n");
        add("%LMX*%\n");
        add("%LR90*%\n");
        add("%LS2*%\n");
        add("%XX1*%\n");
        add("G99*\n");
        add("D99*\n");
        add("%ADD10C,2*%\n");
        add("%ADD9C,1*%\n");
        add("%ADD11NOPE,1*%\n");
        add("%TF.FilePolarity,Negative*%\n");
        add("X2000000001Y0D03*\n");
        add("X1Q2D01*\n");
        add("X1000000Y0D02*\nG74*\nG03*\nX0Y1000000I1000000J0D01*\n", 8);
        add("X1000000Y0D02*\nG03*\nX0Y1000000I-1000000J0D01*\n", 7);
        add("X1000000Y0D02*\nG75*\nG03*\nX0Y2000000I-1000000J0D01*\n", 8);
        add("G36*\nX0Y0D03*\nG37*\n", 6);
        add("%ADD11O,2X1*%\nD11*\nX0Y0D02*\nG01*\nX1000000Y0D01*\n", 9);

        add("%ADD11R,1X1*%\nD11*\nX1000000Y0D02*\nG75*\nG03*\nX0Y1000000I-1000000J0D01*\n", 10);

        QTest::newRow("flash before FS")
            << QByteArray("%MOMM*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\nM02*\n") << 4;
        QTest::newRow("no MO") << QByteArray("%FSLAX46Y46*%\n%ADD10C,1*%\nM02*\n") << 2;
        QTest::newRow("trailing FS") << QByteArray("%FSTAX46Y46*%\nM02*\n") << 1;
        QTest::newRow("incremental FS") << QByteArray("%FSLIX46Y46*%\nM02*\n") << 1;
        QTest::newRow("too many digits") << QByteArray("%FSLAX79Y79*%\nM02*\n") << 1;
        QTest::newRow("no M02") << header << 0;
    }

    void refused()
    {
        QFETCH(QByteArray, data);
        QFETCH(int, line);

        const Parsed<GerberImage> result = parseGerber(data);

        QVERIFY(result.error);
        QVERIFY(!result.error->message.isEmpty());
        if (line != 0) {
            QCOMPARE(result.error->line, line);
        }
    }

    void thermalMacro()
    {
        const QByteArray
            data = "%FSLAX46Y46*%\n%MOMM*%\n%AMT*\n7,0,0,2,1,0.2,0*%\n%ADD10T*%\nM02*\n";
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(result.error);
        QVERIFY(!result.error->message.isEmpty());
        QVERIFY2(result.error->line >= 3 && result.error->line <= 5,
                 qPrintable(QString::number(result.error->line)));
    }

    // The line of G36 or that of M02.
    void openRegion()
    {
        const Parsed<GerberImage>
            result = parseGerber("%FSLAX46Y46*%\n%MOMM*%\nG36*\nX0Y0D02*\nX1Y1D01*\nM02*\n");
        QVERIFY(result.error);
        QVERIFY(result.error->line == 3 || result.error->line == 6);
    }

    void defaultTransforms()
    {
        const QByteArray header = "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,1.000000*%\nD10*\n";
        const QByteArray trailer = "M02*\n";

        constexpr std::array<const char *, 5> commands = { "%LMN*%\n", "%LR0*%\n", "%LS1*%\n",
                                                           "%LR0.0*%\n", "%LS1.0*%\n" };

        for (const char *command : commands) {
            const Parsed<GerberImage> result = parseGerber(header + command + trailer);
            QVERIFY(!result.error);
        }
    }

    void truncations()
    {
        QFile file(QString::fromLatin1(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-F_Cu.gtl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        QVERIFY(!data.isEmpty());

        for (int length = 97; length < data.size(); length += 97) {
            const Parsed<GerberImage> result = parseGerber(data.left(length));
            QVERIFY(result.error);
        }
    }

    void mutations()
    {
        QFile file(QString::fromLatin1(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-F_Cu.gtl"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        QVERIFY(!data.isEmpty());

        QRandomGenerator random(1);
        for (int i = 0; i < 500; ++i) {
            QByteArray mutated = data;
            const int position = random.generate() % mutated.size();
            mutated[position] = static_cast<char>(random.generate());
            const Parsed<GerberImage> result = parseGerber(mutated);
            if (result.error) {
                QVERIFY(!result.error->message.isEmpty());
            }
        }
    }

    void pointBudget()
    {
        QByteArray data = "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,1000.000000*%\nD10*\n";
        for (int i = 0; i < 1400; ++i) {
            data += "X0Y0D03*\n";
        }
        data += "M02*\n";

        QElapsedTimer timer;
        timer.start();
        const Parsed<GerberImage> result = parseGerber(data);
        QVERIFY(timer.elapsed() < 5000);

        QVERIFY(result.error);
        QVERIFY(result.error->line > 1000);
    }

    // Points count as they come, not only once a region ends or a stroke has a width.
    void arcBudget_data()
    {
        QTest::addColumn<QByteArray>("start");
        QTest::newRow("region") << QByteArray("G36*\n");
        QTest::newRow("no width") << QByteArray("%ADD11C,0*%\nD11*\n");
    }

    void arcBudget()
    {
        QFETCH(QByteArray, start);
        QByteArray data = "%FSLAX46Y46*%\n%MOMM*%\n" + start + "G75*\nX0Y0D02*\nG02*\n";
        const int last = 2000;
        for (int i = 0; i < last; ++i)
            data += "X0Y0I1000000000J0D01*\n"; // a circle, 2000 chords and more
        const Parsed<GerberImage> result = parseGerber(data + "M02*\n");
        QVERIFY(result.error);
        QVERIFY2(result.error->line > 100 && result.error->line < last,
                 qPrintable(QString::number(result.error->line)));
    }

    void cancelled()
    {
        const QByteArray Header = "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,1.000000*%\nD10*\n";
        const QByteArray data = Header + "X0Y0D02*\nX1000000Y0D01*\nM02*\n";

        std::atomic_bool cancel{ true };
        const Parsed<GerberImage> result = parseGerber(data, &cancel);

        QVERIFY(!result.error);
        QVERIFY(result.value.copper.empty());
    }
};

QTEST_APPLESS_MAIN(TestGerberrefusals)
#include "test_gerberrefusals.moc"
