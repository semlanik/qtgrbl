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

#include "macroexpression.h"

#include <QtTest>

using namespace PcbCam;

class TestMacroexpression : public QObject
{
    Q_OBJECT

private slots:
    void values_data();
    void values();
    void malformed_data();
    void malformed();
};

void TestMacroexpression::values_data()
{
    QTest::addColumn<QByteArray>("expression");
    QTest::addColumn<double>("expected");

    QTest::newRow("1.5") << QByteArray("1.5") << 1.5;
    QTest::newRow("-2") << QByteArray("-2") << -2.0;
    QTest::newRow("+2") << QByteArray("+2") << 2.0;
    QTest::newRow("$1+$1") << QByteArray("$1+$1") << 0.5;
    QTest::newRow("$2") << QByteArray("$2") << -3.0;
    QTest::newRow("$9") << QByteArray("$9") << 0.0;
    QTest::newRow("1+2x3") << QByteArray("1+2x3") << 7.0;
    QTest::newRow("1+2X3") << QByteArray("1+2X3") << 7.0;
    QTest::newRow("(1+2)x3") << QByteArray("(1+2)x3") << 9.0;
    QTest::newRow("8/2/2") << QByteArray("8/2/2") << 2.0;
    QTest::newRow("10-3-2") << QByteArray("10-3-2") << 5.0;
    QTest::newRow("-$1x4") << QByteArray("-$1x4") << -1.0;
    QTest::newRow("2x-3") << QByteArray("2x-3") << -6.0;
    QTest::newRow("-(1+1)") << QByteArray("-(1+1)") << -2.0;
    QTest::newRow(".5") << QByteArray(".5") << 0.5;
    QTest::newRow("((2))") << QByteArray("((2))") << 2.0;
    QTest::newRow("1 + 2") << QByteArray("1 + 2") << 3.0;
}

void TestMacroexpression::values()
{
    QFETCH(QByteArray, expression);
    QFETCH(double, expected);

    const QHash<int, double> variables{
        { 1, 0.25 },
        { 2, -3   }
    };
    const auto value = evaluate(expression, variables);
    QVERIFY(value);
    QCOMPARE(*value, expected);
}

void TestMacroexpression::malformed_data()
{
    QTest::addColumn<QByteArray>("expression");

    QTest::newRow("empty") << QByteArray();
    QTest::newRow("trailing operator") << QByteArray("1+");
    QTest::newRow("unclosed parenthesis") << QByteArray("(1");
    QTest::newRow("unexpected parenthesis") << QByteArray("1)");
    QTest::newRow("two values") << QByteArray("1 2");
    QTest::newRow("variable without index") << QByteArray("$");
    QTest::newRow("invalid variable index") << QByteArray("$x");
    QTest::newRow("unknown name") << QByteArray("abc");
    QTest::newRow("repeated division") << QByteArray("1//2");
    QTest::newRow("division by zero") << QByteArray("1/0");
    QTest::newRow("invalid number") << QByteArray("1.2.3");
    QTest::newRow("leading multiplication") << QByteArray("*1");
    QTest::newRow("deep nesting") << QByteArray(100000, '(');
}

void TestMacroexpression::malformed()
{
    QFETCH(QByteArray, expression);
    QVERIFY(!evaluate(expression, { }));
}

QTEST_APPLESS_MAIN(TestMacroexpression)
#include "test_macroexpression.moc"
