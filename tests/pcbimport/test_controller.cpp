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

#include "pcbimportcontroller.h"
#include "tools.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace QtGrbl;

namespace {

constexpr int Timeout = 20000; // a run takes well under a second; sanitizer builds are slower

QUrl boardFile(const char *suffix)
{
    return QUrl::fromLocalFile(QStringLiteral(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-")
                               + QLatin1StringView(suffix));
}

QString name(const QString &path)
{
    return QFileInfo(path).fileName();
}

} // namespace

class TestController : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        QVERIFY(m_folder->isValid());
        m_toolkit = std::make_unique<Toolkit>(m_folder->filePath("toolkit.json"));
        const QString vbit = TestTools::vbit(*m_toolkit);
        TestTools::endMill(*m_toolkit);
        TestTools::drill(*m_toolkit);
        m_controller = create();
        m_controller->selectTool(Toolkit::Use::Isolation, vbit); // the others are the only ones
    }

    void cleanup()
    {
        m_controller.reset();
        m_toolkit.reset();
        m_folder.reset();
    }

    void siblings_data()
    {
        QTest::addColumn<QString>("chosen");
        QTest::addColumn<QString>("copper");
        QTest::addColumn<bool>("back");

        QTest::newRow("front") << "F_Cu.gtl" << "rotary_sensor-F_Cu.gtl" << false;
        QTest::newRow("back") << "B_Cu.gbl" << "rotary_sensor-B_Cu.gbl" << true;
        QTest::newRow("outline") << "Edge_Cuts.gm1" << "rotary_sensor-F_Cu.gtl" << false;
    }

    void siblings()
    {
        QFETCH(QString, chosen);
        QFETCH(QString, copper);
        QFETCH(bool, back);
        m_controller->chooseGerber(boardFile(qPrintable(chosen)));
        QCOMPARE(name(m_controller->copper()), copper);
        QCOMPARE(name(m_controller->outline()), "rotary_sensor-Edge_Cuts.gm1");
        QCOMPARE(m_controller->back(), back);
        QStringList drills;
        for (const QString &path : m_controller->drills())
            drills.append(name(path));
        QCOMPARE(drills, QStringList({ "rotary_sensor-NPTH.drl", "rotary_sensor-PTH.drl" }));
    }

    void otherBoardsAreNoSiblings()
    {
        write("a-F_Cu.gtl", "%TF.FileFunction,Copper,L1,Top*%\n");
        write("a-In1_Cu.g1", "%TF.FileFunction,Copper,L2,Inr*%\n");
        write("a-In2_Cu.g2", "%TF.FileFunction,Copper,L3,Inr*%\n");
        write("a-Edge_Cuts.gm1", "%TF.FileFunction,Profile,NP*%\n");
        write("a-F_Mask.gts", "%TF.FileFunction,Soldermask,Top*%\n");
        write("another-Edge_Cuts.gm1", "%TF.FileFunction,Profile,NP*%\n");
        write("another-PTH.drl", "; #@! TF.FileFunction,Plated,1,2,PTH\n");
        for (const char *chosen : { "a-F_Cu.gtl", "a-In1_Cu.g1" }) {
            m_controller->chooseGerber(QUrl::fromLocalFile(m_folder->filePath(chosen)));
            QCOMPARE(name(m_controller->copper()), chosen);
            QCOMPARE(name(m_controller->outline()), "a-Edge_Cuts.gm1");
            QVERIFY(m_controller->drills().isEmpty());
        }
    }

    void converts()
    {
        // Nothing runs before the dialog is open.
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        QVERIFY(!m_controller->running());
        m_controller->activate();
        QVERIFY(m_controller->running());
        QVERIFY(!m_controller->ready());
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
        QVERIFY(!m_controller->running());
        const QVariantList files = m_controller->files();
        QCOMPARE(files.size(), 3);
        QCOMPARE(files.first().toMap().value("name"), "rotary_sensor-F_Cu-isolation.nc");
        QVERIFY(files.first().toMap().value("lines").toInt() > 100);
        QVERIFY(std::abs(m_controller->boardSize().width() - 33.24154) < 0.001);
        QVERIFY(!m_controller->result().preview.copper.isEmpty());
    }

    void newestRunWins()
    {
        QSignalSpy results(m_controller.get(), &PcbImportController::resultChanged);
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        m_controller->activate();
        // Let the first run start, then change it several times.
        QTest::qWait(250);
        for (const double depth : { 0.06, 0.07, 0.08 })
            m_controller->setOption("depth", depth);
        m_controller->setBack(true);
        m_controller->setCopper(boardFile("B_Cu.gbl").toLocalFile());
        QVERIFY(!m_controller->ready());
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
        const PcbCam::OutputFile &file = m_controller->result().files.first();
        QCOMPARE(file.name, "rotary_sensor-B_Cu-isolation.nc");
        QVERIFY(file.gcode.contains("G1 Z-0.08 "));
        // At most the first run, had it ended in time, and the last.
        QVERIFY(results.size() <= 2);
        QTest::qWait(300);
        QCOMPARE(m_controller->result().files.first().name, "rotary_sensor-B_Cu-isolation.nc");
    }

    void cancelDropsTheRun()
    {
        QSignalSpy results(m_controller.get(), &PcbImportController::resultChanged);
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        m_controller->activate();
        QTest::qWait(210);
        m_controller->cancel();
        QVERIFY(!m_controller->running());
        QTest::qWait(500);
        QCOMPARE(results.size(), 0);
        QVERIFY(!m_controller->ready());
        m_controller->activate();
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
    }

    void destroyedWhileRunning()
    {
        for (const int wait : { 0, 200, 205, 220 }) {
            std::unique_ptr<PcbImportController> controller = create();
            controller->chooseGerber(boardFile("F_Cu.gtl"));
            controller->activate();
            QTest::qWait(wait);
            controller.reset();
            QCoreApplication::processEvents();
        }
    }

    void errorsAreShown()
    {
        const QString path = write("broken.gtl", "%FSLAX46Y46*%\n%MOMM*%\nG91*\nM02*\n");
        m_controller->setCopper(path);
        m_controller->activate();
        QTRY_VERIFY_WITH_TIMEOUT(!m_controller->running(), Timeout);
        QVERIFY(!m_controller->ready());
        QVERIFY(m_controller->files().isEmpty());
        const QVariantList diagnostics = m_controller->diagnostics();
        QCOMPARE(diagnostics.size(), 1);
        QVERIFY(diagnostics.first().toMap().value("error").toBool());
        const QString text = diagnostics.first().toMap().value("text").toString();
        QVERIFY2(text.contains("broken.gtl") && text.contains("3"), qPrintable(text));
        QVERIFY(!m_controller->save(QUrl::fromLocalFile(m_folder->path()), true));
    }

    void clearingRemovesErrors()
    {
        m_controller->setCopper(write("broken.gtl", "%FSLAX46Y46*%\n%MOMM*%\nG91*\nM02*\n"));
        m_controller->activate();
        QTRY_COMPARE_WITH_TIMEOUT(m_controller->diagnostics().size(), 1, Timeout);
        m_controller->setCopper({ });
        QVERIFY(m_controller->diagnostics().isEmpty());
    }

    // No folder is not the current folder.
    void existingFilesNeedAFolder()
    {
        convert();
        const QString before = QDir::currentPath();
        const auto restore = qScopeGuard([before] { QDir::setCurrent(before); });
        QVERIFY(m_controller->save(QUrl::fromLocalFile(m_folder->path()), true));
        QVERIFY(QDir::setCurrent(m_folder->path()));
        QCOMPARE(m_controller->existingFiles(QUrl::fromLocalFile(m_folder->path())).size(), 3);
        QVERIFY(m_controller->existingFiles(QUrl()).isEmpty());
        QVERIFY(m_controller->existingFiles(QUrl("http://localhost/x")).isEmpty());
    }

    void savesAndReplaces()
    {
        convert();
        const QUrl folder = QUrl::fromLocalFile(m_folder->filePath("new/gcode"));
        QVERIFY(m_controller->existingFiles(folder).isEmpty());
        QVERIFY(m_controller->save(folder, false));
        QCOMPARE(m_controller->savedFiles().size(), 3);
        const QString first = m_controller->savedFiles().first();
        QCOMPARE(contents(first), m_controller->result().files.first().gcode);

        // One file is in the way: none is written without the permission to replace.
        QVERIFY(QFile::remove(m_controller->savedFiles().last()));
        overwrite(first, "mine");
        QCOMPARE(m_controller->existingFiles(folder).size(), 2);
        QVERIFY(!m_controller->save(folder, false));
        QVERIFY(!m_controller->saveError().isEmpty());
        QVERIFY(m_controller->savedFiles().isEmpty());
        QCOMPARE(contents(first), "mine");
        QCOMPARE(QDir(folder.toLocalFile()).entryList(QDir::Files).size(), 2);

        QVERIFY(m_controller->save(folder, true));
        QVERIFY(m_controller->saveError().isEmpty());
        QCOMPARE(contents(first), m_controller->result().files.first().gcode);

        // A change makes them files of an earlier state.
        m_controller->setOption("depth", 0.06);
        QVERIFY(m_controller->savedFiles().isEmpty());
    }

    void unwritableFolder()
    {
        convert();
        const QString file = write("file", "");
        QVERIFY(!m_controller->save(QUrl::fromLocalFile(file + "/gcode"), true));
        QVERIFY(!m_controller->saveError().isEmpty());
        QVERIFY(m_controller->savedFiles().isEmpty());
    }

    void defaultFolder()
    {
        QVERIFY(m_controller->defaultFolder().isEmpty());
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        QCOMPARE(m_controller->defaultFolder(),
                 QUrl::fromLocalFile(QStringLiteral(PCB_DATA_DIR "/rotary_sensor/gcode")));
    }

    void optionsPersist()
    {
        QCOMPARE(m_controller->options().value("depth").toDouble(), 0.05);
        QCOMPARE(m_controller->options().value("tabs").toDouble(), 4.0);
        m_controller->setOption("depth", 0.07);
        m_controller->setOption("tabs", 6);
        m_controller = create();
        QCOMPARE(m_controller->options().value("depth").toDouble(), 0.07);
        QCOMPARE(m_controller->options().value("tabs").toDouble(), 6.0);

        // Rubbish in the file leaves the default; other settings are not touched.
        QSettings(settingsPath(), QSettings::IniFormat).setValue("pcbImport/depth", "rubbish");
        QSettings(settingsPath(), QSettings::IniFormat).setValue("theme", "dark");
        m_controller = create();
        QCOMPARE(m_controller->options().value("depth").toDouble(), 0.05);
        m_controller->resetOptions();
        QCOMPARE(m_controller->options().value("tabs").toDouble(), 4.0);
        m_controller = create();
        QCOMPARE(m_controller->options().value("tabs").toDouble(), 4.0);
        QCOMPARE(QSettings(settingsPath(), QSettings::IniFormat).value("theme"), "dark");
    }

private:
    std::unique_ptr<PcbImportController> create() const
    {
        return std::make_unique<PcbImportController>(nullptr, settingsPath(), m_toolkit.get());
    }
    QString settingsPath() const { return m_folder->filePath("settings.ini"); }

    void convert()
    {
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        m_controller->activate();
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
    }
    static QByteArray contents(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }
    static void overwrite(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }
    QString write(const char *name, const QByteArray &data) const
    {
        const QString path = m_folder->filePath(name);
        overwrite(path, data);
        return path;
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<Toolkit> m_toolkit;
    std::unique_ptr<PcbImportController> m_controller;
};

QTEST_GUILESS_MAIN(TestController)
#include "test_controller.moc"
