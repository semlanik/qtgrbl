/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "grblparsers.h"
#include "grblpositionlist.h"
#include "grblpositiontravel.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QScopeGuard>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>
#include <limits>

using namespace QtGrbl;

namespace {
// A plan's step as the backend writes it; empty when there is none.
QByteArray line(const std::optional<JogRequest> &step)
{
    return step ? GrblParsers::formatJog(*step) : QByteArray();
}
TravelInputs base()
{
    TravelInputs in;
    in.target = { -10, -20, -30 };
    in.current = { -5, -5, -5 };
    in.topZ = -1;
    in.maxTravel = { 300, 200, 80 };
    in.limitsKnown = true;
    in.homed = true;
    in.zHomesDown = false;
    in.xyRate = 1000;
    in.zRate = 500;
    in.jogFeed = 300;
    in.zeroDistance = 10;
    in.plateThickness = 2;
    in.safeZ = 5;
    return in;
}
} // namespace

class TestPositions : public QObject
{
    Q_OBJECT
private slots:
    void basic()
    {
        const auto plan = planPositionTravel(base());
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(line(plan.raise), QByteArray("$J=G21G53Z-1.000000F500.000000"));
        QCOMPARE(line(plan.move), QByteArray("$J=G21G53X-10.000000Y-20.000000F1000.000000"));
        QCOMPARE(plan.raiseTarget[2], -1.0);
        QCOMPARE(plan.moveTarget[0], -10.0);
        QCOMPARE(plan.moveTarget[1], -20.0);
        QCOMPARE(plan.approachZ, -21.0);
        QCOMPARE(plan.bottomZ, -31.0);
        QCOMPARE(plan.approachFeed, 300.0);
    }

    void approachCappedAtTop()
    {
        auto in = base();
        in.target = { -10, -20, -3 };
        in.plateThickness = 0.5;
        const auto plan = planPositionTravel(in);
        QVERIFY2(plan.error.isEmpty(), qPrintable(plan.error));
        QCOMPARE(plan.approachZ, -1.0);
        QCOMPARE(plan.bottomZ, -4.0);
    }

    void raiseEvenAtTop()
    {
        auto in = base();
        in.current = { 0, 0, -1 };
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QVERIFY(!line(plan.raise).isEmpty());
    }

    void refusedNoRoomAbovePlate()
    {
        auto in = base();
        in.zeroDistance = 2;
        in.plateThickness = 2;
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.contains("probe distance"));
        QVERIFY(line(plan.raise).isEmpty());
        QVERIFY(line(plan.move).isEmpty());
    }

    // At least 1 mm between the approach height and the plate top: the
    // descent must not end touching the plate.
    void clearanceAbovePlate_data()
    {
        QTest::addColumn<double>("distance");
        QTest::addColumn<bool>("accepted");
        // Saved Z -30, plate 2: the plate top is -28; approach -30 + d - 1.
        QTest::newRow("1 mm") << 4.0 << true;
        QTest::newRow("0.5 mm") << 3.5 << false;
        QTest::newRow("0.01 mm") << 3.01 << false;
    }
    void clearanceAbovePlate()
    {
        QFETCH(double, distance);
        QFETCH(bool, accepted);
        auto in = base();
        in.zeroDistance = distance;
        const auto plan = planPositionTravel(in);
        QCOMPARE(plan.error.isEmpty(), accepted);
        if (!accepted)
            QVERIFY(plan.error.contains("probe distance"));
    }

    // Find Z 0 there would refuse a clearance not above the plate: Go stays
    // off instead of failing after the travel.
    void refusedClearanceNotAbovePlate()
    {
        auto in = base();
        for (double safeZ : { 2.0, 2.0004, 1.0 }) {
            in.safeZ = safeZ;
            const auto plan = planPositionTravel(in);
            QVERIFY2(plan.error.contains("Clearance must be above"), qPrintable(plan.error));
            QVERIFY(line(plan.raise).isEmpty());
        }
        in.safeZ = 2.001;
        QVERIFY2(planPositionTravel(in).error.isEmpty(), qPrintable(planPositionTravel(in).error));
    }

    void refusedNotHomed()
    {
        auto in = base();
        in.homed = false;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedLimitsUnknown()
    {
        auto in = base();
        in.limitsKnown = false;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedZHomesDown()
    {
        auto in = base();
        in.zHomesDown = true;
        QVERIFY(!planPositionTravel(in).error.isEmpty());
    }

    void refusedOutside_data()
    {
        QTest::addColumn<int>("axis");
        QTest::addColumn<double>("value");
        QTest::newRow("x above 0") << 0 << 5.0;
        QTest::newRow("x below travel") << 0 << -300.5;
        QTest::newRow("y above 0") << 1 << 0.5;
        QTest::newRow("y below travel") << 1 << -200.5;
        QTest::newRow("z below travel") << 2 << -80.5;
        QTest::newRow("z above top") << 2 << -0.5;
    }
    void refusedOutside()
    {
        QFETCH(int, axis);
        QFETCH(double, value);
        auto in = base();
        in.target[axis] = value;
        const auto plan = planPositionTravel(in);
        QVERIFY(!plan.error.isEmpty());
        QVERIFY(line(plan.raise).isEmpty());
    }

    void feedFallback()
    {
        auto in = base();
        in.xyRate = 0;
        in.zRate = 0;
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QCOMPARE(line(plan.raise), QByteArray("$J=G21G53Z-1.000000F300.000000"));
        QVERIFY(line(plan.move).endsWith("F300.000000"));
    }

    void numbersFormatted()
    {
        auto in = base();
        in.target = { -10.1234567, -20.5, -30 };
        const auto plan = planPositionTravel(in);
        QVERIFY(plan.error.isEmpty());
        QVERIFY(line(plan.move).contains("X-10.123457Y-20.500000"));
        QVERIFY(!line(plan.move).contains("nan"));
    }

    void nanGivesError_data()
    {
        QTest::addColumn<int>("field");
        QTest::newRow("target x") << 0;
        QTest::newRow("topZ") << 1;
        QTest::newRow("maxTravel") << 2;
        QTest::newRow("jogFeed with no rates") << 3;
        QTest::newRow("zeroDistance") << 4;
    }
    void nanGivesError()
    {
        QFETCH(int, field);
        const double nan = std::numeric_limits<double>::quiet_NaN();
        auto in = base();
        switch (field) {
        case 0:
            in.target[0] = nan;
            break;
        case 1:
            in.topZ = nan;
            break;
        case 2:
            in.maxTravel[1] = nan;
            break;
        case 3:
            in.xyRate = 0;
            in.zRate = 0;
            in.jogFeed = nan;
            break;
        default:
            in.zeroDistance = nan;
            break;
        }
        const auto plan = planPositionTravel(in);
        QVERIFY(!plan.error.isEmpty());
        QVERIFY(line(plan.raise).isEmpty());
        QVERIFY(line(plan.move).isEmpty());
    }

    void addNamesSequentially()
    {
        GrblPositionList list;
        QCOMPARE(list.add(1, 2, 3), 0);
        QCOMPARE(list.add(4, 5, 6), 1);
        QCOMPARE(list.at(0)->name, QStringLiteral("Position 1"));
        QCOMPARE(list.at(1)->name, QStringLiteral("Position 2"));
        QVERIFY(!list.at(0)->persistent);
        QVERIFY(!list.at(2).has_value());
        QCOMPARE(list.data(list.index(1), GrblPositionList::YRole).toDouble(), 5.0);
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        const auto inf = std::numeric_limits<double>::infinity();
        QCOMPARE(list.add(nan, 0, 0), -1);
        QCOMPARE(list.add(0, inf, 0), -1);
        QCOMPARE(list.add(0, 0, -inf), -1);
        QCOMPARE(list.rowCount(), 2);
    }

    void onlyPersistentSaved()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("p.ini");
        {
            QSettings other(path, QSettings::IniFormat);
            other.setValue("appearance/theme", "dark");
        }
        {
            GrblPositionList list;
            list.setSettingsPath(path);
            list.add(1, 2, 3);
            list.add(-0.1, 1.0 / 3.0, -123.456789);
            list.setPersistent(1, true);
        }
        GrblPositionList reloaded;
        reloaded.setSettingsPath(path);
        QCOMPARE(reloaded.rowCount(), 1);
        const auto entry = reloaded.at(0);
        QVERIFY(entry.has_value());
        QCOMPARE(entry->name, QStringLiteral("Position 2"));
        QVERIFY(entry->persistent);
        QCOMPARE(entry->machine[0], -0.1);
        QCOMPARE(entry->machine[1], 1.0 / 3.0);
        QCOMPARE(entry->machine[2], -123.456789);
        QSettings other(path, QSettings::IniFormat);
        QCOMPARE(other.value("appearance/theme").toString(), QStringLiteral("dark"));
    }

    void corruptEntrySkipped()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("p.ini");
        {
            QSettings s(path, QSettings::IniFormat);
            s.beginWriteArray("positions");
            const char *xs[3] = { "1", "abc", "3" };
            for (int i = 0; i < 3; ++i) {
                s.setArrayIndex(i);
                s.setValue("name", QString("E%1").arg(i));
                s.setValue("x", xs[i]);
                s.setValue("y", "2");
                s.setValue("z", "3");
            }
            s.endArray();
        }
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Skipping 1 malformed"));
        GrblPositionList list;
        list.setSettingsPath(path);
        QCOMPARE(list.rowCount(), 2);
        QCOMPARE(list.at(0)->name, QStringLiteral("E0"));
        QCOMPARE(list.at(1)->name, QStringLiteral("E2"));
        QVERIFY(list.at(1)->persistent);
    }

    // A corrupt array size is not trusted: at most MaximumPersisted entries
    // are read, with one warning, however large the size claims to be.
    void persistedSizeCapped_data()
    {
        QTest::addColumn<int>("size");
        QTest::addColumn<int>("written");
        QTest::addColumn<int>("rows");
        QTest::newRow("over the cap") << GrblPositionList::MaximumPersisted + 5
                                      << GrblPositionList::MaximumPersisted + 5
                                      << GrblPositionList::MaximumPersisted;
        QTest::newRow("corrupt size") << 2000000000 << 2 << 2;
    }
    void persistedSizeCapped()
    {
        QFETCH(int, size);
        QFETCH(int, written);
        QFETCH(int, rows);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("p.ini");
        {
            QSettings s(path, QSettings::IniFormat);
            s.beginWriteArray("positions");
            for (int i = 0; i < written; ++i) {
                s.setArrayIndex(i);
                s.setValue("name", QString("E%1").arg(i));
                s.setValue("x", "1");
                s.setValue("y", "2");
                s.setValue("z", "3");
            }
            s.endArray();
            s.setValue("positions/size", size);
        }
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Reading only the first 1000"));
        if (written < GrblPositionList::MaximumPersisted)
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Skipping \\d+ malformed"));
        QTest::failOnWarning(QRegularExpression(".*"));
        QElapsedTimer timer;
        timer.start();
        GrblPositionList list;
        list.setSettingsPath(path);
        QVERIFY(timer.elapsed() < 5000);
        QCOMPARE(list.rowCount(), rows);
        QCOMPARE(list.at(0)->name, QStringLiteral("E0"));
    }

    // A file that cannot be written (here a read-only directory) is reported.
    void failedSaveWarns()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto folder = dir.filePath("ro");
        QVERIFY(QDir().mkpath(folder));
        GrblPositionList list;
        list.setSettingsPath(folder + "/p.ini");
        list.add(1, 2, 3);
        QVERIFY(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto restore = qScopeGuard([&] {
            QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                          | QFileDevice::ExeOwner);
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Unable to save the saved positions"));
        list.setPersistent(0, true);
    }

    void removePersistentForgets()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("p.ini");
        {
            GrblPositionList list;
            list.setSettingsPath(path);
            list.add(1, 2, 3);
            list.setPersistent(0, true);
            list.remove(0);
            QCOMPARE(list.rowCount(), 0);
        }
        GrblPositionList reloaded;
        reloaded.setSettingsPath(path);
        QCOMPARE(reloaded.rowCount(), 0);
    }

    void renamePersistentSaved()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("p.ini");
        {
            GrblPositionList list;
            list.setSettingsPath(path);
            list.add(1, 2, 3);
            list.setPersistent(0, true);
            list.rename(0, "Corner");
        }
        GrblPositionList reloaded;
        reloaded.setSettingsPath(path);
        QCOMPARE(reloaded.at(0)->name, QStringLiteral("Corner"));
    }
};

QTEST_GUILESS_MAIN(TestPositions)
#include "test_positions.moc"
