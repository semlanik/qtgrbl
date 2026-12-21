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

// Job recovery through the real backend and the PTY simulator (design:
// docs/superpowers/orchestrator/2026-12-20-job-recovery, §8).

#include "../support/simulatedgrbl.h"
#include "../testsupport.h"
#include "backendselection.h"
#include "grblengine.h"
#include "grblfamilybackend.h"
#include "grblserial.h"
#include "machinebackendhost.h"

#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

#include <initializer_list>
#include <memory>

using namespace QtGrbl;

namespace {
// One source line per item, '\n' after each.
QByteArray program(std::initializer_list<const char *> lines)
{
    QByteArray result;
    for (const char *line : lines) {
        result += line;
        result += '\n';
    }
    return result;
}
// Lines 1-12: cut at Z-1 with M3 S12000, M8, F600; line 8 enters at (10, 0, -1).
QByteArray plainProgram()
{
    return program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000", "M8", "G1 Z-1 F600",
                     "G1 X10", "G1 Y10", "G1 X0", "G0 Z5", "M5 M9", "M2" });
}
// Inside the 0..2 x 0..1 map the probe settings of init() scan; line 7 enters at (2, 0, -1).
QByteArray mapProgram()
{
    return program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000", "G1 Z-1 F600", "G1 X2",
                     "G1 Y1", "G1 X0" });
}
// 60 one-move lines "G1 X1 F100", "G1 X2", ... "G1 X60".
QByteArray sixtyLines()
{
    QByteArray result = "G1 X1 F100\n";
    for (int i = 2; i <= 60; ++i)
        result += "G1 X" + QByteArray::number(i) + '\n';
    return result;
}
} // namespace

class TestJobRecoveryIntegration : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void cleanup();
    void fullJobWireUnchanged();
    void jobStartedReport();
    void jobLinesAfterAcks();
    void jobCompletedOnlyForJobs();
    void interruptedByStop();
    void interruptedByCancel();
    void interruptedByAlarm();
    void interruptedByError();
    void interruptedByReboot();
    void interruptedByReset();
    void interruptedByDisconnect();
    void interruptedByShutdown();
    void refusedStartNoSignals();
    void resumePlainWire();
    void refusedResumes();
    void lineOneRecovery();
    void frameRestoreWire();
    void g55ResumePlain();
    void compensatedResume();
    void compensatedParkedOffMap();
    void doubleFailureFileLines();
    void resumeLineSkipsComment();
    void fileG92NotCountedTwice();
    void g55CompensatedResume();
    void rebindEndToEnd();

private:
    GrblFamilyBackend *backend() const { return TestSupport::familyBackend(*m_host); }
    // Writes `content` to a new job file and returns its path.
    QString writeJob(const QByteArray &content)
    {
        const QString path = m_directory.filePath(QStringLiteral("job-%1.nc").arg(++m_files));
        QFile file(path);
        if (file.open(QFile::WriteOnly))
            file.write(content);
        return path;
    }
    // The lines the simulator received that are not `$` queries (the job as sent).
    QByteArrayList sent() const
    {
        QByteArrayList result;
        for (const QByteArray &line : std::as_const(m_fake->commands)) {
            if (!line.startsWith('$'))
                result.append(line);
        }
        return result;
    }
    // Selects the file and starts it as a whole job.
    void startWhole(const QString &path)
    {
        m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
        m_engine->start();
    }
    // A 60-line whole job waiting for the ok of line 41 (40 lines acknowledged).
    void startHeldJob()
    {
        m_fake->heldReplies = { "G1 X41" };
        startWhole(writeJob(sixtyLines()));
        QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("G1 X41"), 5000);
    }

    // Starts `path` with `start` through the engine and waits for the end; true when it ran
    // to completion without error (false: refused, failed or timed out).
    bool runFrom(const QString &path, const JobStart &start)
    {
        QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
        m_engine->setFilePath(QUrl::fromLocalFile(path).toString());
        m_engine->startFrom(start);
        if (!QTest::qWaitFor([&] { return complete.size() > 0 || !m_engine->error().isEmpty(); },
                             5000)) {
            return false;
        }
        QTest::qWait(50);
        return complete.size() > 0 && m_engine->error().isEmpty();
    }

    // A scan in `wcs` (its offset from the simulator) from a zero at work (ZeroCheckX, 0), where
    // the simulated surface is Z 0; compensation on. A failed QVERIFY returns from here only:
    // callers check QTest::currentTestFailed().
    void scan(int wcs = 54)
    {
        QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
        TestSupport::foundZero(*m_engine->probe(), m_fake->wcsOffsets.value(wcs), wcs);
        m_engine->startProbing();
        QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
        QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
        QVERIFY(m_engine->probe()->hasMap());
        QVERIFY(m_engine->probe()->enabled());
    }

    std::unique_ptr<SimulatedGrbl> m_fake;
    std::unique_ptr<GrblEngine> m_engine;
    std::unique_ptr<MachineBackendHost> m_host; // Not threaded.
    GrblSerial *m_serial = nullptr;
    QTemporaryDir m_directory;
    int m_files = 0;
};

void TestJobRecoveryIntegration::initTestCase()
{
    registerMachineTypes();
}

void TestJobRecoveryIntegration::init()
{
    m_fake = std::make_unique<SimulatedGrbl>();
    QVERIFY2(!m_fake->portName.isEmpty(), "Unable to create local PTY simulator");
    m_engine = std::make_unique<GrblEngine>();
    BackendSelection::instance()->setSettingsPath(m_directory.filePath("appearance.ini"));
    m_host = std::make_unique<MachineBackendHost>();
    m_host->setFacades(m_engine.get(), nullptr, nullptr);
    m_host->start(std::make_unique<GrblFamilyBackend>(), false);
    m_serial = TestSupport::serial(*m_host);
    QVERIFY(m_serial->connectPortName(m_fake->portName));
    // Find Z 0 and the scan use these probe settings (as test_probing_integration does).
    m_engine->probe()->clear();
    QVERIFY(m_engine->probe()->configure(0, 0, 2, 1, 3, 2, 5, -2, 100));
}

void TestJobRecoveryIntegration::cleanup()
{
    if (m_engine)
        m_engine->cancelOperation();
    if (m_serial)
        m_serial->disconnectPort();
    m_host.reset();
    m_engine.reset();
    m_serial = nullptr;
    m_fake.reset();
}

void TestJobRecoveryIntegration::g55CompensatedResume()
{
    m_fake->trackOffsets = true;
    m_fake->wcsOffsets[55] = { 1, 2, -3 };
    m_fake->activeWcs = 55;
    scan(55);
    if (QTest::currentTestFailed())
        return;
    // A stop resets GRBL to G54 (gc_init()): the snapshot is in G54 while the job and the map
    // are in G55, so the resume must match and compensate against the plan's G55 frame.
    const auto inG55 = m_fake->position; // Work position: the simulator keeps the machine's.
    const auto g55 = m_fake->wcsOffsets.value(55);
    const auto g54 = m_fake->wcsOffsets.value(54);
    m_fake->activeWcs = 54;
    for (int axis = 0; axis < 3; ++axis)
        m_fake->position[axis] = inG55[axis] + g55[axis] - g54[axis];
    const QString path = writeJob(program({ "G21 G90 G94", "G55", "G0 Z5", "G0 X0 Y0",
                                            "M3 S12000", "G1 Z-1 F600", "G1 X2", "G1 Y1" }));
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 8;
    start.coordinateSystem = 55;
    start.expectedWcsOffset = Numeric::Position{ 1, 2, -3 };
    m_fake->commands.clear();
    QVERIFY(runFrom(path, start));
    QCOMPARE(sent().value(0), "G21 G90 G94 G17 G55");
    QVERIFY(sent().contains("G1 Z-0.676543 F100.000000"));
    const Numeric::Position expected{ 2, 1, -1 + TestSupport::plane(2, 1) };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(m_fake->position[axis], expected[axis], 1e-6));
}

void TestJobRecoveryIntegration::rebindEndToEnd()
{
    m_fake->trackOffsets = true;
    scan();
    if (QTest::currentTestFailed())
        return;
    m_fake->position = { TestSupport::ZeroCheckX, 0, 5 };
    m_fake->surfaceMz = 31;
    m_engine->probe()->setPlateThickness(0);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    const Numeric::Position offset = m_fake->wcsOffsets.value(54);
    QVERIFY(TestSupport::near(offset[2], 31, 1e-6));
    QVERIFY(m_engine->probe()->needsRebind());
    QVERIFY(m_engine->probe()->canRebind());
    m_engine->probe()->rebind();
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->probe()->rebindPending(), 5000);
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 7;
    start.coordinateSystem = 54;
    // The checkpoint's offset, from before Find Z 0: only X/Y must match.
    start.expectedWcsOffset = Numeric::Position{ 10, -20, 30 };
    QVERIFY(runFrom(writeJob(mapProgram()), start));
    QVERIFY(!m_engine->probe()->rebindPending());
    QVERIFY(!m_engine->probe()->needsRebind());
    m_fake->position = { TestSupport::ZeroCheckX + 5, 0, 5 };
    m_fake->surfaceMz = 32;
    m_engine->findZero();
    // complete also counted the resumed job.
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 3, 5000);
    QVERIFY(m_engine->probe()->needsRebind());
    QVERIFY(!m_engine->probe()->canRebind());
    m_engine->probe()->rebind();
    QTest::qWait(100);
    QVERIFY(!m_engine->probe()->rebindPending());
}

void TestJobRecoveryIntegration::fullJobWireUnchanged()
{
    const QString path = writeJob(plainProgram());
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_fake->commands.clear();
    startWhole(path);
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QVERIFY2(m_engine->error().isEmpty(), qPrintable(m_engine->error()));
    const QByteArrayList expected = { "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000", "M8",
                                      "G1 Z-1 F600", "G1 X10", "G1 Y10", "G1 X0", "G0 Z5",
                                      "M5 M9", "M2" };
    QCOMPARE(sent(), expected);
}

void TestJobRecoveryIntegration::jobStartedReport()
{
    const QString path = writeJob(plainProgram());
    QSignalSpy started(backend(), &MachineBackend::jobStarted);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    startWhole(path);
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(started.count(), 1);
    const JobStartReport report = started.at(0).at(0).value<JobStartReport>();
    QCOMPARE(report.path, path);
    QCOMPARE(report.startLine, 1);
    QVERIFY(!report.recovery);
    QCOMPARE(report.sourceLines, 12);
    QCOMPARE(report.coordinateSystem, 54);
    const Numeric::Position expectedOffset{ 10, -20, 30 };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(report.wcsOffset[axis], expectedOffset[axis], 1e-6));
    const Numeric::Position expectedG92{ 0, 0, 0 };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(report.g92[axis], expectedG92[axis], 1e-6));
    QVERIFY(TestSupport::near(report.tlo, 0.0, 1e-6));
    QVERIFY(!report.compensated);
}

void TestJobRecoveryIntegration::jobLinesAfterAcks()
{
    m_fake->heldReplies = { "G1 X41" };
    QSignalSpy lines(backend(), &MachineBackend::jobLinesChanged);
    startWhole(writeJob(sixtyLines()));
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("G1 X41"), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!lines.isEmpty() && lines.last().at(0).toInt() == 40, 5000);
    QCOMPARE(lines.last().at(1).toInt(), 26);
    m_engine->stop();
}

void TestJobRecoveryIntegration::jobCompletedOnlyForJobs()
{
    QSignalSpy completed(backend(), &MachineBackend::jobCompleted);
    QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
    m_engine->findZero();
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    QCOMPARE(completed.count(), 0);
    // jobCompleted comes before the activity ends (machinebackend.h): the checkpoint is
    // gone when the UI sees the job end.
    QStringList order;
    connect(backend(), &MachineBackend::jobCompleted, this,
            [&order] { order.append(QStringLiteral("completed")); }, Qt::DirectConnection);
    connect(backend(), &MachineBackend::activityChanged, this,
            [&order](GrblActivity::Activity activity) {
                if (activity == GrblActivity::None)
                    order.append(QStringLiteral("none"));
            },
            Qt::DirectConnection);
    startWhole(writeJob(plainProgram()));
    QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 2, 5000);
    QCOMPARE(completed.count(), 1);
    QCOMPARE(order, QStringList({ QStringLiteral("completed"), QStringLiteral("none") }));
    disconnect(backend(), nullptr, this, nullptr);
}

void TestJobRecoveryIntegration::interruptedByStop()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_engine->stop();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::Stopped);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByCancel()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_engine->cancelOperation();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::Stopped);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByAlarm()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_fake->raiseAlarm(1);
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::ControllerAlarm);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByError()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_fake->heldReplies.clear();
    m_fake->reply("error:20\r\n");
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::ControllerError);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByReboot()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_fake->reboot();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::ControllerReset);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByReset()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_engine->reset();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::ControllerReset);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByDisconnect()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_serial->disconnectPort();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::Disconnected);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::interruptedByShutdown()
{
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    startHeldJob();
    m_host->shutdown();
    m_serial = nullptr;
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
    QVERIFY(interrupted.at(0).at(0).value<JobInterruption>() == JobInterruption::AppClosing);
    QVERIFY(!interrupted.at(0).at(1).toString().isEmpty());
    QTest::qWait(100);
    QCOMPARE(interrupted.count(), 1);
}

void TestJobRecoveryIntegration::refusedStartNoSignals()
{
    QSignalSpy started(backend(), &MachineBackend::jobStarted);
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    JobStart start;
    start.startLine = 13;
    backend()->startFile(writeJob(plainProgram()), 1.0, start);
    QTRY_VERIFY_WITH_TIMEOUT(!m_engine->error().isEmpty(), 5000);
    QTest::qWait(100);
    QCOMPARE(started.count(), 0);
    QCOMPARE(interrupted.count(), 0);
    for (const QByteArray &line : sent()) {
        QVERIFY(!line.startsWith("G0"));
        QVERIFY(!line.startsWith("G1"));
    }
}

void TestJobRecoveryIntegration::resumePlainWire()
{
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 8;
    m_fake->commands.clear();
    QVERIFY(runFrom(writeJob(plainProgram()), start));
    const QByteArrayList expected = {
        "G21 G90 G94 G17 G54", "G0 X10.000000 Y0.000000", "M3 S12000.000000",
        "G4 P2.000000", "M8", "G0 Z0.000000", "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1", "G1 Y10", "G1 X0", "G0 Z5", "M5 M9", "M2"
    };
    QCOMPARE(sent(), expected);
}

void TestJobRecoveryIntegration::refusedResumes()
{
    for (int testCase = 0; testCase < 5; ++testCase) {
        JobStart start;
        start.pauseBeforePlunge = false;
        start.startLine = 8;
        QByteArray content = plainProgram();
        switch (testCase) {
        case 0:
            m_fake->settings = "$22=1\n";
            break;
        case 1:
            m_fake->accessories = "M3 M9";
            break;
        case 2:
            start.expectedWcsOffset = Numeric::Position{ 11, -20, 30 };
            start.coordinateSystem = 54;
            break;
        case 3:
            content += "G0 X1\n";
            start.startLine = 13;
            break;
        case 4: // Not the bytes the recovery checked.
            start.expectedSha256 = QByteArray(64, '0');
            break;
        }
        m_fake->commands.clear();
        QVERIFY(!runFrom(writeJob(content), start));
        QVERIFY(!m_engine->error().isEmpty());
        for (const QByteArray &line : sent()) {
            QVERIFY(!line.startsWith("G0"));
            QVERIFY(!line.startsWith("G1"));
        }
        // Undo (a) and (b); start and content are per case. The backend keeps every setting
        // it was sent, so homing must be reported off again, not just left out.
        m_fake->settings = "$22=0\n";
        m_fake->accessories = "M5 M9";
        QSignalSpy complete(m_engine.get(), &GrblEngine::operationCompleted);
        startWhole(writeJob(plainProgram()));
        QTRY_COMPARE_WITH_TIMEOUT(complete.size(), 1, 5000);
    }
}

void TestJobRecoveryIntegration::lineOneRecovery()
{
    m_fake->trackOffsets = true;
    m_fake->wcsOffsets[55] = { 1, 2, -3 };
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 1;
    start.coordinateSystem = 55;
    start.expectedWcsOffset = Numeric::Position{ 1, 2, -3 };
    QSignalSpy started(backend(), &MachineBackend::jobStarted);
    m_fake->commands.clear();
    QVERIFY(runFrom(writeJob(plainProgram()), start));
    QByteArrayList expected = { "G21 G90 G94 G17 G55" };
    expected += { "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "M3 S12000", "M8",
                  "G1 Z-1 F600", "G1 X10", "G1 Y10", "G1 X0", "G0 Z5", "M5 M9", "M2" };
    QCOMPARE(sent(), expected);
    QCOMPARE(started.count(), 1);
    const JobStartReport report = started.at(0).at(0).value<JobStartReport>();
    QCOMPARE(report.coordinateSystem, 55);
    QCOMPARE(report.startLine, 1);
    QVERIFY(report.recovery); // A line-1 recovery runs a preamble too.
}

void TestJobRecoveryIntegration::frameRestoreWire()
{
    m_serial->sendCommand(QByteArray("$H"));
    QTRY_VERIFY_WITH_TIMEOUT(m_engine->homed(), 2000);
    QTest::qWait(100);
    m_fake->trackOffsets = true;
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 8;
    start.coordinateSystem = 54;
    start.startG92 = { 1, 2, 3 };
    start.startTlo = 4;
    start.restoreAxes = 7;
    start.expectedWcsOffset = Numeric::Position{ 10, -20, 30 };
    m_fake->commands.clear();
    QVERIFY(runFrom(writeJob(plainProgram()), start));
    const QByteArrayList expected = { "G21 G90 G94 G17 G54", "G43.1 Z4.000000",
                                      "G92 X-1.000000 Y-2.000000 Z-2.000000", "G0 Z5.000000" };
    QCOMPARE(sent().mid(0, 4), expected);
    const Numeric::Position expectedG92{ 1, 2, 3 };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(m_fake->g92[axis], expectedG92[axis], 1e-6));
    QVERIFY(TestSupport::near(m_fake->tlo, 4.0, 1e-6));
}

void TestJobRecoveryIntegration::g55ResumePlain()
{
    m_fake->trackOffsets = true;
    m_fake->wcsOffsets[55] = { 1, 2, -3 };
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 8;
    start.coordinateSystem = 54;
    start.expectedWcsOffset = Numeric::Position{ 10, -20, 30 };
    m_fake->commands.clear();
    QVERIFY(runFrom(writeJob(program({ "G21 G90 G94", "G55", "G0 Z5", "G0 X1 Y1",
                                      "M3 S12000", "G1 Z-1 F600", "G1 X2", "G1 Y2" })),
                    start));
    const QByteArrayList expected = {
        "G21 G90 G94 G17 G55", "G0 X2.000000 Y1.000000", "M3 S12000.000000",
        "G4 P2.000000", "G0 Z0.000000", "G1 Z-1.000000 F100.000000",
        "G21 G90 G94 F600.000000 G1", "G1 Y2", "G4 P0"
    };
    QCOMPARE(sent(), expected);
    QCOMPARE(m_fake->activeWcs, 55);
}

void TestJobRecoveryIntegration::compensatedResume()
{
    scan();
    if (QTest::currentTestFailed())
        return;
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 7;
    m_fake->commands.clear();
    QVERIFY(runFrom(writeJob(mapProgram()), start));
    const QByteArrayList lines = sent();
    QVERIFY(lines.size() >= 5);
    const int approach = lines.indexOf("G0 X2.000000 Y0.000000");
    const int lift = lines.indexOf("G0 Z0.323457");
    const int plunge = lines.indexOf("G1 Z-0.676543 F100.000000");
    QVERIFY(approach >= 0);
    QVERIFY(lift > approach);
    QVERIFY(plunge > lift);
    int tailHeader = -1;
    for (int i = plunge + 1; i < lines.size(); ++i) {
        if (lines.at(i) == "G21 G90 G94") {
            tailHeader = i;
            break;
        }
    }
    QVERIFY(tailHeader > plunge);
    QVERIFY(!lines.isEmpty());
    QCOMPARE(lines.last(), QByteArray("G4 P0"));
    const Numeric::Position expected{ 0.0, 1.0, -1.0 + TestSupport::plane(0, 1) };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(m_fake->position[axis], expected[axis], 1e-6));
}

void TestJobRecoveryIntegration::compensatedParkedOffMap()
{
    scan();
    if (QTest::currentTestFailed())
        return;
    m_fake->position = { 50, 50, 5 };
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 7;
    QVERIFY(runFrom(writeJob(mapProgram()), start));
}

void TestJobRecoveryIntegration::doubleFailureFileLines()
{
    QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100" });
    for (int i = 1; i <= 56; ++i)
        source += "G1 X" + QByteArray::number(i) + '\n';
    m_fake->heldReplies = { "G1 X40" };
    QSignalSpy lines(backend(), &MachineBackend::jobLinesChanged);
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 20;
    start.safeZ = 5;
    m_engine->setFilePath(QUrl::fromLocalFile(writeJob(source)).toString());
    m_engine->startFrom(start);
    QTRY_VERIFY_WITH_TIMEOUT(m_fake->commands.contains("G1 X40"), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!lines.isEmpty() && lines.last().at(0).toInt() == 43, 5000);
    QCOMPARE(lines.last().at(1).toInt(), 29);
    QSignalSpy interrupted(backend(), &MachineBackend::jobInterrupted);
    m_engine->stop();
    QTRY_COMPARE_WITH_TIMEOUT(interrupted.count(), 1, 5000);
}

// A start on a comment resumes at the next command: so do the lines reported while the
// preamble is acknowledged.
void TestJobRecoveryIntegration::resumeLineSkipsComment()
{
    QByteArray source = program({ "G21 G90 G94", "G0 Z5", "G0 X0 Y0", "G1 Z-1 F100" });
    for (int i = 1; i <= 30; ++i)
        source += i == 16 ? QByteArray("(next pass)\n") : "G1 X" + QByteArray::number(i) + '\n';
    QSignalSpy lines(backend(), &MachineBackend::jobLinesChanged);
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 20;
    start.safeZ = 5;
    QVERIFY(runFrom(writeJob(source), start));
    QVERIFY(!lines.isEmpty());
    QCOMPARE(lines.first().at(0).toInt(), 0);
    QCOMPARE(lines.first().at(1).toInt(), 21);
}

void TestJobRecoveryIntegration::fileG92NotCountedTwice()
{
    m_fake->trackOffsets = true;
    const QString path = writeJob(program({ "G21 G90 G94", "G0 Z5", "G0 X3 Y0", "G92 X0",
                                            "G1 Z-1 F100", "G1 X1", "G1 X2" }));
    JobStart start;
    start.pauseBeforePlunge = false;
    start.startLine = 7;
    QSignalSpy started(backend(), &MachineBackend::jobStarted);
    m_fake->commands.clear();
    QVERIFY(runFrom(path, start));
    QVERIFY(sent().contains("G92 X-3.000000"));
    QVERIFY(TestSupport::near(m_fake->g92[0], 3.0, 1e-6));
    QCOMPARE(started.count(), 1);
    const JobStartReport report = started.at(0).at(0).value<JobStartReport>();
    const Numeric::Position expectedG92{ 0, 0, 0 };
    for (int axis = 0; axis < 3; ++axis)
        QVERIFY(TestSupport::near(report.g92[axis], expectedG92[axis], 1e-6));
}

int main(int argc, char **argv)
{
    QTemporaryDir data;
    qputenv("XDG_DATA_HOME", data.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", (data.path() + QStringLiteral("/config")).toUtf8());
    QGuiApplication app(argc, argv);
    TestJobRecoveryIntegration test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_job_recovery_integration.moc"
