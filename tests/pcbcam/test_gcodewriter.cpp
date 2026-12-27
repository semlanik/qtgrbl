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

#include <QLocale>
#include <QtTest>

#include <algorithm>
#include <array>

using namespace PcbCam;

namespace {
ProgramSettings boardSettings()
{
    ProgramSettings settings;
    settings.title = "Board";
    settings.safeZ = 2;
    settings.spinUpSeconds = 2;
    settings.spindle = 10000;
    settings.feed = 100;
    settings.plungeFeed = 50;
    return settings;
}

// The program's lines without comments; it must end with a line break.
QByteArrayList commandsOf(const QByteArray &program)
{
    QByteArrayList commands;
    if (!program.endsWith('\n'))
        return commands;
    for (const QByteArray &line : program.chopped(1).split('\n')) {
        if (!line.startsWith('('))
            commands.append(line);
    }
    return commands;
}
} // namespace

class TestGcodewriter : public QObject
{
    Q_OBJECT
private slots:
    void cutProgram()
    {
        const ProgramSettings settings = boardSettings();

        Cut cut;
        cut << Vec3{ 0, 0, -0.05 } << Vec3{ 10, 0, -0.05 } << Vec3{ 10, 5.12345, -0.05 }
            << Vec3{ 0, 0, -0.05 };

        const QByteArray program = writeCuts(QList<Cut>{ cut }, settings);
        const QByteArrayList commands = commandsOf(program);

        const QByteArrayList expected = { QByteArray("G21 G90 G94 G17"),
                                          QByteArray("G0 Z2"),
                                          QByteArray("M3 S10000"),
                                          QByteArray("G4 P2"),
                                          QByteArray("G0 X0 Y0"),
                                          QByteArray("G1 Z-0.05 F50"),
                                          QByteArray("G1 X10 Y0 F100"),
                                          QByteArray("G1 X10 Y5.1235"),
                                          QByteArray("G1 X0 Y0"),
                                          QByteArray("G0 Z2"),
                                          QByteArray("M5") };
        QCOMPARE(commands, expected);
    }

    void depthsInOneCut()
    {
        const ProgramSettings settings = boardSettings();

        Cut cut;
        cut << Vec3{ 0, 0, -0.4 } << Vec3{ 5, 0, -0.4 } << Vec3{ 0, 0, -0.4 } << Vec3{ 0, 0, -0.8 }
            << Vec3{ 5, 0, -0.8 } << Vec3{ 5, 0, -0.5 } << Vec3{ 6, 0, -0.5 };

        const QByteArray program = writeCuts(QList<Cut>{ cut }, settings);
        const QByteArrayList commands = commandsOf(program);

        const QByteArrayList expected = { QByteArray("G1 Z-0.8 F50"), QByteArray("G1 X5 Y0 F100"),
                                          QByteArray("G1 Z-0.5"), QByteArray("G1 X6 Y0") };

        const qsizetype first = commands.indexOf(expected.first());
        QVERIFY(first > 0);
        QCOMPARE(commands.mid(first, expected.size()), expected);
        QVERIFY(!commands.at(first - 1).startsWith("G0"));
    }

    void drillProgram()
    {
        ProgramSettings settings;
        settings.title = "Board";
        settings.safeZ = 2;
        settings.spinUpSeconds = 2;
        settings.spindle = 10000;
        settings.feed = 50;
        settings.plungeFeed = 7;

        const QList<QPointF> holes = { QPointF(1, 2) };
        const QByteArray program = writeDrills(holes, 1.5, 0.6, settings);
        const QByteArrayList commands = commandsOf(program);

        const QByteArrayList expected = { QByteArray("G21 G90 G94 G17"), QByteArray("G0 Z2"),
                                          QByteArray("M3 S10000"),       QByteArray("G4 P2"),
                                          QByteArray("G0 X1 Y2"),        QByteArray("G1 Z-0.6 F50"),
                                          QByteArray("G0 Z2"),           QByteArray("G0 Z-0.4"),
                                          QByteArray("G1 Z-1.2 F50"),    QByteArray("G0 Z2"),
                                          QByteArray("G0 Z-1"),          QByteArray("G1 Z-1.5 F50"),
                                          QByteArray("G0 Z2"),           QByteArray("M5") };
        QCOMPARE(commands, expected);
        QVERIFY(!program.contains("F7"));
    }

    void safeBeforeTravel()
    {
        const ProgramSettings settings = boardSettings();

        Cut first;
        first << Vec3{ 0, 0, -0.05 } << Vec3{ 10, 0, -0.05 } << Vec3{ 0, 0, -0.05 };
        Cut second;
        second << Vec3{ 100, 100, -0.1 } << Vec3{ 110, 100, -0.1 } << Vec3{ 100, 100, -0.1 };

        const QByteArray program = writeCuts(QList<Cut>{ first, second }, settings);
        const QList<QByteArray> lines = program.split('\n');

        QVERIFY(!lines.first().isEmpty());
        double lastZ = 0;
        int travels = 0;
        for (const QByteArray &line : lines) {
            if (line.startsWith('(')) {
                continue;
            }
            if (line.startsWith("G0 Z") || line.startsWith("G1 Z")) {
                const int zStart = line.indexOf('Z') + 1;
                const int zEnd = line.indexOf(' ', zStart);
                const QByteArray zText = zEnd < 0 ? line.mid(zStart)
                                                  : line.mid(zStart, zEnd - zStart);
                lastZ = zText.toDouble();
            }
            if (line.startsWith("G0") && (line.contains('X') || line.contains('Y'))) {
                QCOMPARE(lastZ, 2.0);
                ++travels;
            }
        }
        QCOMPARE(travels, 2);
    }

    void forbiddenWords()
    {
        const ProgramSettings settings = boardSettings();

        Cut cut;
        cut << Vec3{ 0, 0, -0.05 } << Vec3{ 10, 0, -0.05 } << Vec3{ 0, 0, -0.05 };

        const QList<QByteArray> programs = { writeCuts(QList<Cut>{ cut }, settings),
                                             writeDrills(QList<QPointF>{ QPointF(1, 2) }, 1.5, 0.6,
                                                         settings) };
        constexpr std::array<QByteArrayView, 8> forbidden = { "M2",  "M30", "G81", "G83",
                                                              "G64", "M6",  "G2",  "G3" };

        for (const QByteArray &program : programs) {
            QVERIFY(!program.isEmpty());
            const QList<QByteArray> lines = program.split('\n');
            for (const QByteArray &line : lines) {
                const QList<QByteArray> words = line.split(' ');
                for (const QByteArray &word : words) {
                    QVERIFY(std::find(forbidden.begin(), forbidden.end(), QByteArrayView(word))
                            == forbidden.end());
                }
            }
        }
    }

    void noSpindle()
    {
        ProgramSettings settings;
        settings.title = "Board";
        settings.safeZ = 2;
        settings.spinUpSeconds = 2;
        settings.spindle = 0;
        settings.feed = 100;
        settings.plungeFeed = 50;

        Cut cut;
        cut << Vec3{ 0, 0, -0.05 } << Vec3{ 10, 0, -0.05 } << Vec3{ 0, 0, -0.05 };

        const QByteArray noSpindleProgram = writeCuts(QList<Cut>{ cut }, settings);
        const QList<QByteArray> lines = noSpindleProgram.split('\n');
        QVERIFY(noSpindleProgram.contains("G1 X10 Y0"));
        for (const QByteArray &line : lines) {
            QVERIFY(!line.startsWith("M3"));
            QVERIFY(!line.startsWith("M5"));
            QVERIFY(!line.startsWith("G4"));
        }

        settings.spindle = 10000;
        settings.spinUpSeconds = 0;
        const QByteArray noSpinUpProgram = writeCuts(QList<Cut>{ cut }, settings);
        const QList<QByteArray> spinUpLines = noSpinUpProgram.split('\n');
        bool hasM3 = false;
        for (const QByteArray &line : spinUpLines) {
            if (line.startsWith("M3")) {
                hasM3 = true;
            }
            QVERIFY(!line.startsWith("G4"));
        }
        QVERIFY(hasM3);
    }

    void title()
    {
        ProgramSettings settings = boardSettings();
        const QList<Cut> cuts = {
            Cut{ Vec3{ 0, 0, -0.05 }, Vec3{ 10, 0, -0.05 } }
        };
        for (const QString &title :
             { QString::fromUtf8("a(b)c\nM3 S9 \u00e9 $H"), QString(500, 'a') }) {
            settings.title = title;
            const QByteArray program = writeCuts(cuts, settings);
            QVERIFY(program.endsWith('\n'));
            int comments = 0;
            for (const QByteArray &line : program.chopped(1).split('\n')) {
                QVERIFY2(line.size() <= 79, line.constData());
                for (const char c : line)
                    QVERIFY(c >= ' ' && c <= '~');
                if (line.startsWith('(')) {
                    ++comments;
                    QCOMPARE(line.count('('), 1);
                    QCOMPARE(line.count(')'), 1);
                    QVERIFY(line.endsWith(')'));
                } else {
                    QVERIFY(!line.contains("$H"));
                    QVERIFY(!line.contains("S9"));
                }
            }
            // As many lines as the title has, whatever other comments there are.
            settings.title = "x";
            const int others = writeCuts(cuts, settings).count('(') - 1;
            QCOMPARE(comments - others, title.count('\n') + 1);
        }
    }

    void locale()
    {
        const QList<Cut> cuts = {
            Cut{ Vec3{ 0, 0, -0.05 }, Vec3{ 10, 5.12345, -0.05 } }
        };
        const QByteArray expected = writeCuts(cuts, boardSettings());
        QLocale::setDefault(QLocale(QLocale::German));
        const QByteArray program = writeCuts(cuts, boardSettings());
        QLocale::setDefault(QLocale::c());
        QVERIFY(program.contains("Y5.1235"));
        QCOMPARE(program, expected);
    }

    void empty()
    {
        const ProgramSettings settings = boardSettings();

        QVERIFY(writeCuts(QList<Cut>{ }, settings).isEmpty());
        QVERIFY(writeDrills(QList<QPointF>{ }, 1.5, 0.6, settings).isEmpty());

        const QByteArray program = writeCuts(QList<Cut>{ Cut{ } }, settings);
        QVERIFY(program.isEmpty());
    }

    void negativeZero()
    {
        const ProgramSettings settings = boardSettings();

        Cut cut;
        cut << Vec3{ -0.00001, 0, -0.05 };

        const QByteArray program = writeCuts(QList<Cut>{ cut }, settings);
        const QList<QByteArray> lines = program.split('\n');

        bool found = false;
        for (const QByteArray &line : lines) {
            if (line.contains("X0")) {
                found = true;
                QVERIFY(!line.contains("X-0"));
            }
        }
        QVERIFY(found);
    }
};

QTEST_APPLESS_MAIN(TestGcodewriter)
#include "test_gcodewriter.moc"
