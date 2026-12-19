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

#include "JogControl/grbljogsequencer.h"
#include "grblpositiontracker.h"
#include "grblresponse.h"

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

    void trackerHoming();
    void trackerAlarmKeepingPosition();
    void trackerAlarmLosingPosition();
    void trackerHomingSetting();
    void trackerStateChanges();
    void trackerResets();
    void trackerPositionEvents();

    void jogSequencerSingleCancelPerJog();
    void jogSequencerQuickTapBeforeAck();
    void jogSequencerCornerCases();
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

namespace {
struct Machine
{
    GrblPositionTracker tracker;
    QSignalSpy lost{ &tracker, &GrblPositionTracker::positionLost };
    QSignalSpy homing{ &tracker, &GrblPositionTracker::homingCompleted };
    QSignalSpy compensation{ &tracker, &GrblPositionTracker::compensationLost };

    void report(const QByteArray &line) { tracker.receiveReply(GrblResponse(line)); }
    void state(const QByteArray &state)
    {
        report("<" + state + "|MPos:0.000,0.000,0.000|FS:0,0>\r\n");
    }
    // The backend's parameters after a $22 line (MachineParameters::homingEnabled).
    void homingSetting(bool enabled)
    {
        MachineParameters parameters;
        parameters.homingEnabled = enabled;
        tracker.setParameters(parameters);
    }
    void home()
    {
        homingSetting(true);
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
    QSignalSpy changed{ &m.tracker, &GrblPositionTracker::referenceChanged };
    m.homingSetting(true); // Unchanged.
    QVERIFY(m.tracker.homed());
    QCOMPARE(changed.size(), 0);
    // Other parameters leave homing alone; a $22 line itself is no longer read.
    MachineParameters parameters;
    parameters.homingEnabled = true;
    parameters.maxTravel = { 200, 200, 50 };
    m.tracker.setParameters(parameters);
    m.report("$22=0");
    QVERIFY(m.tracker.homingEnabled());
    QCOMPARE(changed.size(), 0);
    m.homingSetting(false);
    QCOMPARE(changed.size(), 1); // Both homed and homingEnabled changed: one signal.
    QVERIFY(!m.tracker.homed());
    QVERIFY(!m.tracker.homingEnabled());
    QCOMPARE(m.lost.size(), 0);
    QCOMPARE(m.compensation.size(), 0);

    // A disconnect forgets $22 (the settings are cleared) and with it homing.
    m.home();
    QVERIFY(m.tracker.homed());
    m.tracker.disconnected();
    QVERIFY(!m.tracker.homed());
    QVERIFY(!m.tracker.homingEnabled());
}

// Leaving the Alarm state (any other report) ends an alarm that kept the
// position, as before.
void ResponseTest::trackerStateChanges()
{
    Machine m;
    m.home();
    m.report("ALARM:2");
    m.state("Alarm");
    QCOMPARE(m.tracker.reference(), MachineReference::HomedInAlarm);
    m.state("Alarm"); // Unchanged state: no event.
    QCOMPARE(m.tracker.reference(), MachineReference::HomedInAlarm);
    m.state("Idle");
    QCOMPARE(m.tracker.reference(), MachineReference::Homed);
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

namespace {
struct SequencerHarness
{
    QByteArrayList sentLines;
    QByteArrayList queuedLines;
    int cancels = 0;
    GrblJogSequencer seq{
        [this](const QByteArray &command, CommandPriority priority) {
            if (priority == CommandPriority::Realtime && command == "\x85")
                ++cancels;
            else
                sentLines.append(command);
        },
        [this](const QByteArray &line) {
            for (qsizetype i = queuedLines.size() - 1; i >= 0; --i) {
                if (queuedLines.at(i).trimmed() == line.trimmed()) {
                    queuedLines.removeAt(i);
                    return true;
                }
            }
            return false;
        }
    };
};
} // namespace

// Re-pressing and releasing while GRBL is still cancelling must never send a
// second 0x85 (which could land inside GRBL's st_reset()/delay_ms($1) window).
void ResponseTest::jogSequencerSingleCancelPerJog()
{
    using S = GrblJogSequencer::State;
    SequencerHarness h;
    QCOMPARE(h.seq.state(), S::Idle);

    // Exact replay of the 2026-12-11 hang sequence:
    // press #1 -> ok -> release #1 -> Jog -> press #2 -> release #2 -> Idle -> press #3.
    h.seq.jog("$J=G21G91 Z-28.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::AwaitingAck);
    QCOMPARE(h.sentLines.size(), 1);
    QCOMPARE(h.cancels, 0);

    h.seq.acknowledged("$J=G21G91 Z-28.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Active);

    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 1);

    h.seq.statusReported("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);

    h.seq.jog("$J=G21G91 Z-27.883 F500.000", "Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 1);
    QCOMPARE(h.sentLines.size(), 1);

    h.seq.cancel("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 1); // Still strictly one 0x85.

    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.sentLines.size(), 1); // Released press #2 was dropped.

    h.seq.jog("$J=G21G91 Z-27.745 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::AwaitingAck);
    QCOMPARE(h.sentLines.size(), 2);

    // Fast click-release-click-release within one 200 ms poll interval (stale
    // "Idle" reported): press #2 is ignored until a fresh Idle arrives, and
    // no delayed jog starts automatically on Idle.
    h.seq.acknowledged("$J=G21G91 Z-27.745 F500.000\n", true);
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 2);

    h.seq.jog("$J=G21G91 Z-10.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.sentLines.size(), 2); // Ignored until fresh Idle confirms cancel.
    QCOMPARE(h.cancels, 2);

    h.seq.cancel("Idle");
    QCOMPARE(h.cancels, 2); // No second 0x85 during cancel.

    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.sentLines.size(), 2); // No surprise motion on Idle.

    // Once Idle has been confirmed, a fresh press starts a new jog.
    h.seq.jog("$J=G21G91 X10.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::AwaitingAck);
    QCOMPARE(h.sentLines.size(), 3);
    QCOMPARE(h.sentLines.last(), QByteArray("$J=G21G91 X10.000 F500.000"));
}

// Releasing before ok waits for ok (or a Jog report if ok is lost) and sends
// strictly one 0x85; any press before Idle is ignored.
void ResponseTest::jogSequencerQuickTapBeforeAck()
{
    using S = GrblJogSequencer::State;
    SequencerHarness h;

    h.seq.jog("$J=G21G91 X-10.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::AwaitingAck);
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    QCOMPARE(h.cancels, 0); // Waits for ok instead of sending twice.

    // Re-pressed before ok: ignored, still no 0x85.
    h.seq.jog("$J=G21G91 X10.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    QCOMPARE(h.cancels, 0);
    QCOMPARE(h.sentLines.size(), 1);

    // First jog's ok arrives: strictly one 0x85, enters Cancelling.
    h.seq.acknowledged("$J=G21G91 X-10.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 1);
    QCOMPARE(h.sentLines.size(), 1);

    // Fresh Idle confirms cancel finished; no delayed jog fires.
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.sentLines.size(), 1);

    // Lost ok while in CancelBeforeAck: a Jog report proves GRBL parsed the
    // line and triggers the single 0x85 immediately (late ok does not repeat).
    h.seq.jog("$J=G21G91 X10.000 F500.000", "Idle");
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    h.seq.statusReported("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 2);
    h.seq.acknowledged("$J=G21G91 X10.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 2);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);

    // Lost ok while in AwaitingAck: a Jog report promotes to Active so release cancels.
    h.seq.jog("$J=G21G91 Y-10.000 F500.000", "Idle");
    h.seq.statusReported("Jog");
    QCOMPARE(h.seq.state(), S::Active);
    h.seq.cancel("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 3);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);

    // Rejected before ok (error:15): sends no 0x85 and returns cleanly to Idle.
    h.seq.jog("$J=G21G91 X10.000 F500.000", "Idle");
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    h.seq.acknowledged("$J=G21G91 X10.000 F500.000\n", false);
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.cancels, 3);
}

// Queued exact-line withdrawal, other-line error unlock, active "Jog to"
// interruption, external console $J= isolation, hold() safety, and Idle cancel.
void ResponseTest::jogSequencerCornerCases()
{
    using S = GrblJogSequencer::State;
    SequencerHarness h;

    // Cancel in Idle while GRBL is Idle sends no spurious 0x85.
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.cancels, 0);

    // Exact-line withdraw: a different console $J= queued behind our on-the-wire
    // jog must not fool cancel() into thinking our jog was withdrawn.
    h.seq.jog("$J=G21G91 X-10.000 F500.000", "Idle");
    h.queuedLines.append("$J=G21G91 Y5.000 F100.000\n");
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    QCOMPARE(h.queuedLines.size(), 1);
    h.seq.acknowledged("$J=G21G91 X-10.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 1);
    // An external console $J= ok arriving during Cancelling must NOT promote to Active.
    h.seq.acknowledged("$J=G21G91 Y5.000 F100.000\n", true);
    QCOMPARE(h.seq.state(), S::Cancelling);
    h.seq.cancel("Jog");
    QCOMPARE(h.cancels, 1);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    h.queuedLines.clear();

    // Still queued behind another line (e.g. G4): exact cancel withdraws without 0x85.
    h.seq.jog("$J=G21G91 X-10.000 F500.000", "Idle");
    h.queuedLines.append("$J=G21G91 X-10.000 F500.000\n");
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::Idle);
    QCOMPARE(h.cancels, 1);
    QVERIFY(h.queuedLines.isEmpty());

    // Still queued behind another line: new jog replaces it directly.
    h.seq.jog("$J=G21G91 X-10.000 F500.000", "Idle");
    h.queuedLines.append("$J=G21G91 X-10.000 F500.000\n");
    h.seq.jog("$J=G21G91 Y-10.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::AwaitingAck);
    QCOMPARE(h.cancels, 1);
    QCOMPARE(h.sentLines.last(), QByteArray("$J=G21G91 Y-10.000 F500.000"));

    // An earlier line's error discards our queued $J= without matching its text:
    // sequencer must unlock back to Idle rather than staying stuck in AwaitingAck.
    h.seq.acknowledged("G0 X999\n", false);
    QCOMPARE(h.seq.state(), S::Idle);

    // Active "Jog to" followed by another jog before the 200 ms poll (stale
    // "Idle"): cancels the first move once and ignores the new jog until Idle.
    h.seq.jog("$J=G21G91 Y-10.000 F500.000", "Idle");
    h.seq.acknowledged("$J=G21G91 Y-10.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Active);
    h.seq.jog("$J=G21G53 X-5.000 Y-5.000 Z-5.000 F500.000", "Idle");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 2);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);

    // hold() during Active moves to Cancelling (no 0x85 on subsequent press/release).
    h.seq.jog("$J=G21G91 Z-5.000 F500.000", "Idle");
    h.seq.acknowledged("$J=G21G91 Z-5.000 F500.000\n", true);
    h.seq.hold("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 2);
    h.seq.jog("$J=G21G91 Z-5.000 F500.000", "Jog");
    h.seq.cancel("Jog");
    QCOMPARE(h.cancels, 2);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);

    // hold() while CancelBeforeAck keeps it armed so Resume cannot run the jog.
    h.seq.jog("$J=G21G91 Z-5.000 F500.000", "Idle");
    h.seq.cancel("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    h.seq.hold("Idle");
    QCOMPARE(h.seq.state(), S::CancelBeforeAck);
    h.seq.acknowledged("$J=G21G91 Z-5.000 F500.000\n", true);
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 3);
    h.seq.statusReported("Idle");
    QCOMPARE(h.seq.state(), S::Idle);

    // discarded() clears unacked jogs without disturbing Active/Cancelling.
    h.seq.jog("$J=G21G91 Z-5.000 F500.000", "Idle");
    h.seq.discarded();
    QCOMPARE(h.seq.state(), S::Idle);

    // External console $J= accepted in Idle moves Idle -> Active so cancel works once.
    h.seq.acknowledged("$J=G21G91 X5 F100\n", true);
    QCOMPARE(h.seq.state(), S::Active);
    h.seq.cancel("Jog");
    QCOMPARE(h.seq.state(), S::Cancelling);
    QCOMPARE(h.cancels, 4);
    h.seq.cancel("Jog");
    QCOMPARE(h.cancels, 4);
    h.seq.reset();
    QCOMPARE(h.seq.state(), S::Idle);
}

QTEST_GUILESS_MAIN(ResponseTest)
#include "test_response.moc"
