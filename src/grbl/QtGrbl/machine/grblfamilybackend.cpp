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

#include "grblfamilybackend.h"

#include "../JobControl/grblgcodestatistics.h"
#include "../JobControl/grbljobresume.h"
#include "../ProbeControl/grblgcodecompensator.h"
#include "../grblserial.h"
#include "grbldialects.h"
#include "grblparsers.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QEventLoop>
#include <QFile>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
// 5Hz according to recomendation:
// https://github.com/gnea/grbl/wiki/Grbl-v1.1-Interface#status-reporting
constexpr int StatusUpdateInterval = 200;
// A feed hold decelerates within seconds. Should GRBL never report the stop
// (no status replies), reset anyway: the user asked for the motion to end.
constexpr int StopTimeout = 10000;
// Closing the app waits this long for a hold to complete, so it can reset
// the held job out of GRBL's planner before the port closes.
constexpr int ShutdownStopTimeout = 3000;
// Each streamed line must be acknowledged within this time while the machine
// runs; each held status report restarts it and a G4 dwell adds its own length.
constexpr int LineTimeout = 300000;
// A snapshot query must be answered within this time.
constexpr int QueryTimeout = 10000;
// $I and the enumerations answer at once in Idle or Alarm: silent this long (each
// reply line restarts it) while status reports still come, the line's newline was lost.
constexpr int IdentifyTimeout = 3000;
// GRBL acknowledges a line once it is planned, not run: up to this many lines
// before it wait in the planner (BLOCK_BUFFER_SIZE - 1 in GRBL 1.1h).
constexpr qsizetype PlannedLines = 15;

// The number of the file's last line that is not blank.
int lastSourceLine(const QList<QByteArray> &lines)
{
    qsizetype count = lines.size();
    while (count > 0 && lines[count - 1].trimmed().isEmpty())
        --count;
    return int(count);
}

QString mapMismatch()
{
    return QtGrbl::GrblFamilyBackend::tr("Stored map belongs to a different work offset; "
                                         "probe again or select the matching frame");
}

// Seconds of the G4 dwell in a cleaned G-code line, or 0. GRBL 1.1 reads P as
// seconds.
double dwellSeconds(const QByteArray &line)
{
    static const QRegularExpression dwell("G0*4(?![0-9.])",
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression seconds("P([0-9]*\\.?[0-9]+)",
                                            QRegularExpression::CaseInsensitiveOption);
    const auto text = QString::fromLatin1(line).remove(' ');
    if (!dwell.match(text).hasMatch())
        return 0;
    const auto match = seconds.match(text);
    return match.hasMatch() ? match.captured(1).toDouble() : 0;
}
// A cleaned G-code line with M2 or M30 (program end), which waits for all
// planned motion before its ok (protocol_buffer_synchronize() in gcode.c).
bool endsProgram(const QByteArray &line)
{
    static const QRegularExpression end("M0*(2|30)(?![0-9.])",
                                        QRegularExpression::CaseInsensitiveOption);
    return !line.startsWith('$') && end.match(QString::fromLatin1(line).remove(' ')).hasMatch();
}
// The identification's queries: $I and grblHAL's enumerations.
bool isIdentifyQuery(const QByteArray &command)
{
    const auto line = command.trimmed();
    return line == "$I" || line == "$EA" || line == "$EE" || line == "$EG" || line == "$ES";
}

bool sameParameters(const QtGrbl::MachineParameters &a, const QtGrbl::MachineParameters &b)
{
    return a.reportInches == b.reportInches && a.softLimits == b.softLimits
            && a.homingEnabled == b.homingEnabled
            && a.homingDirectionMask == b.homingDirectionMask
            && a.homingSeekRate == b.homingSeekRate && a.stepsPerMm == b.stepsPerMm
            && a.maxRate == b.maxRate && a.maxTravel == b.maxTravel;
}
} // namespace

namespace QtGrbl {

GrblFamilyBackend::GrblFamilyBackend(QObject *parent)
    : MachineBackend(parent),
      // Children all, so that moveToThread() takes them along.
      m_operationTimeout(this),
      m_silenceTimeout(this),
      m_identifyTimeout(this),
      m_stopTimeout(this),
      m_statusTimer(this),
      m_serial(new GrblSerial(this)),
      m_probeSession(std::make_unique<GrblProbeSession>(this)),
      m_positionTracker(std::make_unique<GrblPositionTracker>(this)),
      m_jog([this](const QByteArray &command,
                   CommandPriority priority) { send(command, priority); },
            [this](const QByteArray &line) {
                return m_serial->withdrawQueuedLine(line);
            })
{
    m_statusTimer.setInterval(StatusUpdateInterval);
    m_statusTimer.setSingleShot(false);
    connect(&m_statusTimer, &QTimer::timeout, this,
            [this] { send(QByteArray("?"), CommandPriority::Realtime); });
    m_operationTimeout.setSingleShot(true);
    connect(&m_operationTimeout, &QTimer::timeout, this, [this] {
        const bool querying = acquiringSnapshot();
        abortOperation(tr("Controller response timed out"));
        // A snapshot query left unanswered keeps the transport Busy. If GRBL
        // still answers status, the query's newline was lost: complete the
        // line so its reply arrives (on the next status reply). A reset
        // would also free it but clears the G92 offset (gc_init()).
        if (querying && m_serial->status() == GrblSerial::Status::Busy) {
            m_resyncing = true;
            send(QByteArray("?"), CommandPriority::Realtime);
        }
    });
    m_identifyTimeout.setSingleShot(true);
    m_identifyTimeout.setInterval(IdentifyTimeout);
    connect(&m_identifyTimeout, &QTimer::timeout, this, [this] {
        // Resynchronised as a timed-out snapshot query is: the next Idle or Alarm
        // report completes the line, and its ok ends the step's command.
        if ((m_identifyStep == IdentifyStep::BuildInfo
             || m_identifyStep == IdentifyStep::Enumerations)
            && m_serial->status() == GrblSerial::Status::Busy) {
            m_resyncing = true;
            send(QByteArray("?"), CommandPriority::Realtime);
        }
    });
    m_silenceTimeout.setSingleShot(true);
    connect(&m_silenceTimeout, &QTimer::timeout, this,
            [this] { abortOperation(tr("Controller response timed out")); });
    m_stopTimeout.setSingleShot(true);
    connect(&m_stopTimeout, &QTimer::timeout, this, [this] {
        qWarning() << "No stopped state reported after the feed hold; resetting anyway";
        resetStoppedMachine();
    });

    auto *probe = m_probeSession.get();
    connect(probe, &GrblProbeSession::commandRequested, this, [this](const QByteArray &command) {
        if (m_operation == Operation::Probe) {
            m_sessionCommands = true;
            m_serial->sendOwnedCommand(this, command);
        }
    });
    connect(probe, &GrblProbeSession::abortRequested, this,
            [this] { abortOperation(m_probeSession->error()); });
    // The new offset shows in the next status (WCO) and $# reads.
    connect(probe, &GrblProbeSession::zeroSet, this, &GrblFamilyBackend::finishOperation);
    connect(probe, &GrblProbeSession::endedWithError, this,
            [this] { endOperationWithError(m_probeSession->error()); });
    // The map is with GrblProbeController (scanCompleted) before this.
    connect(probe, &GrblProbeSession::completed, this, &GrblFamilyBackend::finishOperation);

    // A found zero is a machine position: it goes when positions do. The map
    // goes when the job it was for may have been disturbed.
    auto *tracker = m_positionTracker.get();
    connect(tracker, &GrblPositionTracker::positionLost, probe, &GrblProbeSession::forgetZero);
    connect(tracker, &GrblPositionTracker::homingCompleted, probe,
            &GrblProbeSession::forgetZero);
    connect(tracker, &GrblPositionTracker::compensationLost, probe,
            [probe] { probe->setCompensation(false); });
    connect(tracker, &GrblPositionTracker::referenceChanged, this, [this] {
        emit referenceChanged(m_positionTracker->homed(), m_positionTracker->homingEnabled());
    });

    auto *serial = m_serial;
    connect(serial, &GrblSerial::controllerRebooted, m_positionTracker.get(),
            &GrblPositionTracker::controllerRebooted);
    // A reboot may bring other firmware: identify again, ahead of the banner's refresh
    // (receiveReply()). A reset of ours or an alarm's keeps the firmware and the identity.
    connect(serial, &GrblSerial::controllerRebooted, this,
            [this] { setIdentifyStep(IdentifyStep::Pending); });
    connect(serial, &GrblSerial::commandFinished, this, &GrblFamilyBackend::commandFinished);
    connect(serial, &GrblSerial::isConnectedChanged, this, [this] {
        if (!connected()) {
            m_resyncing = false;
            m_settingsPending = false;
            abortOperation(tr("Serial port disconnected"), false,
                           JobInterruption::Disconnected);
            endStop();
            m_state.clear();
            m_modalOutputs.reset();
            m_refreshedOutputs.reset();
            m_jog.reset();
            m_positionTracker->disconnected();
            forgetConnection();
        }
        updatePolling(); // Polls only while connected.
        emit connectedChanged(connected());
    });
    connect(serial, &GrblSerial::queueCleared, this, [this] {
        m_jog.discarded();
        m_refreshedOutputs.reset(); // A queued $G is gone: the next A: asks again.
        updatePolling();
        if (busy())
            abortOperation(tr("Command queue cleared"));
        // A $I or an enumeration still queued is gone with the queue: identify again on
        // the next Idle or Alarm report.
        if (m_identifyStep == IdentifyStep::BuildInfo
            || m_identifyStep == IdentifyStep::Enumerations) {
            setIdentifyStep(IdentifyStep::Pending);
            clearEnumerations();
        }
    });
    connect(serial, &GrblSerial::replyReceived, this, &GrblFamilyBackend::receiveReply);
    // The console's records; a status request goes out as a bare '?'.
    connect(serial, &GrblSerial::commandSent, this, [this](const QByteArray &command) {
        if (identifying() && isIdentifyQuery(command))
            m_identifyTimeout.start();
        emit commandSent(command, command == "?");
    });
    connect(serial, &GrblSerial::statusChanged, this, [this](GrblSerial::Status status) {
        emit transportStatusChanged(TransportStatus(status));
    });
    connect(serial, &GrblSerial::errorCodeChanged, this, &MachineBackend::errorCodeChanged);
    connect(serial, &GrblSerial::alarmCodeChanged, this, &MachineBackend::alarmCodeChanged);
    applyCapabilities(m_dialect->capabilities({ }));
}

GrblFamilyBackend::~GrblFamilyBackend()
{
    if (busy())
        abortOperation(tr("Engine shutting down"), false, JobInterruption::AppClosing);
    // Nobody is left to send the reset: leave a moving machine in its feed hold,
    // where it keeps its position.
    endStop();
    // The serial, a child, closes its port when deleted after this: nothing here hears it.
    m_serial->disconnect(this);
}

bool GrblFamilyBackend::connected() const
{
    return m_serial->isConnected();
}

void GrblFamilyBackend::send(const QByteArray &command, CommandPriority priority)
{
    m_serial->sendCommand(command, priority);
}

void GrblFamilyBackend::shutdown()
{
    if (!connected())
        return;
    m_jog.reset();
    // Planned motion a hold would leave queued in GRBL: sent session lines
    // (not the $$/$G/$# queries before them), a console move, Return to 0.
    const bool planned = (busy() && m_sessionCommands) || stopping()
            || machineState() == MachineState::Run;
    if (busy())
        abortOperation(tr("Application closing"), false, JobInterruption::AppClosing);
    if (planned) {
        if (!stopping()) {
            m_serial->clearCommandQueue();
            m_serial->claim(this);
            beginStop();
        }
        // A held GRBL keeps the rest of the job planned, and a later Resume
        // would run it. Wait a little for the hold to complete, so the stop
        // can reset it; still decelerating, leave it held: a reset now would
        // lose the position.
        QEventLoop wait;
        QTimer deadline;
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, &wait, &QEventLoop::quit);
        QTimer check;
        connect(&check, &QTimer::timeout, &wait, [this, &wait] {
            if (!stopping() || !connected())
                wait.quit();
        });
        deadline.start(ShutdownStopTimeout);
        check.start(20);
        wait.exec();
    } else if (machineState() == MachineState::Jog) {
        // A hold cancels a jog and flushes the planner (protocol.c).
        send(QByteArray("!"), CommandPriority::Realtime);
    }
    endStop(); // No reset now: nobody is left to wait for the hold.
    if (connected())
        m_serial->flushAndDisconnect(500);
}

// The parameters are kept only once nothing else runs: a refused start must
// not change those of the operation in progress.
void GrblFamilyBackend::startFile(const QString &path, double maximumSegmentLength,
                                  const JobStart &start)
{
    if (!mayBeginOperation())
        return;
    m_jobPath = path;
    m_maximumSegmentLength = maximumSegmentLength;
    m_jobStart = start;
    beginOperation(Operation::StartFile);
}

void GrblFamilyBackend::startProbing(const ProbeSettings &settings)
{
    if (!mayBeginOperation(true))
        return;
    m_probeSettings = settings;
    beginOperation(Operation::StartProbe);
}

void GrblFamilyBackend::findZero(const ProbeSettings &settings)
{
    if (!mayBeginOperation(true))
        return;
    m_probeSettings = settings;
    beginOperation(Operation::StartZero);
}

void GrblFamilyBackend::travel(const QList<JogRequest> &steps,
                               const QList<Numeric::Position> &targets)
{
    if (!mayBeginOperation(true))
        return;
    if (steps.size() != TravelSteps || targets.size() != TravelSteps) {
        setError(tr("The travel could not be planned"));
        return;
    }
    m_travelLines.clear();
    // Acknowledgements are matched against the lines as sent.
    for (const auto &step : steps)
        m_travelLines.append(grblLine(GrblParsers::formatJog(step)));
    m_travelTargets = targets;
    beginOperation(Operation::StartTravel);
}

bool GrblFamilyBackend::mayBeginOperation(bool needsIdle)
{
    if (busy()) {
        setError(tr("An operation is already active"));
        return false;
    }
    if (stopping()) {
        setError(tr("Wait until the machine has stopped"));
        return false;
    }
    // A held or moving GRBL would queue the snapshot's $$ unanswered. An unknown
    // state is left to the snapshot's own status query.
    const auto state = machineState();
    if (needsIdle && state != MachineState::Invalid && state != MachineState::Idle) {
        setError(tr("The machine must be idle"));
        return false;
    }
    return true;
}

void GrblFamilyBackend::cancelOperation()
{
    if (busy())
        abortOperation(tr("Operation cancelled"), false, JobInterruption::Stopped);
}

void GrblFamilyBackend::setError(const QString &error)
{
    m_error = error;
    emit errorChanged(m_error);
}

void GrblFamilyBackend::setJobIndex(qsizetype index)
{
    m_jobIndex = index;
    emit jobProgressChanged(jobProgress());
    emit jobEstimateChanged(jobDoneSeconds(), jobTotalSeconds());
    updateJobLines();
}

double GrblFamilyBackend::jobDoneSeconds() const
{
    if (m_jobSeconds.isEmpty())
        return 0;
    // The last ok ends the job: everything planned has run.
    if (m_jobIndex >= m_jobSeconds.size())
        return m_jobSeconds.last();
    const auto run = std::max<qsizetype>(m_jobIndex - PlannedLines, 0);
    return run > 0 ? m_jobSeconds[run - 1] : 0;
}

// Estimated time done of the total; lines done of all when nothing is timed.
double GrblFamilyBackend::jobProgress() const
{
    const double total = jobTotalSeconds();
    if (std::isfinite(total) && total > 0)
        return jobDoneSeconds() / total;
    return m_job.isEmpty() ? 0 : double(m_jobIndex) / m_job.size();
}

GrblActivity::Activity GrblFamilyBackend::startActivity(Operation operation)
{
    switch (operation) {
    case Operation::StartFile:
        return GrblActivity::Job;
    case Operation::StartProbe:
        return GrblActivity::ProbeGrid;
    case Operation::StartZero:
        return GrblActivity::FindZero;
    case Operation::StartTravel:
        return GrblActivity::GoToPosition;
    case Operation::None:
    case Operation::Probe:
    case Operation::Stream:
    case Operation::Finish:
    case Operation::Travel:
        break;
    }
    Q_ASSERT_X(false, "GrblFamilyBackend::startActivity", "not an operation's first step");
    return GrblActivity::None;
}

void GrblFamilyBackend::beginOperation(Operation operation)
{
    Q_ASSERT(!busy() && !stopping()); // mayBeginOperation()
    if (operation == Operation::StartFile && m_jobPath.isEmpty()) {
        setError(tr("Select a G-code file first"));
        return;
    }
    // GrblProbeSession::begin() checks it again against the snapshot.
    if (operation == Operation::StartProbe && !m_probeSession->zeroFound()) {
        setError(tr("Run Find Z 0 before probing the grid"));
        return;
    }
    if (!m_serial->acquire(this)) {
        setError(tr("Connect to an idle controller with an empty command queue first"));
        return;
    }
    setError({ });
    m_snapshot = { };
    m_snapshot.axisCount = m_axisCount;
    m_snapshotStep = SnapshotStep::Settings;
    m_sessionCommands = false;
    m_job.clear();
    m_jobSourceLines.clear();
    m_ackedLine = 0;
    m_resumeLine = 0;
    m_jobSeconds.clear();
    // Progress first: the panel must not show the last job's progress for
    // the new operation.
    setJobIndex(0);
    m_operation = operation;
    emit activityChanged(startActivity(operation));
    m_operationTimeout.start(QueryTimeout);
    m_serial->sendOwnedCommand(this, "$$");
}

void GrblFamilyBackend::receiveOperationResponse(const GrblResponse &reply)
{
    if (!busy())
        return;
    watchResponse(reply);
    using Kind = GrblResponse::Kind;
    if (reply.is(Kind::Alarm) || reply.is(Kind::Error) || reply.is(Kind::Banner)) {
        const JobInterruption kind = reply.is(Kind::Alarm)
                ? JobInterruption::ControllerAlarm
                : reply.is(Kind::Banner) ? JobInterruption::ControllerReset
                                         : JobInterruption::ControllerError;
        abortOperation(tr("Controller interrupted the operation: %1")
                               .arg(QString::fromLatin1(reply.line())),
                       !reply.is(Kind::Error), kind);
        return;
    }
    if (acquiringSnapshot()) {
        QString error;
        if (!m_snapshot.consume(reply.raw(), &error)) {
            abortOperation(error);
            return;
        }
        if (m_snapshotStep == SnapshotStep::Status && reply.is(Kind::Status)) {
            if (!m_snapshot.ready()) {
                abortOperation(tr("A complete, idle machine snapshot is required"));
                return;
            }
            prepareOperation();
        }
    } else if (m_operation == Operation::Probe) {
        m_probeSession->receiveResponse(reply);
    } else if (m_operation == Operation::Travel && reply.is(Kind::Status)) {
        receiveTravelStatus(reply);
    } else if (m_operation == Operation::Finish && reply.is(Kind::Status)
               && stateOf(reply) == MachineState::Idle) {
        finishOperation();
    }
}

void GrblFamilyBackend::commandFinished(const QByteArray &command, bool success)
{
    // A resync completes a line whose newline was lost; a line that finished was not: the
    // newline would go to the next query, and its extra ok acknowledge a later line.
    m_resyncing = false;
    m_positionTracker->commandAcknowledged(command, success);
    m_jog.acknowledged(command, success);
    // A failure discards the queue, a $G asked for an A: too.
    if (!success)
        m_refreshedOutputs.reset();
    updatePolling();
    // A refused $$ (error:8, or failed by an alarm) read nothing: the next
    // reset banner asks again.
    if (success && command.trimmed() == "$$" && std::exchange(m_settingsPending, false))
        emit settingsLoaded();
    if (m_identifyStep == IdentifyStep::BuildInfo) {
        // A refused $I identifies with no build info, not asked again; any other failure
        // discarded the queue, the $I with it.
        // An alarm also fails the $I it interrupts: asked again once unlocked (the
        // unlock's reset banner), only an error: reply refuses it.
        const bool interrupted = !success && m_serial->status() == GrblSerial::Status::Alarm;
        if (command.trimmed() == "$I" && !interrupted)
            finishIdentify();
        else if (!success)
            setIdentifyStep(IdentifyStep::Pending);
    } else if (m_identifyStep == IdentifyStep::Enumerations) {
        // A refused enumeration ends them with what was read; any other failure discarded
        // them from the queue. An alarm fails the one it interrupts: all of them are read
        // again once unlocked, as an interrupted $I is.
        const bool enumeration = !m_enumerations.isEmpty()
                && command.trimmed() == m_enumerations.constFirst();
        const bool interrupted = !success && m_serial->status() == GrblSerial::Status::Alarm;
        if (enumeration && !interrupted) {
            m_enumerations.removeFirst();
            if (!success || m_enumerations.isEmpty())
                finishEnumerations();
        } else if (!success) {
            setIdentifyStep(IdentifyStep::Pending);
            clearEnumerations();
        }
    }
    // A refused setting write discarded the queued rest of an Apply, its $$
    // included: the settings stored before it would stay shown as changed.
    static const QRegularExpression SettingWrite(QStringLiteral("^\\$\\d+="));
    if (!success && m_settingsPending
        && SettingWrite.match(QString::fromLatin1(command.trimmed())).hasMatch()) {
        requestSettings();
    }
    if (!busy()) {
        // A G-code line may change modal state (units, plane, offsets...). '$'
        // lines do not, and excluding them keeps $G and jogs from re-triggering.
        // $H runs the $N startup lines after homing (system.c), which may.
        const auto line = command.trimmed();
        if (success && !line.isEmpty() && (!line.startsWith('$') || grblHomingLine(line)))
            refreshGCodeState();
        return;
    }
    if (!success) {
        abortOperation(tr("Controller rejected a command: %1")
                           .arg(QString::fromLatin1(command.trimmed())));
        return;
    }
    if (acquiringSnapshot()) {
        // The query each step waits for, and the next one to send.
        static constexpr QByteArrayView Queries[] = { "$$", "$G", "$#" };
        const auto step = int(m_snapshotStep);
        if (m_snapshotStep == SnapshotStep::Status || command.trimmed() != Queries[step]) {
            abortOperation(tr("Unexpected acknowledgement while acquiring machine state"));
            return;
        }
        m_snapshotStep = SnapshotStep(step + 1);
        if (m_snapshotStep != SnapshotStep::Status) {
            m_serial->sendOwnedCommand(this, Queries[step + 1].toByteArray());
        } else {
            send(QByteArray("?"), CommandPriority::Realtime);
        }
    } else if (m_operation == Operation::Probe) {
        m_probeSession->commandFinished(command, success);
    } else if (m_operation == Operation::Travel) {
        if (m_travelProgress == TravelProgress::Planned
            || command.trimmed() != m_travelLines[int(m_travelStep)]) {
            abortOperation(tr("Unexpected acknowledgement while travelling"));
            return;
        }
        m_travelProgress = TravelProgress::Planned;
        // The step ends on an Idle report at its target.
        send(QByteArray("?"), CommandPriority::Realtime);
    } else if (m_operation == Operation::Stream) {
        if (m_jobIndex >= m_job.size() || command.trimmed() != m_job[m_jobIndex]) {
            abortOperation(tr("Unexpected acknowledgement while streaming"));
            return;
        }
        setJobIndex(m_jobIndex + 1);
        sendNextLine();
    }
}

void GrblFamilyBackend::prepareOperation()
{
    m_operationTimeout.stop();
    if (m_operation == Operation::StartProbe || m_operation == Operation::StartZero) {
        const bool zero = m_operation == Operation::StartZero;
        m_operation = Operation::Probe; // Still busy.
        startWatch();
        if (!(zero ? m_probeSession->beginFindZero(m_probeSettings, m_snapshot)
                   : m_probeSession->begin(m_probeSettings, m_snapshot)))
            abortOperation(m_probeSession->error());
        return;
    }
    if (m_operation == Operation::StartTravel) {
        prepareTravel();
        return;
    }
    prepareJob();
}

void GrblFamilyBackend::prepareTravel()
{
    // The raise keeps the XY the travel was planned from: the machine must
    // still be there.
    const auto &start = m_travelTargets[int(TravelStep::Raise)];
    for (int axis = 0; axis < 2; ++axis) {
        if (!m_snapshot.machineAt(axis, start[axis])) {
            abortOperation(tr("The machine moved since the travel was planned"));
            return;
        }
    }
    m_operation = Operation::Travel; // Still busy.
    m_travelStep = TravelStep::Raise;
    startWatch();
    sendTravelStep();
}

// Jogs, not G-code: GRBL refuses any G-code line while it jogs (error:9), so
// there is no G4 P0 barrier; a status report shows when a step is done.
void GrblFamilyBackend::sendTravelStep()
{
    const auto &line = m_travelLines[int(m_travelStep)];
    m_travelProgress = TravelProgress::AwaitingOk;
    m_lineTimeout = LineTimeout;
    startLineTimeout();
    // The sequencer owns the jog's cancel: one 0x85, once GRBL has the line.
    m_jog.track(line);
    m_serial->sendOwnedCommand(this, line);
}

void GrblFamilyBackend::receiveTravelStatus(const GrblResponse &reply)
{
    // The snapshot's parser: MPos or WPos (with the $# offsets), in $13 units.
    QString error;
    if (!m_snapshot.consume(reply.raw(), &error)) {
        abortOperation(error);
        return;
    }
    // A report sent before the ok may still say Idle where the jog started.
    if (stateOf(reply) != MachineState::Idle
        || m_travelProgress == TravelProgress::AwaitingOk) {
        return;
    }
    const auto &target = m_travelTargets[int(m_travelStep)];
    for (int axis = 0; axis < 3; ++axis) {
        if (m_snapshot.machineAt(axis, target[axis]))
            continue;
        // Idle away from the target after the ok: a hold, a door or a jog
        // cancel stopped it. GRBL is idle; nothing to cancel.
        endOperationWithError(tr("The machine stopped before reaching the position"));
        return;
    }
    if (m_travelStep == TravelStep::Move) {
        finishOperation();
        return;
    }
    m_travelStep = TravelStep::Move;
    sendTravelStep();
}

void GrblFamilyBackend::prepareJob()
{
    QFile file(m_jobPath);
    if (!file.open(QFile::ReadOnly)) {
        abortOperation(tr("Unable to read G-code file"));
        return;
    }
    if (file.size() > GrblMaximumJobFileSize) {
        abortOperation(tr("G-code file is too large or cannot be rewound"));
        return;
    }
    const auto program = file.readAll();
    if (file.error() != QFile::NoError) {
        abortOperation(tr("Unable to read G-code file"));
        return;
    }
    if (!m_jobStart.expectedSha256.isEmpty()
        && QCryptographicHash::hash(program, QCryptographicHash::Sha256).toHex()
                != m_jobStart.expectedSha256) {
        abortOperation(tr("The G-code file changed since it was checked"));
        return;
    }
    const auto lines = grblLines(program);
    m_jobReport = { };
    m_jobReport.path = m_jobPath;
    m_jobReport.sourceLines = lastSourceLine(lines);
    m_jobReport.coordinateSystem = m_snapshot.coordinateSystem;
    const int wcs = MachineSnapshot::wcsIndex(m_snapshot.coordinateSystem);
    if (wcs >= 0)
        m_jobReport.wcsOffset = m_snapshot.wcsOffsets[wcs];
    m_jobReport.g92 = m_snapshot.g92Offset();
    m_jobReport.tlo = m_snapshot.toolLengthOffset;
    m_jobReport.homed = m_positionTracker->homed();
    m_jobReport.compensated = m_probeSession->compensating();
    m_jobReport.dialectId = m_dialect->id();
    m_jobReport.recovery = m_jobStart.isRecovery();
    if (m_jobStart.isRecovery()) {
        if (!prepareRecovery(program, lines))
            return;
    } else if (m_probeSession->compensating()) {
        // Adopts a pending re-bind (design 2026-12-20 §5.8).
        if (!m_probeSession->matchCompensation(m_snapshot)) {
            abortOperation(mapMismatch());
            return;
        }
        if (!appendCompensated(program, m_snapshot, std::nullopt, 0))
            return;
    } else if (!appendPlain(lines, 0, 0, { })) {
        return;
    }
    // GRBL acknowledges the last line once planned, before the cycle starts,
    // and a status reply queued meanwhile still says Idle. A dwell waits for
    // all planned motion (mc_dwell()), so its ok means the job has run. A
    // program end (M2/M30) waits for it as well; a dwell after it would
    // replace its program-flow state in $G.
    if (m_job.isEmpty() || !endsProgram(m_job.last())) {
        m_job.append("G4 P0");
        m_jobSourceLines.append(0);
    }
    // Timed as sent (compensated or not), from the machine's modal state.
    GCodeStatisticsBuilder estimate;
    estimate.setJobRules(m_capabilities.job);
    estimate.setStart(m_snapshot);
    estimate.setRapidRates(m_snapshot.maxRate);
    m_jobSeconds.reserve(m_job.size());
    double seconds = 0;
    for (const auto &line : std::as_const(m_job)) {
        estimate.addLine(line);
        seconds = Numeric::saturatingSum(seconds, estimate.lastLineSeconds());
        m_jobSeconds.append(seconds);
    }
    m_operation = Operation::Stream; // Still busy.
    startWatch();
    emit jobStarted(m_jobReport);
    sendNextLine();
}

// Already cleaned as GrblSerial will send them, empty lines dropped.
bool GrblFamilyBackend::appendPlain(const QList<QByteArray> &lines, qsizetype first,
                                    int prefixedLine, const QByteArray &prefix)
{
    for (qsizetype i = first; i < lines.size(); ++i) {
        const int sourceLine = int(i) + 1;
        const auto &raw = sourceLine == prefixedLine ? prefix + lines[i] : lines[i];
        // As GrblSerial will send it: no comments, no realtime bytes. A line
        // holding only a comment is left empty; GRBL would only answer it
        // "ok", so skip it.
        const auto line = grblLine(raw);
        if (grblJobLineSkipped(line))
            continue;
        if (GrblParsers::jobLineRefused(raw, line, m_capabilities.job)
            || m_job.size() >= GrblMaximumJobLines) {
            abortOperation(tr("G-code line/output size limit exceeded"));
            return false;
        }
        m_job.append(line);
        m_jobSourceLines.append(sourceLine);
    }
    return true;
}

// program's line n is the file's line n + lineOffset.
bool GrblFamilyBackend::appendCompensated(const QByteArray &program, const MachineSnapshot &frame,
                                          const std::optional<GCodeModalState> &start,
                                          int lineOffset)
{
    const auto &compensation = m_probeSession->compensation();
    GCodeCompensator::Options options;
    options.rules = m_capabilities.job;
    options.referenceZ = compensation.referenceZ;
    options.maximumSegmentLength = m_maximumSegmentLength;
    options.start = start;
    QByteArrayList output;
    QList<int> sourceLines;
    QString error;
    if (!GCodeCompensator::transform(program, compensation.map, frame, options, output, error,
                                     &sourceLines)) {
        abortOperation(error);
        return false;
    }
    if (m_job.size() + output.size() > GrblMaximumJobLines) {
        abortOperation(tr("G-code line/output size limit exceeded"));
        return false;
    }
    for (qsizetype i = 0; i < output.size(); ++i) {
        // Acknowledgements are matched against the lines as sent.
        const auto line = grblLine(output[i]);
        if (line.isEmpty())
            continue;
        m_job.append(line);
        m_jobSourceLines.append(sourceLines[i] > 0 ? sourceLines[i] + lineOffset : 0);
    }
    return true;
}

bool GrblFamilyBackend::prepareRecovery(const QByteArray &program,
                                        const QList<QByteArray> &lines)
{
    // Restoring the frame past line 1 relies on machine coordinates (design §6.1).
    if (m_jobStart.isResume() && m_positionTracker->homingEnabled()
        && !m_positionTracker->homed()) {
        abortOperation(tr("Home the machine ($H) first"));
        return false;
    }
    const bool compensating = m_probeSession->compensating();
    ResumeContext context;
    context.machineKnown = true;
    context.snapshot = m_snapshot;
    context.homed = m_positionTracker->homed();
    if (compensating) {
        context.map = &m_probeSession->compensation().map;
        context.referenceZ = m_probeSession->compensation().referenceZ;
    }
    const auto plan = planResume(program, m_capabilities.job, m_jobStart, context);
    if (!plan.valid) {
        abortOperation(plan.error);
        return false;
    }
    // Against the frame the preamble restores; adopts a pending re-bind (§5.8).
    if (compensating && !m_probeSession->matchCompensation(plan.entrySnapshot)) {
        abortOperation(mapMismatch());
        return false;
    }
    m_jobReport.startLine = plan.startLine;
    if (m_jobStart.coordinateSystem != 0) {
        m_jobReport.coordinateSystem = m_jobStart.coordinateSystem;
        const int wcs = MachineSnapshot::wcsIndex(m_jobStart.coordinateSystem);
        m_jobReport.wcsOffset = wcs >= 0 ? m_snapshot.wcsOffsets[wcs] : Numeric::Position{ };
    }
    m_jobReport.g92 = plan.lineOneG92;
    m_jobReport.tlo = plan.lineOneTlo;
    for (const auto &line : plan.preamble) {
        m_job.append(line);
        m_jobSourceLines.append(0);
    }
    const qsizetype first = plan.startLine - 1;
    if (!compensating)
        return appendPlain(lines, first, plan.prefixedLine, plan.prefix);
    // From line 1 the entry state is the restored frame's own (rule 0).
    const auto start = m_jobStart.isResume() ? std::optional(plan.entry) : std::nullopt;
    return appendCompensated(lines.mid(first).join('\n'), plan.entrySnapshot, start,
                             int(first));
}

void GrblFamilyBackend::updateJobLines()
{
    if (m_jobSourceLines.isEmpty())
        return;
    const auto sourceBefore = [this](qsizetype index) -> int {
        for (qsizetype i = index; i >= 0; --i) {
            if (m_jobSourceLines[i] != 0)
                return m_jobSourceLines[i];
        }
        return 0;
    };
    const int acked = sourceBefore(m_jobIndex - 1);
    int resume = sourceBefore(std::min(std::max<qsizetype>(m_jobIndex - PlannedLines, 0),
                                       m_jobSourceLines.size() - 1));
    if (resume == 0)
        resume = m_jobReport.startLine; // The line resumed (blank lines skipped forward).
    if (acked != m_ackedLine || resume != m_resumeLine) {
        m_ackedLine = acked;
        m_resumeLine = resume;
        emit jobLinesChanged(m_ackedLine, m_resumeLine);
    }
}

void GrblFamilyBackend::sendNextLine()
{
    if (m_jobIndex < m_job.size()) {
        const auto &line = m_job[m_jobIndex];
        // GRBL acknowledges a dwell when it ends.
        m_lineTimeout = LineTimeout + int(std::min(dwellSeconds(line), 86400.0) * 1000);
        startLineTimeout();
        // Homing runs without serving status requests: no silence check.
        const bool wasHoming = std::exchange(m_homing, grblHomingLine(line));
        if (m_homing)
            m_silenceTimeout.stop();
        else if (wasHoming) // Homing is over: GRBL serves status requests again.
            m_silenceTimeout.start(m_silenceLimit);
        m_sessionCommands = true;
        m_serial->sendOwnedCommand(this, line);
    } else {
        m_lineTimeout = LineTimeout;
        startLineTimeout();
        // Every line is acknowledged, so a homing cycle is over: GRBL serves
        // status requests again.
        m_homing = false;
        m_silenceTimeout.start(m_silenceLimit);
        // GRBL ok means accepted, not motion complete. Keep ownership until Idle.
        m_operation = Operation::Finish; // Still busy.
        send(QByteArray("?"), CommandPriority::Realtime);
    }
}

void GrblFamilyBackend::finishOperation()
{
    m_operationTimeout.stop();
    const bool job = streamingJob();
    m_operation = Operation::None;
    endWatch();
    m_serial->release(this);
    if (job)
        emit jobCompleted(); // Before the activity ends (machinebackend.h).
    emit activityChanged(GrblActivity::None);
    emit operationCompleted();
    refreshGCodeState(); // The job or probe session may have changed modes.
}

void GrblFamilyBackend::endOperationWithError(const QString &error)
{
    if (!busy())
        return;
    m_operationTimeout.stop();
    m_operation = Operation::None;
    endWatch();
    setError(error);
    m_serial->release(this);
    emit activityChanged(GrblActivity::None);
    refreshGCodeState(); // The session restored its modes; read them back.
}

void GrblFamilyBackend::abortOperation(const QString &reason, bool controllerStopped,
                                       JobInterruption kind)
{
    if (!busy())
        return;
    // Before the operation ends: a receiver reads the job's last lines first.
    if (streamingJob())
        emit jobInterrupted(kind, reason);
    const bool mayBeMoving = m_sessionCommands;
    const bool travelling = m_operation == Operation::Travel;
    m_operation = Operation::None;
    m_operationTimeout.stop();
    endWatch();
    if (m_probeSession->busy())
        m_probeSession->abort(reason);
    // Compensation stays enabled: the stop holds before it resets, so the
    // position survives, and Start checks the offsets again (matches()). A
    // lost position shows up as an ALARM: line, which disables it.
    setError(reason);
    if (travelling) {
        // A jog cancel (0x85) flushes the jog and leaves GRBL Idle where it
        // stopped, with its position: no hold and no reset. The $J= in
        // flight keeps its ok paired, so that the sequencer cancels it once
        // GRBL has it. An alarm or a reset has stopped GRBL already.
        m_serial->discardPendingCommands(true);
        if (!controllerStopped && m_serial->isConnected()) {
            m_jog.cancel(m_state);
            updatePolling(); // The cancel waits for a non-Jog report.
        }
        m_serial->release(this);
    } else {
        // An in-flight query still owns its eventual ok, even after cancellation.
        // Keep that acknowledgement paired; clear motion only when issuing reset.
        // A controller that has reset itself (its banner) or raised an alarm
        // has stopped and dropped its buffer: nothing to hold or reset.
        m_serial->discardPendingCommands(controllerStopped || !mayBeMoving);
        if (mayBeMoving && !controllerStopped && m_serial->isConnected())
            beginStop();
        else
            m_serial->release(this);
    }
    emit activityChanged(GrblActivity::None);
}

// GRBL acts on a soft reset (0x18) at once, from its serial interrupt, but on a
// feed hold ('!') only when its main loop next runs. A reset that arrives while
// the machine runs, jogs or is still decelerating raises ALARM:3 and kills the
// steppers mid-move, losing position (mc_reset() in motion_control.c). So hold
// first and reset once a status report shows the motion has stopped: the hold
// is complete (Hold:0), the door retract is done (Door:0/1), or nothing moves.
void GrblFamilyBackend::beginStop()
{
    m_stopState = machineState() == MachineState::Jog ? StopState::HoldingSawJog
                                                       : StopState::Holding;
    send(QByteArray("!"), CommandPriority::Realtime);
    updatePolling(); // A stop waits for a stopped report.
    m_stopTimeout.start(StopTimeout);
    send(QByteArray("?"), CommandPriority::Realtime);
}

void GrblFamilyBackend::receiveStopResponse(const GrblResponse &reply)
{
    if (!stopping())
        return;
    using Kind = GrblResponse::Kind;
    // The controller has reset already, or an alarm has stopped and locked
    // it: a reset now would only clear G92 and the tool length offset.
    if (reply.is(Kind::Banner) || reply.is(Kind::Alarm)) {
        endStop();
        return;
    }
    if (!reply.is(Kind::Status))
        return;
    const auto state = stateOf(reply);
    // These states persist until GRBL is told otherwise, so even a report
    // sent before the '!' is still true. Idle is not: a report already in
    // flight may precede motion. After '!' GRBL reaches Idle only when the
    // hold cancels a jog (protocol.c), so accept it only once Jog was seen.
    // An alarm stopped and locked GRBL already, as the ALARM: line says (which
    // may have been lost): a reset would clear G92 and the tool length
    // offset, and the position may be lost, so the map no longer applies.
    if (state == MachineState::Alarm) {
        m_positionTracker->alarmDuringStop();
        endStop();
        return;
    }
    if (state == MachineState::Jog)
        m_stopState = StopState::HoldingSawJog;
    // Stopped: the hold is complete (Hold:0), the door retract is done
    // (Door:0/1), or nothing moves (Check, Sleep), as the dialect says.
    const bool stopped = m_dialect->stoppedForReset(reply.stateName(), reply.subState());
    if (stopped || (state == MachineState::Idle && m_stopState == StopState::HoldingSawJog))
        resetStoppedMachine();
}

void GrblFamilyBackend::resetStoppedMachine()
{
    if (!stopping())
        return;
    if (connected()) {
        send(QByteArray("\x18"), CommandPriority::Realtime);
        m_positionTracker->expectOwnReset();
        // An alarm (e.g. ALARM:5 that aborted a probe) must survive the reset
        // banner until it is cleared; only replace other states.
        if (m_serial->status() != GrblSerial::Status::Alarm)
            m_serial->setStatus(GrblSerial::Status::Unknown);
    }
    endStop();
}

void GrblFamilyBackend::endStop()
{
    if (!stopping())
        return;
    m_stopState = StopState::None;
    m_stopTimeout.stop();
    updatePolling();
    m_serial->release(this);
}

// While probing or streaming the controller polls status, and every reply from
// GRBL restarts the silence watchdog. Hold and Door reports restart the
// per-command deadlines of the stream and the probe session: the machine
// waits for the user (M0, feed hold, safety door) and acknowledges nothing
// meanwhile, for as long as the hold lasts.
void GrblFamilyBackend::startWatch()
{
    updatePolling();
    m_homing = false;
    m_silenceTimeout.start(m_silenceLimit);
}

void GrblFamilyBackend::watchResponse(const GrblResponse &reply)
{
    if (!watching())
        return;
    // During homing nothing restarts it: a message line ([MSG:], [echo:])
    // would arm it for a cycle that serves no status request.
    if (!m_homing)
        m_silenceTimeout.start(m_silenceLimit);
    if (!reply.is(GrblResponse::Kind::Status))
        return;
    const auto state = stateOf(reply);
    // Hold and Door (and grblHAL's Tool): the machine waits with its motion planned.
    const bool held = m_dialect->holdsMotion(reply.stateName(), reply.subState());
    // GRBL holds the ok while its planner is full or for a syncing line
    // (M3/M5/G4/M0...), for as long as the machine moves. The line deadline
    // is for a lost ok, which leaves GRBL Idle: restart it while it moves.
    if (!held && m_operation != Operation::Probe
        && (state == MachineState::Run || state == MachineState::Jog
            || state == MachineState::Home)) {
        startLineTimeout();
    }
    if (!held)
        return;
    // Polled every 200 ms, a held machine keeps its deadline from running out;
    // when the hold ends the deadline has its full interval.
    if (m_operationTimeout.isActive())
        m_operationTimeout.start();
    if (m_operation == Operation::Probe)
        m_probeSession->holdReported();
}

void GrblFamilyBackend::startLineTimeout()
{
    m_operationTimeout.start(m_lineTimeout);
}

void GrblFamilyBackend::endWatch()
{
    m_silenceTimeout.stop();
    m_homing = false;
    updatePolling();
}

void GrblFamilyBackend::receiveReply(const GrblResponse &reply)
{
    using Kind = GrblResponse::Kind;
    emit responseReceived(reply.raw(), reply.is(Kind::Status));
    // Before the stop and the operation see it: whether a found zero or the
    // height map still apply.
    m_positionTracker->receiveReply(reply);
    // Before the operation sees it: a line that aborts the operation starts a
    // stop and must not also count as its stopped report.
    receiveStopResponse(reply);
    if (m_resyncing && (reply.is(Kind::Status) || reply.is(Kind::Banner))) {
        m_resyncing = false;
        // Only a GRBL that parses lines lost the query's newline. Held
        // (Hold/Door), asleep or waiting for planner space, it still has the
        // query and answers it later; a newline would add an ok for the next
        // command.
        const auto state = stateOf(reply);
        if (state == MachineState::Idle || state == MachineState::Alarm
            || state == MachineState::Check) {
            m_serial->resync();
        }
    }
    receiveOperationResponse(reply);
    switch (reply.kind()) {
    case Kind::Alarm:
        m_jog.reset();
        updatePolling();
        break;
    case Kind::Banner:
        m_jog.reset();
        updatePolling();
        // After a reset GRBL is Idle or Alarm: a state from before it (the Hold a
        // cancel resets) would refuse the next start. The queued $G below reads
        // the modal outputs again.
        m_state.clear();
        m_modalOutputs.reset();
        m_refreshedOutputs.reset();
        // Which firmware speaks, should its build info not say (design §6).
        m_banner = reply.line().toByteArray();
        // A $I or an enumeration in flight or queued is dropped with the queue. A reboot
        // (controllerRebooted, after this) identifies again in any case.
        if (m_identifyStep == IdentifyStep::BuildInfo
            || m_identifyStep == IdentifyStep::Enumerations) {
            setIdentifyStep(IdentifyStep::Pending);
            clearEnumerations();
        }
        // A reset restores GRBL's default modal state. GrblSerial clears its
        // queue for the welcome line after this signal, so query afterwards.
        // A reset also drops a $$ still queued (sent while GRBL was locked,
        // then unlocked by a reset): ask again if unanswered. An identification
        // goes first: the queries wait for it.
        QMetaObject::invokeMethod(
                this,
                [this] {
                    sendIdentify();
                    refreshGCodeState();
                    if (m_settingsPending && connected())
                        requestSettings();
                },
                Qt::QueuedConnection);
        break;
    case Kind::Status: {
        const auto status = GrblParsers::parseStatus(reply.line(), *m_dialect);
        emit statusReported(status);
        checkReportedOutputs(status);
        const auto state = reply.stateName();
        if (state != m_state)
            m_state = state.toByteArray();
        // Forward every report, including repeated Idle: a jog cancelled
        // between two 200 ms polls may never report Jog, so Cancelling relies
        // on the next fresh Idle report to confirm GRBL finished st_reset().
        m_jog.statusReported(state);
        updatePolling();
        // An identification deferred while the machine moved or an operation ran.
        sendIdentify();
        break;
    }
    case Kind::GCodeState:
        if (const auto state = GrblParsers::parseModalState(reply.line(), *m_dialect)) {
            // A modal change makes an earlier request stale: the same A: asks again.
            const auto outputs = state->outputs();
            if (!m_modalOutputs || *m_modalOutputs != outputs)
                m_refreshedOutputs.reset();
            m_modalOutputs = outputs;
            emit modalStateReported(*state);
        }
        break;
    case Kind::Setting:
        if (const auto setting = GrblParsers::parseSetting(reply.line()))
            receiveSetting(*setting);
        break;
    case Kind::Feedback:
        // $I's and the enumerations' replies come before their ok.
        if (identifying() && m_identifyTimeout.isActive())
            m_identifyTimeout.start();
        if (m_identifyStep == IdentifyStep::BuildInfo)
            m_buildInfo.append(reply.line().toByteArray());
        else if (m_identifyStep == IdentifyStep::Enumerations)
            receiveEnumeration(reply.line());
        break;
    default:
        break;
    }
}

void GrblFamilyBackend::receiveSetting(const SettingValue &setting)
{
    emit settingReported(setting);
    m_settingValues.insert(setting.id, setting.value);
    setParameters(m_dialect->parameters(m_settingValues));
}

void GrblFamilyBackend::setParameters(const MachineParameters &parameters)
{
    if (sameParameters(parameters, m_parameters))
        return;
    m_parameters = parameters;
    m_positionTracker->setParameters(m_parameters);
    emit parametersChanged(m_parameters);
}

void GrblFamilyBackend::hold()
{
    // In GRBL, '!' during Jog cancels the jog through the same st_reset() path
    // as 0x85; keep the sequencer in Cancelling (or CancelBeforeAck if the $J=
    // is still unacked) so no 0x85 is sent into st_reset() and Resume cannot
    // run a pre-ok jog uncancelled. Held status reports keep restarting
    // session deadlines.
    m_jog.hold(m_state);
    updatePolling();
    send(QByteArray("!"), CommandPriority::Realtime);
}

void GrblFamilyBackend::resume()
{
    if (stopping()) {
        // The cancel discarded the job; resuming would run what GRBL still
        // has planned, and the pending Ctrl-X could then hit a moving machine.
        setError(tr("Wait until the machine has stopped"));
        return;
    }
    // The deadlines restart when a status report shows the hold has ended.
    send(QByteArray("~"), CommandPriority::Realtime);
    subscribeStatusUpdate();
}

void GrblFamilyBackend::stop()
{
    // Stop claims the transport (blocking jogs) until its own reset finishes.
    // A travel's jog is cancelled by the sequencer instead (abortOperation()).
    if (m_operation != Operation::Travel) {
        m_jog.reset();
        updatePolling();
    }
    if (busy()) {
        abortOperation(tr("Operation stopped"), false, JobInterruption::Stopped);
        return;
    }
    // A console move or Return to 0: hold, then reset once stopped, as a
    // cancelled session does. M5/M0 would only run after the planned motion
    // (protocol_buffer_synchronize()), and 0x85 cancels only a jog.
    m_serial->clearCommandQueue();
    if (!stopping() && m_serial->isConnected()) {
        // Until the reset, nothing else may reach GRBL (endStop() releases).
        m_serial->claim(this);
        beginStop();
    }
}

void GrblFamilyBackend::reset()
{
    if (busy())
        abortOperation(tr("Controller reset"), false, JobInterruption::ControllerReset);
    endStop(); // The user's reset replaces the one awaiting the stop.
    m_jog.reset();
    updatePolling();
    m_positionTracker->userReset();
    send(QByteArray("\x18"), CommandPriority::Realtime);
}

void GrblFamilyBackend::refreshGCodeState()
{
    // Keep the displayed state until the reply replaces it.
    if (busy() || !connected())
        return;
    if (identifying())
        waitFor(Query::ModalState);
    else
        send(QByteArray("$G"), CommandPriority::Front);
}

void GrblFamilyBackend::subscribeStatusUpdate()
{
    m_pollingRequested = true;
    updatePolling();
}

void GrblFamilyBackend::unsubscribeStatusUpdate()
{
    m_pollingRequested = false;
    updatePolling();
}

// Polling runs while anyone needs it: the UI (connected), a session's
// watchdog, a stop waiting for its hold, or a jog cancel waiting for Idle.
// One ending must not stop it for the others. Called whenever one changes.
void GrblFamilyBackend::updatePolling()
{
    const bool cancellingJog = m_jog.state() == GrblJogSequencer::State::Cancelling;
    if (connected() && (m_pollingRequested || watching() || stopping() || cancellingJog)) {
        if (!m_statusTimer.isActive())
            m_statusTimer.start();
    } else {
        m_statusTimer.stop();
    }
}

void GrblFamilyBackend::requestSettings()
{
    m_settingsPending = true;
    // Read with the identified dialect's descriptors ($ES, read while identifying).
    if (identifying())
        waitFor(Query::Settings);
    else
        send(QByteArray("$$"), CommandPriority::Front);
}

void GrblFamilyBackend::cancelJog()
{
    m_jog.cancel(m_state);
    updatePolling();
}

// The transport, for the MachineBackend interface.

bool GrblFamilyBackend::connectPort(const QString &name)
{
    return m_serial->connectPortName(name);
}

void GrblFamilyBackend::disconnectPort()
{
    m_serial->disconnectPort();
}

bool GrblFamilyBackend::isConnected() const
{
    return connected();
}

TransportStatus GrblFamilyBackend::transportStatus() const
{
    return TransportStatus(m_serial->status());
}

int GrblFamilyBackend::errorCode() const
{
    return m_serial->errorCode();
}

int GrblFamilyBackend::alarmCode() const
{
    return m_serial->alarmCode();
}

void GrblFamilyBackend::clearError()
{
    m_serial->clearError();
}

void GrblFamilyBackend::clearAlarm()
{
    m_serial->clearAlarm();
}

void GrblFamilyBackend::sendConsoleCommand(const QString &command, CommandPriority priority)
{
    // GRBL's realtime commands typed on their own go out as realtime bytes:
    // inside a line grblLine() removes them.
    const auto trimmed = command.trimmed();
    if (trimmed == u"?" || trimmed == u"!" || trimmed == u"~") {
        m_serial->sendCommand(trimmed, CommandPriority::Realtime);
        return;
    }
    m_serial->sendCommand(command, priority);
}

void GrblFamilyBackend::sendLines(const QByteArrayList &lines, CommandPriority priority)
{
    m_serial->sendCommand(lines, priority);
}

void GrblFamilyBackend::setDialectChoice(const QString &choice)
{
    // The rules of a connection follow its identification.
    if (connected()) {
        qWarning() << "The dialect can only be chosen while disconnected";
        return;
    }
    m_dialectChoice = choice;
    forgetConnection();
}

// The connection's identity, settings and rules are gone: back to the
// choice's defaults (Auto: GRBL 1.1, the strictest), so offline views show
// them.
void GrblFamilyBackend::forgetConnection()
{
    setIdentifyStep(IdentifyStep::None);
    m_buildInfo.clear();
    m_banner.clear();
    clearEnumerations();
    m_waitingQueries.clear();
    m_axisCount = 3;
    m_settingValues.clear();
    const auto *forced = grblDialect(m_dialectChoice);
    useDialect(forced ? *forced : grbl11Dialect());
    setParameters(m_dialect->parameters(m_settingValues));
    applyCapabilities(m_dialect->capabilities({ }));
    emit capabilitiesChanged(m_capabilities);
    emit settingsDescribed(m_dialect->builtInSettings(), { });
}

void GrblFamilyBackend::useDialect(const GrblDialect &dialect)
{
    m_dialect = &dialect;
    m_serial->setDialect(dialect);
    m_positionTracker->setDialect(dialect);
}

void GrblFamilyBackend::applyCapabilities(const MachineCapabilities &capabilities)
{
    m_capabilities = capabilities;
    m_serial->setLineLimits(m_capabilities.job.lineLimit, m_capabilities.job.commandLimit);
}

// $I is an ordinary query (GRBL answers it while Idle or Alarm), never an
// owned one: a lost reply cannot keep the transport from later queries. Once
// per connection, and again only after a reboot.
void GrblFamilyBackend::identify()
{
    if (!connected() || m_identifyStep != IdentifyStep::None)
        return;
    setIdentifyStep(IdentifyStep::Pending);
    sendIdentify();
}

void GrblFamilyBackend::sendIdentify()
{
    if (m_identifyStep != IdentifyStep::Pending || !connected() || m_serial->isOwned())
        return;
    // $I needs IDLE or ALARM (system.c). An unknown state (nothing reported yet) may be
    // either: a board that resets on open is Idle or Alarm after its banner.
    const auto state = machineState();
    if (state != MachineState::Invalid && state != MachineState::Idle
        && state != MachineState::Alarm) {
        return;
    }
    setIdentifyStep(IdentifyStep::BuildInfo);
    m_buildInfo.clear();
    send(QByteArray("$I"), CommandPriority::Back);
}

void GrblFamilyBackend::finishIdentify()
{
    clearEnumerations();
    const auto buildInfo = std::exchange(m_buildInfo, { });
    // What the firmware says it is, whatever the choice: its build info, else the banner
    // of this connection; nothing for a refused $I without a banner.
    static const GrblDialect *const Dialects[] = { &grblHalDialect(), &grbl11Dialect() };
    const GrblDialect *detected = nullptr;
    for (const auto *dialect : Dialects) {
        if (dialect->ownsBuildInfo(buildInfo)) {
            detected = dialect;
            break;
        }
    }
    if (!detected && !m_banner.isEmpty()) {
        for (const auto *dialect : Dialects) {
            if (dialect->ownsBanner(m_banner)) {
                detected = dialect;
                break;
            }
        }
    }
    // A forced choice wins; Auto follows the detection, else GRBL 1.1, the strictest.
    const auto *forced = grblDialect(m_dialectChoice);
    const auto &dialect = forced ? *forced : detected ? *detected : grbl11Dialect();
    auto identity = dialect.identity(buildInfo);
    identity.detectedDialectId = detected ? detected->id() : QString();
    const bool dialectChanged = &dialect != m_dialect;
    useDialect(dialect);
    // Positions and probe reports carry one value per axis.
    m_axisCount = std::max(int(identity.axes.size()), 3);
    applyCapabilities(m_dialect->capabilities(identity));
    setParameters(m_dialect->parameters(m_settingValues));
    emit identified(identity, m_capabilities);
    emit capabilitiesChanged(m_capabilities);
    if (dialectChanged)
        emit settingsDescribed(m_dialect->builtInSettings(), { });
    // Settings read before (connected while moving, or before a reboot) get the
    // descriptors read now: read them again, and the modal state with this dialect.
    // Recorded: the step is still BuildInfo.
    if (m_capabilities.settingDescriptions && !m_settingValues.isEmpty()) {
        requestSettings();
        refreshGCodeState();
    }
    if (m_capabilities.codeDescriptions)
        m_enumerations << "$EA" << "$EE";
    if (m_capabilities.settingDescriptions)
        m_enumerations << "$EG" << "$ES";
    if (m_enumerations.isEmpty()) {
        finishEnumerations();
        return;
    }
    setIdentifyStep(IdentifyStep::Enumerations);
    for (const auto &command : std::as_const(m_enumerations))
        send(command, CommandPriority::Back);
}

void GrblFamilyBackend::receiveEnumeration(QByteArrayView line)
{
    if (const auto error = GrblParsers::parseCodeDescription(line, 'E'))
        m_errorTexts.insert(error->first, error->second);
    else if (const auto alarm = GrblParsers::parseCodeDescription(line, 'A'))
        m_alarmTexts.insert(alarm->first, alarm->second);
    else if (const auto group = GrblParsers::parseSettingGroup(line))
        m_settingGroups.append(*group);
    else if (const auto setting = GrblParsers::parseSettingDescription(line))
        m_settingDescriptors.append(*setting);
}

void GrblFamilyBackend::finishEnumerations()
{
    setIdentifyStep(IdentifyStep::Done);
    m_enumerations.clear();
    const auto errors = std::exchange(m_errorTexts, { });
    const auto alarms = std::exchange(m_alarmTexts, { });
    const auto settings = std::exchange(m_settingDescriptors, { });
    const auto groups = std::exchange(m_settingGroups, { });
    if (m_capabilities.codeDescriptions)
        emit codesDescribed(errors, alarms);
    // Without $ES's descriptors the built-in ones stay.
    if (!settings.isEmpty())
        emit settingsDescribed(settings, groups);
    sendWaitingQueries();
}

void GrblFamilyBackend::setIdentifyStep(IdentifyStep step)
{
    m_identifyStep = step;
    // The deadline belongs to an answer awaited in BuildInfo or Enumerations: left over from
    // an earlier identification it would resync an unrelated query.
    if (step != IdentifyStep::BuildInfo && step != IdentifyStep::Enumerations)
        m_identifyTimeout.stop();
}

void GrblFamilyBackend::clearEnumerations()
{
    m_enumerations.clear();
    m_errorTexts.clear();
    m_alarmTexts.clear();
    m_settingDescriptors.clear();
    m_settingGroups.clear();
}

void GrblFamilyBackend::waitFor(Query query)
{
    if (m_waitingQueries.contains(query))
        return;
    const auto later = std::upper_bound(m_waitingQueries.begin(), m_waitingQueries.end(), query);
    m_waitingQueries.insert(later, query);
}

// Behind what the identification queued (Back), in their order.
void GrblFamilyBackend::sendWaitingQueries()
{
    for (const auto query : std::exchange(m_waitingQueries, { })) {
        if (!connected())
            return;
        if (query == Query::Settings)
            send(QByteArray("$$"), CommandPriority::Back);
        else if (!busy())
            send(QByteArray("$G"), CommandPriority::Back);
    }
}

void GrblFamilyBackend::refreshModalState()
{
    refreshGCodeState();
}

void GrblFamilyBackend::home()
{
    send(QByteArray("$H"), CommandPriority::Back);
}

void GrblFamilyBackend::unlock()
{
    send(QByteArray("$X"), CommandPriority::Front);
}

void GrblFamilyBackend::applySettings(const QList<SettingValue> &changes)
{
    // GRBL writes settings to EEPROM only while idle (or locked): it refuses
    // them in motion (error:8), and $$ is not answered while held.
    const auto state = machineState();
    if (busy() || stopping() || (state != MachineState::Idle && state != MachineState::Alarm)) {
        setError(tr("Settings can only be applied while the machine is idle"));
        return;
    }
    QByteArrayList lines;
    for (const auto &setting : m_dialect->writeOrder(changes)) {
        lines.append('$' + QByteArray::number(setting.id) + '=' + setting.value.toUtf8());
        send(lines.last(), CommandPriority::Back);
    }
    // Read back what GRBL stored. An error discards the queue, this $$ too:
    // commandFinished() asks again then.
    m_settingsPending = true;
    send(QByteArray("$$"), CommandPriority::Back);
    qDebug() << "Apply settings: " << lines;
}

bool GrblFamilyBackend::acceptsLines() const
{
    return connected() && !busy() && !stopping() && !m_serial->isOwned()
        && (m_serial->status() == GrblSerial::Status::Idle
            || m_serial->status() == GrblSerial::Status::Busy);
}

void GrblFamilyBackend::checkReportedOutputs(const MachineStatus &status)
{
    // An absent A: says nothing. In motion $G reports the parser, ahead of the
    // outputs; a $G that would not be sent would block the retry below.
    if (!status.accessories || !m_modalOutputs || status.state != MachineState::Idle
        || !acceptsLines()) {
        return;
    }
    const auto reported = status.accessories->outputs();
    if (reported == *m_modalOutputs) {
        m_refreshedOutputs.reset();
        return;
    }
    // Asked once per value: A: may never match $G (laser mode, M3 S0, grblHAL's
    // other spindles).
    if (m_refreshedOutputs == reported)
        return;
    m_refreshedOutputs = reported;
    refreshGCodeState();
}

void GrblFamilyBackend::jog(const JogRequest &request)
{
    // Refuse while disconnected, owned by a session/stop, or not accepting
    // queued lines: otherwise GrblSerial silently drops the line and leaves
    // the sequencer stuck in AwaitingAck.
    if (!acceptsLines())
        return;
    m_jog.jog(GrblParsers::formatJog(request), m_state);
    updatePolling();
}

GrblSerial *GrblFamilyBackend::serial() const
{
    return m_serial;
}

const GrblDialect &GrblFamilyBackend::dialect() const
{
    return *m_dialect;
}

} // namespace QtGrbl
