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

#include "toolfile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

using namespace QtGrbl;

namespace {

Tool drill(const QString &id, double diameter)
{
    Tool tool;
    tool.id = id;
    tool.type = ToolType::Drill;
    tool.name = QStringLiteral("Drill");
    tool.drilling = true;
    tool.milling = false;
    tool.values[ToolCode::Angle] = 118;
    tool.values[ToolCode::Diameter] = diameter;
    tool.values[ToolCode::CuttingLength] = 10;
    tool.values[ToolCode::Shank] = 3.175;
    tool.values[ToolCode::OverallLength] = 38;
    return tool;
}

Tool vbit(const QString &id)
{
    Tool tool;
    tool.id = id;
    tool.type = ToolType::VBit;
    tool.name = QStringLiteral("V");
    tool.milling = true;
    tool.drilling = true;
    tool.values = {
        { ToolCode::Tip,           0  },
        { ToolCode::Angle,         60 },
        { ToolCode::Shank,         4  },
        { ToolCode::OverallLength, 50 },
        { ToolCode::Flutes,        3  }
    };
    return tool;
}

Tool endMill(const QString &id)
{
    Tool tool;
    tool.id = id;
    tool.type = ToolType::EndMill;
    tool.name = QStringLiteral("E");
    tool.milling = true;
    tool.values = {
        { ToolCode::Diameter,      1     },
        { ToolCode::CuttingLength, 4     },
        { ToolCode::Shank,         3.175 },
        { ToolCode::OverallLength, 38    },
        { ToolCode::Flutes,        2     }
    };
    return tool;
}

QByteArray file(const QByteArray &tools)
{
    return "{\"format\":1,\"tools\":[" + tools + "]}";
}

QByteArray json(const QByteArray &id)
{
    return "{\"id\":\"" + id
        + "\",\"type\":\"drill\",\"name\":\"Drill\","
          "\"milling\":false,\"drilling\":true,"
          "\"values\":{\"BA\":118,\"CD\":0.65,\"CL\":10,\"SD\":3.175,\"OL\":38}}";
}

} // namespace

class TestToolfile : public QObject
{
    Q_OBJECT
private slots:
    void roundTrip();
    void schema();
    void noFile();
    void valid();
    void damaged_data();
    void damaged();
    void newer();
    void tooLarge();
    void notAFile();
    void failedWrite();
    void replacesWhole();
};

void TestToolfile::roundTrip()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("sub/toolkit.json");
    const QList<Tool> tools = { drill("a", 0.65), vbit("b"), endMill("c") };
    QString error;
    QVERIFY2(writeToolFile(path, tools, &error), qPrintable(error));
    const ToolFileResult result = readToolFile(path);
    QCOMPARE(result.state, ToolFileResult::State::Ok);
    QCOMPARE(result.tools.size(), 3);
    for (int i = 0; i < tools.size(); ++i) {
        QCOMPARE(result.tools[i].id, tools[i].id);
        QCOMPARE(result.tools[i].type, tools[i].type);
        QCOMPARE(result.tools[i].name, tools[i].name);
        QCOMPARE(result.tools[i].milling, tools[i].milling);
        QCOMPARE(result.tools[i].drilling, tools[i].drilling);
        QCOMPARE(result.tools[i].values, tools[i].values);
    }

    QList<Tool> quoted = tools;
    quoted[0].name = QString::fromUtf8("Drill \"A\"\nПривет");
    QVERIFY(writeToolFile(path, quoted, &error));
    const ToolFileResult reread = readToolFile(path);
    QCOMPARE(reread.state, ToolFileResult::State::Ok);
    QCOMPARE(reread.tools.size(), 3);
    QCOMPARE(reread.tools[0].name, quoted[0].name);

    QVERIFY(writeToolFile(path, { }, &error));
    QVERIFY(QFileInfo::exists(path));
    QCOMPARE(readToolFile(path).state, ToolFileResult::State::Ok);
    QVERIFY(readToolFile(path).tools.isEmpty());
}

// What another version of the app will find in the file.
void TestToolfile::schema()
{
    const QJsonObject root = QJsonDocument::fromJson(toolsToJson({ drill("a", 0.65), vbit("b"),
                                                                   endMill("c") }))
                                 .object();
    QCOMPARE(root.value("format"), QJsonValue(1));
    const QJsonArray tools = root.value("tools").toArray();
    QCOMPARE(tools.size(), 3);
    QCOMPARE(tools[0].toObject(), QJsonDocument::fromJson(json("a")).object());
    QCOMPARE(tools[1].toObject().value("type"), QJsonValue("vbit"));
    QCOMPARE(tools[1].toObject().value("milling"), QJsonValue(true));
    QCOMPARE(tools[1].toObject().value("values").toObject().value("BT"), QJsonValue(0));
    QCOMPARE(tools[2].toObject().value("type"), QJsonValue("endmill"));
}

void TestToolfile::noFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const ToolFileResult result = readToolFile(dir.filePath("missing.json"));
    QCOMPARE(result.state, ToolFileResult::State::Ok);
    QVERIFY(result.tools.isEmpty());
}

void TestToolfile::valid()
{
    const ToolFileResult result = toolsFromJson(file(json("a") + "," + json("b")));
    QCOMPARE(result.state, ToolFileResult::State::Ok);
    QCOMPARE(result.tools.size(), 2);

    // A drill never mills, whatever the file says.
    const ToolFileResult milling = toolsFromJson(file(json("a").replace("\"milling\":false",
                                                                        "\"milling\":true")));
    QCOMPARE(milling.state, ToolFileResult::State::Ok);
    QCOMPARE(milling.tools.size(), 1);
    QVERIFY(!milling.tools.first().milling);
}

void TestToolfile::damaged_data()
{
    QTest::addColumn<QByteArray>("data");

    QTest::newRow("empty") << QByteArray();
    QTest::newRow("open brace") << QByteArray("{");
    QTest::newRow("array") << QByteArray("[]");
    QTest::newRow("empty object") << QByteArray("{}");
    QTest::newRow("no tools") << QByteArray("{\"format\":1}");
    QTest::newRow("tools not array") << QByteArray("{\"format\":1,\"tools\":{}}");
    QTest::newRow("format string") << QByteArray("{\"format\":\"1\",\"tools\":[]}");
    QTest::newRow("format 0") << QByteArray("{\"format\":0,\"tools\":[]}");
    QTest::newRow("format 1.5") << QByteArray("{\"format\":1.5,\"tools\":[]}");
    QTest::newRow("tool number") << file("1");
    QTest::newRow("duplicate id") << file(json("a") + "," + json("a"));
    QTest::newRow("empty id") << file(json(""));
    const auto changed = [](const QByteArray &from, const QByteArray &to) {
        const QByteArray good = json("a");
        Q_ASSERT(good.count(from) == 1);
        return file(QByteArray(good).replace(from, to));
    };
    QTest::newRow("bad type") << changed("\"type\":\"drill\"", "\"type\":\"saw\"");
    QTest::newRow("values missing") << changed("\"values\"", "\"other\"");
    QTest::newRow("values array")
        << file(json("a").replace(json("a").mid(json("a").indexOf("{\"BA\"")), "[118]}"));
    QTest::newRow("value string") << changed("0.65", "\"0.65\"");
    // 0 would be a valid tip: only the JSON type tells.
    const QByteArray bit = "{\"id\":\"v\",\"type\":\"vbit\",\"name\":\"V\",\"milling\":true,"
                           "\"drilling\":false,\"values\":{\"BT\":0,\"BA\":60,\"SD\":4,\"OL\":50,"
                           "\"FL\":3}}";
    Q_ASSERT(bit.count("\"BT\":0") == 1);
    for (const QByteArray &value : { QByteArray("\"0\""), QByteArray("null"), QByteArray("false") })
        QTest::addRow("tip %s", value.constData())
            << file(QByteArray(bit).replace("\"BT\":0", "\"BT\":" + value));
    QTest::newRow("value missing") << changed("\"CD\":0.65,", "");
    QTest::newRow("value unknown") << changed("\"CD\"", "\"BT\":1,\"CD\"");
    QTest::newRow("diameter too large") << changed("0.65", "1000");
    QTest::newRow("name number") << changed("\"Drill\"", "1");
    QTest::newRow("id number") << changed("\"a\"", "1");
    QTest::newRow("type number") << changed("\"type\":\"drill\"", "\"type\":1");
    QTest::newRow("drilling number") << changed("true", "1");
    QTest::newRow("milling string") << changed("false", "\"false\"");
    QTest::newRow("good then bad")
        << file(json("a") + "," + json("b").replace("\"type\":\"drill\"", "\"type\":\"saw\""));

    QByteArrayList many;
    for (int i = 0; i < 10001; ++i)
        many << json(QByteArray::number(i));
    QTest::newRow("too many tools") << file(many.join(','));
}

void TestToolfile::damaged()
{
    QFETCH(QByteArray, data);
    const ToolFileResult result = toolsFromJson(data);
    QCOMPARE(result.state, ToolFileResult::State::Damaged);
    QVERIFY(result.tools.isEmpty());
}

void TestToolfile::newer()
{
    for (const char *data : { "{\"format\":2,\"tools\":[]}", "{\"format\":2}",
                              "{\"format\":2,\"tools\":[{\"new\":1}],\"more\":{}}" }) {
        const ToolFileResult result = toolsFromJson(data);
        QCOMPARE(result.state, ToolFileResult::State::Newer);
        QVERIFY(result.tools.isEmpty());
    }
}

void TestToolfile::tooLarge()
{
    // Fine apart from its size.
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QFile large(dir.filePath("toolkit.json"));
    QVERIFY(large.open(QIODevice::WriteOnly));
    large.write(file(json("a")));
    large.write(QByteArray(17 * 1024 * 1024, ' '));
    large.close();
    QCOMPARE(readToolFile(large.fileName()).state, ToolFileResult::State::Damaged);
}

void TestToolfile::notAFile()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const ToolFileResult result = readToolFile(dir.path());
    QCOMPARE(result.state, ToolFileResult::State::Unreadable);

    const QString link = dir.filePath("link.json");
    QVERIFY(QFile::link(dir.filePath("gone.json"), link));
    QCOMPARE(readToolFile(link).state, ToolFileResult::State::Unreadable);
}

void TestToolfile::failedWrite()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString parent = dir.filePath("parent");
    QFile file(parent);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();

    QString error;
    QVERIFY(!writeToolFile(dir.filePath("parent/toolkit.json"), { drill("a", 0.65) }, &error));
    QVERIFY(!error.isEmpty());
}

void TestToolfile::replacesWhole()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath("toolkit.json");
    QString error;
    QVERIFY(writeToolFile(path, { drill("a", 0.65) }, &error));
    QVERIFY(writeToolFile(path, { drill("b", 0.8) }, &error));

    const ToolFileResult result = readToolFile(path);
    QCOMPARE(result.state, ToolFileResult::State::Ok);
    QCOMPARE(result.tools.size(), 1);
    QCOMPARE(result.tools[0].id, QStringLiteral("b"));
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
}

QTEST_GUILESS_MAIN(TestToolfile)
#include "test_toolfile.moc"
