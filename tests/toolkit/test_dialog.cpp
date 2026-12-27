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
#include "toolkit.h"

#include <QFile>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTranslator>
#include <QtTest>

#include <memory>

using namespace QtGrbl;

namespace {

QStringList warnings;

void collectWarnings(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    if (type != QtDebugMsg && type != QtInfoMsg)
        warnings.append(message);
}

const QVariantMap EndMill{
    { "type",     "endmill"                                                              },
    { "milling",  true                                                                   },
    { "drilling", false                                                                  },
    { "values",
     QVariantMap{ { "CD", 1 }, { "CL", 4 }, { "SD", 3.175 }, { "OL", 38 }, { "FL", 2 } } }
};

// The longest labels the app's translations have for the buttons below the list, and a type.
class LongLabels : public QTranslator
{
public:
    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (context != QByteArray("ToolkitDialog"))
            return { };
        return QHash<QByteArray, QString>{
            { "Add",      QString::fromUtf8("Hinzufügen")   },
            { "Copy",     QString::fromUtf8("Копировать")   },
            { "Delete",   QString::fromUtf8("Löschen")      },
            { "End mill", QString::fromUtf8("Schaftfräser") },
        }
            .value(source);
    }
};

} // namespace

// The dialog with a toolkit of its own, driven by clicks and keys.
class TestDialog : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase() { m_qml = std::make_unique<QQmlEngine>(); }

    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        warnings.clear();
        m_before = qInstallMessageHandler(collectWarnings);
        open();
    }

    void cleanup()
    {
        close();
        qInstallMessageHandler(m_before);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void startsBlank()
    {
        verifyBlank();
        QVERIFY(!enabled("toolkitSave"));
        QVERIFY(!enabled("toolkitSaveNext"));
        QVERIFY(!enabled("toolkitCancel"));
        QVERIFY(!enabled("toolkitCopy"));
        QVERIFY(!enabled("toolkitDelete"));
    }

    // The list and its buttons stay beside the form.
    void longLabels()
    {
        LongLabels labels;
        close();
        QVERIFY(QCoreApplication::installTranslator(&labels));
        open();
        const auto edge = [this](const char *name, bool right) {
            QQuickItem *item = find(name);
            return item->mapToScene(QPointF(right ? item->width() : 0, 0)).x();
        };
        const double list = edge("toolkitList", true);
        const double buttons = edge("toolkitDelete", true);
        const double form = edge("toolkitMilling", false);
        QCOMPARE(find("toolkitAdd")->property("text"), QString::fromUtf8("Hinzufügen"));
        QVERIFY2(buttons < form && list < form,
                 qPrintable(QString("%1 %2 %3").arg(buttons).arg(list).arg(form)));
    }

    // Fields and markers of each type; all empty.
    void fieldsPerType_data()
    {
        QTest::addColumn<int>("index");
        QTest::addColumn<QStringList>("codes");
        QTest::newRow("V-bit") << 0 << QStringList{ "BT", "BA", "SD", "OL", "FL" };
        QTest::newRow("end mill") << 1 << QStringList{ "CD", "CL", "SD", "OL", "FL" };
        QTest::newRow("drill") << 2 << QStringList{ "CD", "BA", "CL", "SD", "OL" };
    }
    void fieldsPerType()
    {
        QFETCH(int, index);
        QFETCH(QStringList, codes);
        choose(index);
        for (const char *code : { "BT", "BA", "CD", "CL", "SD", "OL", "FL" }) {
            QQuickItem *field = find(QString("toolkitField-") + code);
            QCOMPARE(field != nullptr, codes.contains(code));
            QCOMPARE(find(QString("toolMarker-") + code) != nullptr,
                     codes.contains(code) && code != QByteArray("FL"));
            if (field)
                QCOMPARE(text(field->objectName()), "");
        }
        const bool drill = index == 2;
        QCOMPARE(find("toolkitMilling")->property("checked").toBool(), !drill);
        QCOMPARE(enabled("toolkitMilling"), !drill);
        QCOMPARE(find("toolkitDrilling")->property("checked").toBool(), drill);
    }

    void savesATool()
    {
        enterEndMill("1");
        QVERIFY(enabled("toolkitSave"));
        click("toolkitSave");
        QCOMPARE(m_toolkit->count(), 1);
        const QString id = m_toolkit->index(0).data(Toolkit::IdRole).toString();
        QCOMPARE(m_toolkit->tool(id).value("name"), "End mill D1*4*D3.175*38L*2F");
        QCOMPARE(m_dialog->property("toolId"), id);
        QVERIFY(!enabled("toolkitType"));
        QVERIFY(!enabled("toolkitSave"));
        QVERIFY(find("toolkitTool-" + id));

        // The name that nobody typed follows the number.
        type("CD", "2");
        click("toolkitSave");
        QCOMPARE(m_toolkit->tool(id).value("name"), "End mill D2*4*D3.175*38L*2F");
        QCOMPARE(m_toolkit->count(), 1);
    }

    // The name to be stored shows in the empty field and grows with the numbers.
    void generatedName()
    {
        const auto shown = [this] {
            return find("toolkitName")->property("placeholderText").toString();
        };
        QCOMPARE(shown(), "");
        choose(1);
        QCOMPARE(shown(), "");
        type("CD", "1");
        QCOMPARE(shown(), "End mill D1");
        type("CL", "4");
        QCOMPARE(shown(), "End mill D1*4");
        type("SD", "3.175");
        type("OL", "38");
        type("FL", "2");
        QCOMPARE(shown(), "End mill D1*4*D3.175*38L*2F");
        QCOMPARE(text("toolkitName"), "");
        click("toolkitSave");
        const QString id = m_dialog->property("toolId").toString();
        QCOMPARE(m_toolkit->tool(id).value("name"), "End mill D1*4*D3.175*38L*2F");
        QCOMPARE(text("toolkitName"), ""); // still generated

        // A name of one's own stays; without it the generated one is back.
        QQuickItem *name = find("toolkitName");
        name->forceActiveFocus();
        QTest::keyClick(m_window.get(), Qt::Key_X);
        type("CD", "2");
        click("toolkitSave");
        QCOMPARE(m_toolkit->tool(id).value("name"), "x");
        name->forceActiveFocus();
        QTest::keyClick(m_window.get(), Qt::Key_Backspace);
        QCOMPARE(text("toolkitName"), "");
        click("toolkitSave");
        QCOMPARE(m_toolkit->tool(id).value("name"), "End mill D2*4*D3.175*38L*2F");
    }

    // The dialog asks for the tip first, the name begins with the shank.
    void generatedNameOfAVBit()
    {
        const auto shown = [this] {
            return find("toolkitName")->property("placeholderText").toString();
        };
        choose(0);
        type("BT", "0.1");
        QCOMPARE(shown(), "V-bit 0.1");
        type("BA", "60");
        QCOMPARE(shown(), QString::fromUtf8("V-bit 60°*0.1"));
        type("SD", "4");
        QCOMPARE(shown(), QString::fromUtf8("V-bit D4*60°*0.1"));
    }

    void longNameFitsItsField()
    {
        choose(1);
        QQuickItem *name = find("toolkitName");
        const QFontMetricsF metrics(name->property("font").value<QFont>());
        const double room = name->width() - name->property("leftPadding").toReal()
            - name->property("rightPadding").toReal();
        const double needed = metrics.horizontalAdvance("End mill D3.175*22.5*D3.175*38.5L*2F");
        QVERIFY2(needed <= room, qPrintable(QString("%1 > %2").arg(needed).arg(room)));
    }

    // Completely new: nothing of the tool before, no type.
    void saveAndAddNext()
    {
        enterEndMill("1");
        click("toolkitSaveNext");
        QCOMPARE(m_toolkit->count(), 1);
        verifyBlank();
        QVERIFY(!enabled("toolkitCancel"));
        choose(1);
        for (const char *code : { "CD", "CL", "SD", "OL", "FL" })
            QCOMPARE(text(QString("toolkitField-") + code), "");
    }

    void problemsKeepItFromSaving()
    {
        enterEndMill("1");
        type("CD", "11");
        QVERIFY(!enabled("toolkitSave"));
        QVERIFY(!enabled("toolkitSaveNext"));
        QCOMPARE(text("toolkitHint-CD"), m_toolkit->problems(tool()).value("CD").toString());
        QVERIFY(!text("toolkitHint-CD").isEmpty());
        type("CD", "1");
        QCOMPARE(text("toolkitHint-CD"), "");
        QVERIFY(enabled("toolkitSave"));

        click("toolkitMilling");
        QVERIFY(!enabled("toolkitSave"));
        QVERIFY(!text("toolkitHint-marks").isEmpty());
        click("toolkitDrilling");
        QVERIFY(enabled("toolkitSave"));
        QCOMPARE(m_toolkit->count(), 0);
    }

    void cancelChanges()
    {
        const QString id = add(EndMill);
        select(id);
        type("CD", "3");
        click("toolkitCancel");
        QCOMPARE(text("toolkitField-CD"), "1");
        QVERIFY(!enabled("toolkitCancel"));
        QCOMPARE(m_dialog->property("toolId"), id);
    }

    // Every way out asks; Cancel stays, Discard goes.
    void unsavedChangesAsk_data()
    {
        QTest::addColumn<QString>("way");
        for (const char *way : { "choose", "add", "copy", "close", "escape" })
            QTest::newRow(way) << way;
    }
    void unsavedChangesAsk()
    {
        QFETCH(QString, way);
        const QString id = add(EndMill);
        QVariantMap larger = EndMill;
        larger["name"] = "Larger";
        const QString other = add(larger);
        select(id);
        const auto leave = [&] {
            if (way == "choose")
                click("toolkitTool-" + other);
            else if (way == "add")
                click("toolkitAdd");
            else if (way == "copy")
                click("toolkitCopy");
            else if (way == "close")
                click("toolkitClose");
            else
                QTest::keyClick(m_window.get(), Qt::Key_Escape);
        };
        type("CD", "3");
        leave();
        QTRY_VERIFY(asking());
        click("toolkitQuestionCancel");
        QTRY_VERIFY(!asking());
        QCOMPARE(text("toolkitField-CD"), "3");
        QCOMPARE(m_dialog->property("toolId"), id);
        QVERIFY(m_dialog->property("opened").toBool());

        find("toolkitField-CD")->forceActiveFocus();
        leave();
        QTRY_VERIFY(asking());
        click("toolkitQuestionAnswer");
        QTRY_VERIFY(!asking());
        QCOMPARE(m_toolkit->tool(id).value("values").toMap().value("CD").toDouble(), 1.0);
        if (way == "choose") {
            QCOMPARE(m_dialog->property("toolId"), other);
        } else if (way == "add") {
            verifyBlank();
        } else if (way == "copy") {
            QCOMPARE(m_dialog->property("toolId"), "");
            QCOMPARE(text("toolkitField-CD"), "1"); // of the tool as it is saved
        } else {
            QTRY_VERIFY(!m_dialog->property("visible").toBool());
        }
    }

    void leavesWithoutAQuestion()
    {
        const QString id = add(EndMill);
        select(id);
        click("toolkitAdd");
        QVERIFY(!asking());
        verifyBlank();
        QTest::keyClick(m_window.get(), Qt::Key_Escape);
        QTRY_VERIFY(!m_dialog->property("visible").toBool());
    }

    void copies()
    {
        select(add(EndMill));
        click("toolkitCopy");
        QCOMPARE(m_dialog->property("toolId"), "");
        QCOMPARE(text("toolkitField-SD"), "3.175");
        QVERIFY(enabled("toolkitType"));
        QVERIFY(enabled("toolkitSave"));
        type("CD", "2");
        click("toolkitSave");
        QCOMPARE(m_toolkit->count(), 2);
        QCOMPARE(m_toolkit->index(1).data(Toolkit::NameRole), "End mill D2*4*D3.175*38L*2F");
    }

    void deletes()
    {
        const QString id = add(EndMill);
        select(id);
        click("toolkitDelete");
        QTRY_VERIFY(asking());
        click("toolkitQuestionCancel");
        QTRY_VERIFY(!asking());
        QCOMPARE(m_toolkit->count(), 1);
        click("toolkitDelete");
        QTRY_VERIFY(asking());
        click("toolkitQuestionAnswer");
        QTRY_COMPARE(m_toolkit->count(), 0);
        verifyBlank();
    }

    void editedFieldAndMarker()
    {
        choose(0);
        find("toolkitField-BT")->forceActiveFocus();
        QVERIFY(find("toolMarker-BT")->property("highlighted").toBool());
        QVERIFY(!find("toolMarker-BA")->property("highlighted").toBool());
        QTest::keyClick(m_window.get(), Qt::Key_Tab);
        QVERIFY(find("toolkitField-BA")->hasActiveFocus());
        QVERIFY(!find("toolMarker-BT")->property("highlighted").toBool());
        QVERIFY(find("toolMarker-BA")->property("highlighted").toBool());
    }

    // The markers stay on the sheet and apart from each other, whatever the numbers.
    void markersStayReadable()
    {
        const QList<QVariantMap> tools = {
            values(0, { { "BT", 0 }, { "BA", 5 }, { "SD", 25 } }
             ),
            values(0, { { "BT", 5 }, { "BA", 150 }, { "SD", 5.1 } }
             ),
            values(1, { { "CD", 0.1 }, { "SD", 25 } }
             ),
            values(1, { { "CD", 10 }, { "SD", 0.5 } }
             ),
            values(2, { { "CD", 20 }, { "BA", 60 }, { "SD", 0.5 } }
             ),
            values(2, { { "CD", 0.05 }, { "BA", 180 }, { "SD", 25 } }
             ),
        };
        for (const QVariantMap &tool : tools) {
            click("toolkitAdd");
            if (asking())
                click("toolkitQuestionAnswer");
            choose(tool.value("index").toInt());
            const QVariantMap numbers = tool.value("values").toMap();
            for (auto number = numbers.begin(); number != numbers.end(); ++number)
                type(number.key(), number.value().toString());
            QQuickItem *drawing = find("toolkitDrawing");
            const QRectF sheet = drawing->mapRectToScene(drawing->boundingRect());
            QList<QRectF> places;
            for (const char *code : { "BT", "BA", "CD", "CL", "SD", "OL" }) {
                if (QQuickItem *marker = find(QString("toolMarker-") + code)) {
                    const QRectF place = marker->mapRectToScene(marker->boundingRect());
                    QVERIFY2(sheet.contains(place), code);
                    for (const QRectF &earlier : std::as_const(places))
                        QVERIFY2(!earlier.intersects(place), code);
                    places.append(place);
                }
            }
        }
    }

    void fileOfANewerVersion()
    {
        close();
        QFile file(path());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"format\":2}");
        file.close();
        open();
        QVERIFY(find("toolkitError")->isVisible());
        QCOMPARE(text("toolkitError"), m_toolkit->error());
        for (const char *name : { "toolkitAdd", "toolkitCopy", "toolkitDelete", "toolkitSave",
                                  "toolkitSaveNext", "toolkitType", "toolkitName" })
            QVERIFY2(!enabled(name), name);
        QVERIFY(enabled("toolkitClose"));
    }

    void failedWriteKeepsTheForm()
    {
        enterEndMill("1");
        QVERIFY(QDir().mkpath(path())); // nothing can replace a folder
        click("toolkitSaveNext");
        QCOMPARE(m_toolkit->count(), 0);
        QVERIFY(find("toolkitError")->isVisible());
        QCOMPARE(text("toolkitField-CD"), "1");
        QVERIFY(enabled("toolkitSave"));
        QCOMPARE(warnings.size(), 1); // the reason, for the log
        warnings.clear();
    }

    void fits()
    {
        for (int index : { 0, 1, 2 }) {
            choose(index);
            QVERIFY(m_dialog->property("implicitHeight").toReal() <= 800);
            QVERIFY(m_dialog->property("implicitWidth").toReal() <= 1100);
            for (const char *name : { "toolkitClose", "toolkitDrilling", "toolkitDelete" }) {
                QQuickItem *item = find(name);
                QVERIFY2(QRectF(0, 0, 1280, 896)
                             .contains(item->mapRectToScene(item->boundingRect())),
                         name);
            }
        }
    }

    // The types are texts of the language: a new list must not select its first one.
    void language()
    {
        LongLabels labels;
        QVERIFY(QCoreApplication::installTranslator(&labels));
        m_qml->retranslate();
        QCOMPARE(find("toolkitType")->property("currentIndex"), -1);
        verifyBlank();
        choose(1);
        QCOMPARE(find("toolkitType")->property("displayText"), QString::fromUtf8("Schaftfräser"));
        QVERIFY(QCoreApplication::removeTranslator(&labels));
        m_qml->retranslate();
        QCOMPARE(find("toolkitType")->property("displayText"), "End mill");
        click("toolkitCancel");
        verifyBlank();
        choose(0);
        type("BT", "9");
        emit GrblLanguage::instance() -> languageChanged();
        QCOMPARE(text("toolkitField-BT"), "9");
        QVERIFY(!text("toolkitHint-BT").isEmpty());
    }

private:
    QString path() const { return m_folder->filePath("toolkit.json"); }

    void open()
    {
        m_toolkit = std::make_unique<Toolkit>(path());
        m_window = std::make_unique<QQuickWindow>();
        m_window->resize(1280, 896);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        QQmlComponent component(m_qml.get(), QUrl("qrc:/qt/qml/QtGrbl/Toolkit/ToolkitDialog.qml"));
        m_dialog.reset(component.createWithInitialProperties({
            { "toolkit", QVariant::fromValue(m_toolkit.get())         },
            { "parent",  QVariant::fromValue(m_window->contentItem()) }
        }));
        QVERIFY2(m_dialog, qPrintable(component.errorString()));
        QMetaObject::invokeMethod(m_dialog.get(), "open");
        QTRY_VERIFY(m_dialog->property("opened").toBool());
    }
    void close()
    {
        m_dialog.reset();
        m_window.reset();
        m_toolkit.reset();
    }

    QQuickItem *find(const QString &name) const
    {
        QList<QQuickItem *> queue{ m_window->contentItem() };
        while (!queue.isEmpty()) {
            QQuickItem *item = queue.takeFirst();
            if (item->objectName() == name)
                return item;
            queue += item->childItems();
        }
        return nullptr;
    }
    bool enabled(const QString &name) const { return find(name)->isEnabled(); }
    QString text(const QString &name) const { return find(name)->property("text").toString(); }
    QVariantMap tool() const { return m_dialog->property("tool").toMap(); }
    bool asking() const
    {
        const QQuickItem *answer = find("toolkitQuestionAnswer");
        return answer && answer->isVisible();
    }

    void click(const QString &name)
    {
        // Lists and rows are laid out on the next frame.
        QTRY_VERIFY2(find(name) && find(name)->isVisible() && find(name)->width() > 0,
                     qPrintable(name));
        QTest::qWait(20);
        QQuickItem *item = find(name);
        QTest::mouseClick(m_window.get(), Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene(item->boundingRect().center()).toPoint());
        QTest::qWait(20);
    }
    void choose(int index)
    {
        QQuickItem *selector = find("toolkitType");
        QVERIFY(selector->isEnabled());
        selector->setProperty("currentIndex", index);
        QMetaObject::invokeMethod(selector, "activated", index);
        QTRY_VERIFY(find("toolkitField-SD"));
        QTest::qWait(20);
    }
    void type(const QString &code, const QString &number)
    {
        QQuickItem *field = find("toolkitField-" + code);
        QVERIFY2(field, qPrintable(code));
        field->forceActiveFocus();
        QMetaObject::invokeMethod(field, "selectAll");
        QTest::keyClick(m_window.get(), Qt::Key_Backspace);
        for (const QChar &key : number)
            QTest::keyClick(m_window.get(), key.toLatin1());
        QCOMPARE(text(field->objectName()), number);
    }
    void enterEndMill(const QString &diameter)
    {
        choose(1);
        type("CD", diameter);
        type("CL", "4");
        type("SD", "3.175");
        type("OL", "38");
        type("FL", "2");
    }
    QString add(const QVariantMap &tool) { return m_toolkit->save(tool); }
    void select(const QString &id)
    {
        click("toolkitTool-" + id);
        QCOMPARE(m_dialog->property("toolId"), id);
    }
    static QVariantMap values(int index, const QVariantMap &numbers)
    {
        return {
            { "index",  index   },
            { "values", numbers }
        };
    }
    void verifyBlank()
    {
        QCOMPARE(m_dialog->property("toolId"), "");
        QCOMPARE(find("toolkitType")->property("currentIndex"), -1);
        QCOMPARE(text("toolkitName"), "");
        QVERIFY(enabled("toolkitType"));
        QVERIFY(!find("toolkitField-SD"));
        QVERIFY(!find("toolMarker-SD"));
        QVERIFY(!find("toolkitMilling")->isVisible());
        QVERIFY(!find("toolkitDrilling")->isVisible());
    }

    std::unique_ptr<QQmlEngine> m_qml;
    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<Toolkit> m_toolkit;
    std::unique_ptr<QQuickWindow> m_window;
    std::unique_ptr<QObject> m_dialog;
    QtMessageHandler m_before = nullptr;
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
