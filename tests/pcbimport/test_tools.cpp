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

#include "grbllanguage.h"
#include "pcbimportcontroller.h"
#include "tools.h"

#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>
#include <memory>

using namespace QtGrbl;
using Use = Toolkit::Use;

namespace {
constexpr int Timeout = 20000;
}

// The tools of an import: which are offered and selected, and what they do to the G-code.
class TestImportTools : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        m_toolkit = std::make_unique<Toolkit>(m_folder->filePath("toolkit.json"));
        create();
    }
    void cleanup()
    {
        m_controller.reset();
        m_toolkit.reset();
    }

    void choices()
    {
        const QString vbit = TestTools::vbit(*m_toolkit);
        const QString mill = TestTools::endMill(*m_toolkit);
        const QString drillingMill = TestTools::endMill(*m_toolkit, 2, false, true);
        const QString drill = TestTools::drill(*m_toolkit);
        convert();
        QCOMPARE(ids(m_controller->isolationTool()), QStringList({ vbit, mill }));
        QCOMPARE(ids(m_controller->outlineTool()), QStringList({ mill }));
        QCOMPARE(m_controller->drillTools().size(), 1);
        QCOMPARE(m_controller->drillTools().first().toMap().value("hole").toDouble(), 0.65);
        QCOMPARE(ids(drillTool()), QStringList({ drillingMill, drill }));

        // Refused where it does not suit.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no suitable tool"));
        m_controller->selectTool(Use::Isolation, drill);
        QCOMPARE(selected(m_controller->isolationTool()), vbit); // the first one, on its own then
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no suitable tool"));
        m_controller->selectTool(Use::Outline, vbit);
        QCOMPARE(selected(m_controller->outlineTool()), mill);
    }

    void startSelection()
    {
        const QString vbit = TestTools::vbit(*m_toolkit);
        create();
        QCOMPARE(selected(m_controller->isolationTool()), vbit); // the only one
        QCOMPARE(selected(m_controller->outlineTool()), "");
        TestTools::vbit(*m_toolkit, 0.2, 30);
        create();
        QCOMPARE(selected(m_controller->isolationTool()), ""); // two to choose from
        m_controller->selectTool(Use::Isolation, vbit);
        create();
        QCOMPARE(selected(m_controller->isolationTool()), vbit); // used last
    }

    void startDrill_data()
    {
        // type, diameter, length each; which one is selected for 0.65 mm
        QTest::addColumn<QStringList>("tools");
        QTest::addColumn<int>("expected");
        QTest::newRow("closest") << QStringList{ "drill 0.5 10", "drill 0.7 10", "drill 1 10" }
                                 << 1;
        QTest::newRow("larger of two") << QStringList{ "drill 0.6 10", "drill 0.7 10" } << 1;
        QTest::newRow("drill before mill") << QStringList{ "mill 0.65 12", "drill 0.65 10" } << 1;
        QTest::newRow("longer") << QStringList{ "drill 0.65 10", "drill 0.65 12", "drill 0.65 11" }
                                << 1;
        QTest::newRow("V-bit last") << QStringList{ "vbit 0.1 0", "drill 3 10" } << 1;
        QTest::newRow("V-bit alone") << QStringList{ "vbit 0.1 0" } << 0;
    }
    void startDrill()
    {
        QFETCH(QStringList, tools);
        QFETCH(int, expected);
        QStringList added;
        for (const QString &tool : tools) {
            const QStringList part = tool.split(' ');
            const double size = part[1].toDouble();
            const double length = part[2].toDouble();
            added.append(part[0] == "drill" ? TestTools::drill(*m_toolkit, size, length)
                             : part[0] == "mill"
                             ? TestTools::endMill(*m_toolkit, size, false, true, length)
                             : TestTools::vbit(*m_toolkit, size, 60, true));
        }
        convert();
        QCOMPARE(selected(drillTool()), added.at(expected));
    }

    // No tool, no files; the board is shown.
    void missingTools()
    {
        convert();
        QVERIFY(!m_controller->ready());
        QVERIFY(m_controller->files().isEmpty());
        QCOMPARE(errors().size(), 3); // isolation, outline, 0.65 mm
        QVERIFY(errors().filter("0.65").size() == 1);
        QVERIFY(!m_controller->result().preview.copper.isEmpty());
        QVERIFY(!m_controller->result().preview.holes.isEmpty());
        QVERIFY(m_controller->boardSize().width() > 33);
        QVERIFY(!m_controller->save(QUrl::fromLocalFile(m_folder->path()), true));

        // Each is made as soon as a tool suits.
        const QString drill = TestTools::drill(*m_toolkit);
        wait();
        QCOMPARE(selected(drillTool()), drill);
        QCOMPARE(errors().size(), 2);
        const QString mill = TestTools::endMill(*m_toolkit);
        wait();
        QCOMPARE(selected(m_controller->isolationTool()), mill);
        QCOMPARE(selected(m_controller->outlineTool()), mill);
        QCOMPARE(errors(), QStringList());
        QVERIFY(m_controller->ready());
    }

    void onlyWhatTheBoardNeeds()
    {
        TestTools::vbit(*m_toolkit);
        m_controller->setCopper(board("F_Cu.gtl"));
        m_controller->activate();
        wait();
        QVERIFY(m_controller->ready());
        // A drill file without holes.
        m_controller->setDrills({ board("NPTH.drl") });
        wait();
        QVERIFY(m_controller->ready());
        QVERIFY(m_controller->drillTools().isEmpty());
        m_controller->setOutline(board("Edge_Cuts.gm1"));
        wait();
        QCOMPARE(errors().size(), 1);
        m_controller->setOutline({ });
        m_controller->setDrills({ board("PTH.drl") });
        wait();
        QCOMPARE(errors().size(), 1);
    }

    // Deleted, or its mark taken away: nothing takes its place until the user picks a tool or
    // opens the import again.
    void lostSelections_data()
    {
        QTest::addColumn<bool>("deleted");
        QTest::newRow("deleted") << true;
        QTest::newRow("mark removed") << false;
    }
    void lostSelections()
    {
        QFETCH(bool, deleted);
        const QString mill = TestTools::endMill(*m_toolkit, 1, true, true);
        const QString other = TestTools::endMill(*m_toolkit, 0.8, true, true);
        m_controller->selectTool(Use::Isolation, mill);
        m_controller->selectTool(Use::Outline, mill);
        convert();
        m_controller->selectTool(Use::Drilling, mill, 0.65);
        wait();
        QCOMPARE(selected(drillTool()), mill);
        const auto lose = [&](const char *mark) {
            if (deleted)
                return m_toolkit->remove(mill);
            QVariantMap tool = m_toolkit->tool(mill);
            tool[mark] = false;
            return !m_toolkit->save(tool).isEmpty();
        };
        QVERIFY(lose("milling"));
        QCOMPARE(selected(m_controller->isolationTool()), "");
        QCOMPARE(selected(m_controller->outlineTool()), "");
        if (!deleted) {
            QCOMPARE(selected(drillTool()), mill);
            QVariantMap tool = m_toolkit->tool(mill);
            tool["milling"] = true;
            tool["drilling"] = false;
            QVERIFY(!m_toolkit->save(tool).isEmpty());
        }
        QCOMPARE(selected(drillTool()), "");
        wait();
        QCOMPARE(selected(drillTool()), "");
        QCOMPARE(errors().size(), 3);
        // Another change does not fill them either.
        TestTools::endMill(*m_toolkit, 3, true, true);
        wait();
        QCOMPARE(selected(drillTool()), "");
        QCOMPARE(selected(m_controller->outlineTool()), "");

        m_controller->selectTool(Use::Drilling, other, 0.65);
        QCOMPARE(selected(drillTool()), other);
        m_controller->activate();
        wait();
        // Only for those with one tool used last or offered; here none.
        QCOMPARE(selected(drillTool()), other);
        QCOMPARE(selected(m_controller->outlineTool()), deleted ? "" : mill);
    }

    void toolsReachTheGCode()
    {
        const QString vbit = TestTools::vbit(*m_toolkit, 0.2, 30);
        TestTools::endMill(*m_toolkit, 1.5);
        TestTools::drill(*m_toolkit, 0.7);
        m_controller->selectTool(Use::Isolation, vbit);
        convert();
        QVERIFY(gcode("isolation").contains("(Tool: 0.2 mm, 30 deg)"));
        QVERIFY(gcode("outline").contains("(Tool: 1.5 mm)"));
        QVERIFY(gcode("drill-0.65mm").contains("(Tool: 0.7 mm)"));
        QVERIFY(gcode("drill-0.65mm").contains("(Hole: 0.65 mm)"));
        QVERIFY2(warnings().filter("0.7 mm").size() == 1, qPrintable(warnings().join('\n')));

        // The chosen tool is edited: converted again with its new numbers.
        QVariantMap tool = m_toolkit->tool(vbit);
        QVariantMap values = tool.value("values").toMap();
        values["BT"] = 0.3;
        tool["values"] = values;
        tool["name"] = "(Worn)\nG0 X999";
        QCOMPARE(m_toolkit->save(tool), vbit);
        QVERIFY(!m_controller->ready());
        wait();
        QVERIFY(gcode("isolation").contains("(Tool: 0.3 mm, 30 deg)"));
        for (const PcbCam::OutputFile &file : m_controller->result().files)
            QVERIFY(!file.gcode.contains("Worn") && !file.gcode.contains("X999"));
    }

    void endMillIsolates()
    {
        TestTools::endMill(*m_toolkit, 0.4);
        TestTools::drill(*m_toolkit);
        convert();
        QVERIFY(gcode("isolation").contains("(Tool: 0.4 mm)"));
    }

    void vbitDrills()
    {
        TestTools::vbit(*m_toolkit, 0.1, 60, true, 6);
        m_controller->setCopper(board("F_Cu.gtl"));
        m_controller->setDrills({ board("PTH.drl") });
        m_controller->activate();
        wait();
        QVERIFY(gcode("drill-0.65mm").contains("(Tool: 0.1 mm, 60 deg)"));
        QCOMPARE(warnings().size(), 1); // 2.29 mm wide at the surface
    }

    void cuttingLengths()
    {
        const QString vbit = TestTools::vbit(*m_toolkit, 0.1, 60);
        TestTools::endMill(*m_toolkit, 1, true, false, 1.5);
        TestTools::drill(*m_toolkit, 0.65, 1.5);
        m_controller->selectTool(Use::Isolation, vbit);
        convert();
        QVERIFY(m_controller->ready());
        QCOMPARE(warnings().size(), 2); // outline and drill are too short for the board
    }

    void tooWideForIsolation()
    {
        TestTools::add(*m_toolkit, "vbit", true, false,
                       {
                           { "BT", 4.9 },
                           { "BA", 120 },
                           { "SD", 8   },
                           { "OL", 50  },
                           { "FL", 1   }
        },
                       "Shovel");
        m_controller->setCopper(board("F_Cu.gtl"));
        m_controller->setOption("depth", 0.1);
        m_controller->activate();
        wait();
        QCOMPARE(errors().size(), 1);
        QVERIFY2(errors().first().contains("Shovel"), qPrintable(errors().first()));
        QVERIFY(!m_controller->result().preview.copper.isEmpty());
        QVERIFY(m_controller->files().isEmpty());
    }

    void summaries()
    {
        TestTools::vbit(*m_toolkit);
        QSignalSpy changed(m_controller.get(), &PcbImportController::toolsChanged);
        m_controller->setOption("depth", 0.05);
        const QString before = summary(m_controller->isolationTool());
        QVERIFY2(before.startsWith(QString::fromUtf8("BT 0.1 mm · BA 60°")), qPrintable(before));
        QVERIFY2(before.endsWith("0.158 mm"), qPrintable(before));
        m_controller->setOption("depth", 0.1);
        QVERIFY(changed.size() >= 1);
        QVERIFY(summary(m_controller->isolationTool()).endsWith("0.215 mm"));
    }

    void oldFieldsAreGone()
    {
        QSettings(settingsPath(), QSettings::IniFormat).setValue("pcbImport/tip", 0.9);
        TestTools::vbit(*m_toolkit);
        create();
        for (const char *key : { "tip", "angle", "cutter" }) {
            QVERIFY(!m_controller->options().contains(key));
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("no option"));
            m_controller->setOption(key, 1);
        }
        m_controller->setCopper(board("F_Cu.gtl"));
        m_controller->activate();
        wait();
        QVERIFY(gcode("isolation").contains("(Tool: 0.1 mm, 60 deg)"));
    }

    // A start selection is kept once files are saved with it, and only for what they need.
    void whenSelectionsAreStored()
    {
        const QString vbit = TestTools::vbit(*m_toolkit);
        const QString drill = TestTools::drill(*m_toolkit);
        create();
        m_controller->setCopper(board("F_Cu.gtl"));
        m_controller->setDrills({ board("PTH.drl") });
        m_controller->activate();
        wait();
        QVERIFY(m_controller->ready());
        QCOMPARE(stored("isolation"), "");
        QCOMPARE(stored("drill-0.65"), "");
        QVERIFY(m_controller->save(QUrl::fromLocalFile(m_folder->filePath("out")), false));
        QCOMPARE(stored("isolation"), vbit);
        QCOMPARE(stored("drill-0.65"), drill);
        const QString mill = TestTools::endMill(*m_toolkit);
        QCOMPARE(stored("outline"), "");
        m_controller->selectTool(Use::Outline, mill);
        QCOMPARE(stored("outline"), mill);

        // The numbers go back, the tools stay.
        m_controller->resetOptions();
        QCOMPARE(stored("isolation"), vbit);
        QCOMPARE(selected(m_controller->isolationTool()), vbit);
        // Used last wins over closer.
        const QString closer = TestTools::drill(*m_toolkit, 0.651);
        m_controller->selectTool(Use::Drilling, closer, 0.65);
        create();
        convert();
        QCOMPARE(selected(drillTool()), closer);
    }

    void anotherToolkit()
    {
        const QString first = TestTools::vbit(*m_toolkit);
        Toolkit other(m_folder->filePath("other.json"));
        const QString second = TestTools::vbit(other);
        QCOMPARE(selected(m_controller->isolationTool()), first);
        m_controller->setToolkit(&other);
        QCOMPARE(selected(m_controller->isolationTool()), second);
        QVERIFY(m_toolkit->remove(first)); // no longer its business
        QCOMPARE(selected(m_controller->isolationTool()), second);
        m_controller->setToolkit(m_toolkit.get());
    }

    void language()
    {
        convert();
        QSignalSpy tools(m_controller.get(), &PcbImportController::toolsChanged);
        QSignalSpy results(m_controller.get(), &PcbImportController::resultChanged);
        emit GrblLanguage::instance() -> languageChanged();
        QVERIFY(tools.size() >= 1);
        QTRY_VERIFY_WITH_TIMEOUT(results.size() >= 1, Timeout);
    }

private:
    QString settingsPath() const { return m_folder->filePath("settings.ini"); }
    static QString board(const char *suffix)
    {
        return QStringLiteral(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-")
            + QLatin1StringView(suffix);
    }
    void create()
    {
        m_controller = std::make_unique<PcbImportController>(nullptr, settingsPath(),
                                                             m_toolkit.get());
    }
    void convert()
    {
        m_controller->chooseGerber(QUrl::fromLocalFile(board("F_Cu.gtl")));
        m_controller->activate();
        wait();
    }
    void wait() { QTRY_VERIFY_WITH_TIMEOUT(!m_controller->running(), Timeout); }
    static QString selected(const QVariantMap &tool) { return tool.value("selected").toString(); }
    static QString summary(const QVariantMap &tool) { return tool.value("summary").toString(); }
    static QStringList ids(const QVariantMap &tool)
    {
        QStringList result;
        for (const QVariant &choice : tool.value("choices").toList())
            result.append(choice.toMap().value("id").toString());
        return result;
    }
    QVariantMap drillTool() const { return m_controller->drillTools().value(0).toMap(); }
    QString stored(const char *key) const
    {
        return QSettings(settingsPath(), QSettings::IniFormat)
            .value(QLatin1StringView("pcbImportTools/") + QLatin1StringView(key))
            .toString();
    }
    QStringList messages(bool error) const
    {
        QStringList result;
        for (const QVariant &diagnostic : m_controller->diagnostics()) {
            if (diagnostic.toMap().value("error").toBool() == error)
                result.append(diagnostic.toMap().value("text").toString());
        }
        return result;
    }
    QStringList errors() const { return messages(true); }
    QStringList warnings() const { return messages(false); }
    QByteArray gcode(const char *part) const
    {
        for (const PcbCam::OutputFile &file : m_controller->result().files) {
            if (file.name.contains(QLatin1StringView(part)))
                return file.gcode;
        }
        return { };
    }

    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<Toolkit> m_toolkit;
    std::unique_ptr<PcbImportController> m_controller;
};

QTEST_GUILESS_MAIN(TestImportTools)
#include "test_tools.moc"
