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

#include "grblengine.h"
#include "machinebackendhost.h"
#include "machinebackendregistry.h"
#include "pcbimportcontroller.h"
#include "statepolicy.h"
#include "tools.h"

#include <QFile>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <memory>

namespace {

constexpr int Timeout = 20000;

QUrl boardFile(const char *suffix)
{
    return QUrl::fromLocalFile(QStringLiteral(PCB_DATA_DIR "/rotary_sensor/rotary_sensor-")
                               + QLatin1StringView(suffix));
}

QStringList warnings;
void collectWarnings(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (type != QtDebugMsg && type != QtInfoMsg)
        warnings.append(message);
}

} // namespace

// GrblEngine as the dialog uses it.
class FakeEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy MEMBER busy NOTIFY changed)
    Q_PROPERTY(QString filePath MEMBER filePath NOTIFY changed)
public:
    bool busy = false;
    QString filePath;
signals:
    void changed();
};

class TestDialog : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase()
    {
        StatePolicyCollection::instance();
        m_qml = std::make_unique<QQmlEngine>();
        auto *host = new QtGrbl::MachineBackendHost(m_qml.get());
        host->setFacades(QtGrbl::GrblEngine::instance(), nullptr, nullptr);
        host->start(QtGrbl::MachineBackendRegistry::create("grbl-family"), false);
    }

    void init()
    {
        exitStates();
        m_engine = std::make_unique<FakeEngine>();
        m_folder = std::make_unique<QTemporaryDir>();
        m_toolkit = std::make_unique<QtGrbl::Toolkit>(m_folder->filePath("toolkit.json"));
        m_vbit = TestTools::vbit(*m_toolkit);
        TestTools::endMill(*m_toolkit);
        TestTools::drill(*m_toolkit);
        m_window = std::make_unique<QQuickWindow>();
        m_window->resize(1280, 800);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));

        warnings.clear();
        const QtMessageHandler before = qInstallMessageHandler(collectWarnings);
        QQmlComponent component(m_qml.get(),
                                QUrl("qrc:/qt/qml/QtGrbl/PcbImport/PcbImportDialog.qml"));
        m_dialog.reset(component.createWithInitialProperties({
            { "engine",        QVariant::fromValue(static_cast<QObject *>(m_engine.get())) },
            { "toolkit",       QVariant::fromValue(m_toolkit.get())                        },
            { "parent",        QVariant::fromValue(m_window->contentItem())                },
            { "contentWidth",  880                                                         },
            { "contentHeight", 640                                                         }
        }));
        if (m_dialog)
            QMetaObject::invokeMethod(m_dialog.get(), "open");
        QTest::qWait(50);
        qInstallMessageHandler(before);
        QVERIFY2(m_dialog, qPrintable(component.errorString()));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QTRY_VERIFY(m_dialog->property("opened").toBool());
        m_controller = m_dialog->property("controller").value<QtGrbl::PcbImportController *>();
        QVERIFY(m_controller);
        m_controller->resetOptions();
        m_controller->selectTool(QtGrbl::Toolkit::Use::Isolation, m_vbit);
    }

    void cleanup()
    {
        m_dialog.reset();
        m_window.reset();
        m_engine.reset();
        m_toolkit.reset();
        exitStates();
    }

    void showsTheBoard()
    {
        QVERIFY(!find("pcbSaveButton")->isEnabled());
        convert();
        QVERIFY(find("pcbSaveButton")->isEnabled());
        QCOMPARE(find("pcbCopperButton")->property("text"), "rotary_sensor-F_Cu.gtl");
        QCOMPARE(find("pcbOutlineButton")->property("text"), "rotary_sensor-Edge_Cuts.gm1");
        QVERIFY(find("pcbStatus")->property("text").toString().contains("33.24"));

        // Something is drawn in the copper's colour.
        QQuickItem *preview = find("pcbPreview");
        const auto shot = preview->grabToImage();
        QVERIFY(shot);
        QSignalSpy ready(shot.get(), &QQuickItemGrabResult::ready);
        QVERIFY(ready.wait(5000));
        const QImage image = shot->image();
        int drawn = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x)
                drawn += qAlpha(image.pixel(x, y)) > 0;
        }
        QVERIFY2(drawn > 1000, qPrintable(QString::number(drawn)));
    }

    void fieldsReachTheOptions()
    {
        QQuickItem *field = find("pcbOption-depth");
        QCOMPARE(field->property("text"), "0.05");
        field->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(field, "selectAll"));
        for (const char c : { '0', '.', '2', '5' })
            QTest::keyClick(m_window.get(), c);
        QCOMPARE(m_controller->options().value("depth").toDouble(), 0.25);
        // Left empty, the field shows the option again.
        QVERIFY(QMetaObject::invokeMethod(field, "selectAll"));
        QTest::keyClick(m_window.get(), Qt::Key_Delete);
        QCOMPARE(field->property("text"), "");
        find("pcbOption-passes")->forceActiveFocus();
        QCOMPARE(field->property("text"), "0.25");
        // And follows it.
        m_controller->resetOptions();
        QCOMPARE(field->property("text"), "0.05");
        QCOMPARE(find("pcbOption-tabs")->property("text"), "4");
    }

    // A field being edited shows the default again as well.
    void defaultValuesReachTheFocusedField()
    {
        QQuickItem *field = find("pcbOption-depth");
        field->forceActiveFocus();
        QVERIFY(QMetaObject::invokeMethod(field, "selectAll"));
        for (const char c : { '0', '.', '2', '5' })
            QTest::keyClick(m_window.get(), c);
        QCOMPARE(field->property("text"), "0.25");
        QVERIFY(QMetaObject::invokeMethod(find("pcbResetButton"), "clicked"));
        QCOMPARE(m_controller->options().value("depth").toDouble(), 0.05);
        QCOMPARE(field->property("text"), "0.05");
    }

    void diagnosticsAreShown()
    {
        convert();
        QVERIFY(!find("pcbDiagnostics")->isVisible());
        m_controller->setOption("depth", 2);
        QTRY_VERIFY_WITH_TIMEOUT(!m_controller->running(), Timeout);
        QTRY_VERIFY(find("pcbDiagnostics")->isVisible());
        QVERIFY(!find("pcbSaveButton")->isEnabled());
        m_controller->setOption("depth", 0.05);
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
        QVERIFY(!find("pcbDiagnostics")->isVisible());
    }

    void selectingTools()
    {
        convert();
        for (const char *old : { "tip", "angle", "cutter" })
            QVERIFY(!find(QString("pcbOption-") + old));
        QQuickItem *isolation = find("pcbTool-isolation");
        QCOMPARE(isolation->property("count"), 2);
        QCOMPARE(isolation->property("displayText"), QString::fromUtf8("V-bit D4*60°*0.1*50L*3F"));
        QCOMPARE(find("pcbTool-isolation-summary")->property("text"),
                 m_controller->isolationTool().value("summary"));
        QCOMPARE(find("pcbTool-outline")->property("displayText"), "End mill D1*4*D3.175*38L*2F");
        QCOMPARE(find("pcbTool-drill-0.65")->property("displayText"),
                 QString::fromUtf8("Drill D0.65*118°*10*D3.175*38L"));

        QMetaObject::invokeMethod(isolation, "activated", 1);
        QCOMPARE(m_controller->isolationTool().value("summary").toString().left(7), "CD 1 mm");
        QCOMPARE(isolation->property("displayText"), "End mill D1*4*D3.175*38L*2F");
        QVERIFY(!find("pcbSaveButton")->isEnabled());
    }

    void longNameFitsTheSelector()
    {
        QQuickItem *selector = find("pcbTool-isolation");
        auto *shown = selector->property("contentItem").value<QQuickItem *>();
        QVERIFY(shown);
        const QFontMetricsF metrics(selector->property("font").value<QFont>());
        const double room = shown->width() - shown->property("leftPadding").toReal()
            - shown->property("rightPadding").toReal();
        const double needed = metrics.horizontalAdvance("End mill D3.175*22.5*D3.175*38.5L*2F");
        QVERIFY2(needed <= room, qPrintable(QString("%1 > %2").arg(needed).arg(room)));
    }

    // What the dialog shows when a tool goes, and when there are none.
    void missingTools()
    {
        convert();
        QVERIFY(m_toolkit->remove(m_vbit));
        QCOMPARE(find("pcbTool-isolation")->property("currentIndex"), -1);
        QVERIFY(find("pcbTool-isolation")->isEnabled());
        QVERIFY(!find("pcbTool-isolation-summary")->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!m_controller->running(), Timeout);
        QTRY_VERIFY(find("pcbDiagnostics")->isVisible());
        QVERIFY(!find("pcbSaveButton")->isEnabled());
        QVERIFY(!find("pcbSaveToButton")->isEnabled());
        QVERIFY(!m_controller->result().preview.copper.isEmpty());

        while (m_toolkit->count())
            QVERIFY(m_toolkit
                        ->remove(m_toolkit->index(0).data(QtGrbl::Toolkit::IdRole).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!m_controller->running(), Timeout);
        for (const char *name : { "pcbTool-isolation", "pcbTool-outline", "pcbTool-drill-0.65" }) {
            QVERIFY2(!find(name)->isEnabled(), name);
            QCOMPARE(find(name)->property("displayText"), "No suitable tool");
        }

        QSignalSpy requested(m_dialog.get(), SIGNAL(toolkitRequested()));
        QMetaObject::invokeMethod(find("pcbToolkitButton"), "clicked");
        QCOMPARE(requested.size(), 1);
    }

    // Only a saved file, only while the machine is idle and nothing runs.
    void useAsJob()
    {
        convert();
        QTRY_VERIFY(find("pcbUse-rotary_sensor-F_Cu-isolation.nc"));
        QQuickItem *use = find("pcbUse-rotary_sensor-F_Cu-isolation.nc");
        enterStates();
        QVERIFY(!use->isEnabled());
        QTemporaryDir folder;
        QVERIFY(m_controller->save(QUrl::fromLocalFile(folder.path()), false));
        QTRY_VERIFY(use->isEnabled());
        m_engine->busy = true;
        emit m_engine->changed();
        QTRY_VERIFY(!use->isEnabled());
        m_engine->busy = false;
        emit m_engine->changed();
        QTRY_VERIFY(use->isEnabled());
        exitStates();
        QTRY_VERIFY(!use->isEnabled());
        enterStates();
        QTRY_VERIFY(use->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(use, "clicked"));
        QCOMPARE(m_engine->filePath, folder.filePath("rotary_sensor-F_Cu-isolation.nc"));
        QTRY_VERIFY(!m_dialog->property("visible").toBool());
    }

    void asksBeforeReplacing()
    {
        convert();
        QTemporaryDir folder;
        const QVariant url = QUrl::fromLocalFile(folder.path());
        QVERIFY(QMetaObject::invokeMethod(m_dialog.get(), "save", Q_ARG(QVariant, url)));
        QCOMPARE(m_controller->savedFiles().size(), 3);
        const QString path = m_controller->savedFiles().first();
        {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
        }
        QVERIFY(QMetaObject::invokeMethod(m_dialog.get(), "save", Q_ARG(QVariant, url)));
        auto *ask = m_dialog->findChild<QObject *>("pcbReplaceDialog");
        QVERIFY(ask);
        QTRY_VERIFY(ask->property("opened").toBool());
        QCOMPARE(QFileInfo(path).size(), 0);
        QQuickItem *replace = find("pcbReplaceButton",
                                   ask->property("contentItem").value<QQuickItem *>());
        QVERIFY(replace);
        QVERIFY(QMetaObject::invokeMethod(replace, "clicked"));
        QVERIFY(QFileInfo(path).size() > 0);
    }

    void closingStopsTheRun()
    {
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        QVERIFY(m_controller->running());
        QVERIFY(QMetaObject::invokeMethod(m_dialog.get(), "close"));
        QTRY_VERIFY(!m_controller->running());
        QVERIFY(!m_controller->ready());
    }

private:
    void convert()
    {
        m_controller->chooseGerber(boardFile("F_Cu.gtl"));
        QTRY_VERIFY_WITH_TIMEOUT(m_controller->ready(), Timeout);
        QTest::qWait(20); // the layout follows
    }
    QQuickItem *find(const QString &name, QQuickItem *root = nullptr) const
    {
        if (!root)
            root = m_dialog->property("contentItem").value<QQuickItem *>();
        if (root->objectName() == name)
            return root;
        for (QQuickItem *child : root->childItems()) {
            if (QQuickItem *found = find(name, child))
                return found;
        }
        return nullptr;
    }
    static void enterStates()
    {
        for (const char *state : { "connected", "idle" })
            StatePolicyCollection::instance()->enterState(state);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    }
    static void exitStates()
    {
        for (const char *state : { "disconnected", "connected", "idle" })
            StatePolicyCollection::instance()->exitState(state);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    }

    std::unique_ptr<QQmlEngine> m_qml;
    std::unique_ptr<QQuickWindow> m_window;
    std::unique_ptr<FakeEngine> m_engine;
    std::unique_ptr<QObject> m_dialog;
    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<QtGrbl::Toolkit> m_toolkit;
    QString m_vbit;
    QtGrbl::PcbImportController *m_controller = nullptr;
};

int main(int argc, char **argv)
{
    // Not the user's own settings.
    QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath("data")));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath("config")));
    QStandardPaths::setTestModeEnabled(true);
    QGuiApplication app(argc, argv);
    TestDialog test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_dialog.moc"
