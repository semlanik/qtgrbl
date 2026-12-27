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

#include "tool.h"

#include <QtTest>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace QtGrbl;

namespace {

Tool valid(ToolType type)
{
    Tool tool;
    tool.id = QStringLiteral("x");
    tool.name = QStringLiteral("n");
    tool.type = type;

    switch (type) {
    case ToolType::VBit:
        tool.milling = true;
        tool.values.insert(ToolCode::Tip, 0.1);
        tool.values.insert(ToolCode::Angle, 60);
        tool.values.insert(ToolCode::Shank, 4);
        tool.values.insert(ToolCode::OverallLength, 50);
        tool.values.insert(ToolCode::Flutes, 3);
        break;
    case ToolType::EndMill:
        tool.milling = true;
        tool.values.insert(ToolCode::Diameter, 1);
        tool.values.insert(ToolCode::CuttingLength, 4);
        tool.values.insert(ToolCode::Shank, 3.175);
        tool.values.insert(ToolCode::OverallLength, 38);
        tool.values.insert(ToolCode::Flutes, 2);
        break;
    case ToolType::Drill:
        tool.drilling = true;
        tool.values.insert(ToolCode::Angle, 118);
        tool.values.insert(ToolCode::Diameter, 0.65);
        tool.values.insert(ToolCode::CuttingLength, 10);
        tool.values.insert(ToolCode::Shank, 3.175);
        tool.values.insert(ToolCode::OverallLength, 38);
        break;
    case ToolType::None:
        break;
    }

    return tool;
}

// A plural for the translators: without a catalogue it reads "3 flute(s)".
QString flutes(int count)
{
    return QCoreApplication::translate("Toolkit", "%n flute(s)", nullptr, count);
}

QStringList codes(ToolType type)
{
    QStringList result;
    for (const auto &parameter : toolParameters(type))
        result << QString::fromLatin1(parameter.code);
    return result;
}

} // namespace

class TestTool : public QObject
{
    Q_OBJECT
private slots:
    void parameters();
    void labels();
    void summary();
    void limits_data();
    void limits();
    void validTools();
    void invalidValues();
    void typeAndMarks();
    void dimensions();
    void dimensionsWhileEntering();
    void names_data();
    void names();
    void nothingToName();
    void normalized();
    void startMarks();
    void drilled();
    void cutting();
    void order();
};

void TestTool::parameters()
{
    QCOMPARE(codes(ToolType::VBit),
             QStringList({ QStringLiteral("BT"), QStringLiteral("BA"), QStringLiteral("SD"),
                           QStringLiteral("OL"), QStringLiteral("FL") }));
    QCOMPARE(codes(ToolType::EndMill),
             QStringList({ QStringLiteral("CD"), QStringLiteral("CL"), QStringLiteral("SD"),
                           QStringLiteral("OL"), QStringLiteral("FL") }));
    QCOMPARE(codes(ToolType::Drill),
             QStringList({ QStringLiteral("CD"), QStringLiteral("BA"), QStringLiteral("CL"),
                           QStringLiteral("SD"), QStringLiteral("OL") }));
    QVERIFY(toolParameters(ToolType::None).empty());

    for (ToolType type : { ToolType::VBit, ToolType::EndMill, ToolType::Drill }) {
        for (const auto &parameter : toolParameters(type)) {
            if (QString::fromLatin1(parameter.code) == QStringLiteral("FL")) {
                QVERIFY(parameter.whole);
                QVERIFY(!parameter.marker);
            } else {
                QVERIFY(!parameter.whole);
                QVERIFY(parameter.marker);
            }
        }
    }
}

void TestTool::labels()
{
    const auto texts = [](ToolType type) {
        QStringList result;
        for (const ToolParameter &parameter : toolParameters(type))
            result << QString::fromUtf8(parameter.label) + u'|' + QString::fromUtf8(parameter.unit);
        return result;
    };
    const QString degrees = QString::fromUtf8("|°");
    QCOMPARE(texts(ToolType::VBit),
             QStringList({ "Bit tip|mm", "Bit angle" + degrees, "Shank|mm", "Overall length|mm",
                           "Flutes|" }));
    QCOMPARE(texts(ToolType::EndMill),
             QStringList({ "Cutting diameter|mm", "Cutting length|mm", "Shank|mm",
                           "Overall length|mm", "Flutes|" }));
    QCOMPARE(texts(ToolType::Drill),
             QStringList({ "Drill diameter|mm", "Point angle" + degrees, "Cutting length|mm",
                           "Shank|mm", "Overall length|mm" }));
}

void TestTool::summary()
{
    QCOMPARE(toolSummary(valid(ToolType::VBit)),
             QString::fromUtf8("BT 0.1 mm · BA 60° · SD 4 mm · OL 50 mm · ") + flutes(3));
    QCOMPARE(toolSummary(valid(ToolType::Drill)),
             QString::fromUtf8("CD 0.65 mm · BA 118° · CL 10 mm · SD 3.175 mm · OL 38 mm"));
    Tool tool = valid(ToolType::EndMill);
    tool.values.insert(ToolCode::Flutes, 1);
    QCOMPARE(toolSummary(tool),
             QString::fromUtf8("CD 1 mm · CL 4 mm · SD 3.175 mm · OL 38 mm · ") + flutes(1));
    // What is not entered is left out.
    tool.values.remove(ToolCode::CuttingLength);
    tool.values.remove(ToolCode::Flutes);
    QCOMPARE(toolSummary(tool), QString::fromUtf8("CD 1 mm · SD 3.175 mm · OL 38 mm"));
    QVERIFY(toolSummary(Tool{ }).isEmpty());
}

void TestTool::limits_data()
{
    QTest::addColumn<int>("type");
    QTest::addColumn<QString>("code");
    QTest::addColumn<double>("low");
    QTest::addColumn<double>("high");

    const auto row = [](ToolType type, const char *name, const char *code, double low,
                        double high) {
        QTest::addRow("%s %s", name, code) << int(type) << code << low << high;
    };
    row(ToolType::VBit, "V-bit", "BT", 0, 5);
    row(ToolType::VBit, "V-bit", "BA", 5, 150);
    row(ToolType::VBit, "V-bit", "SD", 0.5, 25);
    row(ToolType::VBit, "V-bit", "OL", 5, 300);
    row(ToolType::VBit, "V-bit", "FL", 1, 12);
    row(ToolType::EndMill, "end mill", "CD", 0.1, 10);
    row(ToolType::EndMill, "end mill", "CL", 0.1, 200);
    row(ToolType::EndMill, "end mill", "SD", 0.5, 25);
    row(ToolType::EndMill, "end mill", "OL", 5, 300);
    row(ToolType::EndMill, "end mill", "FL", 1, 12);
    row(ToolType::Drill, "drill", "CD", 0.05, 20);
    row(ToolType::Drill, "drill", "BA", 60, 180);
    row(ToolType::Drill, "drill", "CL", 0.1, 200);
    row(ToolType::Drill, "drill", "SD", 0.5, 25);
    row(ToolType::Drill, "drill", "OL", 5, 300);
}

void TestTool::limits()
{
    QFETCH(int, type);
    QFETCH(QString, code);
    QFETCH(double, low);
    QFETCH(double, high);

    const auto typeEnum = static_cast<ToolType>(type);
    const auto &parameters = toolParameters(typeEnum);
    const auto it = std::find_if(parameters.begin(), parameters.end(),
                                 [&code](const ToolParameter &parameter) {
                                     return code == QString::fromLatin1(parameter.code);
                                 });
    QVERIFY(it != parameters.end());
    QCOMPARE(it->minimum, low);
    QCOMPARE(it->maximum, high);

    // The others so that only the limit of this value counts.
    Tool tool = valid(typeEnum);
    if (typeEnum != ToolType::VBit)
        tool.values.insert(ToolCode::CuttingLength, 1);
    if (code == ToolCode::Tip || code == ToolCode::Angle)
        tool.values.insert(ToolCode::Shank, 25);
    if (code != ToolCode::OverallLength)
        tool.values.insert(ToolCode::OverallLength, 300);
    for (const double inside : { low, high }) {
        tool.values.insert(code, inside);
        const QMap<QString, QString> problems = toolProblems(tool);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.keys().join(u' ')));
    }
    const double step = it->whole ? 1 : 0.01;
    for (const double outside : { low - step, high + step }) {
        tool.values.insert(code, outside);
        QVERIFY(toolProblems(tool).contains(code));
    }
}

void TestTool::validTools()
{
    for (ToolType type : { ToolType::VBit, ToolType::EndMill, ToolType::Drill }) {
        QVERIFY(toolProblems(valid(type)).isEmpty());
    }
}

void TestTool::invalidValues()
{
    Tool tool = valid(ToolType::VBit);
    tool.values.remove(ToolCode::Tip);
    QVERIFY(toolProblems(tool).contains(QStringLiteral("BT")));

    tool = valid(ToolType::VBit);
    tool.values.insert(ToolCode::Shank, std::numeric_limits<double>::quiet_NaN());
    QVERIFY(toolProblems(tool).contains(QStringLiteral("SD")));

    tool = valid(ToolType::VBit);
    tool.values.insert(ToolCode::Shank, std::numeric_limits<double>::infinity());
    QVERIFY(toolProblems(tool).contains(QStringLiteral("SD")));

    tool = valid(ToolType::VBit);
    tool.values.insert(ToolCode::Flutes, 2.5);
    QVERIFY(toolProblems(tool).contains(QStringLiteral("FL")));
}

void TestTool::typeAndMarks()
{
    QVERIFY(toolProblems(Tool{ }).contains(QStringLiteral("type")));

    Tool tool = valid(ToolType::EndMill);
    tool.milling = false;
    QVERIFY(toolProblems(tool).contains(QStringLiteral("marks")));

    for (ToolType type : { ToolType::VBit, ToolType::EndMill }) {
        tool = valid(type);
        tool.milling = false;
        tool.drilling = true;
        QVERIFY(toolProblems(tool).isEmpty());
    }

    tool = valid(ToolType::Drill);
    tool.drilling = false;
    tool.milling = true;
    QVERIFY(toolProblems(tool).contains(QStringLiteral("marks")));
}

void TestTool::dimensions()
{
    Tool tool = valid(ToolType::VBit);
    tool.values.insert(ToolCode::Tip, 4);
    QVERIFY(toolProblems(tool).contains(QStringLiteral("BT")));

    tool = valid(ToolType::EndMill);
    tool.values.insert(ToolCode::CuttingLength, 38);
    QVERIFY(toolProblems(tool).contains(QStringLiteral("CL")));

    tool = valid(ToolType::VBit);
    tool.values.insert(ToolCode::Tip, 0);
    tool.values.insert(ToolCode::Angle, 5);
    tool.values.insert(ToolCode::Shank, 25);
    tool.values.insert(ToolCode::OverallLength, 50);
    QVERIFY(!toolProblems(tool).isEmpty());
}

// Each check needs only the numbers it compares.
void TestTool::dimensionsWhileEntering()
{
    Tool vbit;
    vbit.type = ToolType::VBit;
    vbit.milling = true;
    vbit.values = {
        { ToolCode::Tip,   4 },
        { ToolCode::Shank, 3 }
    };
    QCOMPARE(toolProblems(vbit).value(ToolCode::Tip), "Must be less than the shank.");

    Tool drill;
    drill.type = ToolType::Drill;
    drill.drilling = true;
    drill.values = {
        { ToolCode::CuttingLength, 40 },
        { ToolCode::OverallLength, 38 }
    };
    QCOMPARE(toolProblems(drill).value(ToolCode::CuttingLength),
             "Must be less than the overall length.");
}

// The size notation of the trade, as on the box of a bit: "D4*60*50L*3F".
void TestTool::names_data()
{
    QTest::addColumn<ToolType>("type");
    QTest::addColumn<QString>("without"); // the code of a number not entered yet
    QTest::addColumn<QString>("expected");
    const auto row = [](ToolType type, const char *without, const char *expected) {
        QTest::addRow("%d %s", int(type), without)
            << type << QString(without) << QString::fromUtf8(expected);
    };
    row(ToolType::VBit, "", "V-bit D4*60°*0.1*50L*3F");
    row(ToolType::VBit, "SD", "V-bit 60°*0.1*50L*3F");
    row(ToolType::VBit, "BA", "V-bit D4*0.1*50L*3F");
    row(ToolType::VBit, "BT", "V-bit D4*60°*50L*3F");
    row(ToolType::VBit, "OL", "V-bit D4*60°*0.1*3F");
    row(ToolType::VBit, "FL", "V-bit D4*60°*0.1*50L");
    row(ToolType::EndMill, "", "End mill D1*4*D3.175*38L*2F");
    row(ToolType::EndMill, "CD", "End mill 4*D3.175*38L*2F");
    row(ToolType::EndMill, "CL", "End mill D1*D3.175*38L*2F");
    row(ToolType::EndMill, "SD", "End mill D1*4*38L*2F");
    row(ToolType::EndMill, "OL", "End mill D1*4*D3.175*2F");
    row(ToolType::EndMill, "FL", "End mill D1*4*D3.175*38L");
    row(ToolType::Drill, "", "Drill D0.65*118°*10*D3.175*38L");
    row(ToolType::Drill, "CD", "Drill 118°*10*D3.175*38L");
    row(ToolType::Drill, "BA", "Drill D0.65*10*D3.175*38L");
    row(ToolType::Drill, "CL", "Drill D0.65*118°*D3.175*38L");
    row(ToolType::Drill, "SD", "Drill D0.65*118°*10*38L");
    row(ToolType::Drill, "OL", "Drill D0.65*118°*10*D3.175");
}

void TestTool::names()
{
    QFETCH(ToolType, type);
    QFETCH(QString, without);
    QFETCH(QString, expected);
    Tool tool = valid(type);
    tool.values.remove(without);
    QCOMPARE(suggestedToolName(tool), expected);
    if (without.isEmpty())
        return;
    for (const double value :
         { std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN() }) {
        tool.values.insert(without, value);
        QCOMPARE(suggestedToolName(tool), expected);
    }
}

void TestTool::nothingToName()
{
    QVERIFY(suggestedToolName(Tool()).isEmpty());
    for (ToolType type : { ToolType::VBit, ToolType::EndMill, ToolType::Drill }) {
        Tool tool;
        tool.type = type;
        QVERIFY(suggestedToolName(tool).isEmpty());
    }
    // Of no use to an end mill.
    Tool mill;
    mill.type = ToolType::EndMill;
    mill.values.insert(ToolCode::Tip, 0.1);
    QVERIFY(suggestedToolName(mill).isEmpty());
}

void TestTool::normalized()
{
    Tool tool = valid(ToolType::Drill);
    tool.milling = true;
    tool.name = QStringLiteral("  a  ");
    tool.values.insert(ToolCode::Tip, 1);
    Tool result = normalizedTool(tool);
    QVERIFY(!result.milling);
    QCOMPARE(result.name, QStringLiteral("a"));
    QVERIFY(!result.values.contains(ToolCode::Tip));

    tool.name = QStringLiteral("  ");
    result = normalizedTool(tool);
    QCOMPARE(result.name, QString::fromUtf8("Drill D0.65*118°*10*D3.175*38L"));

    for (ToolType type : { ToolType::VBit, ToolType::EndMill }) {
        tool = valid(type);
        tool.drilling = true;
        result = normalizedTool(tool);
        QVERIFY(result.milling && result.drilling);
        QVERIFY(!normalizedTool(valid(type)).drilling);
        QCOMPARE(result.values, tool.values);
    }
}

void TestTool::startMarks()
{
    for (ToolType type : { ToolType::VBit, ToolType::EndMill, ToolType::Drill }) {
        // From the wrong marks: they must be set, not kept.
        Tool tool;
        tool.type = type;
        tool.milling = type == ToolType::Drill;
        tool.drilling = !tool.milling;
        tool = withStartMarks(tool);
        QCOMPARE(tool.milling, type != ToolType::Drill);
        QCOMPARE(tool.drilling, type == ToolType::Drill);
    }
}

void TestTool::drilled()
{
    QCOMPARE(drilledDiameter(valid(ToolType::EndMill), 2), 1.0);
    QCOMPARE(drilledDiameter(valid(ToolType::Drill), 2), 0.65);
    QCOMPARE(drilledDiameter(valid(ToolType::VBit), 0), 0.1);

    Tool tool = valid(ToolType::VBit);
    const double expected = 0.1 + 2 * std::tan(30 * M_PI / 180);
    QVERIFY(std::abs(drilledDiameter(tool, 1) - expected) < 0.001);
    QCOMPARE(drilledDiameter(tool, 100), 4.0);
}

void TestTool::cutting()
{
    QCOMPARE(cuttingLength(valid(ToolType::Drill)), 10.0);
    QCOMPARE(cuttingLength(valid(ToolType::EndMill)), 4.0);

    Tool tool = valid(ToolType::VBit);
    const double expected = (4 - 0.1) / (2 * std::tan(30 * M_PI / 180));
    QVERIFY(std::abs(cuttingLength(tool) - expected) < 0.001);

    QCOMPARE(cuttingLength(Tool{ }), 0.0);
    QCOMPARE(drilledDiameter(Tool{ }, 1), 0.0);

    for (const double angle : { 180.0, 0.0, -60.0 }) {
        tool.values.insert(ToolCode::Angle, angle);
        QCOMPARE(cuttingLength(tool), 0.0);
        QCOMPARE(drilledDiameter(tool, 1), 0.0);
    }
    tool = valid(ToolType::VBit);
    tool.values.remove(ToolCode::Shank);
    QCOMPARE(cuttingLength(tool), 0.0);

    tool = valid(ToolType::VBit);
    QCOMPARE(drilledDiameter(tool, -1), 0.0);
    QCOMPARE(drilledDiameter(tool, std::numeric_limits<double>::quiet_NaN()), 0.0);
}

void TestTool::order()
{
    const auto vbit = [](double angle, double tip) {
        Tool tool = valid(ToolType::VBit);
        tool.values.insert(ToolCode::Angle, angle);
        tool.values.insert(ToolCode::Tip, tip);
        return tool;
    };
    const auto round = [](ToolType type, double diameter, const QString &name = "n",
                          const QString &id = "x") {
        Tool tool = valid(type);
        tool.values.insert(ToolCode::Diameter, diameter);
        tool.name = name;
        tool.id = id;
        return tool;
    };
    const QList<Tool> sorted = {
        vbit(30, 0.2),
        vbit(60, 0.1),
        vbit(60, 0.2),
        round(ToolType::EndMill, 1),
        round(ToolType::EndMill, 2),
        round(ToolType::Drill, 0.8, "a", "z"),
        round(ToolType::Drill, 0.8, "b", "x"),
        round(ToolType::Drill, 0.8, "b", "y"),
        round(ToolType::Drill, 0.9, "a", "a"),
    };
    for (qsizetype i = 0; i < sorted.size(); ++i) {
        for (qsizetype j = 0; j < sorted.size(); ++j)
            QVERIFY2(toolLess(sorted[i], sorted[j]) == (i < j),
                     qPrintable(QString("%1 %2").arg(i).arg(j)));
    }
}

QTEST_GUILESS_MAIN(TestTool)
#include "test_tool.moc"
