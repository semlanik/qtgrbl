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

#include "../support/simulatedgrbl.h"
#include "../testsupport.h"
#include "ProbeControl/grblheightmapsurface.h"
#include "backendselection.h"
#include "grblalarmcodemapper.h"
#include "grblconnection.h"
#include "grblengine.h"
#include "grblerrorcodemapper.h"
#include "grblfamilybackend.h"
#include "grblmachinereference.h"
#include "grblserial.h"
#include "machinebackendhost.h"
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QSemaphore>
#include <QThread>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

using namespace QtGrbl;
namespace {
// The transport of the test's engine (init()).
GrblSerial *testSerial = nullptr;
// A line as GRBL sends it: through the transport's reply signal, so the
// controller side (stop, jogs, position tracker) and the models see it.
void report(const QByteArray &line)
{
    emit testSerial->replyReceived(GrblResponse(line));
}
} // namespace
class TestProbingIntegration : public QObject
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void probeStoreCompensate();
    void contactWaitsForAcknowledgement();
    void motionBarrierWaitsForCompletion();
    void abortFailureAndDisconnect();
    void preflightRejectsBeforeMotion();
    void ownershipAndRealtime();
    void parserBoundsAndInitialValues();
    void gcodeStateReport();
    void statusReport();
    void jogUsesMetricUnits();
    void jogToRefusesGroupedNumber();
    void jogCancelIsRealtime();
    void jogCancelSentOnceDuringDeceleration();
    void jogQuickTapSendsSingleCancelOnOk();
    void jogCancelOnJogReportIfOkLost();
    void jogDoesNotLockUpWhenOwnedOrOtherLineErrors();
    void jogRejectedBeforeAckDropsPending();
    void jogDuringActiveInterruptsBeforePoll();
    void modalStateRefreshAfterCommand();
    void modalStateRefreshAfterReset();
    void jogDoesNotRefreshModalState();
    void jogKeepsHomingThroughProbeAlarm_data();
    void jogKeepsHomingThroughProbeAlarm();
    void jogStaysInsideSoftLimitsUnhomed();
    void machineReferenceTransitions_data();
    void machineReferenceTransitions();
    void jogKeepsHomingThroughOwnReset_data();
    void jogKeepsHomingThroughOwnReset();
    void jogForgetsHomingAfterRebootInLimitAlarm();
    void jogForgetsHomingAfterReboot_data();
    void jogForgetsHomingAfterReboot();
    void errorDuringAlarmKeepsAlarm();
    void alarmSurvivesResetBanner();
    void findZeroSetsWorkZero();
    void activityNamesTheOperation();
    void findZeroFailureSetsNoZero_data();
    void findZeroFailureSetsNoZero();
    void findZeroCancelHoldsThenResets();
    void findZeroRefusedWhileScanning();
    void scanRefusedWithoutZero();
    void probingRefusedWithAccessoriesOn_data();
    void probingRefusedWithAccessoriesOn();
    void zeroForgotten_data();
    void zeroForgotten();
    void zeroCheckFailureRetracts();
    void runsInHardwareThread();
    void noExtraJogAfterHoldStopReset_data();
    void noExtraJogAfterHoldStopReset();
    void refusedStartKeepsActiveJob();
    void jobProgressWeightedByTime();
    void shortJobProgressReachesOne();
    void jobEstimateTimesRapids();
    void hugeEstimateKeepsProgressFinite();
    void gridRemainingFromProbeProgress();
    void gridRemainingWaitsForSession();
    void elapsedRunsWithActivity();
    void remainingFromMeasuredSpeed();
    void remainingWaitsForMeasuredTime();
    void holdTimeExcludedFromFactor();
    void findZeroShowsElapsedOnly();
    void cancelledConnectNotAnnounced();
    void travelRaisesThenMoves();
    void findZeroRetractCeiling_data();
    void findZeroRetractCeiling();
    void travelRaisesWhenAlreadyAtTop();
    void savePositionChecks();
    void savePositionConvertsInches();
    void travelIgnoresStaleIdle();
    void travelStoppedBeforeFirstPoll();
    void travelInInchReports();
    void travelStoppedShortFails();
    void travelCancelDuringMove_data();
    void travelCancelDuringMove();
    void travelCancelBeforeOk_data();
    void travelCancelBeforeOk();
    void travelAlarmEnds();
    void travelRefusedNotHomed();
    void travelErrorFollowsPlanner();
    void approachProbesFromApproachHeight();
    void approachContactRetracts();
    void approachRefusedAwayFromEntry();
    void approachCancelDuringDescent();
    void probingRefusedWhenNotIdle_data();
    void probingRefusedWhenNotIdle();
    void probingAllowedAfterResetFromHold();
    void probingRefusedWhenSnapshotNotIdle();
    void probingRefusedWhileJobRuns_data();
    void probingRefusedWhileJobRuns();
    void probingRefusedWhileStopping();

private:
    // The simulator's G54 is (10, -20, 30): a zero found at work
    // (ZeroCheckX, 0), where its surface is Z 0, then Probe grid.
    void startScan()
    {
        TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
        m_engine->startProbing();
    }
    // The host's backend, which drives m_engine.
    GrblFamilyBackend *backend() const { return TestSupport::familyBackend(*m_host); }
    // A one-line job left running at its closing G4 P0, on the test clock.
    void startHeldJob();
    void jogLeft();
    QByteArray jogOnce(GrblJogController::JogDirection direction);
    void configureJog(bool softLimits);
    // Settings for a travel, a homed machine at machine (x, y, z) and one
    // saved position, row 0, at machine (-10, -20, -30).
    void prepareTravel(double x = -50, double y = -60, double z = -20, bool home = true,
                       bool inches = false);
    std::unique_ptr<SimulatedGrbl> m_fake;
    std::unique_ptr<GrblEngine> m_engine;
    std::unique_ptr<MachineBackendHost> m_host; // Not threaded; its backend drives m_engine.
    GrblSerial *m_serial = nullptr;
    QTemporaryDir m_directory;
    qint64 m_now = 0; // The engine's clock, ms.
};
void TestProbingIntegration::init()
{
    m_fake = std::make_unique<SimulatedGrbl>();
    QVERIFY2(!m_fake->portName.isEmpty(), "Unable to create local PTY simulator");
    m_engine = std::make_unique<GrblEngine>();
    // Auto, whatever the user's saved firmware choice.
    BackendSelection::instance()->setSettingsPath(m_directory.filePath("appearance.ini"));
    m_host = std::make_unique<MachineBackendHost>();
    m_host->setFacades(m_engine.get(), nullptr, nullptr);
    m_host->start(std::make_unique<GrblFamilyBackend>(), false);
    m_serial = TestSupport::serial(*m_host);
    testSerial = m_serial;
    QVERIFY(m_serial->connectPortName(m_fake->portName));
    m_now = 0;
    m_engine->setClockForTest([this] { return m_now; });
    m_engine->probe()->clear();
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
}
void TestProbingIntegration::cleanup()
{
    if (m_engine)
        m_engine->cancelOperation();
    if (m_serial)
        m_serial->disconnectPort();
    m_host.reset();
    m_engine.reset();
    m_serial = nullptr;
    testSerial = nullptr;
    m_fake.reset();
}
void TestProbingIntegration::probeStoreCompensate()
{
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(m_engine->probe()->hasMap());
    QVERIFY(m_engine->probe()->enabled());
    QCOMPARE(m_fake->probes, 7); // The zero check, then 3 x 2 grid points.
    QFile automatic(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                    + "/heightmap.json");
    QVERIFY(automatic.open(QFile::ReadOnly));
    QVERIFY(QJsonDocument::fromJson(automatic.readAll()).isObject());
    HeightMapSurface surface;
    surface.setController(m_engine->probe());
    QCOMPARE(surface.vertexData().size(), 6 * int(10 * sizeof(float)));
    QCOMPARE(surface.indexData().size(), 2 * 1 * 6 * int(sizeof(quint32)));
    const auto *indices = reinterpret_cast<const quint32 *>(surface.indexData().constData());
    for (int i = 0; i < 12; ++i)
        QVERIFY(indices[i] < 6);
    const auto filePath = m_directory.filePath("job.nc");
    QFile file(filePath);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21G90\nG1X2Y1Z-.1F120\nM5\n");
    file.close();
    m_engine->setFilePath(QUrl::fromLocalFile(filePath).toString());
    const auto previous = m_fake->commands.size();
    QSignalSpy estimate(backend(), &GrblFamilyBackend::jobEstimateChanged);
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 2, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(TestSupport::near(m_fake->position[0], 2));
    QVERIFY(TestSupport::near(m_fake->position[1], 1));
    QVERIFY(TestSupport::near(m_fake->position[2], 0.3 + TestSupport::plane(0, 0), 1e-6));
    QVERIFY(m_fake->commands.size() > previous + 5);
    QCOMPARE(m_engine->jobProgress(), 1.0);
    // The compensated lines as sent are timed.
    QVERIFY(!estimate.isEmpty());
    QVERIFY(estimate.last().at(1).toDouble() > 0);
    // Starting the same file rewinds and preflights again.
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 3, 5000);
    QVERIFY(TestSupport::near(m_fake->position[2], 0.3 + TestSupport::plane(0, 0), 1e-6));
}
void TestProbingIntegration::contactWaitsForAcknowledgement()
{
    m_fake->pauseProbe = true;
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->probes, 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->busy(), 1000);
    const auto size = m_fake->commands.size();
    QTest::qWait(30);
    QCOMPARE(m_fake->commands.size(), size);
    QCOMPARE(m_engine->probe()->progress(), 0.0);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_fake->acknowledgeProbe();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY(m_engine->probe()->hasMap());
}
void TestProbingIntegration::motionBarrierWaitsForCompletion()
{
    m_fake->pauseBarrier = true;
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->barriers, 1, 1000);
    QTest::qWait(30);
    QCOMPARE(m_fake->probes, 0);
    for (const auto &command : m_fake->commands)
        QVERIFY(!command.startsWith("G0 X"));
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_fake->releaseBarrier();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(m_fake->probes, 7); // The zero check, then 3 x 2 grid points.
}
void TestProbingIntegration::abortFailureAndDisconnect()
{
    m_fake->failProbe = true;
    startScan();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    QVERIFY(!m_engine->probe()->hasMap());
    QVERIFY(!m_engine->error().isEmpty());
    const auto probes = m_fake->probes;
    QTest::qWait(30);
    QCOMPARE(m_fake->probes, probes);
    // ALARM:5 stops and locks GRBL; the alarm stays until the user dismisses it.
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), 5, 1000);
    QCOMPARE(m_serial->status(), GrblSerial::Status::Alarm);
    m_serial->clearAlarm();
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 1000);
    m_fake->failProbe = false;
    m_fake->pauseProbe = true;
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->probes, probes + 1, 5000);
    m_engine->cancelOperation();
    QVERIFY(!m_engine->busy());
    QVERIFY(!m_engine->probe()->hasMap());
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 1000);
    startScan();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->busy(), 5000);
    m_serial->disconnectPort();
    QVERIFY(!m_engine->busy());
    QVERIFY(!m_engine->probe()->hasMap());
}
void TestProbingIntegration::preflightRejectsBeforeMotion()
{
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QFile file(m_directory.filePath("bad.nc"));
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G1X1F100\nG92Z0\n");
    file.close();
    m_engine->setFilePath(QUrl::fromLocalFile(file.fileName()).toString());
    auto count = m_fake->commands.size();
    m_engine->start();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    QVERIFY(m_engine->error().contains("Line 2"));
    for (auto line : m_fake->commands.mid(count))
        QVERIFY(line.startsWith('$'));
    QCOMPARE(m_fake->resetCount, 0); // A preflight rejection does not reset/move the machine.
    QVERIFY(m_engine->probe()->enabled());
    count = m_fake->commands.size();
    m_engine->start();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    QVERIFY(m_engine->error().contains("Line 2"));
    for (auto line : m_fake->commands.mid(count))
        QVERIFY(line.startsWith('$'));
}
void TestProbingIntegration::ownershipAndRealtime()
{
    m_fake->respond = false;
    startScan();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$$"), 1000);
    const auto count = m_fake->commands.size();
    m_serial->sendCommand(QByteArray("G0X999"));
    m_engine->home();
    m_serial->sendCommand(QByteArray("?"), CommandPriority::Realtime);
    QTest::qWait(30);
    QCOMPARE(m_fake->commands.size(), count);
    m_engine->cancelOperation();
    QVERIFY(!m_engine->busy());
    m_fake->respond = true;
    m_serial->sendCommand(QByteArray("G0 X1"));
    QTest::qWait(10);
    QCOMPARE(m_fake->commands.size(), count);
    m_fake->reply("ok\r\n"); // The cancelled query still has an outstanding acknowledgement.
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("G0 X1"), 1000);
}
void TestProbingIntegration::parserBoundsAndInitialValues()
{
    GrblCoordinates coordinate;
    QVERIFY(coordinate.update("1,2,3"));
    QVERIFY(!coordinate.update("4,5,6,7"));
    QCOMPARE(coordinate.x(), 1.0);
    QVERIFY(!coordinate.update("nan,2,3"));
    QCOMPARE(coordinate.x(), 1.0);
    GrblStatus status;
    status.parseRawData("<Idle|MPos:1,2,3|WCO:0,0,0|FS:123.456,1000>\r\n");
    QVERIFY(status.isValid());
    QCOMPARE(status.feedSpeed(), 123.456);
    // Extra axes after Z (4-axis GRBL, grblHAL) are ignored, not fatal.
    status.parseRawData("<Idle|MPos:4,5,6,7>\r\n");
    QVERIFY(status.isValid());
    QCOMPARE(status.mPos().x(), 4.0);
    GrblGCodeState gcode;
    QCOMPARE(gcode.feedRate(), 0.0);
    QCOMPARE(gcode.spindleSpeed(), 0.0);
    QCOMPARE(gcode.toolNumber(), 0);
    QCOMPARE(gcode.feedRateMode(), GrblGCodeState::PerMinute);
    QCOMPARE(gcode.spindleState(), GrblGCodeState::SpindleStop);
}
void TestProbingIntegration::statusReport()
{
    GrblStatus status;
    QSignalSpy pos(&status, &GrblStatus::posChanged);
    QSignalSpy stateText(&status, &GrblStatus::grblStateChanged);

    // Before a WCO arrives, only the reported position is known.
    status.parseRawData("<Idle|MPos:150.000,0.000,0.000|FS:0,0>\r\n");
    QVERIFY(status.isValid());
    QVERIFY(status.mPosKnown());
    QVERIFY(!status.wPosKnown());
    QVERIFY(stateText.count() > 0);

    // One report with MPos and WCO announces the position once, already offset.
    pos.clear();
    QList<qreal> seenWPos;
    auto watch = connect(&status, &GrblStatus::posChanged, [&] { seenWPos << status.wPos().x(); });
    status.parseRawData("<Idle|MPos:150.000,0.000,0.000|FS:0,0|WCO:100.000,0.000,0.000>\r\n");
    disconnect(watch);
    QCOMPARE(pos.count(), 1);
    QCOMPARE(seenWPos, QList<qreal>{ 50.0 });
    QVERIFY(status.wPosKnown());

    // Clearing forgets the offset: a reconnect does not reuse it.
    status.clear();
    QVERIFY(!status.isValid());
    QCOMPARE(status.grblStateString(), QString("-"));
    status.parseRawData("<Idle|MPos:150.000,0.000,0.000|FS:0,0>\r\n");
    QVERIFY(!status.wPosKnown());
    QCOMPARE(status.wPos().x(), 150.0); // not shown: wPosKnown is false

    // A bad optional field is skipped; the state and other fields still apply.
    status.parseRawData("<Run|MPos:1,2|FS:300,0>\r\n");
    QVERIFY(status.isValid());
    QCOMPARE(status.grblState(), GrblStatus::GrblState::Run);
    QCOMPARE(status.mPos().x(), 150.0);
    QCOMPARE(status.feedSpeed(), 300.0);

    // An unknown state rejects the report and applies none of its fields.
    status.parseRawData("<Bogus|MPos:9,9,9|FS:999,0>\r\n");
    QVERIFY(!status.isValid());
    QCOMPARE(status.mPos().x(), 150.0);
    QCOMPARE(status.feedSpeed(), 300.0);

    // Standard fields the app does not use are accepted without warnings.
    QTest::failOnWarning(QRegularExpression("Unhandled status field"));
    status.parseRawData("<Run|MPos:1,0,0|Bf:15,128|Ln:20|FS:300,0|Pn:XP|WCO:0,0,0|Ov:100,100,100|A:"
                        "SF>\r\n");
    QVERIFY(status.isValid());
    QCOMPARE(status.mPos().x(), 1.0);
    // Builds without variable spindle send "F:feed".
    status.parseRawData("<Run|MPos:0,0,0|F:500>\r\n");
    QCOMPARE(status.feedSpeed(), 500.0);

    // WPos reports ($10=0): machine position known once the WCO arrives.
    status.clear();
    status.parseRawData("<Idle|WPos:5,0,0|FS:0,0>\r\n");
    QVERIFY(status.wPosKnown());
    QVERIFY(!status.mPosKnown());
    status.parseRawData("<Idle|WPos:5,0,0|FS:0,0|WCO:10,0,0>\r\n");
    QVERIFY(status.mPosKnown());
    QCOMPARE(status.mPos().x(), 15.0);
}
void TestProbingIntegration::gcodeStateReport()
{
    GrblGCodeState gcode;
    QSignalSpy planeText(&gcode, &GrblGCodeState::planeSelectChanged);
    QSignalSpy coolantText(&gcode, &GrblGCodeState::coolantStateChanged);
    QCOMPARE(gcode.planeSelectString(), QString("-"));

    // A first report equal to the defaults still refreshes every display string.
    gcode.parseRawData("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]\r\n");
    QVERIFY(gcode.isValid());
    QVERIFY(planeText.count() > 0);
    QVERIFY(coolantText.count() > 0);
    QCOMPARE(gcode.planeSelectString(), QString("G17 XY"));
    QCOMPARE(gcode.unitsModeString(), QString("G21 mm"));
    QCOMPARE(gcode.programMode(), GrblGCodeState::ProgramRunning);
    QCOMPARE(gcode.coordinateSystem(), 54);

    // G93 sets the feed mode and leaves the feed rate to F.
    gcode.parseRawData("[GC:G1 G55 G17 G21 G90 G93 M3 M8 T2 F250 S1200]\r\n");
    QCOMPARE(gcode.feedRateMode(), GrblGCodeState::InverseTime);
    QCOMPARE(gcode.feedRate(), 250.0);
    QCOMPARE(gcode.spindleSpeed(), 1200.0);
    QCOMPARE(gcode.coordinateSystem(), 55);
    QCOMPARE(gcode.coolantState(), GrblGCodeState::CoolantFlood);

    // Mist and flood together; program flow only while reported.
    gcode.parseRawData("[GC:G1 G54 G17 G21 G90 G94 M2 M3 M7 M8 T2 F250 S1200]\r\n");
    QCOMPARE(gcode.coolantState(), GrblGCodeState::CoolantMistAndFlood);
    QCOMPARE(gcode.programMode(), GrblGCodeState::EndOfProgram);
    gcode.parseRawData("[GC:G1 G54 G17 G21 G90 G94 M3 M9 T2 F250 S1200]\r\n");
    QCOMPARE(gcode.programMode(), GrblGCodeState::ProgramRunning);
    QCOMPARE(gcode.coolantState(), GrblGCodeState::CoolantOff);

    // Probing is a motion mode.
    gcode.parseRawData("[GC:G38.2 G54 G17 G21 G91 G94 M5 M9 T0 F50 S0]\r\n");
    QCOMPARE(gcode.motionMode(), GrblGCodeState::ProbeToward);
    QCOMPARE(gcode.motionModeString(), QString("G38.2 probe"));

    // Every group from the token table; G40 and G91.1 (GRBL's only modes,
    // reported by other firmware) are accepted and change nothing.
    gcode.parseRawData("[GC:G3 G59 G19 G20 G91 G91.1 G40 G94 M4 M7 M30 T0 F50 S0]\r\n");
    QVERIFY(gcode.isValid());
    QCOMPARE(gcode.motionMode(), GrblGCodeState::CircularInterpolationCCW);
    QCOMPARE(gcode.coordinateSystem(), 59);
    QCOMPARE(gcode.planeSelect(), GrblGCodeState::YZPlane);
    QCOMPARE(gcode.unitsMode(), GrblGCodeState::Inches);
    QCOMPARE(gcode.distanceMode(), GrblGCodeState::IncrementalProgramming);
    QCOMPARE(gcode.spindleState(), GrblGCodeState::SpindleOnCCW);
    QCOMPARE(gcode.coolantState(), GrblGCodeState::CoolantMist);
    QCOMPARE(gcode.programMode(), GrblGCodeState::EndOfProgramWithReturn);
    // An unknown token is skipped with a warning; the rest still applies.
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression("Unknown token in G-code state report.*G99"));
    gcode.parseRawData("[GC:G1 G54 G17 G21 G90 G99 G94 M5 M9 T0 F50 S0]\r\n");
    QCOMPARE(gcode.motionMode(), GrblGCodeState::LinearInterpolation);
    QCOMPARE(gcode.unitsMode(), GrblGCodeState::Millimeters);

    // A report cut short is rejected rather than read with a damaged last value.
    gcode.parseRawData("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S1200\r\n");
    QVERIFY(!gcode.isValid());
    QCOMPARE(gcode.spindleSpeed(), 0.0);
    QCOMPARE(gcode.planeSelectString(), QString("-"));

    // Clearing also turns the display strings back to "-".
    gcode.parseRawData("[GC:G0 G54 G17 G21 G90 G94 M5 M9 T0 F0 S0]\r\n");
    planeText.clear();
    gcode.clear();
    QVERIFY(planeText.count() > 0);
    QCOMPARE(gcode.planeSelectString(), QString("-"));
}
void TestProbingIntegration::jogLeft()
{
    report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
    QVERIFY(m_engine->jog()
                ->jog(GrblJogController::JogDirections(GrblJogController::JogDirection::Left)));
}
// "1,500" (a decimal comma) is not a number GRBL reads; QString::toDouble()
// fails on it and returns 0, which must not become a jog to machine 0.
void TestProbingIntegration::jogToRefusesGroupedNumber()
{
    for (const char *line : { "$130=200.000", "$131=200.000", "$132=200.000" })
        m_engine->settings()->parseItemData(line);
    // The same limits as the backend reports them (MachineParameters replaces the
    // settings-model lookups).
    MachineParameters parameters;
    parameters.maxTravel = { 200, 200, 200 };
    m_engine->setParameters(parameters);
    report("<Idle|MPos:-10,-10,-10|FS:0,0>\r\n");
    QVERIFY(m_engine->jog()->limitsKnown());
    m_fake->commands.clear();
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Refusing a jog to an invalid target"));
    QVERIFY(!m_engine->jog()->jog("-1,500", "-10", "-10"));
    QVERIFY(m_engine->jog()->jog("-1.500", "-10", "-10"));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY2(m_fake->commands[0].startsWith("$J=G21G53"), m_fake->commands[0].constData());
    QVERIFY2(m_fake->commands[0].contains("X-1.5"), m_fake->commands[0].constData());
}
void TestProbingIntegration::jogUsesMetricUnits()
{
    // GRBL reads jog targets in the modal units; after G20 millimetre targets
    // would travel 25.4 times too far unless the jog line selects G21 itself.
    m_fake->commands.clear();
    jogLeft();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY2(m_fake->commands[0].startsWith("$J=G21G91"), m_fake->commands[0].constData());
}
void TestProbingIntegration::jogCancelIsRealtime()
{
    // A queued 0x85 would wait behind a line still waiting for "ok".
    report("<Jog|MPos:0,0,0|FS:0,0>\r\n");
    m_fake->respond = false;
    m_serial->sendCommand(QByteArray("G4 P1"), CommandPriority::Back);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY(m_engine->jog()->cancel());
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    m_fake->respond = true;
    m_fake->reply("ok\r\n");
    QTest::qWait(50);
    // A queued cancel would append an empty line after 0x85.
    QVERIFY(!m_fake->commands.contains(QByteArray()));
}
// Re-pressing and releasing while GRBL still decelerates sends strictly one
// 0x85 (avoiding GRBL 1.1h's st_reset()/delay_ms($1) suspend race).
void TestProbingIntegration::jogCancelSentOnceDuringDeceleration()
{
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;

    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 2000);

    // Keep the simulator from answering Cancelling's 200 ms status poll with
    // Idle while simulating GRBL still decelerating.
    m_fake->respond = false;

    // Release #1: sends the single 0x85.
    QVERIFY(m_engine->jog()->cancel());
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    report("<Jog|MPos:-1.1,-1,-1|FS:72,0>\r\n");

    // Re-press and release while still decelerating: no extra 0x85, no $J=.
    QVERIFY(m_engine->jog()->jog(left));
    QVERIFY(m_engine->jog()->cancel());
    QTest::qWait(50);
    QCOMPARE(m_fake->jogCancels, 1);
    QCOMPARE(m_fake->commands.size(), 1);

    // Fresh Idle confirms the cancel finished; next jog proceeds normally.
    m_fake->respond = true;
    report("<Idle|MPos:-1.2,-1,-1|FS:0,0>\r\n");
    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 2, 2000);
    QCOMPARE(m_fake->jogCancels, 1);
}
// A quick tap released before ok waits for ok and sends strictly one 0x85; any
// press before Idle is ignored and a fresh press after Idle starts a new jog.
void TestProbingIntegration::jogQuickTapSendsSingleCancelOnOk()
{
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;
    m_fake->respond = false;

    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY(m_engine->jog()->cancel());
    QVERIFY(m_engine->jog()->jog(left)); // Ignored while waiting for ok.
    QTest::qWait(50);
    QCOMPARE(m_fake->jogCancels, 0); // No early 0x85 before ok.
    QCOMPARE(m_fake->commands.size(), 1);

    m_fake->respond = true;
    m_fake->reply("ok\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    report("<Idle|MPos:-1.1,-1,-1|FS:0,0>\r\n");
    QTest::qWait(50);
    QCOMPARE(m_fake->commands.size(), 1); // No delayed jog fires on Idle.

    // Fresh press after Idle proceeds normally.
    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 2, 2000);
    QCOMPARE(m_fake->jogCancels, 1);
}
// If ok is lost after a pre-ok release, a Jog status report still proves GRBL
// parsed the jog and sends the single 0x85 immediately.
void TestProbingIntegration::jogCancelOnJogReportIfOkLost()
{
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;
    m_fake->respond = false;

    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY(m_engine->jog()->cancel());
    QTest::qWait(30);
    QCOMPARE(m_fake->jogCancels, 0);

    // GRBL reports Jog even though ok never arrived: must cancel once now.
    report("<Jog|MPos:-1.1,-1,-1|FS:72,0>\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    m_fake->respond = true;
    m_fake->reply("ok\r\n"); // Late ok must not emit a second 0x85.
    QTest::qWait(50);
    QCOMPARE(m_fake->jogCancels, 1);
}
// Jog presses while the transport is owned (session/stop) or when an earlier
// line fails with error: must never wedge GrblJogSequencer in AwaitingAck.
void TestProbingIntegration::jogDoesNotLockUpWhenOwnedOrOtherLineErrors()
{
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();

    // 1. Owned transport (e.g. session snapshot in Idle): jog is refused cleanly.
    QObject owner;
    QVERIFY(m_serial->acquire(&owner));
    QVERIFY(m_engine->jog()->jog(left));
    QTest::qWait(30);
    QVERIFY(m_fake->commands.isEmpty());
    m_serial->release(&owner);

    // Immediately usable once ownership ends.
    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 2000);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");

    // 2. Queued behind another line that fails with error: clears AwaitingAck.
    m_fake->respond = false;
    m_serial->sendCommand(QByteArray("G0 X1"), CommandPriority::Back);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 2, 2000);
    QVERIFY(m_engine->jog()->jog(left)); // Queued behind G0 X1.
    m_fake->respond = true;
    m_fake->reply("error:20\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->errorCode(), 20, 2000);
    m_serial->clearError();

    // Immediately usable after dismissing the error.
    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 3, 2000);
    QVERIFY(m_fake->commands.last().startsWith("$J="));
}
// A jog rejected before ok (error:15) sends no 0x85 and leaves nothing queued
// when the user dismisses the error popup.
void TestProbingIntegration::jogRejectedBeforeAckDropsPending()
{
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;
    m_fake->respond = false;

    QVERIFY(m_engine->jog()->jog(left));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QVERIFY(m_engine->jog()->cancel());
    QVERIFY(m_engine->jog()->jog(left));
    m_fake->respond = true;
    m_fake->reply("error:15\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->errorCode(), 15, 2000);

    m_serial->clearError();
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    QTest::qWait(100);
    QCOMPARE(m_fake->jogCancels, 0);
    QCOMPARE(m_fake->commands.size(), 1);
}
// Starting a second jog right after an acknowledged "Jog to" (before the 200 ms
// status poll reports Jog) cancels the first move once and ignores the new jog
// until Idle confirms the cancel finished.
void TestProbingIntegration::jogDuringActiveInterruptsBeforePoll()
{
    configureJog(true);
    report("<Idle|MPos:-1,-1,-1|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;

    QVERIFY(m_engine->jog()->jog("-100", "-1", "-1"));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 2000);

    // Status is still the stale Idle from before the Jog to; must cancel once
    // and ignore the second target instead of queuing behind -100 in GRBL.
    QVERIFY(m_engine->jog()->jog("-10", "-1", "-1"));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    report("<Idle|MPos:-2,-1,-1|FS:0,0>\r\n");
    QTest::qWait(50);
    QCOMPARE(m_fake->commands.size(), 1);

    // Fresh request after Idle proceeds normally.
    QVERIFY(m_engine->jog()->jog("-10", "-1", "-1"));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 2, 2000);
    QCOMPARE(m_fake->jogCancels, 1);
}
// A start that arrives while another operation gathers its snapshot ($$, $G,
// $#) is refused, and must not swap the file the active one then streams.
void TestProbingIntegration::refusedStartKeepsActiveJob()
{
    const auto write = [this](const QString &name, const QByteArray &program) {
        QFile file(m_directory.filePath(name));
        if (!file.open(QFile::WriteOnly))
            return QString();
        file.write(program);
        return file.fileName();
    };
    const auto first = write("first.nc", "G21G90\nG1X2Y1F120\n");
    const auto second = write("second.nc", "G21G90\nG1X5Y4F120\n");
    QVERIFY(!first.isEmpty() && !second.isEmpty());
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->setFilePath(QUrl::fromLocalFile(first).toString());
    m_engine->start();
    QVERIFY(m_engine->busy());
    backend()->startFile(second, 1.0, QtGrbl::JobStart{ });
    QCOMPARE(m_engine->error(), QString("An operation is already active"));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY(m_fake->commands.contains("G1X2Y1F120"));
    for (const auto &command : std::as_const(m_fake->commands))
        QVERIFY2(!command.contains("X5"), command.constData());
}
// Progress counts estimated seconds, not lines, and an ok counts as run only
// once 15 more lines are planned behind it (GRBL's planner buffer): 80 short
// moves (0.01 s each) then one 6 s move are about 12 % done when the last
// short move is acknowledged, not 98 %.
void TestProbingIntegration::jobProgressWeightedByTime()
{
    QByteArray program = "G21 G90 G94 F600\n";
    for (int i = 0; i < 40; ++i)
        program += "G1 X0.1\nG1 X0\n";
    program += "G1 X60\n";
    const auto path = m_directory.filePath("weighted.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write(program);
    file.close();
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QSignalSpy estimate(backend(), &GrblFamilyBackend::jobEstimateChanged);
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(estimate.size() > 1);
    const double total = estimate.last().at(1).toDouble();
    QVERIFY(qAbs(total - 6.8) < 1e-3);
    QCOMPARE(estimate.last().at(0).toDouble(), total);
    double previous = 0;
    for (qsizetype i = 0; i + 1 < estimate.size(); ++i) {
        const double done = estimate.at(i).at(0).toDouble();
        QVERIFY(done >= previous);
        QVERIFY(done <= 0.8 + 1e-6);
        previous = done;
    }
    QCOMPARE(m_engine->jobProgress(), 1.0);
}

// A job shorter than the planner buffer counts nothing done until its end.
void TestProbingIntegration::shortJobProgressReachesOne()
{
    const auto path = m_directory.filePath("short.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21 G90 G94 F600\nG1 X1\nG1 X2\nG1 X3\nG1 X4\n");
    file.close();
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QSignalSpy estimate(backend(), &GrblFamilyBackend::jobEstimateChanged);
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY(!estimate.isEmpty());
    const double total = estimate.last().at(1).toDouble();
    QVERIFY(qAbs(total - 0.4) < 1e-6);
    QCOMPARE(estimate.last().at(0).toDouble(), total);
    for (qsizetype i = 0; i + 1 < estimate.size(); ++i)
        QCOMPARE(estimate.at(i).at(0).toDouble(), 0.0);
    QCOMPARE(m_engine->jobProgress(), 1.0);
}
// Rapids take the slowest axis's time at the machine's max rates, read
// with $$ when the job starts: 10 mm out and back at 600 mm/min.
void TestProbingIntegration::jobEstimateTimesRapids()
{
    m_fake->settings = "$110=600.000\r\n$111=600.000\r\n$112=300.000\r\n";
    const auto path = m_directory.filePath("rapids.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21 G90\nG0 X10\nG0 X0\n");
    file.close();
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QSignalSpy estimate(backend(), &GrblFamilyBackend::jobEstimateChanged);
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(!estimate.isEmpty());
    QVERIFY(qAbs(estimate.last().at(1).toDouble() - 2.0) < 1e-6);
}

// Dwells past float's range (10^39 s, short enough for GRBL's line buffer):
// the estimate and the progress stay finite, and the progress ends at 1.
void TestProbingIntegration::hugeEstimateKeepsProgressFinite()
{
    const QByteArray dwell = "G4 P1" + QByteArray(39, '0') + "\n";
    const auto path = m_directory.filePath("huge.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21\n" + dwell.repeated(40));
    file.close();
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QSignalSpy estimate(backend(), &GrblFamilyBackend::jobEstimateChanged);
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    for (const auto &arguments : std::as_const(estimate)) {
        QVERIFY(qIsFinite(arguments.at(0).toDouble()));
        QVERIFY(qIsFinite(arguments.at(1).toDouble()));
    }
    QCOMPARE(m_engine->jobProgress(), 1.0);
}

// A grid scan's remaining time follows its probed points.
void TestProbingIntegration::gridRemainingFromProbeProgress()
{
    m_fake->pauseProbe = true;
    startScan();
    // Each probe waits; let them through one by one until some are done.
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->probes, 1, 5000);
    while (m_engine->probe()->progress() < 0.3) {
        const int probes = m_fake->probes;
        m_fake->acknowledgeProbe();
        m_fake->pauseProbe = true;
        QTRY_COMPARE_WITH_TIMEOUT(m_fake->probes, probes + 1, 5000);
    }
    const double progress = m_engine->probe()->progress();
    QVERIFY(progress < 1);
    m_now += 60000;
    QVERIFY(qAbs(m_engine->remainingSeconds() - 60 * (1 - progress) / progress) < 1e-6);
}

// A stored map's progress (1) means nothing before the new scan's session
// starts: no remaining while the snapshot is read.
void TestProbingIntegration::gridRemainingWaitsForSession()
{
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(m_engine->probe()->progress(), 1.0);
    m_fake->respond = false;
    startScan();
    QCOMPARE(m_engine->activity(), GrblActivity::ProbeGrid);
    QVERIFY(!m_engine->probe()->busy());
    m_now += 60000;
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
}

void TestProbingIntegration::startHeldJob()
{
    const auto path = m_directory.filePath("held.nc");
    QFile file(path);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21 G1 X1 F600\n");
    file.close();
    m_fake->pauseBarrier = true;
    m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->barriers, 1, 5000);
    QCOMPARE(m_engine->activity(), GrblActivity::Job);
}

// Elapsed runs while an operation does, keeps its final value after it and
// restarts with the next one.
void TestProbingIntegration::elapsedRunsWithActivity()
{
    startHeldJob();
    QCOMPARE(m_engine->elapsedSeconds(), 0);
    m_now += 5000;
    QCOMPARE(m_engine->elapsedSeconds(), 5);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_fake->releaseBarrier();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 2000);
    m_now += 4000;
    QCOMPARE(m_engine->elapsedSeconds(), 5);
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
    m_fake->barriers = 0;
    startHeldJob();
    QCOMPARE(m_engine->elapsedSeconds(), 0);
}

// Remaining = (total - done) x run time / done: 10 of 100 estimated seconds
// done in 40 s runs at a quarter of the estimate.
void TestProbingIntegration::remainingFromMeasuredSpeed()
{
    startHeldJob();
    emit backend()->jobEstimateChanged(10, 100);
    m_now += 40000;
    QVERIFY(qAbs(m_engine->remainingSeconds() - 360) < 1e-6);
}

// No remaining until 2 % is done by estimate and 30 s have run, and never
// from an estimate of nothing done (rapids at unknown rates).
void TestProbingIntegration::remainingWaitsForMeasuredTime()
{
    startHeldJob();
    emit backend()->jobEstimateChanged(0, 100);
    m_now += 60000;
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
    emit backend()->jobEstimateChanged(1, 100);
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
    m_fake->releaseBarrier();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    m_fake->barriers = 0;
    startHeldJob();
    emit backend()->jobEstimateChanged(10, 100);
    m_now += 20000;
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
}

// A feed hold counts in elapsed but not in the speed factor.
void TestProbingIntegration::holdTimeExcludedFromFactor()
{
    startHeldJob();
    emit backend()->jobEstimateChanged(10, 100);
    m_now += 40000;
    m_engine->hold();
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(), GrblStatus::GrblState::Hold,
                              2000);
    m_now += 60000;
    QVERIFY(qAbs(m_engine->remainingSeconds() - 360) < 1e-6);
    m_engine->resume();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->grblStatus()->grblState() != GrblStatus::GrblState::Hold,
                             2000);
    QCOMPARE(m_engine->elapsedSeconds(), 100);
    QVERIFY(qAbs(m_engine->remainingSeconds() - 360) < 1e-6);
}

// Find Z 0 has no estimate: elapsed only.
void TestProbingIntegration::findZeroShowsElapsedOnly()
{
    m_fake->pauseProbe = true;
    m_engine->findZero();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->findingZero(), 5000);
    m_now += 40000;
    QCOMPARE(m_engine->elapsedSeconds(), 40);
    QCOMPARE(m_engine->remainingSeconds(), -1.0);
}

void TestProbingIntegration::noExtraJogAfterHoldStopReset_data()
{
    QTest::addColumn<QString>("action");
    QTest::newRow("hold") << "hold";
    QTest::newRow("stop") << "stop";
    QTest::newRow("reset") << "reset";
}
// Hold, stop and reset during an active jog: hold keeps the sequencer in
// Cancelling so pressing or releasing a jog button while GRBL still reports Jog
// sends no extra 0x85 into GRBL's st_reset() window; stop and reset emit no
// queued jogs afterwards.
void TestProbingIntegration::noExtraJogAfterHoldStopReset()
{
    QFETCH(QString, action);
    const auto left = GrblJogController::JogDirections(GrblJogController::JogDirection::Left);
    report("<Jog|MPos:0,0,0|FS:0,0>\r\n");
    m_fake->commands.clear();
    m_fake->jogCancels = 0;
    int banners = 0;
    const auto counter = connect(m_serial, &GrblSerial::replyReceived, this,
                                 [&banners](const GrblResponse &reply) {
                                     banners += reply.kind() == GrblResponse::Kind::Banner;
                                 });
    const auto cleanup = qScopeGuard([counter] { disconnect(counter); });
    if (action == "hold") {
        m_fake->respond = false;
        m_engine->hold();
        QTRY_COMPARE_WITH_TIMEOUT(m_fake->feedHolds, 1, 2000);
        // Stale Jog still shown while '!' decelerates the jog: neither a press
        // nor a release may send 0x85 into GRBL's st_reset() window.
        QVERIFY(m_engine->jog()->jog(left));
        QVERIFY(m_engine->jog()->cancel());
        QTest::qWait(50);
        QCOMPARE(m_fake->jogCancels, 0);
        m_fake->respond = true;
        report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
    } else if (action == "stop") {
        m_engine->stop();
        report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
        QTRY_COMPARE_WITH_TIMEOUT(banners, 1, 2000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend()->stopping(), 2000);
    } else {
        m_engine->reset();
        QTRY_COMPARE_WITH_TIMEOUT(banners, 1, 2000);
        report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
    }
    QTest::qWait(100);
    for (const auto &command : std::as_const(m_fake->commands))
        QVERIFY2(!command.startsWith("$J="), command.constData());
}
void TestProbingIntegration::errorDuringAlarmKeepsAlarm()
{
    // GRBL answers commands with error:9 while an alarm locks it out.
    m_fake->reply("ALARM:1\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), 1, 2000);
    m_fake->reply("error:9\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->errorCode(), 9, 2000);
    QCOMPARE(m_serial->status(), GrblSerial::Status::Alarm);
    // Dismissing the error must not unlock the alarm.
    m_serial->clearError();
    QCOMPARE(m_serial->errorCode(), 0);
    QCOMPARE(m_serial->status(), GrblSerial::Status::Alarm);
    QCOMPARE(m_serial->alarmCode(), 1);
    // The alarm's reset still works afterwards and clears both.
    m_fake->reply("error:9\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->errorCode(), 9, 2000);
    m_serial->clearAlarm();
    QCOMPARE(m_serial->alarmCode(), 0);
    QCOMPARE(m_serial->errorCode(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
}
void TestProbingIntegration::alarmSurvivesResetBanner()
{
    // Seen on hardware: an abort during a probe move sends "!" and a soft
    // reset; GRBL answers ALARM:3 and then reboots with its banner.
    m_fake->reply("ALARM:3\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), 3, 2000);
    m_fake->reply("Grbl 1.1h ['$' for help]\r\n[MSG:'$H'|'$X' to unlock]\r\n");
    QTest::qWait(50);
    // The alarm stays, and dismissing it works.
    QCOMPARE(m_serial->status(), GrblSerial::Status::Alarm);
    QCOMPARE(m_serial->alarmCode(), 3);
    const int resets = m_fake->resetCount;
    m_serial->clearAlarm();
    QCOMPARE(m_serial->alarmCode(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, resets + 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->status(), GrblSerial::Status::Idle, 2000);
}
void TestProbingIntegration::modalStateRefreshAfterCommand()
{
    m_fake->commands.clear();
    m_serial->sendCommand(QByteArray("G20"), CommandPriority::Front);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands, QByteArrayList({ "G20", "$G" }), 2000);
    QTest::qWait(50);
    QCOMPARE(m_fake->commands, QByteArrayList({ "G20", "$G" })); // $G itself triggers nothing.
}
void TestProbingIntegration::modalStateRefreshAfterReset()
{
    m_fake->commands.clear();
    m_engine->reset();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    // The welcome line means gc_init() restored default modal state.
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands, QByteArrayList({ "$G" }), 2000);
}
void TestProbingIntegration::jogDoesNotRefreshModalState()
{
    m_fake->commands.clear();
    jogLeft();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->commands.size(), 1, 2000);
    QTest::qWait(50);
    QCOMPARE(m_fake->commands.size(), 1);
}
int main(int argc, char **argv)
{
    QTemporaryDir data;
    qputenv("XDG_DATA_HOME", data.path().toUtf8());
    QGuiApplication app(argc, argv);
    TestProbingIntegration test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_probing_integration.moc"

void TestProbingIntegration::activityNamesTheOperation()
{
    // Each operation reports its kind from start to end, through every step
    // (snapshot, probing or streaming), then None.
    QList<GrblActivity::Activity> seen;
    connect(m_engine.get(), &GrblEngine::busyChanged, this,
            [&] { seen.append(m_engine->activity()); });
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    // The scan probes the Find Z 0 spot again first: still the grid scan.
    startScan();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->busy(), 5000);
    QCOMPARE(m_engine->activity(), GrblActivity::ProbeGrid);
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::ProbeGrid, GrblActivity::None }));

    seen.clear();
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 2, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::FindZero, GrblActivity::None }));

    seen.clear();
    const auto filePath = m_directory.filePath("activity.nc");
    QFile file(filePath);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21G90\nG1X1F120\n");
    file.close();
    m_engine->setFilePath(QUrl::fromLocalFile(filePath).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 3, 5000);
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::Job, GrblActivity::None }));
}

// Find Z 0 reads the machine state like a scan, probes down relative to the
// current Z, returns to the probe clearance above the new zero in machine
// coordinates and stores the contact as the active WCS's Z zero (G10 L2 P0,
// from the PRB report, not from where the machine stopped past it).
void TestProbingIntegration::findZeroSetsWorkZero()
{
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->probe()->setPlateThickness(0.5);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(!m_engine->busy());
    QVERIFY(!m_engine->probe()->findingZero());
    const QByteArrayList expected{ "$$", "$G", "$#", "G21 G90 G94 M5",
                                   "G91 G38.2 Z-10.000000 F100.000000", "G90 G53 G0 Z38.000000",
                                   "G4 P0",
                                   // Contact at MZ 33.5, TLO 0, plate 0.5: the
                                   // new G54 Z puts work Z 0.5 at the contact
                                   // and retracts to work Z 5 (MZ 38).
                                   "G10 L2 P0 Z33.000000", "G21 G90 G94 G17 G0 F120.000000" };
    QCOMPARE(m_fake->commands.mid(0, expected.size()), expected);
    QVERIFY(TestSupport::near(m_fake->position[2] + 30, 38)); // At clearance (work Z 5).
    QCOMPARE(m_fake->resetCount, 0);
    QVERIFY(!m_engine->probe()->hasMap()); // No scan, no map, nothing saved.
    // The zero the scan will check: G54 Z 33 (G92 and TLO are 0), at the
    // contact's XY.
    QVERIFY(m_engine->probe()->zeroFound());
    const auto &reference = m_engine->probe()->zeroReference();
    QCOMPARE(reference.coordinateSystem, 54);
    QVERIFY(TestSupport::near(reference.machineZ, 33));
    QVERIFY(TestSupport::near(reference.machineXY.x(), 10));
    QVERIFY(TestSupport::near(reference.machineXY.y(), -20));
    // The session released the port.
    // (QTRY would evaluate acquire() again after it succeeds.)
    const bool released = m_serial->acquire(this);
    QVERIFY(released);
    m_serial->release(this);
}
void TestProbingIntegration::findZeroFailureSetsNoZero_data()
{
    QTest::addColumn<bool>("touching");
    QTest::addColumn<int>("alarm");
    QTest::newRow("already-touching") << true << 4;
    QTest::newRow("no-contact") << false << 5;
}
// A failed probe locks GRBL in an alarm (motion_control.c); nothing may be
// sent after it, above all no new zero, and no reset (it would clear G92).
void TestProbingIntegration::findZeroFailureSetsNoZero()
{
    QFETCH(bool, touching);
    QFETCH(int, alarm);
    m_fake->probeTouching = touching;
    m_fake->surfaceMz = 10; // Out of reach of a 10 mm probe from MZ 35.
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->zeroProbes, 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    QVERIFY(!m_engine->error().isEmpty());
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), alarm, 1000);
    const auto size = m_fake->commands.size();
    QTest::qWait(50);
    QCOMPARE(m_fake->commands.size(), size);
    QVERIFY(m_fake->commands.last().startsWith("G91 G38.2"));
    QCOMPARE(m_fake->resetCount, 0);
    // GRBL has already stopped: the alarm comes first, so no hold either.
    QCOMPARE(m_fake->feedHolds, 0);
    m_serial->clearAlarm();
}
// Cancel during the probe: hold, then reset once stopped, like a scan.
void TestProbingIntegration::findZeroCancelHoldsThenResets()
{
    m_fake->pauseProbe = true;
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->zeroProbes, 1, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->findingZero(), 1000);
    m_engine->cancelOperation();
    QVERIFY(!m_engine->busy());
    QVERIFY(!m_engine->probe()->findingZero());
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    for (const auto &line : m_fake->commands)
        QVERIFY2(!line.startsWith("G10") && !line.startsWith("G53"), line.constData());
}
// One session at a time: a Find Z 0 requested during a scan is refused and
// must not turn the running scan into one.
void TestProbingIntegration::findZeroRefusedWhileScanning()
{
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_fake->pauseProbe = true;
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->probes, 1, 5000);
    m_engine->findZero();
    QVERIFY(m_engine->busy());
    QVERIFY(!m_engine->probe()->findingZero());
    m_fake->pauseProbe = false;
    m_fake->acknowledgeProbe();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY(m_engine->probe()->hasMap());
    QCOMPARE(m_fake->zeroProbes, 0);
    // Nor may one requested during the snapshot queries.
    startScan();
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 2, 5000);
    QCOMPARE(m_fake->zeroProbes, 0);
    QCOMPARE(m_fake->probes, 14); // Two scans: a zero check and 6 grid points each.
}

// Probe grid without a found zero: refused at once, before any query.
void TestProbingIntegration::scanRefusedWithoutZero()
{
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QVERIFY(!m_engine->probe()->zeroFound());
    m_engine->startProbing();
    QVERIFY(!m_engine->busy());
    QVERIFY2(m_engine->error().contains("Find Z 0"), qPrintable(m_engine->error()));
    QTest::qWait(100);
    QCOMPARE(m_fake->commands, QByteArrayList{ });
    QCOMPARE(m_fake->resetCount, 0);
    // With a zero whose offsets no longer match ($# reports G54 Z 30), the
    // snapshot decides: refused before motion, and the zero is forgotten.
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 31 });
    m_engine->startProbing();
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
    QVERIFY2(m_engine->error().contains("changed"), qPrintable(m_engine->error()));
    QVERIFY(!m_engine->probe()->zeroFound());
    QCOMPARE(m_fake->probes, 0);
    for (const auto &line : m_fake->commands)
        QVERIFY2(!line.startsWith("G0") && !line.startsWith("G21"), line.constData());
}
void TestProbingIntegration::probingRefusedWithAccessoriesOn_data()
{
    QTest::addColumn<QByteArray>("accessories");
    QTest::newRow("spindle") << QByteArray("M3 M9");
    QTest::newRow("coolant") << QByteArray("M5 M8");
}
// A console M3 or M8, or a job that left them on: Find Z 0 and the scan read
// it from their own $G and stop before any motion, without a hold or reset.
void TestProbingIntegration::probingRefusedWithAccessoriesOn()
{
    QFETCH(QByteArray, accessories);
    m_fake->accessories = accessories;
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    const QByteArrayList snapshot{ "$$", "$G", "$#" };
    for (const bool scan : { false, true }) {
        m_fake->commands.clear();
        if (scan)
            m_engine->startProbing();
        else
            m_engine->findZero();
        QTRY_VERIFY_WITH_TIMEOUT(m_engine->error().contains("spindle and coolant"), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
        QTest::qWait(100);
        QCOMPARE(m_fake->commands, snapshot);
        QCOMPARE(m_fake->probes, 0);
        QCOMPARE(m_fake->feedHolds, 0);
        QCOMPARE(m_fake->resetCount, 0);
        QVERIFY(m_engine->probe()->zeroFound()); // Refused, not forgotten.
    }
    // The port is free again: switched off, Find Z 0 runs.
    m_fake->accessories = "M5 M9";
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->zeroProbes, 1);
}
void TestProbingIntegration::zeroForgotten_data()
{
    QTest::addColumn<QString>("event");
    QTest::addColumn<bool>("kept");
    // Alarms that keep GRBL's position keep the zero: a failed probe, a soft
    // limit (held before the alarm).
    QTest::newRow("probe-alarm") << "ALARM:5" << true;
    QTest::newRow("soft-limit") << "ALARM:2" << true;
    QTest::newRow("hard-limit") << "ALARM:1" << false;
    QTest::newRow("reset-in-motion") << "ALARM:3" << false;
    QTest::newRow("reboot") << "reboot" << false;
    QTest::newRow("unlock") << "$X" << true;
    QTest::newRow("homing") << "$H" << false; // Redefines the machine position.
    QTest::newRow("steps-per-mm") << "$102=800" << false; // Rescales it.
    QTest::newRow("other-setting") << "$110=500" << true;
    QTest::newRow("sleep") << "[MSG:Sleeping]" << false; // Steppers off.
    QTest::newRow("restore-defaults") << "[MSG:Restoring defaults]" << false;
    // G92 at the current Z: the next scan's snapshot shows whether the zero
    // moved; at the zero itself it did not.
    QTest::newRow("reset-to-zero") << "resetToZero" << true;
    QTest::newRow("disconnect") << "disconnect" << false;
}
void TestProbingIntegration::zeroForgotten()
{
    QFETCH(QString, event);
    QFETCH(bool, kept);
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    QSignalSpy changed(m_engine->probe(), &GrblProbeController::zeroFoundChanged);
    if (event.startsWith("ALARM:")) {
        m_fake->reply(event.toLatin1() + "\r\n");
        QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), event.mid(6).toInt(), 2000);
    } else if (event == "reboot") {
        m_fake->reply("\r\nGrbl 1.1h ['$' for help]\r\n");
    } else if (event.startsWith('[')) {
        m_fake->reply(event.toLatin1() + "\r\n");
    } else if (event.startsWith('$')) {
        m_serial->sendCommand(event.toLatin1());
        QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains(event.toLatin1()), 2000);
    } else if (event == "resetToZero") {
        m_engine->resetToZero();
    } else {
        m_serial->disconnectPort();
    }
    if (kept) {
        QTest::qWait(200);
        QVERIFY(m_engine->probe()->zeroFound());
        QCOMPARE(changed.size(), 0);
    } else {
        QTRY_VERIFY_WITH_TIMEOUT(!m_engine->probe()->zeroFound(), 2000);
    }
}

// A failed zero check ends the scan cleanly: GRBL already stopped after the
// probe, so it goes back to clearance and its modes, with no feed hold or
// reset (which would clear G92 X/Y and the tool length offset). The zero is
// kept; once the spot reads 0 the scan runs.
void TestProbingIntegration::zeroCheckFailureRetracts()
{
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    // Find Z 0 at work (0, 0): the simulated surface reads Z 0.123 there.
    m_engine->probe()->setZeroReference({ 54, 30, QPointF(10, -20) });
    m_engine->startProbing();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->probes == 1 && !m_engine->busy(), 5000);
    QVERIFY2(m_engine->error().contains("Z zero check failed"), qPrintable(m_engine->error()));
    QCOMPARE(complete.size(), 0);
    QVERIFY(!m_engine->probe()->hasMap());
    QVERIFY(m_engine->probe()->zeroFound());
    QTest::qWait(200);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    QVERIFY(TestSupport::near(m_fake->position[2], 5)); // Back at clearance.
    const auto probe = m_fake->commands.indexOf("G38.2 Z-2.000000 F100.000000");
    QVERIFY(probe > 0);
    QCOMPARE(m_fake->commands.value(probe + 1), QByteArray("G0 Z5.000000"));
    QCOMPARE(m_fake->commands.value(probe + 2), QByteArray("G4 P0"));
    QCOMPARE(m_fake->commands.value(probe + 3), QByteArray("G21 G90 G94 G17 G0 F120.000000"));
    // The port is free again.
    const bool released = m_serial->acquire(this);
    QVERIFY(released);
    m_serial->release(this);
    // A spot that reads Z 0: the scan completes.
    startScan();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY(m_engine->probe()->hasMap());
    QCOMPARE(m_fake->probes, 1 + 7);
}

QByteArray TestProbingIntegration::jogOnce(GrblJogController::JogDirection direction)
{
    m_fake->commands.clear();
    if (!m_engine->jog()->jog(GrblJogController::JogDirections(direction)))
        return { };
    // GRBL answered ok and was released at once: Idle again for the next one.
    if (!QTest::qWaitFor([&] { return !m_fake->commands.isEmpty(); }, 2000))
        return { };
    if (!QTest::qWaitFor([&] { return m_serial->status() == GrblSerial::Status::Idle; }, 2000))
        return { };
    m_engine->jog()->cancel();
    QTest::qWait(20);
    const auto pos = m_engine->grblStatus()->mPos();
    report("<Idle|MPos:" + TestSupport::number(pos.x()) + "," + TestSupport::number(pos.y()) + ","
           + TestSupport::number(pos.z()) + "|FS:0,0>\r\n");
    return m_fake->commands.first();
}
void TestProbingIntegration::configureJog(bool softLimits)
{
    for (const QByteArray line :
         { QByteArray("$130=200.000"), QByteArray("$131=200.000"), QByteArray("$132=50.000"),
           QByteArray("$22=1"), QByteArray(softLimits ? "$20=1" : "$20=0") }) {
        // As GRBL's $$ reply: the jog limits and the position tracker read it.
        emit m_serial->replyReceived(GrblResponse(line + "\r\n"));
    }
}
void TestProbingIntegration::jogKeepsHomingThroughProbeAlarm_data()
{
    QTest::addColumn<QByteArray>("alarm");
    QTest::addColumn<double>("travelAfter");
    // A failed probe (and a soft limit) stops under control: still homed,
    // the jog stays 1 mm inside the envelope. Lost-position alarms, and the
    // power-up lock (Alarm with no ALARM: line), need $H again: with soft
    // limits off, a full-travel jog as before homing.
    QTest::newRow("probe-no-contact") << QByteArray("ALARM:5") << 32.0;
    QTest::newRow("probe-touching") << QByteArray("ALARM:4") << 32.0;
    QTest::newRow("soft-limit") << QByteArray("ALARM:2") << 32.0;
    QTest::newRow("hard-limit") << QByteArray("ALARM:1") << 50.0;
    QTest::newRow("abort-in-motion") << QByteArray("ALARM:3") << 50.0;
    QTest::newRow("homing-fail") << QByteArray("ALARM:9") << 50.0;
    QTest::newRow("power-up-lock") << QByteArray() << 50.0;
}
// Find Z 0 that touches nothing raises ALARM:5. GRBL keeps the position, so
// after $X the jog buttons must keep working without homing again.
void TestProbingIntegration::jogKeepsHomingThroughProbeAlarm()
{
    QFETCH(QByteArray, alarm);
    QFETCH(double, travelAfter);
    using D = GrblJogController::JogDirection;
    configureJog(false);
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$H"), 2000);
    QTest::qWait(50); // Its ok.
    report("<Idle|MPos:-90.670,-78.918,-17.000|FS:0,0>\r\n");
    auto line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -32), line.constData());

    if (!alarm.isEmpty()) {
        // As GRBL 1.1: a failed homing resets it and ALARM:3 comes from a
        // reset, so the startup banner follows. A hard or soft limit waits
        // for the host's reset instead (protocol.c); a probe failure neither.
        const bool selfReset = alarm == "ALARM:3" || alarm == "ALARM:9";
        const bool critical = alarm == "ALARM:1" || alarm == "ALARM:2";
        m_fake->reply(alarm + "\r\n"
                      + (selfReset ? "\r\nGrbl 1.1h ['$' for help]\r\n[MSG:'$H'|'$X' to unlock]\r\n"
                             : critical ? "[MSG:Reset to continue]\r\n"
                                        : ""));
        QTRY_VERIFY_WITH_TIMEOUT(m_serial->alarmCode() != 0, 2000);
        QTest::qWait(50);
    }
    report("<Alarm|MPos:-90.670,-78.918,-17.000|FS:0,0>\r\n");
    // As in the field: the popup's reset (GRBL stays locked), then $X.
    m_serial->clearAlarm();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, alarm.isEmpty() ? 0 : 1, 2000);
    m_engine->resetAlarm();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$X"), 2000);
    QTest::qWait(100); // The banner's $G refresh goes out before the jog.
    report("<Idle|MPos:-90.670,-78.918,-17.000|FS:0,0>\r\n");
    line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -travelAfter), line.constData());
}
// $20=1: GRBL refuses (error:15) any jog target outside [-travel, 0], homed
// or not, so the buttons stay inside it even before $H.
void TestProbingIntegration::jogStaysInsideSoftLimitsUnhomed()
{
    using D = GrblJogController::JogDirection;
    configureJog(true);
    report("<Idle|MPos:-90.670,-78.918,-16.999|FS:0,0>\r\n");
    auto line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -32.001), line.constData());
    line = jogOnce(D::Front);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Y'), -120.082), line.constData());
    line = jogOnce(D::Up);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), 15.999), line.constData());
    // Soft limits off and not homed: the full travel, as before.
    configureJog(false);
    line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -50), line.constData());
}
void TestProbingIntegration::jogForgetsHomingAfterReboot_data()
{
    QTest::addColumn<bool>("rebootInAlarm");
    // GRBL reboots (power, board reset) while already locked by ALARM:5: no
    // state change, but a banner no reset of ours asked for.
    QTest::newRow("reboot-while-in-alarm") << true;
    // ALARM:5 unlocked before any Alarm report was polled, then a power-up
    // lock with no banner seen: the ALARM:5 must not excuse that lock.
    QTest::newRow("unlocked-before-poll") << false;
}
// A soft limit (ALARM:2) waits for the host's reset; a banner meanwhile is a
// power-cycle, not GRBL's own reset, and loses the position.
void TestProbingIntegration::jogForgetsHomingAfterRebootInLimitAlarm()
{
    using D = GrblJogController::JogDirection;
    configureJog(false);
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$H"), 2000);
    QTest::qWait(50);
    report("<Idle|MPos:0,0,-17.000|FS:0,0>\r\n");
    m_fake->reply("ALARM:2\r\n[MSG:Reset to continue]\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), 2, 2000);
    report("<Alarm|MPos:0,0,-17.000|FS:0,0>\r\n");
    m_fake->reply("\r\nGrbl 1.1h ['$' for help]\r\n[MSG:'$H'|'$X' to unlock]\r\n");
    QTest::qWait(100);
    report("<Alarm|MPos:0,0,0|FS:0,0>\r\n");
    m_serial->clearAlarm();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    m_engine->resetAlarm();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$X"), 2000);
    QTest::qWait(100);
    report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
    const auto line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -50), line.constData());
}
void TestProbingIntegration::jogForgetsHomingAfterReboot()
{
    QFETCH(bool, rebootInAlarm);
    using D = GrblJogController::JogDirection;
    configureJog(false);
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$H"), 2000);
    QTest::qWait(50);
    report("<Idle|MPos:0,0,-17.000|FS:0,0>\r\n");
    auto line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -32), line.constData());

    m_fake->reply("ALARM:5\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_serial->alarmCode(), 5, 2000);
    if (rebootInAlarm) {
        report("<Alarm|MPos:0,0,-17.000|FS:0,0>\r\n");
        m_fake->reply("\r\nGrbl 1.1h ['$' for help]\r\n[MSG:'$H'|'$X' to unlock]\r\n");
        QTest::qWait(100);
        report("<Alarm|MPos:0,0,0|FS:0,0>\r\n");
    }
    m_serial->clearAlarm(); // Our own reset: its banner is not a reboot.
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    m_engine->resetAlarm();
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$X"), 2000);
    QTest::qWait(100);
    if (!rebootInAlarm) {
        report("<Alarm|MPos:0,0,0|FS:0,0>\r\n"); // Power-up lock.
        report("<Idle|MPos:0,0,0|FS:0,0>\r\n"); // $X'd.
    }
    report("<Idle|MPos:0,0,0|FS:0,0>\r\n");
    // Not homed: the full travel ($20=0), not 49 mm inside an envelope
    // measured from a power-up MPos 0.
    line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -50), line.constData());
}
// Every state against every event: the whole table, so a change to one
// transition is a deliberate change to this test.
void TestProbingIntegration::machineReferenceTransitions_data()
{
    using S = MachineReference;
    using E = MachineReferenceEvent;
    QTest::addColumn<int>("from");
    QTest::addColumn<int>("event");
    QTest::addColumn<int>("to");
    const S states[] = { S::NotHomed, S::Homed, S::AlarmAnnounced, S::HomedInAlarm };
    const char *stateNames[] = { "not-homed", "homed", "announced", "in-alarm" };
    const std::pair<E, const char *> events[] = {
        { E::HomingDone,           "homing-done"    },
        { E::Unlocked,             "unlocked"       },
        { E::AlarmKeepsPosition,   "alarm-keeps"    },
        { E::AlarmLosesPosition,   "alarm-loses"    },
        { E::AlarmEntered,         "alarm-entered"  },
        { E::NotInAlarm,           "not-in-alarm"   },
        { E::Rebooted,             "rebooted"       },
        { E::HomingSettingChanged, "homing-setting" },
    };
    // Rows: the states above; columns: the events above.
    // clang-format off
    const S table[4][8] = {
        //  done      unlocked    keeps               loses        entered          not-in-alarm rebooted     setting
        { S::Homed, S::NotHomed, S::NotHomed,       S::NotHomed, S::NotHomed,     S::NotHomed, S::NotHomed, S::NotHomed },
        { S::Homed, S::Homed,    S::AlarmAnnounced, S::NotHomed, S::NotHomed,     S::Homed,    S::NotHomed, S::NotHomed },
        { S::Homed, S::Homed,    S::AlarmAnnounced, S::NotHomed, S::HomedInAlarm, S::Homed,    S::NotHomed, S::NotHomed },
        { S::Homed, S::Homed,    S::HomedInAlarm,   S::NotHomed, S::HomedInAlarm, S::Homed,    S::NotHomed, S::NotHomed },
    };
    // clang-format on
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 8; ++j) {
            QTest::addRow("%s/%s", stateNames[i], events[j].second)
                << int(states[i]) << int(events[j].first) << int(table[i][j]);
        }
    }
}
void TestProbingIntegration::machineReferenceTransitions()
{
    QFETCH(int, from);
    QFETCH(int, event);
    QFETCH(int, to);
    QCOMPARE(int(nextMachineReference(MachineReference(from), MachineReferenceEvent(event))), to);
    // Position-keeping codes: soft limit (held first) and probe failures.
    for (int code = 0; code < 12; ++code)
        QCOMPARE(alarmKeepsPosition(code), code == 2 || code == 4 || code == 5);
}
void TestProbingIntegration::jogKeepsHomingThroughOwnReset_data()
{
    QTest::addColumn<QByteArray>("before");
    QTest::addColumn<double>("travelAfter");
    // GRBL announces these resets of its own, which keep the position.
    QTest::newRow("check-mode-off") << QByteArray("[MSG:Disabled]\r\n") << 32.0;
    QTest::newRow("restore-defaults") << QByteArray("[MSG:Restoring defaults]\r\n") << 32.0;
    // A banner with nothing before it is a reboot: MPos starts at 0.
    QTest::newRow("unannounced") << QByteArray() << 50.0;
}
// A startup banner after GRBL's own announced reset is not a reboot.
void TestProbingIntegration::jogKeepsHomingThroughOwnReset()
{
    QFETCH(QByteArray, before);
    QFETCH(double, travelAfter);
    using D = GrblJogController::JogDirection;
    configureJog(false);
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$H"), 2000);
    QTest::qWait(50);
    m_fake->reply(before + "\r\nGrbl 1.1h ['$' for help]\r\n");
    QTest::qWait(100); // The banner's $G refresh goes out before the jog.
    report("<Idle|MPos:0,0,-17.000|FS:0,0>\r\n");
    const auto line = jogOnce(D::Down);
    QVERIFY2(TestSupport::near(TestSupport::word(line, 'Z'), -travelAfter), line.constData());
}

// As the application runs: the transport and the controller in their own
// thread, the engine, its models and the probe controller here. Requests
// cross as queued invocations and the state comes back as signals: a scan,
// a compensated job and status polling work across it, and a shutdown
// closes the port from that thread.
void TestProbingIntegration::runsInHardwareThread()
{
    QThread hardware;
    auto *controller = backend();
    auto *serial = m_serial;
    // As main.cpp: the GUI side reads the transport's state while both share
    // a thread.
    auto *port = GrblConnection::instance();
    port->attach(controller);
    controller->moveToThread(&hardware);
    hardware.start();
    bool joined = false;
    const auto join = [&] {
        if (std::exchange(joined, true))
            return;
        auto *main = QThread::currentThread();
        QMetaObject::invokeMethod(
                controller,
                [controller, main] { controller->moveToThread(main); },
                Qt::BlockingQueuedConnection);
        hardware.quit();
        hardware.wait();
    };
    const auto cleanup = qScopeGuard(join);
    QVERIFY(controller->thread() == &hardware);
    QVERIFY(m_engine->thread() == QThread::currentThread());

    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->zeroFound(), 2000);
    m_engine->startProbing();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->busy(), 2000);
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY(!m_engine->busy());
    QVERIFY(m_engine->probe()->hasMap());
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->enabled(), 2000);
    QCOMPARE(m_fake->probes, 7);

    const auto filePath = m_directory.filePath("threaded.nc");
    QFile file(filePath);
    QVERIFY(file.open(QFile::WriteOnly));
    file.write("G21G90\nG1X2Y1Z-.1F120\nM5\n");
    file.close();
    m_engine->setFilePath(QUrl::fromLocalFile(filePath).toString());
    m_engine->start();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 2, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_engine->jobProgress(), 1.0);
    QVERIFY(TestSupport::near(m_fake->position[0], 2));
    QVERIFY(TestSupport::near(m_fake->position[2], 0.3 + TestSupport::plane(0, 0), 1e-6));

    // Polling runs in the controller's thread; the model fills here.
    m_engine->subscribeStatusUpdate();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->grblStatus()->isValid(), 2000);
    m_engine->unsubscribeStatusUpdate();

    // An alarm and an error handled in the controller's thread reach the
    // port's QML view; the code mappers (QML singletons) stay in this thread.
    m_fake->reply("ALARM:1\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(port->alarmCode(), 1, 2000);
    QCOMPARE(port->status(), GrblConnection::Status::Alarm);
    m_fake->reply("error:9\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(port->errorCode(), 9, 2000);
    QVERIFY(GrblAlarmCodeMapper::instance()->thread() == QThread::currentThread());
    QVERIFY(GrblErrorCodeMapper::instance()->thread() == QThread::currentThread());

    // Waits for the controller, which closes the port in its own thread.
    m_engine->shutdown();
    join();
    QVERIFY(!serial->isConnected());
    QTRY_VERIFY_WITH_TIMEOUT(!port->isConnected(), 2000);
    QVERIFY(controller->thread() == QThread::currentThread());
}

// Connect, Cancel, Connect clicked before the transport's thread has opened
// the port: the first attempt's open and close must not be taken for the
// second's (the connection state machine would fail or stall), only the
// outcome of the last request is announced.
void TestProbingIntegration::cancelledConnectNotAnnounced()
{
    m_serial->disconnectPort();
    auto *port = GrblConnection::instance();
    port->attach(backend());
    QVERIFY(!port->isConnected());
    // The engine's controller follows the transport: both move, as in
    // main.cpp, or the controller would read the port from this thread.
    QThread hardware;
    auto *serial = m_serial;
    auto *controller = backend();
    controller->moveToThread(&hardware);
    hardware.start();
    const auto join = qScopeGuard([&] {
        auto *main = QThread::currentThread();
        QMetaObject::invokeMethod(
                serial,
                [controller, main] { controller->moveToThread(main); },
                Qt::BlockingQueuedConnection);
        hardware.quit();
        hardware.wait();
    });
    // Hold the transport's thread busy, as a slow open would, while the
    // requests queue up.
    QSemaphore gate;
    QMetaObject::invokeMethod(serial, [&gate] { gate.acquire(); });
    QSignalSpy changed(port, &GrblConnection::isConnectedChanged);
    port->connectPortName(m_fake->portName);
    port->disconnectPort();
    QVERIFY(!port->isConnected()); // Cancelled: the UI is disconnected.
    port->connectPortName(m_fake->portName);
    gate.release();
    QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 1, 2000);
    QTest::qWait(100);
    QCOMPARE(changed.size(), 1);
    QVERIFY(port->isConnected());

    // A port lost meanwhile is still announced at once.
    QMetaObject::invokeMethod(serial, [serial] { serial->disconnectPort(); });
    QTRY_COMPARE_WITH_TIMEOUT(changed.size(), 2, 2000);
    QVERIFY(!port->isConnected());
}

void TestProbingIntegration::prepareTravel(double x, double y, double z, bool home,
                                           bool inches)
{
    configureJog(false); // $130-$132: 200, 200, 50; the top is Z -1.
    m_fake->inches = inches;
    for (const QByteArray line : { QByteArray("$110=3000.000"), QByteArray("$111=2000.000"),
                                   QByteArray("$112=500.000"), QByteArray("$23=0"),
                                   QByteArray(inches ? "$13=1" : "$13=0") }) {
        emit m_serial->replyReceived(GrblResponse(line + "\r\n"));
    }
    if (home) {
        m_serial->sendCommand(QByteArray("$H"));
        QTRY_VERIFY_WITH_TIMEOUT(m_engine->homed(), 2000);
    }
    m_fake->position = { x - 10, y + 20, z - 30 }; // The WCO is (10, -20, 30).
    m_serial->sendCommand(QByteArray("?"), CommandPriority::Realtime);
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->grblStatus()->mPosKnown()
                                     && TestSupport::near(m_engine->grblStatus()->mPos().z(),
                                                          inches ? z / 25.4 : z, 1e-6),
                             2000);
    QTest::qWait(100); // The $G refresh after $H is acknowledged.
    QCOMPARE(m_engine->positions()->add(-10, -20, -30), 0);
    m_fake->commands.clear();
}
// Up to the top (Z -1: 1 mm below the Z home switch) at $112, then XY at
// min($110, $111), both as G53 jogs; the operation ends Idle at the top.
void TestProbingIntegration::travelRaisesThenMoves()
{
    prepareTravel();
    QList<GrblActivity::Activity> seen;
    connect(m_engine.get(), &GrblEngine::busyChanged, this,
            [&] { seen.append(m_engine->activity()); });
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(m_engine->activity(), GrblActivity::None);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->jogLines, (QByteArrayList{ "$J=G21G53Z-1.000000F500.000000",
                                                "$J=G21G53X-10.000000Y-20.000000F2000.000000" }));
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::GoToPosition,
                                                    GrblActivity::None }));
    QVERIFY(TestSupport::near(m_fake->position[0] + 10, -10, 1e-9));
    QVERIFY(TestSupport::near(m_fake->position[1] - 20, -20, 1e-9));
    QVERIFY(TestSupport::near(m_fake->position[2] + 30, -1, 1e-9));
    QCOMPARE(m_fake->jogCancels, 0);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    const bool released = m_serial->acquire(this);
    QVERIFY(released);
    m_serial->release(this);
}
void TestProbingIntegration::findZeroRetractCeiling_data()
{
    QTest::addColumn<bool>("home");
    QTest::addColumn<QByteArray>("retract");
    // Contact at MZ -8, no plate, clearance 10: MZ 2, past the Z-top switch
    // (MZ 0 after the pull-off). Homed: the envelope top (Z -1) instead.
    QTest::newRow("homed") << true << QByteArray("G90 G53 G0 Z-1.000000");
    // Not homed: machine Z says nothing about the switch; not capped.
    QTest::newRow("not-homed") << false << QByteArray("G90 G53 G0 Z2.000000");
}
// GrblEngine::findZero() hands the session the jog envelope's top as the
// retract ceiling only when homed with the limits known.
void TestProbingIntegration::findZeroRetractCeiling()
{
    QFETCH(bool, home);
    QFETCH(QByteArray, retract);
    prepareTravel(-10, -20, -5, home);
    m_fake->surfaceMz = -8;
    m_engine->probe()->setPlateThickness(0);
    m_engine->probe()->setSafeZ(10);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QVERIFY2(m_fake->commands.contains(retract), m_fake->commands.join(" | ").constData());
    QCOMPARE(m_fake->resetCount, 0);
}
// No "already high enough" shortcut: at the top the raise is still sent; it
// plans no motion, and the first Idle report at the top completes it.
void TestProbingIntegration::travelRaisesWhenAlreadyAtTop()
{
    prepareTravel(-50, -60, -1);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->jogLines.size(), 2);
    QVERIFY(m_fake->jogLines[0].startsWith("$J=G21G53Z-1.000000"));
}
// Save reads the reported MPos: refused unless homed, idle and not busy.
void TestProbingIntegration::savePositionChecks()
{
    prepareTravel(-50, -60, -20, false);
    QCOMPARE(m_engine->positions()->rowCount(), 1);
    QCOMPARE(m_engine->savePosition(), -1);
    QVERIFY2(m_engine->error().contains("Home"), qPrintable(m_engine->error()));
    QCOMPARE(m_engine->positions()->rowCount(), 1);
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->homed(), 2000);
    QCOMPARE(m_engine->savePosition(), 1);
    const auto entry = m_engine->positions()->at(1);
    QVERIFY(entry);
    QVERIFY(TestSupport::near(entry->machine[0], -50, 1e-9));
    QVERIFY(TestSupport::near(entry->machine[1], -60, 1e-9));
    QVERIFY(TestSupport::near(entry->machine[2], -20, 1e-9));
    // Moving: the reported MPos is already behind.
    report("<Jog|MPos:-40.000,-60.000,-20.000|FS:500,0>\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(),
                              GrblStatus::GrblState::Jog, 2000);
    QCOMPARE(m_engine->savePosition(), -1);
    QVERIFY2(m_engine->error().contains("idle"), qPrintable(m_engine->error()));
    QCOMPARE(m_engine->positions()->rowCount(), 2);
}
// Entries are mm; a report in inches ($13=1) is converted when saved.
void TestProbingIntegration::savePositionConvertsInches()
{
    prepareTravel(-50.8, -63.5, -25.4, true, true); // -2, -2.5, -1 in.
    QCOMPARE(m_engine->savePosition(), 1);
    const auto entry = m_engine->positions()->at(1);
    QVERIFY(entry);
    QVERIFY(TestSupport::near(entry->machine[0], -50.8, 1e-9));
    QVERIFY(TestSupport::near(entry->machine[1], -63.5, 1e-9));
    QVERIFY(TestSupport::near(entry->machine[2], -25.4, 1e-9));
}
// An Idle report from before GRBL acknowledged the jog shows the old
// position: the step is not over, and no error either. GRBL sets Jog before
// it writes the ok (jog.c), so only reports before the ok can be stale.
void TestProbingIntegration::travelIgnoresStaleIdle()
{
    prepareTravel();
    m_fake->staleReports = 2;
    m_fake->holdJogOk = true;
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogLines.size(), 1, 5000);
    for (int i = 0; i < 2; ++i)
        m_serial->sendCommand(QByteArray("?"), CommandPriority::Realtime);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->staleServed, 2, 5000);
    QTest::qWait(100);
    QCOMPARE(m_engine->activity(), GrblActivity::GoToPosition);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    m_fake->staleReports = 0;
    m_fake->holdJogOk = false;
    m_fake->reply("ok\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->jogLines.size(), 2);
    QCOMPARE(m_fake->staleServed, 2);
}
// A hold (or a jog cancel from elsewhere) ends the jog before the first poll
// after its ok: the first report already says Idle short of the target. GRBL
// is idle; the travel ends at once with the error, nothing to cancel.
void TestProbingIntegration::travelStoppedBeforeFirstPoll()
{
    prepareTravel();
    m_fake->holdJogOk = true;
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogLines.size(), 1, 5000);
    m_fake->jogging = false;
    m_fake->position[2] += 5; // Part of the way up, then stopped.
    m_fake->holdJogOk = false;
    m_fake->reply("ok\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 2000);
    QVERIFY2(m_engine->error().contains("stopped before reaching"), qPrintable(m_engine->error()));
    QTest::qWait(300);
    QCOMPARE(m_fake->jogLines.size(), 1);
    QCOMPARE(m_fake->jogCancels, 0);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
}
// $13=1: GRBL reports in inches; the plan and the step targets stay mm, and
// the reports are converted before they are compared.
void TestProbingIntegration::travelInInchReports()
{
    prepareTravel(-50, -60, -20, true, true);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->jogLines, (QByteArrayList{ "$J=G21G53Z-1.000000F500.000000",
                                                "$J=G21G53X-10.000000Y-20.000000F2000.000000" }));
    QVERIFY(TestSupport::near(m_fake->position[0] + 10, -10, 1e-9));
    QVERIFY(TestSupport::near(m_fake->position[1] - 20, -20, 1e-9));
    QVERIFY(TestSupport::near(m_fake->position[2] + 30, -1, 1e-9));
}
// Idle away from the target after the jog was seen running: something
// stopped it (a hold, a jog cancel from elsewhere). Fail, and send no more.
void TestProbingIntegration::travelStoppedShortFails()
{
    prepareTravel();
    m_fake->completeJogs = 0;
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->jogReports > 0, 5000);
    m_fake->position[2] -= 5; // Half way up, then stopped.
    m_fake->jogging = false;
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 5000);
    QVERIFY(m_engine->error().contains("stopped before reaching"));
    QTest::qWait(300);
    QCOMPARE(m_fake->jogLines.size(), 1);
    QCOMPARE(m_fake->jogCancels, 0);
    QCOMPARE(m_fake->resetCount, 0);
}
void TestProbingIntegration::travelCancelDuringMove_data()
{
    QTest::addColumn<bool>("stop");
    QTest::newRow("cancel") << false;
    QTest::newRow("stop") << true;
}
// A jog cancel (0x85, once, after GRBL reported Jog) flushes the jog and
// leaves GRBL Idle where it stopped: no hold, no reset, no further step.
void TestProbingIntegration::travelCancelDuringMove()
{
    QFETCH(bool, stop);
    prepareTravel();
    m_fake->completeJogs = 1;
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogLines.size(), 2, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->jogReports >= 2, 5000);
    const auto sent = m_fake->commands.size();
    if (stop)
        m_engine->stop();
    else
        m_engine->cancelOperation();
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    QTest::qWait(500);
    QCOMPARE(m_fake->jogCancels, 1);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    QCOMPARE(m_fake->jogLines.size(), 2);
    // Only the $G refresh may follow.
    for (const auto &line : m_fake->commands.mid(sent))
        QCOMPARE(line, QByteArray("$G"));
    QVERIFY(!m_engine->error().isEmpty());
    const bool released = m_serial->acquire(this);
    QVERIFY(released);
    m_serial->release(this);
}
void TestProbingIntegration::travelCancelBeforeOk_data()
{
    travelCancelDuringMove_data();
}
// Cancelled while GRBL has the raise but has not acknowledged it: the jog will
// run once parsed, so the single 0x85 goes out on its ok (the sequencer's
// CancelBeforeAck), not before; still no hold and no reset.
void TestProbingIntegration::travelCancelBeforeOk()
{
    QFETCH(bool, stop);
    prepareTravel();
    m_fake->completeJogs = 0;
    m_fake->holdJogOk = true;
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogLines.size(), 1, 5000);
    if (stop)
        m_engine->stop();
    else
        m_engine->cancelOperation();
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 2000);
    QTest::qWait(100);
    QCOMPARE(m_fake->jogCancels, 0);
    m_fake->reply("ok\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogCancels, 1, 2000);
    QTest::qWait(500);
    QCOMPARE(m_fake->jogCancels, 1);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    QCOMPARE(m_fake->jogLines.size(), 1);
}
// An alarm ends the travel through the alarm path: no cancel, no reset, and
// a hard limit loses the homed reference.
void TestProbingIntegration::travelAlarmEnds()
{
    prepareTravel();
    m_fake->completeJogs = 1;
    QVERIFY2(m_engine->goToPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->jogLines.size(), 2, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->jogReports >= 2, 5000);
    m_fake->jogging = false;
    m_fake->reply("ALARM:1\r\n[MSG:Reset to continue]\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 2000);
    QVERIFY(!m_engine->error().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->homed(), 2000);
    QTest::qWait(300);
    QCOMPARE(m_fake->jogLines.size(), 2);
    QCOMPARE(m_fake->jogCancels, 0);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    m_serial->clearAlarm();
}
// Not homed: refused with the planner's message, before anything is sent.
void TestProbingIntegration::travelRefusedNotHomed()
{
    prepareTravel(-50, -60, -20, false);
    QVERIFY(!m_engine->homed());
    QVERIFY(!m_engine->goToPosition(0));
    QVERIFY2(m_engine->error().contains("Home"), qPrintable(m_engine->error()));
    QVERIFY(!m_engine->busy());
    QTest::qWait(300);
    QCOMPARE(m_fake->commands, QByteArrayList{ });
    QVERIFY(m_fake->jogLines.isEmpty());
}
// The panel's Go asks the planner itself: the top is Z -1 (the margin), so
// an entry between it and Z 0 is refused, as goToPosition() would; the
// revision changes with the planner's inputs.
void TestProbingIntegration::travelErrorFollowsPlanner()
{
    prepareTravel();
    QVERIFY2(m_engine->travelError(0).isEmpty(), qPrintable(m_engine->travelError(0)));
    QCOMPARE(m_engine->positions()->add(-10, -20, -0.5), 1);
    QVERIFY2(m_engine->travelError(1).contains("above the safe Z"),
             qPrintable(m_engine->travelError(1)));
    QVERIFY(!m_engine->goToPosition(1));
    QCOMPARE(m_engine->error(), m_engine->travelError(1));
    QVERIFY(!m_engine->travelError(7).isEmpty());
    QSignalSpy changed(m_engine.get(), &GrblEngine::travelInputsChanged);
    const int revision = m_engine->travelRevision();
    const double plate = m_engine->probe()->plateThickness();
    m_engine->probe()->setPlateThickness(plate + 1);
    QVERIFY(changed.size() > 0);
    QVERIFY(m_engine->travelRevision() != revision);
    m_engine->probe()->setPlateThickness(plate);
    // Find Z 0 there would refuse a clearance not above the plate.
    const double clearance = m_engine->probe()->safeZ();
    m_engine->probe()->setSafeZ(plate);
    QVERIFY2(m_engine->travelError(0).contains("Clearance must be above"),
             qPrintable(m_engine->travelError(0)));
    m_engine->probe()->setSafeZ(clearance);
    QVERIFY2(m_engine->travelError(0).isEmpty(), qPrintable(m_engine->travelError(0)));
    changed.clear();
    emit m_serial->replyReceived(GrblResponse(QByteArray("$23=4\r\n")));
    QTRY_VERIFY(changed.size() > 0);
    QVERIFY2(m_engine->travelError(0).contains("home upward"), qPrintable(m_engine->travelError(0)));
}
// Operation 2 at the saved position (-10, -20, -30), the machine at the top
// above it: down to the approach height (-30 + 10 - 1) at the jog feed,
// then the probe no further than 1 mm below the saved Z.
void TestProbingIntegration::approachProbesFromApproachHeight()
{
    prepareTravel(-10, -20, -1);
    m_fake->surfaceMz = -30.2;
    QList<GrblActivity::Activity> seen;
    connect(m_engine.get(), &GrblEngine::busyChanged, this,
            [&] { seen.append(m_engine->activity()); });
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    QVERIFY2(m_engine->findZeroAtPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    // The descent is a G38.3 toward machine Z -21: work Z -21 - 30.
    const QByteArrayList expected{ "$$", "$G", "$#", "G21 G90 G94 M5",
                                   "G90 G38.3 Z-51.000000 F"
                                           + Numeric::format(m_engine->jog()->feedRate()),
                                   "G91 G38.2 Z-10.000000 F100.000000",
                                   // Contact at MZ -30.2, no plate, clearance 5 -> MZ -25.2.
                                   "G90 G53 G0 Z-25.200000", "G4 P0",
                                   // Contact at MZ -30.2, TLO 0, no plate.
                                   "G10 L2 P0 Z-30.200000", "G21 G90 G94 G17 G0 F120.000000" };
    QCOMPARE(m_fake->commands.mid(0, expected.size()), expected);
    QVERIFY(TestSupport::near(m_fake->position[2] + 30, -25.2)); // At clearance (work Z 5).
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::FindZero, GrblActivity::None }));
    QVERIFY(m_engine->probe()->zeroFound());
    QVERIFY(TestSupport::near(m_engine->probe()->zeroReference().machineZ, -30.2));
    QCOMPARE(m_fake->resetCount, 0);
}
// Something rose above the saved position since it was saved: the descent
// stops on contact, and Find Z 0 ends with the reason back at the top, with
// no probe, no zero, no hold and no reset (GRBL is idle after a probe).
void TestProbingIntegration::approachContactRetracts()
{
    prepareTravel(-10, -20, -1);
    m_fake->surfaceMz = -15; // Above the approach height (-21).
    QList<GrblActivity::Activity> seen;
    connect(m_engine.get(), &GrblEngine::busyChanged, this,
            [&] { seen.append(m_engine->activity()); });
    QVERIFY2(m_engine->findZeroAtPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 5000);
    QVERIFY2(m_engine->error().contains("in the way"), qPrintable(m_engine->error()));
    const QByteArrayList expected{ "$$", "$G", "$#", "G21 G90 G94 M5",
                                   "G90 G38.3 Z-51.000000 F"
                                           + Numeric::format(m_engine->jog()->feedRate()),
                                   "G90 G53 G0 Z-1.000000", "G4 P0",
                                   "G21 G90 G94 G17 G0 F120.000000" };
    QCOMPARE(m_fake->commands.mid(0, expected.size()), expected);
    QVERIFY(TestSupport::near(m_fake->position[2] + 30, -1)); // Back at the top.
    QCOMPARE(seen, (QList<GrblActivity::Activity>{ GrblActivity::FindZero, GrblActivity::None }));
    QVERIFY(!m_engine->probe()->zeroFound());
    QCOMPARE(m_fake->zeroProbes, 0);
    QTest::qWait(300);
    QCOMPARE(m_fake->resetCount, 0);
    QCOMPARE(m_fake->feedHolds, 0);
    for (const auto &line : m_fake->commands)
        QVERIFY2(!line.startsWith("G10"), line.constData());
}
// Moved away from the entry (or not at the top) between the two operations:
// refused with nothing sent, rather than probing somewhere else.
void TestProbingIntegration::approachRefusedAwayFromEntry()
{
    prepareTravel(-10, -20, -1);
    const auto moveTo = [this](double x, double y, double z) {
        m_fake->position = { x - 10, y + 20, z - 30 };
        m_serial->sendCommand(QByteArray("?"), CommandPriority::Realtime);
        QTRY_VERIFY_WITH_TIMEOUT(TestSupport::near(m_engine->grblStatus()->mPos().x(), x, 1e-6)
                                         && TestSupport::near(m_engine->grblStatus()->mPos().z(),
                                                              z, 1e-6),
                                 2000);
    };
    moveTo(-15, -20, -1); // Jogged away in X.
    QVERIFY(!m_engine->findZeroAtPosition(0));
    QVERIFY2(m_engine->error().contains("saved position"), qPrintable(m_engine->error()));
    moveTo(-10, -20, -5); // Lowered.
    QVERIFY(!m_engine->findZeroAtPosition(0));
    QVERIFY(!m_engine->error().isEmpty());
    moveTo(-10, -20, -1);
    QVERIFY(!m_engine->findZeroAtPosition(1)); // No such row.
    QVERIFY(!m_engine->error().isEmpty());
    QVERIFY(!m_engine->busy());
    QTest::qWait(300);
    QCOMPARE(m_fake->commands, QByteArrayList{ });
}
// Cancel while descending: the descent is G-code in the Find Z 0 session, so
// the session's stop applies (hold, then reset once stopped); no probe.
void TestProbingIntegration::approachCancelDuringDescent()
{
    prepareTravel(-10, -20, -1);
    m_fake->pauseProbe = true;
    QVERIFY2(m_engine->findZeroAtPosition(0), qPrintable(m_engine->error()));
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->descents, 1, 5000);
    QVERIFY(m_fake->commands.last().startsWith("G90 G38.3 Z-51"));
    QCOMPARE(m_engine->activity(), GrblActivity::FindZero);
    m_engine->cancelOperation();
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->activity(), GrblActivity::None, 2000);
    QVERIFY(!m_engine->probe()->findingZero());
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    QCOMPARE(m_fake->feedHolds, 1);
    QVERIFY(!m_engine->error().isEmpty());
    for (const auto &line : m_fake->commands)
        QVERIFY2(!line.contains("G38.2") && !line.startsWith("G10"), line.constData());
}
namespace {
constexpr QLatin1StringView MustBeIdle("The machine must be idle");
constexpr QLatin1StringView AlreadyActive("An operation is already active");
constexpr QLatin1StringView WaitStopped("Wait until the machine has stopped");
constexpr QLatin1StringView SnapshotNotIdle("A complete, idle machine snapshot is required");
constexpr QByteArrayView SetupLine("G21 G90 G94 M5");
} // namespace
void TestProbingIntegration::probingRefusedWhenNotIdle_data()
{
    QTest::addColumn<QByteArray>("state");
    QTest::addColumn<GrblStatus::GrblState>("expected");
    QTest::newRow("Run") << QByteArray("Run") << GrblStatus::GrblState::Run;
    QTest::newRow("Jog") << QByteArray("Jog") << GrblStatus::GrblState::Jog;
    QTest::newRow("Hold:0") << QByteArray("Hold:0") << GrblStatus::GrblState::Hold;
    QTest::newRow("Door:0") << QByteArray("Door:0") << GrblStatus::GrblState::Door;
    QTest::newRow("Check") << QByteArray("Check") << GrblStatus::GrblState::Check;
    QTest::newRow("Alarm") << QByteArray("Alarm") << GrblStatus::GrblState::Alarm;
    QTest::newRow("Home") << QByteArray("Home") << GrblStatus::GrblState::Home;
    QTest::newRow("Sleep") << QByteArray("Sleep") << GrblStatus::GrblState::Sleep;
}
// A state the backend knows is not Idle: Find Z 0, the scan and the travel
// are refused before the transport is taken, with no query sent (a held
// GRBL would leave the snapshot's $$ unanswered, a running one refuse it).
void TestProbingIntegration::probingRefusedWhenNotIdle()
{
    QFETCH(QByteArray, state);
    QFETCH(GrblStatus::GrblState, expected);
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    prepareTravel(); // Homed at machine (-50, -60, -20), row 0 saved.
    m_engine->subscribeStatusUpdate();
    m_fake->realQueryStates = true;
    m_fake->injectedState = state;
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(), expected, 2000);
    m_fake->commands.clear();
    // Each call reports its own refusal: the engine's error alone would still
    // show the previous one.
    QSignalSpy errors(backend(), &MachineBackend::errorChanged);
    const auto refused = [this, &errors] {
        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 2000);
        QCOMPARE(errors.takeFirst().at(0).toString(), QString(MustBeIdle));
        QCOMPARE(m_engine->error(), QString(MustBeIdle));
        QCOMPARE(m_engine->activity(), GrblActivity::None);
        QVERIFY(!m_engine->busy());
        QTest::qWait(100);
        QCOMPARE(m_fake->commands, QByteArrayList{ });
    };
    m_engine->findZero();
    refused();
    if (QTest::currentTestFailed())
        return;
    m_engine->startProbing();
    refused();
    if (QTest::currentTestFailed())
        return;
    if (expected != GrblStatus::GrblState::Alarm) {
        QVERIFY(m_engine->goToPosition(0));
    } else {
        // An <Alarm> report drops homed: the engine refuses before the
        // backend. The steps the engine plans for row 0 (travelRaisesThenMoves).
        QVERIFY(!m_engine->homed());
        JogRequest raise;
        raise.kind = JogRequest::Kind::Travel;
        raise.mode = JogRequest::Mode::MachineAbsolute;
        raise.axes[2] = -1.0;
        raise.feed = 500;
        JogRequest move;
        move.kind = JogRequest::Kind::Travel;
        move.mode = JogRequest::Mode::MachineAbsolute;
        move.axes[0] = -10.0;
        move.axes[1] = -20.0;
        move.feed = 2000;
        backend()->travel({ raise, move },
                          { QtGrbl::Numeric::Position{ -50, -60, -1 },
                            QtGrbl::Numeric::Position{ -10, -20, -1 } });
    }
    refused();
    if (QTest::currentTestFailed())
        return;
    QVERIFY(m_fake->jogLines.isEmpty());
    // Idle again: Find Z 0 runs (the surface 5 mm below machine Z -20).
    m_fake->injectedState.clear();
    m_fake->surfaceMz = -25;
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(), GrblStatus::GrblState::Idle,
                              2000);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->zeroProbes, 1);
    m_engine->unsubscribeStatusUpdate();
}
// A Hold known from a poll, then a soft reset with polling off: GRBL is Idle
// after the banner (or Alarm), so the stale Hold must not refuse Find Z 0.
void TestProbingIntegration::probingAllowedAfterResetFromHold()
{
    m_engine->subscribeStatusUpdate();
    m_fake->injectedState = "Hold:0";
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(), GrblStatus::GrblState::Hold,
                              2000);
    m_engine->unsubscribeStatusUpdate();
    m_fake->injectedState.clear();
    m_fake->commands.clear();
    m_engine->reset();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    // The banner's $G refresh is done: the transport is Idle again.
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$G")
                                     && m_serial->status() == GrblSerial::Status::Idle,
                             2000);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    // findZero() is queued to the backend: its refusal shows only as a signal.
    QSignalSpy errors(backend(), &MachineBackend::errorChanged);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    for (const auto &error : errors)
        QVERIFY2(error.at(0).toString() != MustBeIdle, qPrintable(error.at(0).toString()));
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    QCOMPARE(m_fake->zeroProbes, 1);
}
// Idle known to the backend, but the snapshot's own '?' (after $#) says Run:
// the snapshot refuses, before the setup line and any probe.
void TestProbingIntegration::probingRefusedWhenSnapshotNotIdle()
{
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    for (const bool scan : { false, true }) {
        m_fake->injectedState.clear();
        m_serial->sendCommand(QByteArray("?"), CommandPriority::Realtime);
        QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(),
                                  GrblStatus::GrblState::Idle, 2000);
        m_fake->commands.clear();
        m_fake->heldReplies = { "$#" };
        if (scan)
            m_engine->startProbing();
        else
            m_engine->findZero();
        QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("$#"), 5000);
        QVERIFY(m_engine->busy());
        m_fake->injectedState = "Run";
        m_fake->releaseReplies();
        QTRY_VERIFY_WITH_TIMEOUT(!m_engine->busy(), 5000);
        QCOMPARE(m_engine->error(), QString(SnapshotNotIdle));
        QCOMPARE(m_engine->activity(), GrblActivity::None);
        QTest::qWait(100);
        for (const auto &line : std::as_const(m_fake->commands))
            QVERIFY2(!line.contains("G38") && line != SetupLine, line.constData());
        QCOMPARE(m_fake->probes, 0);
        QCOMPARE(m_fake->zeroProbes, 0);
    }
}
void TestProbingIntegration::probingRefusedWhileJobRuns_data()
{
    QTest::addColumn<bool>("finishing");
    QTest::newRow("Stream") << false;
    QTest::newRow("Finish") << true;
}
// A job streaming its lines, or waiting for Idle after the last ok: Find Z 0
// and the scan are refused and the job runs on to its end.
void TestProbingIntegration::probingRefusedWhileJobRuns()
{
    QFETCH(bool, finishing);
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    startHeldJob(); // Streaming: the closing G4 P0 is not acknowledged.
    if (finishing) {
        // Acknowledged, but GRBL still runs: the job waits for Idle.
        m_fake->injectedState = "Run";
        m_fake->releaseBarrier();
        QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(),
                                  GrblStatus::GrblState::Run, 2000);
    }
    QSignalSpy errors(backend(), &MachineBackend::errorChanged);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 2000);
    QCOMPARE(errors.takeFirst().at(0).toString(), QString(AlreadyActive));
    QCOMPARE(m_engine->activity(), GrblActivity::Job);
    m_engine->startProbing();
    QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 2000);
    QCOMPARE(errors.takeFirst().at(0).toString(), QString(AlreadyActive));
    QCOMPARE(m_engine->activity(), GrblActivity::Job);
    QVERIFY(!m_engine->probe()->findingZero());
    if (finishing)
        m_fake->injectedState.clear();
    else
        m_fake->releaseBarrier();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(m_engine->activity(), GrblActivity::None);
    QVERIFY(m_fake->commands.contains("G21 G1 X1 F600"));
    for (const auto &line : std::as_const(m_fake->commands))
        QVERIFY2(!line.contains("G38"), line.constData());
    QCOMPARE(m_fake->probes, 0);
    QCOMPARE(m_fake->zeroProbes, 0);
}
// A stop waiting for the hold to complete (Hold:1): Find Z 0 and the scan
// are refused; the stop then resets as usual.
void TestProbingIntegration::probingRefusedWhileStopping()
{
    TestSupport::foundZero(*m_engine->probe(), QtGrbl::Numeric::Position{ 10, -20, 30 });
    m_serial->sendCommand(QByteArray("G0 X1"));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("G0 X1"), 2000);
    m_fake->injectedState = "Hold:1"; // Still decelerating.
    m_engine->stop();
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->feedHolds, 1, 2000);
    QTRY_COMPARE_WITH_TIMEOUT(m_engine->grblStatus()->grblState(), GrblStatus::GrblState::Hold,
                              2000);
    QVERIFY(backend()->stopping());
    QSignalSpy errors(backend(), &MachineBackend::errorChanged);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 2000);
    QCOMPARE(errors.takeFirst().at(0).toString(), QString(WaitStopped));
    QVERIFY(!m_engine->busy());
    m_engine->startProbing();
    QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 2000);
    QCOMPARE(errors.takeFirst().at(0).toString(), QString(WaitStopped));
    QVERIFY(!m_engine->busy());
    QCOMPARE(m_fake->resetCount, 0);
    m_fake->injectedState.clear(); // The hold completes: Hold:0.
    QTRY_COMPARE_WITH_TIMEOUT(m_fake->resetCount, 1, 2000);
    QTRY_VERIFY_WITH_TIMEOUT(!backend()->stopping(), 2000);
    QVERIFY(!m_engine->busy());
    for (const auto &line : std::as_const(m_fake->commands))
        QVERIFY2(!line.contains("G38"), line.constData());
    QCOMPARE(m_fake->probes, 0);
    QCOMPARE(m_fake->zeroProbes, 0);
}
