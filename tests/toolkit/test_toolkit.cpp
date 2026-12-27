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
#include "toolfile.h"
#include "toolkit.h"

#include <QAbstractItemModelTester>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

using namespace QtGrbl;

namespace {

QVariantMap endMill(double diameter)
{
    return {
        { "type",     "endmill"      },
        { "name",     ""             },
        { "milling",  true           },
        { "drilling", false          },
        { "values",
         QVariantMap{ { "CD", diameter },
                       { "CL", 4 },
                       { "SD", 3.175 },
                       { "OL", 38 },
                       { "FL", 2 } } }
    };
}

QVariantMap drill(double diameter)
{
    return {
        { "type",     "drill"         },
        { "name",     ""              },
        { "milling",  false           },
        { "drilling", true            },
        { "values",
         QVariantMap{ { "CD", diameter },
                       { "BA", 118 },
                       { "CL", 10 },
                       { "SD", 3.175 },
                       { "OL", 38 } } }
    };
}

QVariantMap vbit(double tip, double angle)
{
    return {
        { "type",     "vbit"                                                                   },
        { "name",     ""                                                                       },
        { "milling",  true                                                                     },
        { "drilling", false                                                                    },
        { "values",
         QVariantMap{ { "BT", tip }, { "BA", angle }, { "SD", 4 }, { "OL", 50 }, { "FL", 3 } } }
    };
}

QStringList names(const QList<Tool> &tools)
{
    QStringList result;
    for (const Tool &tool : tools)
        result.append(tool.name);
    return result;
}

} // namespace

class TestToolkit : public QObject
{
    Q_OBJECT
private slots:
    void init()
    {
        m_folder = std::make_unique<QTemporaryDir>();
        QVERIFY(m_folder->isValid());
    }

    void startsEmpty()
    {
        const Toolkit toolkit(path());
        QCOMPARE(toolkit.count(), 0);
        QVERIFY(toolkit.error().isEmpty());
        QVERIFY(toolkit.writable());
        QVERIFY(!QFile::exists(path()));
    }

    void savesAndLoads()
    {
        QString id;
        {
            Toolkit toolkit(path());
            QAbstractItemModelTester tester(&toolkit);
            QSignalSpy changed(&toolkit, &Toolkit::changed);
            id = toolkit.save(drill(0.65));
            QVERIFY(!id.isEmpty());
            QCOMPARE(changed.size(), 1);
            QVERIFY(!toolkit.save(vbit(0.1, 60)).isEmpty());
            QCOMPARE(toolkit.count(), 2);
        }
        const Toolkit toolkit(path());
        QCOMPARE(toolkit.count(), 2);
        // Sorted: V-bits before drills.
        QCOMPARE(toolkit.data(toolkit.index(0), Toolkit::TypeRole), "vbit");
        QCOMPARE(toolkit.data(toolkit.index(1), Toolkit::IdRole), id);
        QCOMPARE(toolkit.data(toolkit.index(1), Toolkit::NameRole),
                 QString::fromUtf8("Drill D0.65*118°*10*D3.175*38L"));
        QVERIFY(toolkit.data(toolkit.index(1), Toolkit::SummaryRole).toString().contains("0.65"));
        const QVariantMap tool = toolkit.tool(id);
        QCOMPARE(tool.value("type"), "drill");
        QCOMPARE(tool.value("drilling"), true);
        QCOMPARE(tool.value("milling"), false);
        QCOMPARE(tool.value("values").toMap().value("CD").toDouble(), 0.65);
        QVERIFY(toolkit.tool("unknown").isEmpty());
    }

    void changesATool()
    {
        Toolkit toolkit(path());
        QAbstractItemModelTester tester(&toolkit);
        const QString id = toolkit.save(endMill(1));
        QVERIFY(!toolkit.save(endMill(2)).isEmpty());
        QVariantMap tool = toolkit.tool(id);
        tool["name"] = "Worn";
        QVariantMap values = tool.value("values").toMap();
        values["CD"] = 3;
        tool["values"] = values;
        QCOMPARE(toolkit.save(tool), id);
        QCOMPARE(toolkit.count(), 2);
        QCOMPARE(toolkit.data(toolkit.index(1), Toolkit::NameRole), "Worn"); // now the larger one
        QCOMPARE(Toolkit(path()).tool(id), toolkit.tool(id));
    }

    void refusesToSave()
    {
        Toolkit toolkit(path());
        const QString id = toolkit.save(endMill(1));
        QVariantMap other = drill(1);
        other["id"] = id;
        QVERIFY(toolkit.save(other).isEmpty()); // another type
        QVariantMap unknown = endMill(1);
        unknown["id"] = "gone";
        QVERIFY(toolkit.save(unknown).isEmpty());
        QVERIFY(toolkit.save(endMill(1000)).isEmpty());
        QVERIFY(toolkit.save({ }).isEmpty());
        QCOMPARE(toolkit.count(), 1);
        QVERIFY(toolkit.problems(endMill(1)).isEmpty());
        QVERIFY(toolkit.problems(endMill(1000)).contains("CD"));
        // As the dialog has it before anything is entered.
        QVERIFY(toolkit.problems({ }).contains("type"));
        QVariantMap blank = endMill(1);
        blank["values"] = QVariantMap{
            { "CD", QVariant() }
        };
        QVERIFY(toolkit.problems(blank).contains("CD"));
    }

    // One more than the file may have would make it a damaged one.
    void full()
    {
        QVERIFY(!Toolkit(path()).save(endMill(1)).isEmpty());
        QList<Tool> tools = readToolFile(path()).tools;
        const Tool tool = tools.value(0);
        while (tools.size() < 10000) {
            tools.append(tool);
            tools.last().id = QString::number(tools.size());
        }
        QString error;
        QVERIFY(writeToolFile(path(), tools, &error));
        Toolkit toolkit(path());
        QCOMPARE(toolkit.count(), 10000);
        QVERIFY(toolkit.save(endMill(2)).isEmpty());
        QCOMPARE(toolkit.count(), 10000);
        QCOMPARE(toolkit.save(toolkit.tool(tool.id)), tool.id); // a change adds none
    }

    void removes()
    {
        Toolkit toolkit(path());
        QAbstractItemModelTester tester(&toolkit);
        const QString first = toolkit.save(endMill(1));
        const QString second = toolkit.save(endMill(2));
        QVERIFY(!toolkit.remove("unknown"));
        QVERIFY(toolkit.remove(first));
        QCOMPARE(toolkit.count(), 1);
        const Toolkit again(path());
        QCOMPARE(again.count(), 1);
        QVERIFY(again.find(second));
        QVERIFY(!again.find(first));
    }

    void parametersForTheDialog()
    {
        const Toolkit toolkit(path());
        const QVariantList parameters = toolkit.parameters("vbit");
        QCOMPARE(parameters.size(), 5);
        const QVariantMap tip = parameters.first().toMap();
        QCOMPARE(tip.value("code"), "BT");
        QCOMPARE(tip.value("label"), "Bit tip");
        QCOMPARE(tip.value("unit"), "mm");
        QCOMPARE(tip.value("maximum").toDouble(), 5.0);
        QCOMPARE(tip.value("minimum").toDouble(), 0.0);
        QCOMPARE(tip.value("marker"), true);
        QCOMPARE(tip.value("whole"), false);
        const QVariantMap flutes = parameters.last().toMap();
        QCOMPARE(flutes.value("code"), "FL");
        QCOMPARE(flutes.value("minimum").toDouble(), 1.0);
        QCOMPARE(flutes.value("marker"), false);
        QCOMPARE(flutes.value("whole"), true);
        QVERIFY(toolkit.parameters("").isEmpty());
        QCOMPARE(toolkit.startMarks("drill"),
                 (QVariantMap{
                     { "milling",  false },
                     { "drilling", true  }
        }));
        QCOMPARE(toolkit.startMarks("vbit"),
                 (QVariantMap{
                     { "milling",  true  },
                     { "drilling", false }
        }));
        QCOMPARE(toolkit.suggestedName(drill(0.8)),
                 QString::fromUtf8("Drill D0.8*118°*10*D3.175*38L"));
    }

    // Drills only for drilling, whatever is asked for.
    void suitability()
    {
        Toolkit toolkit(path());
        QVariantMap cheat = drill(0.8);
        cheat["milling"] = true;
        QVERIFY(!toolkit.save(cheat).isEmpty());
        QVERIFY(!toolkit.save(vbit(0.1, 60)).isEmpty());
        QVERIFY(!toolkit.save(endMill(1)).isEmpty());
        QVariantMap both = endMill(2);
        both["drilling"] = true;
        QVERIFY(!toolkit.save(both).isEmpty());
        QVariantMap drillingBit = vbit(0.2, 90);
        drillingBit["drilling"] = true;
        QVERIFY(!toolkit.save(drillingBit).isEmpty());
        QVariantMap onlyDrilling = endMill(3);
        onlyDrilling["milling"] = false;
        onlyDrilling["drilling"] = true;
        QVERIFY(!toolkit.save(onlyDrilling).isEmpty());

        const QString narrow = QString::fromUtf8("V-bit D4*60°*0.1*50L*3F");
        const QString wide = QString::fromUtf8("V-bit D4*90°*0.2*50L*3F");
        QCOMPARE(names(toolkit.suitable(Toolkit::Use::Isolation)),
                 QStringList({ narrow, wide, "End mill D1*4*D3.175*38L*2F",
                               "End mill D2*4*D3.175*38L*2F" }));
        QCOMPARE(names(toolkit.suitable(Toolkit::Use::Outline)),
                 QStringList({ "End mill D1*4*D3.175*38L*2F", "End mill D2*4*D3.175*38L*2F" }));
        QCOMPARE(names(toolkit.suitable(Toolkit::Use::Drilling)),
                 QStringList({ wide, "End mill D2*4*D3.175*38L*2F", "End mill D3*4*D3.175*38L*2F",
                               QString::fromUtf8("Drill D0.8*118°*10*D3.175*38L") }));
    }

    // Kept beside the file, never over an earlier one.
    void damagedFile()
    {
        for (const QByteArray &damage : { QByteArray("{ damaged 1"), QByteArray("{ damaged 2") }) {
            write(path(), damage);
            Toolkit toolkit(path());
            QCOMPARE(toolkit.count(), 0);
            QVERIFY(!toolkit.error().isEmpty());
            QVERIFY(toolkit.writable());
            QVERIFY(!QFile::exists(path()));
            QVERIFY(!toolkit.save(endMill(1)).isEmpty());
        }
        QCOMPARE(read(path() + ".bad"), "{ damaged 1");
        QCOMPARE(read(path() + ".bad.1"), "{ damaged 2");
    }

    // Views and the dialog read every text again.
    void textsFollowTheLanguage()
    {
        write(path(), "{ damaged");
        Toolkit toolkit(path());
        QVERIFY(!toolkit.error().isEmpty());
        QSignalSpy errors(&toolkit, &Toolkit::errorChanged);
        emit GrblLanguage::instance() -> languageChanged();
        QCOMPARE(errors.size(), 1);
        QVERIFY(!toolkit.save(endMill(1)).isEmpty());
        QSignalSpy data(&toolkit, &Toolkit::dataChanged);
        emit GrblLanguage::instance() -> languageChanged();
        QCOMPARE(data.size(), 1);
    }

    // Neither replaced nor lost when it cannot be put aside.
    void damagedFileThatStays()
    {
        write(path(), "{ damaged");
        const auto normal = QFile::permissions(m_folder->path());
        QVERIFY(QFile::setPermissions(m_folder->path(), QFile::ReadOwner | QFile::ExeOwner));
        const auto restore = qScopeGuard([&] { QFile::setPermissions(m_folder->path(), normal); });
        if (QFile probe(m_folder->filePath("probe")); probe.open(QIODevice::WriteOnly))
            QSKIP("This user may write everywhere.");
        Toolkit toolkit(path());
        QVERIFY(!toolkit.writable());
        QVERIFY(!toolkit.error().isEmpty());
        QFile::setPermissions(m_folder->path(), normal);
        QVERIFY(toolkit.save(endMill(1)).isEmpty());
        QVERIFY(!toolkit.remove("a"));
        QCOMPARE(read(path()), "{ damaged");
    }

    void newerFileIsNotWritten()
    {
        const QByteArray newer = "{\"format\":2,\"tools\":[]}";
        write(path(), newer);
        Toolkit toolkit(path());
        QVERIFY(!toolkit.writable());
        QVERIFY(!toolkit.error().isEmpty());
        QVERIFY(toolkit.save(endMill(1)).isEmpty());
        QVERIFY(!toolkit.remove("a"));
        QCOMPARE(toolkit.count(), 0);
        QCOMPARE(read(path()), newer);
    }

    void unreadableFileIsNotWritten()
    {
        QVERIFY(QDir().mkpath(path())); // a folder of that name
        Toolkit toolkit(path());
        QVERIFY(!toolkit.error().isEmpty());
        QVERIFY(!toolkit.writable());
        QVERIFY(toolkit.save(endMill(1)).isEmpty());
        QVERIFY(!toolkit.remove("a"));
    }

    void failedWriteChangesNothing()
    {
        write(m_folder->filePath("file"), "x");
        Toolkit toolkit(m_folder->filePath("file/toolkit.json")); // its folder is a file
        QSignalSpy errors(&toolkit, &Toolkit::errorChanged);
        QVERIFY(toolkit.save(endMill(1)).isEmpty());
        QVERIFY(!toolkit.remove("a"));
        QCOMPARE(toolkit.count(), 0);
        QVERIFY(!toolkit.error().isEmpty());
        QCOMPARE(errors.size(), 1);
    }

    void failedWriteKeepsTheTools()
    {
        Toolkit toolkit(path());
        const QString id = toolkit.save(endMill(1));
        const QVariantMap before = toolkit.tool(id);
        const QByteArray file = read(path());
        const auto normal = QFile::permissions(m_folder->path());
        QVERIFY(QFile::setPermissions(m_folder->path(), QFile::ReadOwner | QFile::ExeOwner));
        const auto restore = qScopeGuard([&] { QFile::setPermissions(m_folder->path(), normal); });
        if (QFile probe(m_folder->filePath("probe")); probe.open(QIODevice::WriteOnly))
            QSKIP("This user may write everywhere.");

        QSignalSpy changed(&toolkit, &Toolkit::changed);
        QVariantMap edited = before;
        edited["name"] = "Edited";
        QVERIFY(toolkit.save(edited).isEmpty());
        QVERIFY(!toolkit.error().isEmpty());
        QVERIFY(toolkit.save(endMill(2)).isEmpty());
        QVERIFY(!toolkit.remove(id));
        QCOMPARE(toolkit.count(), 1);
        QCOMPARE(toolkit.tool(id), before);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(read(path()), file);

        // Works again as soon as the folder does.
        QFile::setPermissions(m_folder->path(), normal);
        QCOMPARE(toolkit.save(edited), id);
        QVERIFY(toolkit.error().isEmpty());
    }

private:
    QString path() const { return m_folder->filePath("toolkit.json"); }
    static void write(const QString &path, const QByteArray &data)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(data), data.size());
    }
    static QByteArray read(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> m_folder;
};

QTEST_GUILESS_MAIN(TestToolkit)
#include "test_toolkit.moc"
