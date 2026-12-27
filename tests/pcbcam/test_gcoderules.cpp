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

#include "../testsupport.h"
#include "grblgcodecompensator.h"
#include "grblgcodestatistics.h"
#include "grblheightmap.h"
#include "grbljobrules.h"
#include "grblparsers.h"
#include "pcbjob.h"
#include "support/referenceboard.h"

#include <QtTest>

#include <cmath>

namespace {
PcbCam::Result board(PcbCam::Side side)
{
    PcbCam::Sources sources;
    sources.copper = boardFile(side == PcbCam::Side::Front ? "F_Cu.gtl" : "B_Cu.gbl");
    sources.outline = boardFile("Edge_Cuts.gm1");
    sources.drills = { boardFile("PTH.drl"), boardFile("NPTH.drl") };
    sources.side = side;
    return PcbCam::generate(sources, PcbCam::Options(), nullptr);
}

QtGrbl::GCodeStatistics statisticsOf(const QByteArray &program)
{
    QtGrbl::GCodeStatisticsBuilder builder;
    builder.setFileSize(program.size());
    for (const QByteArray &line : QtGrbl::grblLines(program))
        builder.addLine(line);
    return builder.statistics();
}
} // namespace

class TestGcoderules : public QObject
{
    Q_OBJECT
private slots:
    void accepted_data()
    {
        QTest::addColumn<bool>("back");
        QTest::newRow("front") << false;
        QTest::newRow("back") << true;
    }

    void accepted()
    {
        QFETCH(bool, back);
        const PcbCam::Result result = board(back ? PcbCam::Side::Back : PcbCam::Side::Front);
        QCOMPARE(result.files.size(), 3);
        for (const PcbCam::OutputFile &file : result.files) {
            const QtGrbl::GCodeStatistics statistics = statisticsOf(file.gcode);
            QVERIFY2(statistics.commands > 0, qPrintable(file.name));
            QCOMPARE(statistics.refusedLines, qint64(0));
            QCOMPARE(statistics.unsupportedLines, qint64(0));
            QCOMPARE(statistics.systemCommands, qint64(0));
            QCOMPARE(statistics.arcMoves, qint64(0));
            QCOMPARE(statistics.toolChanges, qint64(0));
            QVERIFY2(!statistics.programEnd, qPrintable(file.name));
            QVERIFY2(!statistics.usesInches, qPrintable(file.name));
            QVERIFY2(statistics.usesMillimetres, qPrintable(file.name));
            QVERIFY2(statistics.spindleClockwise, qPrintable(file.name));
            QVERIFY2(!statistics.exceedsJobLimits(), qPrintable(file.name));
        }
    }

    void depths()
    {
        const PcbCam::Result result = board(PcbCam::Side::Front);
        QCOMPARE(result.files.size(), 3);
        const QList<double> expectedMinimum = { -0.05, -1.9, -1.8 };
        for (int i = 0; i < result.files.size(); ++i) {
            const QtGrbl::GCodeStatistics statistics = statisticsOf(result.files.at(i).gcode);
            QCOMPARE(statistics.minimum.size(), 3);
            QCOMPARE(statistics.maximum.size(), 3);
            QVERIFY2(std::abs(statistics.minimum.at(2) - expectedMinimum.at(i)) < 0.0001,
                     qPrintable(result.files.at(i).name));
            QVERIFY2(std::abs(statistics.maximum.at(2) - 2) < 0.0001,
                     qPrintable(result.files.at(i).name));
        }
    }

    void isolationCompensates()
    {
        const PcbCam::Result result = board(PcbCam::Side::Front);
        QCOMPARE(result.files.size(), 3);
        const QByteArray &gcode = result.files.at(0).gcode;
        const QtGrbl::HeightMap map = TestSupport::map(QRectF(-2, -2, 38, 25), { 5, 5 });
        const QtGrbl::MachineSnapshot start = TestSupport::snapshot({ 0, 0, 5 });
        QtGrbl::GCodeCompensator::Options options;
        QByteArrayList output;
        QString error;
        QVERIFY2(QtGrbl::GCodeCompensator::transform(gcode, map, start, options, output, error),
                 qPrintable(error));
        QVERIFY(!output.isEmpty());
        QVERIFY(output.size() >= statisticsOf(gcode).linearMoves);
    }
};

QTEST_GUILESS_MAIN(TestGcoderules)
#include "test_gcoderules.moc"
