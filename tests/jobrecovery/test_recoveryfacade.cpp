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

// Job recovery (design: docs/superpowers/orchestrator/2026-12-20-job-recovery; notes:
// docs/design/ui-state.md § Job recovery).

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <optional>

#include "grbljobrecovery.h"
#include "grbljobrules.h"
#include "../support/fakebackend.h"
#include "grblconnection.h"
#include "grblconsole.h"
#include "grblengine.h"
#include "grblparsers.h"
#include "grbldialects.h"
#include "machinebackendhost.h"

#include <QStandardPaths>
#include <memory>

using namespace QtGrbl;

// Lines 1-12: cut at Z-1 with M3 S12000, M8, F600; line 8 enters at (10, 0, -1).
static QByteArray plainJob()
{
    return "G21 G90 G94\nG0 Z5\nG0 X0 Y0\nM3 S12000\nM8\nG1 Z-1 F600\nG1 X10\nG1 Y10\n"
           "G1 X0\nG0 Z5\nM5 M9\nM2\n";
}

static JobStartReport report(const QString &path, int startLine = 1)
{
    JobStartReport result;
    result.path = path;
    result.startLine = startLine;
    result.sourceLines = 12;
    result.coordinateSystem = 55;
    result.wcsOffset = { 1, 2, 3 };
    result.g92 = { 0.5, 0, 0 };
    result.tlo = 2;
    result.homed = true;
    result.dialectId = QStringLiteral("grbl");
    result.recovery = startLine > 1;
    return result;
}

// A valid checkpoint of the job file `path` as it is on disk now.
static JobCheckpoint stored(const QString &path, JobCheckpoint::State state)
{
    const QFileInfo info(path);
    JobCheckpoint result;
    result.state = state;
    if (state == JobCheckpoint::State::Interrupted) {
        result.interruption = JobInterruption::Stopped;
        result.reason = QStringLiteral("Stopped by the user");
    }
    result.startedAt = QDateTime::currentDateTimeUtc();
    result.updatedAt = result.startedAt;
    result.path = info.absoluteFilePath();
    result.size = info.size();
    result.modified = info.lastModified().toUTC();
    result.sha256 = fileSha256(path);
    result.dialectId = QStringLiteral("grbl");
    result.sourceLines = 12;
    result.ackedLine = 7;
    result.resumeLine = 6;
    result.coordinateSystem = 55;
    result.wcsOffset = { 1, 2, 3 };
    result.g92 = { 0.5, 0, 0 };
    result.tlo = 2;
    result.stopMachine = Numeric::Position{ 6, 2, 2 };
    result.stopWork = Numeric::Position{ 5, 0, -1 };
    result.homedAtStart = true;
    return result;
}

// The JSON file's checkpoint, or nothing when it is missing or unreadable.
static std::optional<JobCheckpoint> onDisk(const QString &json)
{
    JobCheckpoint result;
    if (!loadJobCheckpoint(json, &result, nullptr))
        return std::nullopt;
    return result;
}

// Where GrblEngine keeps its checkpoint (the XDG folders main() sets).
static QString engineCheckpoint()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/job-checkpoint.json");
}

class TestRecoveryfacade : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void startupRunningIsHostLost();
    void startupInterrupted();
    void corruptFileKept();
    void writeFailureRaisesNote();
    void jobStartedWritesRunning();
    void interruptedWritesNow();
    void linesThrottled();
    void linesWrittenAfterInterval();
    void completedRemoves();
    void otherOperationsKeep();
    void flushAppClosing();
    void discardRemoves();
    void runningFromLine();
    void rezeroedSinceInterruption();
    void fileSame();
    void fileChanged();
    void fileMissing();
    void fileEditedAfterCheck();
    void fileRecreatedAfterCheck();
    void previewFromLine();
    void previewNewerWins();
    void nearestToStop();
    void nearestToCurrentFile();
    void nearestToCurrentCheckpoint();
    void nearestToCurrentWorkOnly();
    void nearestWithoutPosition();
    void nearestNewerWins();
    void startCheckpoint();
    void startFromLine();
    void startChangedFile();
    void engineJobSignals();
    void engineInchReports();
    void engineInchesAfterStatus();
    void positionKeptAcrossStart();
    void engineDetachEndsJob();
    void stopFrameIsReportLine();
    void stopFrameNewJob();
    void stopDuringPreamble();
    void stopKeptPositionRecovery();
    void engineWorkReports();
    void engineStartRequested();
    void engineShutdownFlushes();

private:
    // A job file with `content` in the temporary folder (a new name each call).
    QString jobFile(const QByteArray &content = plainJob());
    // A new JSON checkpoint path in the temporary folder (not created).
    QString jsonPath();

    QTemporaryDir m_directory;
    int m_files = 0;
};

void TestRecoveryfacade::initTestCase()
{
    QVERIFY(m_directory.isValid());
    registerMachineTypes();
}

QString TestRecoveryfacade::jobFile(const QByteArray &content)
{
    const QString path = m_directory.filePath(QStringLiteral("job-%1.nc").arg(++m_files));
    QFile file(path);
    if (file.open(QIODevice::WriteOnly))
        file.write(content);
    return path;
}

QString TestRecoveryfacade::jsonPath()
{
    return m_directory.filePath(QStringLiteral("checkpoint-%1.json").arg(++m_files));
}

void TestRecoveryfacade::startupRunningIsHostLost()
{
    const QString json = jsonPath();
    QVERIFY(saveJobCheckpoint(json, stored(jobFile(), JobCheckpoint::State::Running), nullptr));
    GrblJobRecovery recovery(json);
    QVERIFY(recovery.available());
    QCOMPARE(recovery.interruption(), GrblJobRecovery::HostLost);
    QVERIFY(!recovery.reason().isEmpty()); // The dialog shows it after "stopped at line".
    QCOMPARE(recovery.suggestedLine(), 6);
    QCOMPARE(recovery.ackedLine(), 7);
    QVERIFY(recovery.hasStopPosition());
    QCOMPARE(recovery.stopWork(), QList<double>({ 5, 0, -1 }));
    QVERIFY(recovery.startupNote().isEmpty());
}

void TestRecoveryfacade::startupInterrupted()
{
    const QString json = jsonPath();
    const JobCheckpoint checkpoint = stored(jobFile(), JobCheckpoint::State::Interrupted);
    QVERIFY(saveJobCheckpoint(json, checkpoint, nullptr));
    GrblJobRecovery recovery(json);
    QVERIFY(recovery.available());
    QCOMPARE(recovery.interruption(), GrblJobRecovery::Stopped);
    QCOMPARE(recovery.reason(), QStringLiteral("Stopped by the user"));
    QCOMPARE(recovery.checkpointPath(), checkpoint.path);
}

void TestRecoveryfacade::corruptFileKept()
{
    const QString json = jsonPath();
    QFile file(json);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write("{ not json") > 0);
    file.close();
    GrblJobRecovery recovery(json);
    QVERIFY(!recovery.available());
    QVERIFY(QFile::exists(json));
    QVERIFY(!recovery.startupNote().isEmpty());
}

void TestRecoveryfacade::writeFailureRaisesNote()
{
    const QString blocker = jobFile(QByteArrayLiteral("x"));
    GrblJobRecovery recovery(blocker + QStringLiteral("/checkpoint.json"));
    QSignalSpy notes(&recovery, &GrblJobRecovery::noteRaised);
    recovery.jobStarted(report(jobFile()));
    QTRY_VERIFY_WITH_TIMEOUT(notes.count() > 0, 3000);
}

void TestRecoveryfacade::jobStartedWritesRunning()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    QVERIFY(!recovery.available());
    const QString job = jobFile();
    recovery.jobStarted(report(job));
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Running);
    QCOMPARE(checkpoint->path, QFileInfo(job).absoluteFilePath());
    QCOMPARE(checkpoint->coordinateSystem, 55);
    QCOMPARE(checkpoint->wcsOffset, Numeric::Position({ 1, 2, 3 }));
    QCOMPARE(checkpoint->g92, Numeric::Position({ 0.5, 0, 0 }));
    QCOMPARE(checkpoint->tlo, 2);
    QVERIFY(checkpoint->homedAtStart);
    QCOMPARE(checkpoint->startLine, 1);
    QCOMPARE(checkpoint->sourceLines, 12);
    QTRY_VERIFY_WITH_TIMEOUT(recovery.checkpoint().has_value()
                                 && !recovery.checkpoint()->sha256.isEmpty(),
                             3000);
    QCOMPARE(recovery.checkpoint()->sha256, fileSha256(job));
}

void TestRecoveryfacade::interruptedWritesNow()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setWriteIntervalForTest(10000);
    recovery.jobStarted(report(jobFile()));
    recovery.positionReported(Numeric::Position{ 11, 12, 13 }, Numeric::Position{ 1, 2, 3 });
    recovery.jobLinesChanged(5, 3);
    recovery.jobInterrupted(JobInterruption::ControllerAlarm, QStringLiteral("ALARM:1"));
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Interrupted);
    QVERIFY(checkpoint->interruption.has_value());
    QCOMPARE(checkpoint->interruption.value(), JobInterruption::ControllerAlarm);
    QCOMPARE(checkpoint->reason, QStringLiteral("ALARM:1"));
    QCOMPARE(checkpoint->ackedLine, 5);
    QCOMPARE(checkpoint->resumeLine, 3);
    QVERIFY(checkpoint->stopWork.has_value());
    QCOMPARE(checkpoint->stopWork.value(), Numeric::Position({ 1, 2, 3 }));
    QVERIFY(checkpoint->stopMachine.has_value());
    QCOMPARE(checkpoint->stopMachine.value(), Numeric::Position({ 11, 12, 13 }));
    QVERIFY(recovery.available());
    QCOMPARE(recovery.interruption(), GrblJobRecovery::ControllerAlarm);
    QCOMPARE(recovery.suggestedLine(), 3);
}

void TestRecoveryfacade::linesThrottled()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setWriteIntervalForTest(10000);
    const QString job = jobFile();
    recovery.jobStarted(report(job));
    QTRY_VERIFY_WITH_TIMEOUT(recovery.checkpoint().has_value()
                                 && !recovery.checkpoint()->sha256.isEmpty(),
                             3000);
    recovery.jobLinesChanged(5, 3);
    QCOMPARE(recovery.ackedLine(), 5);
    QTest::qWait(300);
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->ackedLine, 0);
}

void TestRecoveryfacade::linesWrittenAfterInterval()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setWriteIntervalForTest(50);
    const QString job = jobFile();
    recovery.jobStarted(report(job));
    QTRY_VERIFY_WITH_TIMEOUT(recovery.checkpoint().has_value()
                                 && !recovery.checkpoint()->sha256.isEmpty(),
                             3000);
    recovery.jobLinesChanged(5, 3);
    recovery.jobLinesChanged(9, 8);
    QTRY_VERIFY_WITH_TIMEOUT(onDisk(json) && onDisk(json)->ackedLine == 9, 3000);
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->resumeLine, 8);
}

void TestRecoveryfacade::completedRemoves()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.jobStarted(report(jobFile()));
    recovery.jobCompleted();
    QVERIFY(!QFile::exists(json));
    QVERIFY(!recovery.available());
}

void TestRecoveryfacade::otherOperationsKeep()
{
    const QString json = jsonPath();
    QVERIFY(saveJobCheckpoint(json, stored(jobFile(), JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.positionReported(Numeric::Position{ 1, 1, 1 }, Numeric::Position{ 0, 0, 0 });
    recovery.zeroFound();
    QTest::qWait(100);
    QVERIFY(QFile::exists(json));
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Interrupted);
    QVERIFY(checkpoint->stopWork.has_value());
    QCOMPARE(checkpoint->stopWork.value(), Numeric::Position({ 5, 0, -1 }));
    QVERIFY(recovery.available());
}

void TestRecoveryfacade::flushAppClosing()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setWriteIntervalForTest(10000);
    recovery.jobStarted(report(jobFile()));
    recovery.jobLinesChanged(4, 4);
    recovery.flush();
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Interrupted);
    QVERIFY(checkpoint->interruption.has_value());
    QCOMPARE(checkpoint->interruption.value(), JobInterruption::AppClosing);
    QCOMPARE(checkpoint->ackedLine, 4);
}

void TestRecoveryfacade::discardRemoves()
{
    const QString json = jsonPath();
    QVERIFY(saveJobCheckpoint(json, stored(jobFile(), JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    QSignalSpy changed(&recovery, &GrblJobRecovery::checkpointChanged);
    recovery.discard();
    QVERIFY(!QFile::exists(json));
    QVERIFY(!recovery.available());
    QVERIFY(changed.count() >= 1);
}

void TestRecoveryfacade::runningFromLine()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.jobStarted(report(jobFile(), 8));
    QCOMPARE(recovery.runningFromLine(), 8);
    recovery.jobCompleted();
    QCOMPARE(recovery.runningFromLine(), 0);
    recovery.jobStarted(report(jobFile(), 8));
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    QCOMPARE(recovery.runningFromLine(), 0);
    recovery.jobStarted(report(jobFile(), 1));
    QCOMPARE(recovery.runningFromLine(), 0);
}

void TestRecoveryfacade::rezeroedSinceInterruption()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.jobStarted(report(jobFile()));
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    QVERIFY(!recovery.rezeroedSinceInterruption());
    recovery.zeroFound();
    QVERIFY(recovery.rezeroedSinceInterruption());
    recovery.jobStarted(report(jobFile()));
    QVERIFY(!recovery.rezeroedSinceInterruption());
}

void TestRecoveryfacade::fileSame()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Same, 3000);
}

void TestRecoveryfacade::fileChanged()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    QFile file(job);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(file.write(plainJob() + "G0 X1\n") > 0);
    file.close();
    GrblJobRecovery recovery(json);
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Changed, 3000);
}

void TestRecoveryfacade::fileMissing()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    QVERIFY(QFile::remove(job));
    GrblJobRecovery recovery(json);
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Missing, 3000);
}

// An edit after a Same check is seen at start: checked again, refused until confirmed.
void TestRecoveryfacade::fileEditedAfterCheck()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Same, 3000);
    recovery.preview(true, 8, 5, 1, 100, 2, true, 7);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);

    QFile file(job);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Append));
    QVERIFY(file.write("G0 X1\n") > 0);
    file.close();
    QSignalSpy requested(&recovery, &GrblJobRecovery::startRequested);
    QVERIFY(!recovery.start(true, 8, 5, 1, 100, 2, true, 7, false));
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Changed, 3000);
    QVERIFY(!recovery.start(true, 8, 5, 1, 100, 2, true, 7, false));
    QVERIFY(recovery.start(true, 8, 5, 1, 100, 2, true, 7, true));
    QCOMPARE(requested.count(), 1);
}

// A missing file that comes back is checked again by the next preview.
void TestRecoveryfacade::fileRecreatedAfterCheck()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    QFile file(job);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray content = file.readAll();
    file.close();
    QVERIFY(QFile::remove(job));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Missing, 3000);

    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(content) == content.size());
    file.close();
    recovery.preview(true, 8, 5, 1, 100, 2, true, 7);
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Same, 3000);
}

void TestRecoveryfacade::previewFromLine()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.setSelectedFile(jobFile());
    QSignalSpy planned(&recovery, &GrblJobRecovery::planChanged);
    recovery.preview(false, 8, qQNaN(), 1, 100, 2, true, 0);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);
    QVERIFY(planned.count() >= 1);
    QVERIFY(recovery.planValid());
    QCOMPARE(recovery.planLine(), 8);
    QCOMPARE(recovery.preamble().size(), 10);
    QCOMPARE(recovery.preamble().first(), QStringLiteral("G21 G90 G94 G17 G54"));
    QCOMPARE(recovery.preamble().last(), QStringLiteral("G21 G90 G94 F600.000000 G1"));
}

void TestRecoveryfacade::previewNewerWins()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.setSelectedFile(jobFile());
    QSignalSpy planned(&recovery, &GrblJobRecovery::planChanged);
    recovery.preview(false, 8, qQNaN(), 1, 100, 2, true, 0);
    recovery.preview(false, 9, qQNaN(), 1, 100, 2, true, 0);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);
    QCOMPARE(recovery.planLine(), 9);
    QTest::qWait(200);
    QCOMPARE(recovery.planLine(), 9);
}

void TestRecoveryfacade::nearestToStop()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.findNearestToStop();
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    QVERIFY(!recovery.nearest().isEmpty());
    QCOMPARE(recovery.nearest().first().toMap().value(QStringLiteral("line")).toInt(), 7);
}

void TestRecoveryfacade::startCheckpoint()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Same, 3000);
    recovery.preview(true, 8, 5, 1, 100, 2, true, 7);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);
    QSignalSpy requested(&recovery, &GrblJobRecovery::startRequested);
    QVERIFY(recovery.start(true, 8, 5, 1, 100, 2, true, 7, false));
    QCOMPARE(requested.count(), 1);
    const auto path = requested.at(0).at(0).toString();
    const auto start = requested.at(0).at(1).value<JobStart>();
    QCOMPARE(path, QFileInfo(job).absoluteFilePath());
    QCOMPARE(start.startLine, 8);
    QCOMPARE(start.safeZ, 5);
    QCOMPARE(start.approachMargin, 1);
    QCOMPARE(start.plungeFeed, 100);
    QCOMPARE(start.spinupSeconds, 2);
    QVERIFY(start.pauseBeforePlunge);
    QCOMPARE(start.coordinateSystem, 55);
    QCOMPARE(start.startG92, Numeric::Position({ 0.5, 0, 0 }));
    QCOMPARE(start.startTlo, 2);
    QCOMPARE(start.restoreAxes, 7);
    QVERIFY(start.expectedWcsOffset.has_value());
    QCOMPARE(start.expectedWcsOffset.value(), Numeric::Position({ 1, 2, 3 }));
    // The backend starts only the bytes this check saw.
    QCOMPARE(start.expectedSha256, fileSha256(job));
}

void TestRecoveryfacade::startFromLine()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    const QString job = jobFile();
    recovery.setSelectedFile(job);
    recovery.preview(false, 8, 5, 1, 100, 2, false, 0);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);
    QSignalSpy requested(&recovery, &GrblJobRecovery::startRequested);
    QVERIFY(recovery.start(false, 8, 5, 1, 100, 2, false, 0, false));
    QCOMPARE(requested.count(), 1);
    const auto path = requested.at(0).at(0).toString();
    const auto start = requested.at(0).at(1).value<JobStart>();
    QCOMPARE(path, QFileInfo(job).absoluteFilePath());
    QCOMPARE(start.startLine, 8);
    QVERIFY(!start.pauseBeforePlunge);
    QCOMPARE(start.coordinateSystem, 0);
    QCOMPARE(start.restoreAxes, 0);
    QVERIFY(!start.expectedWcsOffset.has_value());
}

void TestRecoveryfacade::startChangedFile()
{
    const QString json = jsonPath();
    const QString job = jobFile();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    QFile file(job);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(file.write(plainJob() + "G0 X1\n") > 0);
    file.close();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    QTRY_COMPARE_WITH_TIMEOUT(recovery.fileCheck(), GrblJobRecovery::Changed, 3000);
    recovery.preview(true, 8, 5, 1, 100, 2, true, 0);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.planning(), 3000);
    QSignalSpy requested(&recovery, &GrblJobRecovery::startRequested);
    QVERIFY(!recovery.start(true, 8, 5, 1, 100, 2, true, 0, false));
    QCOMPARE(requested.count(), 0);
    QVERIFY(!recovery.planError().isEmpty());
    QVERIFY(recovery.start(true, 8, 5, 1, 100, 2, true, 0, true));
    QCOMPARE(requested.count(), 1);
}

void TestRecoveryfacade::engineJobSignals()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    TestSupport::FakeBackend backend;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    QVERIFY(recovery != nullptr);

    emit backend.jobStarted(report(jobFile()));
    QVERIFY(recovery->checkpoint().has_value());
    emit backend.jobLinesChanged(5, 3);
    QCOMPARE(recovery->ackedLine(), 5);
    emit backend.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    QVERIFY(recovery->available());
    QCOMPARE(recovery->interruption(), GrblJobRecovery::Stopped);
    emit backend.jobStarted(report(jobFile()));
    emit backend.jobCompleted();
    QVERIFY(!recovery->available());
    engine.detach();
}

void TestRecoveryfacade::engineInchReports()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    TestSupport::FakeBackend backend;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    QVERIFY(recovery != nullptr);

    MachineParameters parameters;
    parameters.reportInches = true;
    emit backend.parametersChanged(parameters);
    emit backend.jobStarted(report(jobFile()));
    emit backend.statusReported(GrblParsers::parseStatus(
        "<Run|MPos:1.000,2.000,3.000|FS:0,0|WCO:0.000,0.000,0.000>", grbl11Dialect()));
    emit backend.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    const QList<double> stopWork = recovery->stopWork();
    QCOMPARE(stopWork.size(), 3);
    QVERIFY(qAbs(stopWork.at(0) - 25.4) < 1e-9);
    QVERIFY(qAbs(stopWork.at(1) - 50.8) < 1e-9);
    QVERIFY(qAbs(stopWork.at(2) - 76.2) < 1e-9);
    engine.detach();
}

// $13 read after the last status: the position is rescaled without a new report.
void TestRecoveryfacade::engineInchesAfterStatus()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    TestSupport::FakeBackend backend;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    emit backend.statusReported(GrblParsers::parseStatus(
        "<Idle|MPos:1.000,2.000,3.000|FS:0,0|WCO:0.000,0.000,0.000>", grbl11Dialect()));
    MachineParameters parameters;
    parameters.reportInches = true;
    emit backend.parametersChanged(parameters);
    emit backend.jobStarted(report(jobFile()));
    emit backend.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    const QList<double> stopWork = recovery->stopWork();
    QCOMPARE(stopWork.size(), 3);
    QVERIFY(qAbs(stopWork.at(0) - 25.4) < 1e-9);
    QVERIFY(qAbs(stopWork.at(2) - 76.2) < 1e-9);
    engine.detach();
}

// A job stopped before the machine moved stops where it started: positions are reported
// only on change.
void TestRecoveryfacade::positionKeptAcrossStart()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.positionReported(Numeric::Position{ 6, 7, 8 }, Numeric::Position{ 1, 2, 3 });
    recovery.jobStarted(report(jobFile()));
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    QCOMPARE(recovery.stopWork(), QList<double>({ 1, 2, 3 }));
}

// A detach during a job (no interruption signal reached the engine) leaves an
// interrupted checkpoint and no "from line" label.
void TestRecoveryfacade::engineDetachEndsJob()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    TestSupport::FakeBackend backend;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    emit backend.jobStarted(report(jobFile(), 5));
    QCOMPARE(recovery->runningFromLine(), 5);
    QVERIFY(!recovery->available());
    engine.detach();
    QCOMPARE(recovery->runningFromLine(), 0);
    QVERIFY(recovery->available());
    QCOMPARE(recovery->interruption(), GrblJobRecovery::Disconnected);
    recovery->discard();
}

// A status report, then more acknowledged lines (maybe a G92) and the stop before the
// next report: the stop position belongs to the frame of the report's line.
void TestRecoveryfacade::stopFrameIsReportLine()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.jobStarted(report(jobFile()));
    recovery.jobLinesChanged(3, 1);
    recovery.positionReported(Numeric::Position{ 6, 7, 8 }, Numeric::Position{ 1, 2, 3 });
    recovery.jobLinesChanged(7, 1);
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->ackedLine, 7);
    QCOMPARE(checkpoint->stopFrameLine, std::optional<int>(3));
}

// A longer job's report line does not reach the next job: its checkpoint stays valid.
void TestRecoveryfacade::stopFrameNewJob()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    JobStartReport longJob = report(jobFile());
    longJob.sourceLines = 50;
    recovery.jobStarted(longJob);
    recovery.jobLinesChanged(40, 30);
    recovery.positionReported(Numeric::Position{ 6, 7, 8 }, Numeric::Position{ 1, 2, 3 });
    recovery.jobCompleted();
    recovery.jobStarted(report(jobFile())); // 12 lines
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Interrupted);
    QCOMPARE(checkpoint->stopFrameLine, std::optional<int>(0));
}

// A resume stopped in its preamble: the report's frame is unknown, so no stop position.
void TestRecoveryfacade::stopDuringPreamble()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.jobStarted(report(jobFile(), 8));
    recovery.positionReported(Numeric::Position{ 6, 7, 8 }, Numeric::Position{ 1, 2, 3 });
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    QVERIFY(!recovery.hasStopPosition());
    const std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QVERIFY(checkpoint->stopMachine.has_value());
    QVERIFY(!checkpoint->stopWork.has_value());
    QVERIFY(!checkpoint->stopFrameLine.has_value());
}

// A recovery from line 1 also runs a preamble, and a position kept from before the start
// has no known frame either; one reported after the first source line has.
void TestRecoveryfacade::stopKeptPositionRecovery()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.positionReported(Numeric::Position{ 6, 7, 8 }, Numeric::Position{ 1, 2, 3 });
    JobStartReport fromLineOne = report(jobFile());
    fromLineOne.recovery = true;
    recovery.jobStarted(fromLineOne);
    recovery.jobInterrupted(JobInterruption::Disconnected, QStringLiteral("gone"));
    std::optional<JobCheckpoint> checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QVERIFY(checkpoint->stopMachine.has_value());
    QVERIFY(!checkpoint->stopWork.has_value());

    recovery.jobStarted(fromLineOne);
    recovery.positionReported(Numeric::Position{ 6, 7, 9 }, Numeric::Position{ 1, 2, 4 });
    recovery.jobLinesChanged(2, 1);
    recovery.positionReported(Numeric::Position{ 6, 7, 10 }, Numeric::Position{ 1, 2, 5 });
    recovery.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    checkpoint = onDisk(json);
    QVERIFY(checkpoint.has_value());
    QVERIFY(checkpoint->stopWork.has_value());
    QCOMPARE(checkpoint->stopFrameLine, std::optional<int>(2));
}

void TestRecoveryfacade::engineWorkReports()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    TestSupport::FakeBackend backend;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    QVERIFY(recovery != nullptr);

    emit backend.jobStarted(report(jobFile()));
    emit backend.statusReported(GrblParsers::parseStatus(
        "<Run|WPos:1.000,2.000,3.000|FS:0,0|WCO:1.000,1.000,1.000>", grbl11Dialect()));
    emit backend.jobInterrupted(JobInterruption::Stopped, QStringLiteral("stop"));
    const QList<double> stopWork = recovery->stopWork();
    QCOMPARE(stopWork.size(), 3);
    QVERIFY(qAbs(stopWork.at(0) - 1.0) < 1e-9);
    QVERIFY(qAbs(stopWork.at(1) - 2.0) < 1e-9);
    QVERIFY(qAbs(stopWork.at(2) - 3.0) < 1e-9);
    QVERIFY(recovery->checkpoint().has_value());
    const std::optional<JobCheckpoint> &checkpoint = recovery->checkpoint();
    QVERIFY(checkpoint->stopMachine.has_value());
    const Numeric::Position stopMachine = checkpoint->stopMachine.value();
    QVERIFY(qAbs(stopMachine[0] - 2.0) < 1e-9);
    QVERIFY(qAbs(stopMachine[1] - 3.0) < 1e-9);
    QVERIFY(qAbs(stopMachine[2] - 4.0) < 1e-9);
    engine.detach();
}

void TestRecoveryfacade::engineStartRequested()
{
    QFile::remove(engineCheckpoint());
    TestSupport::FakeBackend backend;
    backend.connected = true;
    backend.status = TransportStatus::Idle;
    GrblEngine engine;
    engine.attach(&backend);
    auto *recovery = engine.recovery();
    QVERIFY(recovery != nullptr);
    JobStart start;
    start.startLine = 8;
    const QString job = jobFile();
    emit recovery->startRequested(job, start);
    QTRY_COMPARE_WITH_TIMEOUT(backend.count(QStringLiteral("startFile")), 1, 5000);
    QCOMPARE(backend.jobStart.startLine, 8);
    const auto call = backend.calls.indexOf(QStringLiteral("startFile"));
    QVERIFY(call >= 0);
    QCOMPARE(backend.arguments.at(call).at(0).toString(), job);
    engine.detach();
}

void TestRecoveryfacade::engineShutdownFlushes()
{
    QFile::remove(engineCheckpoint());
    GrblEngine engine;
    GrblConsole console;
    auto backendPointer = std::make_unique<TestSupport::FakeBackend>();
    auto *fake = backendPointer.get();
    MachineBackendHost host;
    host.setFacades(&engine, GrblConnection::instance(), &console);
    host.start(std::move(backendPointer), false);
    emit fake->jobStarted(report(jobFile()));
    host.shutdown();
    const std::optional<JobCheckpoint> checkpoint = onDisk(engineCheckpoint());
    QVERIFY(checkpoint.has_value());
    QCOMPARE(checkpoint->state, JobCheckpoint::State::Interrupted);
    QVERIFY(checkpoint->interruption.has_value());
    QCOMPARE(checkpoint->interruption.value(), JobInterruption::AppClosing);
    GrblConnection::instance()->detach();
}

void TestRecoveryfacade::nearestToCurrentFile()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.setSelectedFile(jobFile());
    recovery.positionReported(std::nullopt, Numeric::Position{ 5, 0, -1 });
    recovery.findNearestToCurrent(false);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    const QVariantList nearest = recovery.nearest();
    QVERIFY(!nearest.isEmpty());
    const QVariantMap first = nearest.first().toMap();
    QVERIFY(first.contains(QStringLiteral("line")));
    QCOMPARE(first.value(QStringLiteral("line")).toInt(), 7);
}

void TestRecoveryfacade::nearestToCurrentCheckpoint()
{
    const QString job = jobFile();
    const QString json = jsonPath();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    // G54 active after the stop's reset: its work position is ignored; the machine
    // position is taken through the job's G55 frame (offset 1 2 3, G92 X0.5, TLO 2).
    recovery.positionReported(Numeric::Position{ 6.5, 12, 4 }, Numeric::Position{ 50, 50, 50 });
    recovery.findNearestToCurrent(true);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    const QVariantList nearest = recovery.nearest();
    QVERIFY(!nearest.isEmpty());
    const QVariantMap first = nearest.first().toMap();
    QVERIFY(first.contains(QStringLiteral("line")));
    QCOMPARE(first.value(QStringLiteral("line")).toInt(), 9);
}

// Without a machine position the work position counts only in the job's WCS.
void TestRecoveryfacade::nearestToCurrentWorkOnly()
{
    const QString job = jobFile();
    const QString json = jsonPath();
    QVERIFY(saveJobCheckpoint(json, stored(job, JobCheckpoint::State::Interrupted), nullptr));
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.positionReported(std::nullopt, Numeric::Position{ 5, 10, -1 });
    recovery.findNearestToCurrent(true);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    QVERIFY(recovery.nearest().isEmpty());
    recovery.setCoordinateSystem(55);
    recovery.findNearestToCurrent(true);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    QVERIFY(!recovery.nearest().isEmpty());
    QCOMPARE(recovery.nearest().first().toMap().value(QStringLiteral("line")).toInt(), 9);
}

void TestRecoveryfacade::nearestWithoutPosition()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.setSelectedFile(jobFile());
    recovery.findNearestToCurrent(false);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    QVERIFY(recovery.nearest().isEmpty());
}

void TestRecoveryfacade::nearestNewerWins()
{
    const QString json = jsonPath();
    GrblJobRecovery recovery(json);
    recovery.setJobRules(grbl11JobRules());
    recovery.setSelectedFile(jobFile());
    recovery.positionReported(std::nullopt, Numeric::Position{ 5, 0, -1 });
    recovery.findNearestToCurrent(false);
    recovery.positionReported(std::nullopt, Numeric::Position{ 5, 10, -1 });
    recovery.findNearestToCurrent(false);
    QTRY_VERIFY_WITH_TIMEOUT(!recovery.searching(), 3000);
    QVariantList nearest = recovery.nearest();
    QVERIFY(!nearest.isEmpty());
    QVariantMap first = nearest.first().toMap();
    QVERIFY(first.contains(QStringLiteral("line")));
    QCOMPARE(first.value(QStringLiteral("line")).toInt(), 9);
    QTest::qWait(200);
    nearest = recovery.nearest();
    QVERIFY(!nearest.isEmpty());
    first = nearest.first().toMap();
    QVERIFY(first.contains(QStringLiteral("line")));
    QCOMPARE(first.value(QStringLiteral("line")).toInt(), 9);
}

int main(int argc, char **argv)
{
    // GrblEngine reads and writes under the user's data and config folders: keep them in a
    // temporary one.
    QTemporaryDir home;
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.filePath(QStringLiteral("data"))));
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(home.filePath(QStringLiteral("config"))));
    QGuiApplication app(argc, argv);
    TestRecoveryfacade test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_recoveryfacade.moc"
