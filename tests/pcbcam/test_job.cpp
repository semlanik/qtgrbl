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

#include "pcbjob.h"

#include "support/gcodesweep.h"
#include "support/referenceboard.h"

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>

using namespace PcbCam;

namespace {
Sources reference(Side side = Side::Front)
{
    Sources sources;
    sources.copper = boardFile(side == Side::Front ? "F_Cu.gtl" : "B_Cu.gbl");
    sources.outline = boardFile("Edge_Cuts.gm1");
    sources.drills = { boardFile("PTH.drl"), boardFile("NPTH.drl") };
    sources.side = side;
    return sources;
}

int count(const Result &result, Diagnostic::Severity severity)
{
    return int(std::count_if(result.diagnostics.begin(), result.diagnostics.end(),
                             [&](const Diagnostic &d) { return d.severity == severity; }));
}

int errors(const Result &result)
{
    return count(result, Diagnostic::Severity::Error);
}

int warnings(const Result &result)
{
    return count(result, Diagnostic::Severity::Warning);
}

// Writes a file into the folder and returns its path.
QString write(const QTemporaryDir &folder, const QString &name, const QByteArray &data)
{
    QFile file(folder.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        return QString();
    return file.fileName();
}

// Where the program goes below the surface straight down, each place once.
QList<QPointF> plunges(const QByteArray &gcode)
{
    QList<QPointF> places;
    for (const GCodeSweep::Move &move : GCodeSweep::moves(gcode)) {
        if (!move.rapid && move.from == move.to && move.toZ < 0 && !places.contains(move.to))
            places.append(move.to);
    }
    return places;
}
} // namespace

class TestJob : public QObject
{
    Q_OBJECT
private slots:
    void frontFiles()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(warnings(result), 0);
        QCOMPARE(result.files.size(), 3);
        if (result.files.size() != 3)
            return;

        QCOMPARE(result.files[0].name, QString("rotary_sensor-F_Cu-isolation.nc"));
        QCOMPARE(result.files[1].name, QString("rotary_sensor-F_Cu-drill-0.65mm.nc"));
        QCOMPARE(result.files[2].name, QString("rotary_sensor-F_Cu-outline.nc"));

        for (const OutputFile &file : result.files)
            QVERIFY2(!file.gcode.isEmpty(), qPrintable(file.name));

        QVERIFY2(std::abs(result.files[1].toolDiameter - 0.65) < 0.0001,
                 qPrintable(QString("drill tool diameter")));
        QVERIFY2(std::abs(result.files[2].toolDiameter - 1) < 0.0001,
                 qPrintable(QString("outline tool diameter")));
    }

    void boardFrame()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QVERIFY2(std::abs(result.board.x() - 0) < 0.01, qPrintable(QString("board x")));
        QVERIFY2(std::abs(result.board.y() - 0) < 0.01, qPrintable(QString("board y")));
        QVERIFY2(std::abs(result.board.width() - 33.24154) < 0.01,
                 qPrintable(QString("board width")));
        QVERIFY2(std::abs(result.board.height() - 20.5) < 0.01,
                 qPrintable(QString("board height")));

        QCOMPARE(result.files.size(), 3);
        if (result.files.size() != 3)
            return;

        const QRectF board = result.board.adjusted(-1, -1, 1, 1);
        const QRectF isolation = result.files[0].extents;
        QVERIFY2(board.contains(isolation), qPrintable(QString("isolation extents inside board")));

        const QRectF outline = result.files[2].extents;
        QVERIFY2(std::abs(outline.left() - (result.board.left() - 0.505)) < 0.01,
                 qPrintable(QString("outline left")));
        QVERIFY2(std::abs(outline.top() - (result.board.top() - 0.505)) < 0.01,
                 qPrintable(QString("outline top")));
        QVERIFY2(std::abs(outline.right() - (result.board.right() + 0.505)) < 0.01,
                 qPrintable(QString("outline right")));
        QVERIFY2(std::abs(outline.bottom() - (result.board.bottom() + 0.505)) < 0.01,
                 qPrintable(QString("outline bottom")));
    }

    void frontHoles()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 3);
        if (result.files.size() != 3)
            return;

        const QList<QPointF> places = plunges(result.files[1].gcode);
        QCOMPARE(places.size(), 10);
        if (places.size() != 10)
            return;

        QList<double> ys;
        for (const QPointF &place : places) {
            QVERIFY2(std::abs(place.x() - 2.49077) < 0.001, qPrintable(QString("hole x")));
            ys.append(place.y());
        }
        std::sort(ys.begin(), ys.end());
        for (int i = 0; i < 10; ++i)
            QVERIFY2(std::abs(ys[i] - (3.17 + i * 1.27)) < 0.001, qPrintable(QString("hole y")));
    }

    void backHoles()
    {
        const Result result = generate(reference(Side::Back), Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 3);
        if (result.files.size() != 3)
            return;

        for (const OutputFile &file : result.files)
            QVERIFY2(file.name.startsWith(QString("rotary_sensor-B_Cu-")), qPrintable(file.name));

        const QList<QPointF> places = plunges(result.files[1].gcode);
        QCOMPARE(places.size(), 10);
        if (places.size() != 10)
            return;

        QList<double> ys;
        for (const QPointF &place : places) {
            QVERIFY2(std::abs(place.x() - 30.75077) < 0.001, qPrintable(QString("hole x")));
            ys.append(place.y());
        }
        std::sort(ys.begin(), ys.end());
        for (int i = 0; i < 10; ++i)
            QVERIFY2(std::abs(ys[i] - (3.17 + i * 1.27)) < 0.001, qPrintable(QString("hole y")));
    }

    void headers()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(result.files.size(), 3);
        constexpr std::array<QByteArrayView, 3> tools = { "(Tool: 0.1 mm, 30 deg)",
                                                          "(Tool: 0.65 mm)", "(Tool: 1 mm)" };
        constexpr std::array<QByteArrayView, 3> depths = { "(Depth: 0.05 mm)", "(Depth: 1.9 mm)",
                                                           "(Depth: 1.8 mm)" };
        for (size_t i = 0; i < 3; ++i) {
            const QByteArrayList lines = result.files.at(i).gcode.split('\n');
            QVERIFY(lines.contains(tools.at(i).toByteArray()));
            QVERIFY(lines.contains(depths.at(i).toByteArray()));
            QVERIFY(std::any_of(lines.begin(), lines.end(), [](const QByteArray &line) {
                return line.startsWith("(Extents: X");
            }));
        }
    }

    void drillsNearestFirst()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 3);
        if (result.files.size() != 3)
            return;

        const QList<QPointF> places = plunges(result.files[1].gcode);
        QCOMPARE(places.size(), 10);
        if (places.size() != 10)
            return;

        for (int i = 1; i < places.size(); ++i) {
            const QPointF delta = places[i] - places[i - 1];
            QVERIFY2(std::abs(std::sqrt(delta.x() * delta.x() + delta.y() * delta.y()) - 1.27)
                         < 0.001,
                     qPrintable(QString("hole spacing")));
        }
    }

    void wideCutWarns()
    {
        Options options;
        options.isolation.angle = 0;
        options.isolation.tipDiameter = 0.3;
        const Result result = generate(reference(), options, nullptr);
        QCOMPARE(errors(result), 0);
        QVERIFY(warnings(result) >= 1);
        QCOMPARE(result.files.size(), 3);

        const QRectF board = result.board.adjusted(-1, -1, 1, 1);
        for (const Diagnostic &diagnostic : result.diagnostics) {
            if (diagnostic.severity != Diagnostic::Severity::Warning)
                continue;
            QVERIFY(diagnostic.at.has_value());
            QVERIFY2(board.contains(*diagnostic.at), qPrintable(QString("warning location")));
            QVERIFY2(!diagnostic.message.isEmpty(), qPrintable(QString("warning message")));
        }
    }

    void withoutOutline()
    {
        Sources sources = reference();
        sources.outline.clear();
        const Result result = generate(sources, Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 2);
        QVERIFY2(std::abs(result.board.x() - 0) < 0.01, qPrintable(QString("board x")));
        QVERIFY2(std::abs(result.board.y() - 0) < 0.01, qPrintable(QString("board y")));
        QVERIFY2(result.board.width() > 0, qPrintable(QString("board width")));
    }

    void withoutDrills()
    {
        Sources sources = reference();
        sources.drills.clear();
        const Result result = generate(sources, Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 2);
        QCOMPARE(result.files[1].name, QString("rotary_sensor-F_Cu-outline.nc"));
    }

    void diametersMergeAndSort()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        Sources sources;
        sources.copper = boardFile("F_Cu.gtl");
        sources.outline = boardFile("Edge_Cuts.gm1");

        const QString first = write(folder, "first.drl",
                                    "M48\nMETRIC\nT1C1.0\nT2C0.8\n%\nT1\nX140.0Y-45.0\nT2\nX141.0Y-"
                                    "45.0\nM30\n");
        const QString second = write(folder, "second.drl",
                                     "M48\nMETRIC\nT1C0.8\n%\nT1\nX142.0Y-45.0\nM30\n");
        QVERIFY(!first.isEmpty());
        QVERIFY(!second.isEmpty());
        sources.drills = { first, second };

        const Result result = generate(sources, Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QCOMPARE(result.files.size(), 4);
        if (result.files.size() != 4)
            return;

        QCOMPARE(result.files[1].name, QString("rotary_sensor-F_Cu-drill-0.8mm.nc"));
        QCOMPARE(result.files[2].name, QString("rotary_sensor-F_Cu-drill-1mm.nc"));

        const QList<QPointF> smallPlaces = plunges(result.files[1].gcode);
        QCOMPARE(smallPlaces.size(), 2);
        if (smallPlaces.size() != 2)
            return;

        const QList<QPointF> largePlaces = plunges(result.files[2].gcode);
        QCOMPARE(largePlaces.size(), 1);
    }

    void holeOutsideBoard()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        Sources sources;
        sources.copper = boardFile("F_Cu.gtl");
        sources.outline = boardFile("Edge_Cuts.gm1");

        const QString drill = write(folder, "outside.drl",
                                    "M48\nMETRIC\nT1C0.8\n%\nT1\nX10.0Y10.0\nM30\n");
        QVERIFY(!drill.isEmpty());
        sources.drills = { drill };

        const Result result = generate(sources, Options(), nullptr);
        QCOMPARE(errors(result), 0);
        QVERIFY(warnings(result) >= 1);

        bool found = false;
        for (const Diagnostic &diagnostic : result.diagnostics) {
            if (diagnostic.severity == Diagnostic::Severity::Warning && diagnostic.file == drill)
                found = true;
        }
        QVERIFY2(found, qPrintable(QString("warning for outside hole")));

        QCOMPARE(result.files.size(), 3);
    }

    void badOptionsGiveNoFiles()
    {
        Options options;
        options.safeZ = 0;
        const Result result = generate(reference(), options, nullptr);
        QCOMPARE(errors(result), 1);
        QCOMPARE(result.files.size(), 0);
    }

    void brokenDrillGivesNoFiles()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        Sources sources;
        sources.copper = boardFile("F_Cu.gtl");
        sources.outline = boardFile("Edge_Cuts.gm1");

        const QString
            drill = write(folder, "broken.drl",
                          "M48\nMETRIC\nT1C0.8\n%\nT1\nX140.0Y-45.0G85X141.0Y-45.0\nM30\n");
        QVERIFY(!drill.isEmpty());
        sources.drills = { drill };

        const Result result = generate(sources, Options(), nullptr);
        bool found = false;
        for (const Diagnostic &diagnostic : result.diagnostics) {
            if (diagnostic.severity == Diagnostic::Severity::Error && diagnostic.file == drill
                && diagnostic.line == 6) {
                found = true;
            }
        }
        QVERIFY2(found, qPrintable(QString("error for broken drill")));
        QCOMPARE(result.files.size(), 0);
    }

    void missingFile()
    {
        Sources sources = reference();
        sources.copper = boardFile("none.gtl");
        const Result result = generate(sources, Options(), nullptr);
        QVERIFY(errors(result) >= 1);
        bool found = false;
        for (const Diagnostic &diagnostic : result.diagnostics) {
            if (diagnostic.severity == Diagnostic::Severity::Error
                && diagnostic.file == sources.copper) {
                found = true;
            }
        }
        QVERIFY2(found, qPrintable(QString("error for missing copper file")));
        QCOMPARE(result.files.size(), 0);
    }

    void openOutline()
    {
        Sources sources = reference();
        sources.outline = boardFile("F_Cu.gtl");
        const Result result = generate(sources, Options(), nullptr);
        QVERIFY(errors(result) >= 1);
        QCOMPARE(result.files.size(), 0);
    }

    void oversizedFile()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        QFile file(folder.filePath(QString("oversized.gtl")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(33 * 1024 * 1024));

        Sources sources;
        sources.copper = file.fileName();

        QElapsedTimer timer;
        timer.start();
        const Result result = generate(sources, Options(), nullptr);
        QVERIFY(timer.elapsed() < 2000);

        QVERIFY(errors(result) >= 1);
        QCOMPARE(result.files.size(), 0);
    }

    // More G-code than one job may have (200000 lines).
    void tooLongForOneJob()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QByteArray gerber = "%FSLAX46Y46*%\n%MOMM*%\n%ADD10C,1.000000*%\nD10*\n";
        for (int x = 0; x < 12; ++x) {
            for (int y = 0; y < 12; ++y) {
                gerber += "X" + QByteArray::number(x * 8000000) + "Y"
                    + QByteArray::number(y * 8000000) + "D03*\n";
            }
        }
        Sources sources;
        sources.copper = write(folder, "pads.gtl", gerber + "M02*\n");
        QVERIFY(!sources.copper.isEmpty());
        Options options;
        options.isolation.passes = 20;
        const Result result = generate(sources, options, nullptr);
        QCOMPARE(errors(result), 1);
        QVERIFY(result.files.isEmpty());
    }

    // As many holes as a file may have must not take quadratic time.
    void manyHoles()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        QByteArray holes = "M48\nMETRIC\nT1C0.1\n%\nT1\n";
        for (int i = 0; i < 190000; ++i) {
            holes += "X" + QByteArray::number(i % 1000) + ".0Y" + QByteArray::number(i / 1000)
                + ".0\n";
        }
        Sources sources = reference();
        sources.drills = { write(folder, "many.drl", holes + "M30\n") };
        QElapsedTimer timer;
        timer.start();
        const Result result = generate(sources, Options(), nullptr);
        QVERIFY2(timer.elapsed() < 20000, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(errors(result), 1); // longer than one job may be
    }

    void cancelled()
    {
        std::atomic_bool cancel{ true };
        const Result result = generate(reference(), Options(), &cancel);
        QCOMPARE(result.files.size(), 0);
        QCOMPARE(result.diagnostics.size(), 0);
    }

    void preview()
    {
        const Result result = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(result), 0);

        QVERIFY(!result.preview.copper.isEmpty());
        QVERIFY(!result.preview.isolation.isEmpty());
        QVERIFY(!result.preview.outline.isEmpty());

        QCOMPARE(result.preview.holes.size(), 10);
        if (result.preview.holes.size() != 10)
            return;

        for (const QPair<QPointF, double> &hole : result.preview.holes) {
            QVERIFY2(std::abs(hole.second - 0.65) < 0.0001, qPrintable(QString("hole diameter")));
            QVERIFY2(result.board.contains(hole.first), qPrintable(QString("hole inside board")));
        }
    }

    void repeatable()
    {
        const Result first = generate(reference(), Options(), nullptr);
        const Result second = generate(reference(), Options(), nullptr);
        QCOMPARE(errors(first), 0);
        QCOMPARE(errors(second), 0);
        QCOMPARE(first.files.size(), second.files.size());
        if (first.files.size() != second.files.size())
            return;

        for (int i = 0; i < first.files.size(); ++i) {
            QCOMPARE(first.files[i].name, second.files[i].name);
            QCOMPARE(first.files[i].gcode, second.files[i].gcode);
        }
    }
};

QTEST_GUILESS_MAIN(TestJob)
#include "test_job.moc"
