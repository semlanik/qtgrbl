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

#include "support/gcodesweep.h"
#include "support/referenceboard.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>

namespace {
struct Run
{
    int exitCode = -1; // -1: did not start, crashed or hung
    QByteArray output;
    QByteArray errors;
};

Run run(const QStringList &arguments)
{
    QProcess process;
    process.start(QStringLiteral(PCB_CLI), arguments);
    Run result;
    if (!process.waitForFinished(30000) || process.exitStatus() != QProcess::NormalExit)
        return result;
    result.exitCode = process.exitCode();
    result.output = process.readAllStandardOutput();
    result.errors = process.readAllStandardError();
    return result;
}

// The front of the reference board, written to a folder.
QStringList front(const QString &output)
{
    return { "--copper",  boardFile("F_Cu.gtl"),
             "--outline", boardFile("Edge_Cuts.gm1"),
             "--drill",   boardFile("PTH.drl"),
             "--drill",   boardFile("NPTH.drl"),
             "--output",  output };
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
} // namespace

class TestCli : public QObject
{
    Q_OBJECT
private slots:
    void writesFiles()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const Run result = run(front(folder.filePath("out")));
        QCOMPARE(result.exitCode, 0);

        const QString out = folder.filePath("out");
        const QStringList files = QDir(out).entryList(QDir::Files, QDir::Name);
        QCOMPARE(files.size(), 3);
        QVERIFY(files.contains(QString("rotary_sensor-F_Cu-isolation.nc")));
        QVERIFY(files.contains(QString("rotary_sensor-F_Cu-drill-0.65mm.nc")));
        QVERIFY(files.contains(QString("rotary_sensor-F_Cu-outline.nc")));

        for (const QString &file : files) {
            QVERIFY(!contents(out + "/" + file).isEmpty());
            QVERIFY2(result.output.contains(file.toUtf8()), qPrintable(file));
        }
    }

    void backSide()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QStringList arguments = { "--copper",
                                        boardFile("B_Cu.gbl"),
                                        "--outline",
                                        boardFile("Edge_Cuts.gm1"),
                                        "--drill",
                                        boardFile("PTH.drl"),
                                        "--back",
                                        "--output",
                                        folder.filePath("out") };
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 0);

        const QString file = folder.filePath("out/rotary_sensor-B_Cu-isolation.nc");
        QVERIFY(!contents(file).isEmpty());

        // The holes are mirrored: 33.24154 - 2.49077.
        const QByteArray drills = contents(folder
                                               .filePath("out/rotary_sensor-B_Cu-drill-0.65mm.nc"));
        const QList<GCodeSweep::Move> moves = GCodeSweep::moves(drills);
        QVERIFY(!moves.isEmpty());
        QVERIFY(std::abs(moves.last().to.x() - 30.75077) < 0.001);
    }

    void refusesToReplace()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QString out = folder.filePath("out");
        QVERIFY(QDir().mkpath(out));
        const QString file = out + "/rotary_sensor-F_Cu-outline.nc";
        QFile existing(file);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("keep me"), qint64(7));
        existing.close();

        const Run result = run(front(out));
        QCOMPARE(result.exitCode, 1);
        QVERIFY2(result.errors.contains("rotary_sensor-F_Cu-outline.nc"),
                 qPrintable(result.errors));
        QCOMPARE(contents(file), QByteArray("keep me"));
        QVERIFY(!QFileInfo::exists(out + "/rotary_sensor-F_Cu-isolation.nc"));
        QVERIFY(!QFileInfo::exists(out + "/rotary_sensor-F_Cu-drill-0.65mm.nc"));
    }

    void forceReplaces()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QString out = folder.filePath("out");
        QVERIFY(QDir().mkpath(out));
        const QString file = out + "/rotary_sensor-F_Cu-outline.nc";
        QFile existing(file);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("keep me"), qint64(7));
        existing.close();

        QStringList arguments = front(out);
        arguments.append("--force");
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 0);

        const QByteArray generated = contents(file);
        QVERIFY(!generated.isEmpty());
        QVERIFY(generated.startsWith("(") || generated.startsWith("G"));
        QVERIFY(generated != "keep me");
    }

    void strictWarnings()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        QStringList arguments = front(folder.filePath("out"));
        arguments.append("--tip");
        arguments.append("0.3");
        arguments.append("--angle");
        arguments.append("0");
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 0);
        QVERIFY(!result.errors.isEmpty());

        QTemporaryDir strictFolder;
        QVERIFY(strictFolder.isValid());

        arguments = front(strictFolder.filePath("out"));
        arguments.append("--tip");
        arguments.append("0.3");
        arguments.append("--angle");
        arguments.append("0");
        arguments.append("--strict");
        const Run strictResult = run(arguments);
        QCOMPARE(strictResult.exitCode, 2);
        QVERIFY(QFileInfo::exists(strictFolder.filePath("out/rotary_sensor-F_Cu-isolation.nc")));
    }

    void strictWithoutWarnings()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        QStringList arguments = front(folder.filePath("out"));
        arguments.append("--strict");
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 0);
    }

    void usageErrors_data()
    {
        QTest::addColumn<QStringList>("arguments");

        QTest::newRow("unknown option") << QStringList{ "--nonsense" };
        QTest::newRow("no arguments") << QStringList{ };
        QTest::newRow("no output") << QStringList{ "--copper", boardFile("F_Cu.gtl") };
        QTest::newRow("no copper") << QStringList{ "--output", "OUT" };
        QTest::newRow("invalid tip")
            << QStringList{ "--copper", boardFile("F_Cu.gtl"), "--output", "OUT", "--tip", "abc" };
    }

    void usageErrors()
    {
        QFETCH(QStringList, arguments);

        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const QString out = folder.filePath("out");
        arguments.replaceInStrings("OUT", out);
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 1);
        QVERIFY(!result.errors.isEmpty());
        QVERIFY(!QFileInfo::exists(out));
    }

    void missingInput()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QString out = folder.filePath("out");
        const Run result = run({ "--copper", boardFile("none.gtl"), "--output", out });
        QCOMPARE(result.exitCode, 1);
        QVERIFY2(result.errors.contains("none.gtl"), qPrintable(result.errors));

        const QStringList files = QDir(out).entryList(QDir::Files, QDir::Name);
        QCOMPARE(files.size(), 0);
    }

    void outputIsAFile()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QString file = folder.filePath("input");
        QFile existing(file);
        QVERIFY(existing.open(QIODevice::WriteOnly));
        QCOMPARE(existing.write("keep me"), qint64(7));
        existing.close();

        QStringList arguments = front(folder.filePath("out"));
        arguments.last() = file;
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 1);
        QCOMPARE(contents(file), QByteArray("keep me"));
    }

    void errorNamesLine()
    {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());

        const QString drill = folder.filePath("bad.drl");
        QFile file(drill);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray slot("M48\nMETRIC\nT1C0.8\n%\nT1\nX1.0Y1.0G85X2.0Y1.0\nM30\n");
        QCOMPARE(file.write(slot), slot.size());
        file.close();

        const QStringList arguments = { "--copper",  boardFile("F_Cu.gtl"),
                                        "--outline", boardFile("Edge_Cuts.gm1"),
                                        "--drill",   drill,
                                        "--output",  folder.filePath("out") };
        const Run result = run(arguments);
        QCOMPARE(result.exitCode, 1);
        QVERIFY2(result.errors.contains(drill.toUtf8() + ":6"), qPrintable(result.errors));
    }

    void help()
    {
        const Run result = run({ "--help" });
        QCOMPARE(result.exitCode, 0);
        QVERIFY(result.output.contains("--copper"));
        QVERIFY(result.output.contains("--strict"));
    }
};

QTEST_GUILESS_MAIN(TestCli)
#include "test_cli.moc"
