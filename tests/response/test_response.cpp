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

#include "grblpositiontracker.h"
#include "grblresponse.h"
#include "grblsettingsmodel.h"
#include "grblstatus.h"
#include "pausabletimer.h"

#include <QSignalSpy>
#include <QtTest>

using namespace QtGrbl;
using Kind = GrblResponse::Kind;

class ResponseTest : public QObject
{
    Q_OBJECT
private slots:
    void classifies_data();
    void classifies();
    void codes_data();
    void codes();
    void status();
    void message();

    void pausableTimer();

    void trackerHoming();
    void trackerAlarmKeepingPosition();
    void trackerAlarmLosingPosition();
    void trackerHomingSetting();
    void trackerResets();
    void trackerPositionEvents();
};

void ResponseTest::classifies_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<Kind>("kind");
    QTest::newRow("ok") << QByteArray("ok\r\n") << Kind::Ok;
    QTest::newRow("empty") << QByteArray("\r\n") << Kind::Empty;
    QTest::newRow("error") << QByteArray("error:20\r\n") << Kind::Error;
    QTest::newRow("alarm") << QByteArray("ALARM:5\r\n") << Kind::Alarm;
    QTest::newRow("banner") << QByteArray("Grbl 1.1h ['$' for help]\r\n") << Kind::Banner;
    QTest::newRow("status") << QByteArray("<Idle|MPos:0.000,0.000,0.000|FS:0,0>\r\n")
                            << Kind::Status;
    QTest::newRow("truncated status") << QByteArray("<Idle|MPos:0.0\r\n") << Kind::Other;
    QTest::newRow("message") << QByteArray("[MSG:Sleeping]\r\n") << Kind::Message;
    QTest::newRow("probe") << QByteArray("[PRB:1.000,2.000,-3.000:1]\r\n") << Kind::Probe;
    QTest::newRow("modes") << QByteArray("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]\r\n")
                           << Kind::GCodeState;
    QTest::newRow("parameter") << QByteArray("[G54:0.000,0.000,0.000]\r\n") << Kind::Feedback;
    QTest::newRow("setting") << QByteArray("$100=250.000\r\n") << Kind::Setting;
    QTest::newRow("startup line") << QByteArray("$N0=\r\n") << Kind::Setting;
    QTest::newRow("okay is not ok") << QByteArray("okay\r\n") << Kind::Other;
}

void ResponseTest::classifies()
{
    QFETCH(QByteArray, line);
    QFETCH(Kind, kind);
    const GrblResponse reply(line);
    QCOMPARE(reply.kind(), kind);
    QCOMPARE(reply.raw(), line);
    QCOMPARE(reply.line(), line.trimmed());
}

void ResponseTest::codes_data()
{
    QTest::addColumn<QByteArray>("line");
    QTest::addColumn<int>("code");
    QTest::addColumn<bool>("valid");
    QTest::newRow("error") << QByteArray("error:20\r\n") << 20 << true;
    QTest::newRow("alarm") << QByteArray("ALARM:5") << 5 << true;
    QTest::newRow("letters") << QByteArray("ALARM:abc") << 0 << false;
    QTest::newRow("missing") << QByteArray("ALARM:") << 0 << false;
    QTest::newRow("signed") << QByteArray("ALARM:-5") << 0 << false;
    QTest::newRow("trailing text") << QByteArray("error:9 locked") << 0 << false;
}

void ResponseTest::codes()
{
    QFETCH(QByteArray, line);
    QFETCH(int, code);
    QFETCH(bool, valid);
    const GrblResponse reply(line);
    QCOMPARE(reply.code(), code);
    QCOMPARE(reply.codeValid(), valid);
}

void ResponseTest::status()
{
    const GrblResponse hold("<Hold:0|MPos:1.000,2.000,3.000|FS:0,0>\r\n");
    QCOMPARE(hold.state(), "Hold:0");
    QCOMPARE(hold.stateName(), "Hold");
    QCOMPARE(hold.subState(), 0);
    const GrblResponse door("<Door:1|WPos:0,0,0>");
    QCOMPARE(door.stateName(), "Door");
    QCOMPARE(door.subState(), 1);
    const GrblResponse idle("<Idle|MPos:0,0,0>");
    QCOMPARE(idle.state(), "Idle");
    QCOMPARE(idle.subState(), -1);
    const GrblResponse bare("<Check>");
    QCOMPARE(bare.state(), "Check");
    // Not a status report: no state.
    QVERIFY(GrblResponse("ok").state().isEmpty());
}

void ResponseTest::message()
{
    QCOMPARE(GrblResponse("[MSG:Restoring defaults]\r\n").message(), "Restoring defaults");
    QVERIFY(GrblResponse("[GC:G0 G54]").message().isEmpty());
}

// Paused, a deadline does not run; resumed, it starts the full interval
// again. One stopped (or fired) meanwhile stays stopped.
void ResponseTest::pausableTimer()
{
    PausableTimer timer;
    int fired = 0;
    QObject context;
    timer.onTimeout(&context, [&fired] { ++fired; });
    timer.start(10000);
    QVERIFY(timer.isActive());
    timer.setPaused(true);
    QVERIFY(timer.isPaused());
    QVERIFY(!timer.isActive());
    timer.setPaused(false);
    QVERIFY(timer.isActive());
    QVERIFY(timer.remainingTime() > 9000);

    timer.setPaused(true);
    timer.start(20000); // Armed for the resume, not running.
    QVERIFY(!timer.isActive());
    timer.setPaused(false);
    QVERIFY(timer.isActive());
    QCOMPARE(timer.interval(), 20000);

    timer.setPaused(true);
    timer.stop();
    timer.setPaused(false);
    QVERIFY(!timer.isActive());

    timer.start(1);
    QTRY_COMPARE(fired, 1);
    timer.setPaused(true);
    timer.setPaused(false);
    QVERIFY(!timer.isActive()); // It fired: nothing to resume.
}

namespace {
struct Machine
{
    GrblStatus status;
    GrblSettingsModel settings;
    GrblPositionTracker tracker{ &status, &settings };
    QSignalSpy lost{ &tracker, &GrblPositionTracker::positionLost };
    QSignalSpy homing{ &tracker, &GrblPositionTracker::homingCompleted };
    QSignalSpy compensation{ &tracker, &GrblPositionTracker::compensationLost };

    void report(const QByteArray &line) { tracker.receiveReply(GrblResponse(line)); }
    void state(const QByteArray &state)
    {
        status.parseRawData("<" + state + "|MPos:0.000,0.000,0.000|FS:0,0>");
    }
    void home()
    {
        settings.parseItemData("$22=1");
        tracker.commandAcknowledged("$H", true);
        state("Idle");
    }
    void clearSpies()
    {
        lost.clear();
        homing.clear();
        compensation.clear();
    }
};
} // namespace

// $H keeps the machine homed but a zero found before it is gone.
void ResponseTest::trackerHoming()
{
    Machine m;
    QVERIFY(!m.tracker.homed());
    m.tracker.commandAcknowledged("$H", false); // Refused: nothing happened.
    QVERIFY(!m.tracker.homed());
    QCOMPARE(m.homing.size(), 0);
    m.home();
    QVERIFY(m.tracker.homed());
    QVERIFY(m.tracker.homingEnabled());
    QCOMPARE(m.homing.size(), 1);
    QCOMPARE(m.lost.size(), 0);
    QCOMPARE(m.compensation.size(), 0);
}

// ALARM:2/4/5 keep the position: still homed, the zero stays, but
// compensation goes off. The Alarm state that follows keeps homing too, and
// $X ends it.
void ResponseTest::trackerAlarmKeepingPosition()
{
    for (const QByteArray alarm : { "ALARM:2", "ALARM:4", "ALARM:5" }) {
        Machine m;
        m.home();
        m.clearSpies();
        m.report(alarm + "\r\n");
        m.state("Alarm");
        QVERIFY2(m.tracker.homed(), alarm.constData());
        QCOMPARE(m.lost.size(), 0);
        QCOMPARE(m.compensation.size(), 1);
        m.tracker.commandAcknowledged("$X", true);
        m.state("Idle");
        QVERIFY(m.tracker.homed());
        QCOMPARE(m.tracker.reference(), MachineReference::Homed);
    }
}

// Any other code, or one that does not parse, loses the position. So does an
// Alarm state with no ALARM: line before it (lock at power-up, sleep).
void ResponseTest::trackerAlarmLosingPosition()
{
    for (const QByteArray alarm : { "ALARM:1", "ALARM:3", "ALARM:9", "ALARM:x" }) {
        Machine m;
        m.home();
        m.clearSpies();
        m.report(alarm);
        QVERIFY2(!m.tracker.homed(), alarm.constData());
        QCOMPARE(m.lost.size(), 1);
        QCOMPARE(m.compensation.size(), 1);
    }
    Machine m;
    m.home();
    m.state("Alarm");
    QVERIFY(!m.tracker.homed());
}

// $22 changing (or cleared by a disconnect) asks for homing again; it alone
// says nothing about a found zero.
void ResponseTest::trackerHomingSetting()
{
    Machine m;
    m.home();
    m.clearSpies();
    m.settings.parseItemData("$22=1"); // Unchanged.
    QVERIFY(m.tracker.homed());
    m.settings.parseItemData("$22=0");
    QVERIFY(!m.tracker.homed());
    QVERIFY(!m.tracker.homingEnabled());
    QCOMPARE(m.lost.size(), 0);
    QCOMPARE(m.compensation.size(), 0);
}

// The banner after the engine's own stop keeps compensation; any other reset
// turns it off. A reboot also loses the position.
void ResponseTest::trackerResets()
{
    Machine m;
    m.home();
    m.clearSpies();
    m.tracker.expectOwnReset();
    m.report("Grbl 1.1h ['$' for help]");
    QCOMPARE(m.compensation.size(), 0);
    m.report("Grbl 1.1h ['$' for help]"); // Only the one banner was ours.
    QCOMPARE(m.compensation.size(), 1);
    QVERIFY(m.tracker.homed());

    m.tracker.expectOwnReset();
    m.tracker.userReset(); // Replaces the stop's reset.
    QCOMPARE(m.compensation.size(), 2);
    m.report("Grbl 1.1h ['$' for help]");
    QCOMPARE(m.compensation.size(), 3);

    m.clearSpies();
    m.tracker.controllerRebooted();
    QVERIFY(!m.tracker.homed());
    QCOMPARE(m.lost.size(), 1);
}

// The other events that make a found zero stale.
void ResponseTest::trackerPositionEvents()
{
    Machine m;
    m.report("[MSG:Sleeping]");
    QCOMPARE(m.lost.size(), 1);
    m.report("[MSG:Restoring defaults]");
    QCOMPARE(m.lost.size(), 2);
    m.report("[MSG:Caution: Unlocked]");
    QCOMPARE(m.lost.size(), 2);
    m.tracker.commandAcknowledged("$101=80", true);
    QCOMPARE(m.lost.size(), 3);
    m.tracker.commandAcknowledged("$110=500", true); // Not steps/mm.
    QCOMPARE(m.lost.size(), 3);
    m.tracker.alarmDuringStop();
    QCOMPARE(m.lost.size(), 4);
    QCOMPARE(m.compensation.size(), 1);
    m.tracker.disconnected();
    QCOMPARE(m.lost.size(), 5);
    QCOMPARE(m.compensation.size(), 2);
}

QTEST_GUILESS_MAIN(ResponseTest)
#include "test_response.moc"
