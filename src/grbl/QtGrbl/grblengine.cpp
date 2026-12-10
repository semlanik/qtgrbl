/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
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

#include "grblengine.h"

#include "ProbeControl/grblgcodecompensator.h"
#include "grblgcodestate.h"
#include "grbllanguage.h"
#include "grblserial.h"
#include "grblstatus.h"
#include "JogControl/grblmachinereference.h"
#include <QDir>
#include <QStandardPaths>
#include <algorithm>

#include <QFile>
#include <QRegularExpression>
#include <QEventLoop>
#include <QTimer>
#include <QUrl>

#include <QDebug>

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
// runs; a hold pauses it and a G4 dwell adds its own length.
constexpr int LineTimeout = 300000;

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
} // namespace

using namespace QtGrbl;

GrblEngine::GrblEngine(QObject *parent)
    : QObject(parent), m_gcodeState(std::make_unique<GrblGCodeState>()),
      m_grblStatus(std::make_unique<GrblStatus>()),
      m_settings(std::make_unique<GrblSettingsModel>()),
      m_settingsProxy(std::make_unique<GrblSettingsSortingModel>()),
      m_jog(std::make_unique<GrblJogController>(m_settings.get(), this))
{
    m_settingsProxy->setSourceModel(m_settings.get());
    m_settingsProxy->sort(0, Qt::AscendingOrder);
    // Model text is translated when read: re-announce it in the new language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        m_gcodeState->retranslate();
        m_grblStatus->retranslate();
        m_settings->retranslate();
    });
    initStatusUpdates();
    m_probe = std::make_unique<GrblProbeController>();
    m_operationTimeout.setSingleShot(true);
    connect(&m_operationTimeout, &QTimer::timeout, this, [this] {
        const bool querying = acquiringSnapshot();
        abortOperation(tr("Controller response timed out"));
        // A snapshot query left unanswered keeps the transport Busy. If GRBL
        // still answers status, the query's newline was lost: complete the
        // line so its reply arrives (on the next status reply). A reset
        // would also free it but clears the G92 offset (gc_init()).
        if (querying && m_serialEngine && m_serialEngine->status() == GrblSerial::Status::Busy) {
            m_resyncing = true;
            m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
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
    connect(m_probe.get(), &GrblProbeController::commandRequested, this,
            [this](const QByteArray &command) {
                if (m_operation == Operation::Probe && m_serialEngine) {
                    m_sessionCommands = true;
                    m_serialEngine->sendOwnedCommand(this, command);
                }
            });
    connect(m_probe.get(), &GrblProbeController::abortRequested, this,
            [this] { abortOperation(m_probe->error()); });
    // The new offset shows in the next status (WCO) and $# reads.
    connect(m_probe.get(), &GrblProbeController::zeroSet, this, &GrblEngine::finishOperation);
    connect(m_probe.get(), &GrblProbeController::zeroCheckFailed, this,
            [this] { endOperationWithError(m_probe->error()); });
    connect(m_probe.get(), &GrblProbeController::completed, this, [this] {
        const auto path = automaticMapPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())
            || !m_probe->save(QUrl::fromLocalFile(path))) {
            setError(tr("Map is available in memory but automatic saving failed: %1")
                         .arg(m_probe->error()));
        }
        finishOperation();
    });
    const auto path = automaticMapPath();
    if (QFile::exists(path))
        m_probe->load(QUrl::fromLocalFile(path));
}

GrblEngine::~GrblEngine()
{
    if (busy())
        abortOperation(tr("Engine shutting down"));
    // Nobody is left to send the reset: leave a moving machine in its feed hold,
    // where it keeps its position.
    endStop();
}

void GrblEngine::shutdown()
{
    if (!m_serialEngine || !m_serialEngine->isConnected())
        return;
    const auto state = m_grblStatus->grblState();
    // Planned motion a hold would leave queued in GRBL: sent session lines
    // (not the $$/$G/$# queries before them), a console move, Return to 0.
    const bool planned = (busy() && m_sessionCommands) || m_stopping
            || state == GrblStatus::GrblState::Run;
    if (busy())
        abortOperation(tr("Application closing"));
    if (planned) {
        if (!m_stopping) {
            m_serialEngine->clearCommandQueue();
            m_serialEngine->claim(this);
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
            if (!m_stopping || !m_serialEngine || !m_serialEngine->isConnected())
                wait.quit();
        });
        deadline.start(ShutdownStopTimeout);
        check.start(20);
        wait.exec();
    } else if (state == GrblStatus::GrblState::Jog) {
        // A hold cancels a jog and flushes the planner (protocol.c).
        m_serialEngine->sendCommand(QByteArray("!"), CommandPriority::Realtime);
    }
    endStop(); // No reset now: nobody is left to wait for the hold.
    if (m_serialEngine && m_serialEngine->isConnected())
        m_serialEngine->flushAndDisconnect(500);
}

void GrblEngine::initStatusUpdates()
{
    m_statusTimer.setInterval(StatusUpdateInterval);
    m_statusTimer.setSingleShot(false);
    connect(&m_statusTimer, &QTimer::timeout, this,
            [this] { emit sendCommand(QByteArray("?"), CommandPriority::Realtime); });
}

void GrblEngine::setFilePath(const QString &fileUrl)
{
    if (busy()) {
        setError(tr("Wait for the current operation before selecting a file"));
        return;
    }
    QString filePath = QUrl(fileUrl).toLocalFile();
    m_file.close();
    m_file.setFileName("");
    if (!QFile::exists(filePath)) {
        qCritical() << "File doesn't exists" << filePath;
        setError(tr("File not found: %1").arg(filePath));
        emit filePathChanged();
        return;
    }

    m_file.setFileName(filePath);
    if (!m_file.open(QFile::ReadOnly)) {
        qCritical() << "Unable to open file" << filePath;
        setError(tr("Unable to open file %1: %2").arg(filePath, m_file.errorString()));
        m_file.setFileName("");
        emit filePathChanged();
        return;
    }
    setError({ });
    emit filePathChanged();
}

int GrblEngine::withdrawQueuedJogs()
{
    return m_serialEngine ? m_serialEngine->withdrawQueued("$J=") : 0;
}

void GrblEngine::resetState()
{
    m_grblStatus->clear();
    m_gcodeState->clear();
}

void GrblEngine::applySettings()
{
    // GRBL writes settings to EEPROM only while idle (or locked): it refuses
    // them in motion (error:8), and $$ is not answered while held.
    const auto state = m_grblStatus->grblState();
    if (busy() || m_stopping
        || (state != GrblStatus::GrblState::Idle && state != GrblStatus::GrblState::Alarm)) {
        setError(tr("Settings can only be applied while the machine is idle"));
        return;
    }
    const auto settings = m_settings->serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed);
    for (auto it = settings.cbegin(); it != settings.cend(); ++it)
        emit sendCommand(*it, CommandPriority::Back);
    // Read back what GRBL stored. An error discards the queue, this $$ too:
    // commandFinished() asks again then.
    m_settingsPending = true;
    emit sendCommand(QByteArray("$$"), CommandPriority::Back);
    qDebug() << "Apply settings: " << settings;
}

void GrblEngine::saveSettings(const QUrl &fileUrl) const
{
    qDebug() << "Save settings to" << fileUrl;
    if (!fileUrl.isLocalFile()) {
        // TODO: show error message
        qDebug() << "Only local files are supported.";
        return;
    }

    // toLocalFile(): path() keeps the leading slash of "/C:/..." on Windows.
    QFile settingFile(fileUrl.toLocalFile());
    if (!settingFile.open(QFile::WriteOnly)) {
        // TODO: show error message
        qDebug() << "Unable to open file to write settings" << settingFile.fileName();
        return;
    }
    const auto settings = m_settings->serialize();
    settingFile.write(settings.join("\r\n"));
}

void GrblEngine::start()
{
    beginOperation(Operation::StartFile);
}
void GrblEngine::startProbing()
{
    beginOperation(Operation::StartProbe);
}
void GrblEngine::findZero()
{
    beginOperation(Operation::StartZero);
}
void GrblEngine::cancelOperation()
{
    if (busy())
        abortOperation(tr("Operation cancelled"));
}
void GrblEngine::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}
QString GrblEngine::automaticMapPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/heightmap.json";
}
void GrblEngine::beginOperation(Operation operation)
{
    if (busy()) {
        setError(tr("An operation is already active"));
        return;
    }
    if (m_stopping) {
        setError(tr("Wait until the machine has stopped"));
        return;
    }
    if (operation == Operation::StartFile && !m_file.isOpen()) {
        setError(tr("Select a G-code file first"));
        return;
    }
    // GrblProbeController::begin() checks it again against the snapshot.
    if (operation == Operation::StartProbe && !m_probe->zeroFound()) {
        setError(tr("Run Find Z 0 before probing the grid"));
        return;
    }
    if (!m_serialEngine || !m_serialEngine->acquire(this)) {
        setError(tr("Connect to an idle controller with an empty command queue first"));
        return;
    }
    setError({ });
    m_operation = operation;
    m_snapshot = { };
    m_queryStep = 0;
    m_waitingForStatus = false;
    m_sessionCommands = false;
    m_job.clear();
    m_jobIndex = 0;
    emit busyChanged();
    emit jobProgressChanged();
    m_operationTimeout.start(10000);
    m_serialEngine->sendOwnedCommand(this, "$$");
}
void GrblEngine::receiveOperationResponse(const QByteArray &response)
{
    if (!busy())
        return;
    const auto line = response.trimmed();
    watchResponse(line);
    if (line.startsWith("ALARM:") || line.startsWith("error:") || line.startsWith("Grbl ")) {
        abortOperation(tr("Controller interrupted the operation: %1")
                               .arg(QString::fromLatin1(line)),
                       line.startsWith("Grbl ") || line.startsWith("ALARM:"));
        return;
    }
    if (acquiringSnapshot()) {
        QString error;
        if (!m_snapshot.consume(response, &error)) {
            abortOperation(error);
            return;
        }
        if (m_waitingForStatus && line.startsWith('<')) {
            if (!m_snapshot.ready()) {
                abortOperation(tr("A complete, idle machine snapshot is required"));
                return;
            }
            prepareOperation();
        }
    } else if (m_operation == Operation::Probe) {
        m_probe->receiveResponse(response);
    } else if (m_operation == Operation::Finish && line.startsWith("<Idle|")) {
        finishOperation();
    }
}
void GrblEngine::commandFinished(const QByteArray &command, bool success)
{
    emit commandAcknowledged(command, success);
    // Homing redefines the machine position the found zero is stored in, and
    // steps/mm rescale it (MPos = steps / $100-$102).
    static const QRegularExpression StepsPerMm(QStringLiteral("^\\$10[0-2]="));
    if (success
        && (grblHomingLine(command.trimmed())
            || StepsPerMm.match(QString::fromLatin1(command.trimmed())).hasMatch())) {
        m_probe->forgetZero();
    }
    // A refused $$ (error:8, or failed by an alarm) read nothing: the next
    // reset banner asks again.
    if (success && command.trimmed() == "$$")
        m_settingsPending = false;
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
        const QByteArrayList queries{ "$$", "$G", "$#" };
        if (m_queryStep >= queries.size() || command.trimmed() != queries[m_queryStep]) {
            abortOperation(tr("Unexpected acknowledgement while acquiring machine state"));
            return;
        }
        if (++m_queryStep < queries.size()) {
            m_serialEngine->sendOwnedCommand(this, queries[m_queryStep]);
        } else {
            m_waitingForStatus = true;
            m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
        }
    } else if (m_operation == Operation::Probe) {
        m_probe->commandFinished(command, success);
    } else if (m_operation == Operation::Stream) {
        if (m_jobIndex >= m_job.size() || command.trimmed() != m_job[m_jobIndex]) {
            abortOperation(tr("Unexpected acknowledgement while streaming"));
            return;
        }
        ++m_jobIndex;
        emit jobProgressChanged();
        sendNextLine();
    }
}
void GrblEngine::prepareOperation()
{
    m_operationTimeout.stop();
    if (m_operation == Operation::StartProbe || m_operation == Operation::StartZero) {
        const bool zero = m_operation == Operation::StartZero;
        m_operation = Operation::Probe;
        startWatch();
        if (!(zero ? m_probe->beginFindZero(m_snapshot) : m_probe->begin(m_snapshot)))
            abortOperation(m_probe->error());
        return;
    }
    if (m_file.size() > 32 * 1024 * 1024 || !m_file.seek(0)) {
        abortOperation(tr("G-code file is too large or cannot be rewound"));
        return;
    }
    const auto program = m_file.readAll();
    if (m_file.error() != QFile::NoError) {
        abortOperation(tr("Unable to read G-code file"));
        return;
    }
    if (m_probe->enabled()) {
        if (!m_probe->matches(m_snapshot)) {
            abortOperation(tr("Stored map belongs to a different work offset; probe again or "
                              "select the matching frame"));
            return;
        }
        GCodeCompensator::Options options;
        options.referenceZ = m_probe->referenceZ();
        options.maximumSegmentLength = m_probe->maximumSegmentLength();
        QString error;
        if (!GCodeCompensator::transform(program, m_probe->map(), m_snapshot, options, m_job,
                                         error)) {
            abortOperation(error);
            return;
        }
        // Acknowledgements are matched against the lines as sent.
        for (auto &line : m_job)
            line = grblLine(line);
        m_job.removeAll(QByteArray());
    } else {
        // Already cleaned as GrblSerial will send them, empty lines dropped.
        for (const auto &raw : grblLines(program)) {
            // As GrblSerial will send it: no comments, no realtime bytes. A line
            // holding only a comment is left empty; GRBL would only answer it
            // "ok", so skip it.
            const auto line = grblLine(raw);
            if (line.isEmpty() || line == "%")
                continue;
            if (line.size() + 1 > GrblMaxCommandLineSize
                || grblEffectiveLength(line) > GrblLineBufferChars || raw.contains('\0')
                || m_job.size() >= 200000) {
                abortOperation(tr("G-code line/output size limit exceeded"));
                return;
            }
            m_job.append(line);
        }
    }
    // GRBL acknowledges the last line once planned, before the cycle starts,
    // and a status reply queued meanwhile still says Idle. A dwell waits for
    // all planned motion (mc_dwell()), so its ok means the job has run. A
    // program end (M2/M30) waits for it as well; a dwell after it would
    // replace its program-flow state in $G.
    if (m_job.isEmpty() || !endsProgram(m_job.last()))
        m_job.append("G4 P0");
    m_operation = Operation::Stream;
    startWatch();
    sendNextLine();
}
void GrblEngine::sendNextLine()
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
        m_serialEngine->sendOwnedCommand(this, line);
    } else {
        m_lineTimeout = LineTimeout;
        startLineTimeout();
        // Every line is acknowledged, so a homing cycle is over: GRBL serves
        // status requests again.
        m_homing = false;
        m_silenceTimeout.start(m_silenceLimit);
        // GRBL ok means accepted, not motion complete. Keep ownership until Idle.
        m_operation = Operation::Finish;
        m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
    }
}
void GrblEngine::finishOperation()
{
    m_operationTimeout.stop();
    endWatch();
    m_operation = Operation::None;
    if (m_serialEngine)
        m_serialEngine->release(this);
    emit busyChanged();
    emit operationCompleted();
    refreshGCodeState(); // The job or probe session may have changed modes.
}
void GrblEngine::endOperationWithError(const QString &error)
{
    if (!busy())
        return;
    m_operationTimeout.stop();
    endWatch();
    m_operation = Operation::None;
    setError(error);
    if (m_serialEngine)
        m_serialEngine->release(this);
    emit busyChanged();
    refreshGCodeState(); // The session restored its modes; read them back.
}
void GrblEngine::abortOperation(const QString &reason, bool controllerStopped)
{
    if (!busy())
        return;
    const bool mayBeMoving = m_sessionCommands;
    m_operation = Operation::None;
    m_operationTimeout.stop();
    endWatch();
    if (m_probe->busy())
        m_probe->abort(reason);
    // Compensation stays enabled: the stop holds before it resets, so the
    // position survives, and Start checks the offsets again (matches()). A
    // lost position shows up as an ALARM: line, which disables it.
    setError(reason);
    if (m_serialEngine) {
        // An in-flight query still owns its eventual ok, even after cancellation.
        // Keep that acknowledgement paired; clear motion only when issuing reset.
        // A controller that has reset itself (its banner) or raised an alarm
        // has stopped and dropped its buffer: nothing to hold or reset.
        m_serialEngine->discardPendingCommands(controllerStopped || !mayBeMoving);
        if (mayBeMoving && !controllerStopped && m_serialEngine->isConnected())
            beginStop();
        else
            m_serialEngine->release(this);
    }
    emit busyChanged();
}

// GRBL acts on a soft reset (0x18) at once, from its serial interrupt, but on a
// feed hold ('!') only when its main loop next runs. A reset that arrives while
// the machine runs, jogs or is still decelerating raises ALARM:3 and kills the
// steppers mid-move, losing position (mc_reset() in motion_control.c). So hold
// first and reset once a status report shows the motion has stopped: the hold
// is complete (Hold:0), the door retract is done (Door:0/1), or nothing moves.
void GrblEngine::beginStop()
{
    m_stopping = true;
    m_stopSawJog = m_grblStatus->grblState() == GrblStatus::GrblState::Jog;
    m_serialEngine->sendCommand(QByteArray("!"), CommandPriority::Realtime);
    m_stopPolling = true;
    updatePolling();
    m_stopTimeout.start(StopTimeout);
    m_serialEngine->sendCommand(QByteArray("?"), CommandPriority::Realtime);
}
void GrblEngine::receiveStopResponse(const QByteArray &response)
{
    if (!m_stopping)
        return;
    const auto line = response.trimmed();
    // The controller has reset already, or an alarm has stopped and locked
    // it: a reset now would only clear G92 and the tool length offset.
    if (line.startsWith("Grbl ") || line.startsWith("ALARM:")) {
        endStop();
        return;
    }
    if (!line.startsWith('<') || !line.endsWith('>'))
        return;
    const auto state = line.mid(1, line.size() - 2).split('|').first();
    // These states persist until GRBL is told otherwise, so even a report
    // sent before the '!' is still true. Idle is not: a report already in
    // flight may precede motion. After '!' GRBL reaches Idle only when the
    // hold cancels a jog (protocol.c), so accept it only once Jog was seen.
    // An alarm stopped and locked GRBL already, as the ALARM: line says (which
    // may have been lost): a reset would clear G92 and the tool length
    // offset, and the position may be lost, so the map no longer applies.
    if (state == "Alarm") {
        m_probe->setEnabled(false);
        m_probe->forgetZero();
        endStop();
        return;
    }
    static const QByteArrayList Stopped{ "Hold:0", "Door:0", "Door:1", "Check", "Sleep" };
    if (state == "Jog")
        m_stopSawJog = true;
    if (Stopped.contains(state) || (state == "Idle" && m_stopSawJog))
        resetStoppedMachine();
}
void GrblEngine::resetStoppedMachine()
{
    if (!m_stopping)
        return;
    if (m_serialEngine && m_serialEngine->isConnected()) {
        m_serialEngine->sendCommand(QByteArray("\x18"), CommandPriority::Realtime);
        m_expectOwnBanner = true;
        // An alarm (e.g. ALARM:5 that aborted a probe) must survive the reset
        // banner until it is cleared; only replace other states.
        if (m_serialEngine->status() != GrblSerial::Status::Alarm)
            m_serialEngine->setStatus(GrblSerial::Status::Unknown);
    }
    endStop();
}
void GrblEngine::endStop()
{
    if (!m_stopping)
        return;
    m_stopping = false;
    m_stopSawJog = false;
    m_stopTimeout.stop();
    m_stopPolling = false;
    updatePolling();
    if (m_serialEngine)
        m_serialEngine->release(this);
}

// While probing or streaming the engine polls status, and every reply from GRBL
// restarts the silence watchdog. Hold and Door reports pause the per-command
// deadlines of the stream and the probe controller: the machine waits for the
// user (M0, feed hold, safety door) and acknowledges nothing meanwhile.
void GrblEngine::startWatch()
{
    m_watchPolling = true;
    updatePolling();
    m_held = false;
    m_homing = false;
    m_silenceTimeout.start(m_silenceLimit);
}
void GrblEngine::watchResponse(const QByteArray &line)
{
    if (m_operation != Operation::Probe && m_operation != Operation::Stream
        && m_operation != Operation::Finish)
        return;
    // During homing nothing restarts it: a message line ([MSG:], [echo:])
    // would arm it for a cycle that serves no status request.
    if (!m_homing)
        m_silenceTimeout.start(m_silenceLimit);
    if (!line.startsWith('<') || !line.endsWith('>'))
        return;
    const auto state = line.mid(1, line.size() - 2).split('|').first();
    const bool held = state.startsWith("Hold") || state.startsWith("Door");
    // GRBL holds the ok while its planner is full or for a syncing line
    // (M3/M5/G4/M0...), for as long as the machine moves. The line deadline
    // is for a lost ok, which leaves GRBL Idle: restart it while it moves.
    if (!held && m_operation != Operation::Probe
        && (state == "Run" || state == "Jog" || state == "Home"))
        startLineTimeout();
    if (held == m_held)
        return;
    m_held = held;
    if (m_operation == Operation::Probe)
        m_probe->setHeld(held);
    else if (held)
        m_operationTimeout.stop();
    else
        startLineTimeout();
}
void GrblEngine::startLineTimeout()
{
    if (m_held)
        m_operationTimeout.stop();
    else
        m_operationTimeout.start(m_lineTimeout);
}
void GrblEngine::endWatch()
{
    m_silenceTimeout.stop();
    m_held = false;
    m_homing = false;
    m_watchPolling = false;
    updatePolling();
}

void GrblEngine::home()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to reset the current position to zero, serial engine is null";
        return;
    }
    emit sendCommand(QByteArray("$H"), CommandPriority::Back);
}

void GrblEngine::resetToZero()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to reset the current position to zero, serial engine is null";
        return;
    }

    // A changed Z offset is caught by the next scan's snapshot (begin()).
    emit sendCommand(QByteArray("G92 X0 Y0 Z0"), CommandPriority::Back);
}

void GrblEngine::attach(GrblSerial *serialEngine)
{
    if (!m_serialEngine.isNull()) {
        qCritical() << "Already attached to serial engine";
        return;
    }

    m_serialEngine = serialEngine;
    connect(m_serialEngine, &GrblSerial::controllerRebooted, this, &GrblEngine::controllerRebooted);
    connect(m_serialEngine, &GrblSerial::controllerRebooted, m_probe.get(),
            &GrblProbeController::forgetZero);
    connect(this, qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            m_serialEngine,
            qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
    connect(this,
            qOverload<const QByteArrayList &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            m_serialEngine,
            qOverload<QByteArrayList, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
    connect(m_serialEngine, &GrblSerial::commandFinished, this, &GrblEngine::commandFinished);
    connect(m_serialEngine, &GrblSerial::isConnectedChanged, this, [this] {
        if (!m_serialEngine->isConnected()) {
            m_resyncing = false;
            m_expectOwnBanner = false;
            m_settingsPending = false;
            abortOperation(tr("Serial port disconnected"));
            endStop();
            m_probe->setEnabled(false);
            m_probe->forgetZero(); // Another controller may answer next.
        }
    });
    connect(m_serialEngine, &GrblSerial::queueCleared, this, [this] {
        if (busy())
            abortOperation(tr("Command queue cleared"));
    });
    connect(m_serialEngine, &GrblSerial::responseReceived, this,
            [this](const QByteArray &response) {
                // The banner after the engine's own hold-then-reset keeps the
                // map: the position survived. Any other reset may not have.
                if (response.startsWith("Grbl ") && m_expectOwnBanner)
                    m_expectOwnBanner = false;
                else if (response.startsWith("Grbl ") || response.startsWith("ALARM:"))
                    m_probe->setEnabled(false);
                // A failed probe (ALARM:4/5) or a soft limit (ALARM:2, held
                // first) keeps the position, and so the found zero.
                if (response.startsWith("ALARM:")) {
                    bool known = false;
                    const int code = response.mid(6).trimmed().toInt(&known);
                    if (!known || !alarmKeepsPosition(code))
                        m_probe->forgetZero();
                }
                // Sleep turns the steppers off ("position can't be guaranteed",
                // protocol.c) and ends in an alarm lock with no ALARM: line.
                // $RST=$/#/* restores steps/mm or the offsets, then resets with
                // a banner GrblSerial expects, so no reboot is reported.
                if (response.startsWith("[MSG:Sleeping]")
                    || response.startsWith("[MSG:Restoring defaults]")) {
                    m_probe->forgetZero();
                }
                // Before the operation sees it: a line that aborts the operation
                // starts a stop and must not also count as its stopped report.
                receiveStopResponse(response);
                if (m_resyncing && (response.startsWith('<') || response.startsWith("Grbl "))) {
                    m_resyncing = false;
                    // Only a GRBL that parses lines lost the query's newline.
                    // Held (Hold/Door), asleep or waiting for planner space, it
                    // still has the query and answers it later; a newline
                    // would add an ok for the next command.
                    const auto state = response.mid(1);
                    if (state.startsWith("Idle") || state.startsWith("Alarm")
                        || state.startsWith("Check"))
                        m_serialEngine->resync();
                }
                receiveOperationResponse(response);
                if (response.startsWith("ALARM:"))
                    emit alarmReceived(response.mid(6).trimmed().toInt());
                if (response.startsWith("Grbl ")) {
                    // A reset restores GRBL's default modal state. GrblSerial clears its
                    // queue for the welcome line after this signal, so query afterwards.
                    // A reset also drops a $$ still queued (sent while GRBL was
                    // locked, then unlocked by a reset): ask again if unanswered.
                    QMetaObject::invokeMethod(
                            this,
                            [this] {
                                refreshGCodeState();
                                if (m_settingsPending && m_serialEngine
                                    && m_serialEngine->isConnected())
                                    requestSettings();
                            },
                            Qt::QueuedConnection);
                }
                if (response.startsWith(GCodeStatePrefix)) {
                    m_gcodeState->parseRawData(response);
                } else if (response.startsWith(GrblStatusPrefix)) {
                    m_grblStatus->parseRawData(response);
                } else if (response.startsWith('$')) {
                    if (!m_settings->parseItemData(response))
                        qDebug() << "Unknown setting received" << response;
                }
            });
}

void GrblEngine::hold()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to hold, serial engine is null";
        return;
    }
    // The status reports that follow pause the session deadlines while held.
    emit sendCommand(QByteArray("!"), CommandPriority::Realtime);
}

void GrblEngine::resume()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to resume, serial engine is null";
        return;
    }
    if (m_stopping) {
        // The cancel discarded the job; resuming would run what GRBL still
        // has planned, and the pending Ctrl-X could then hit a moving machine.
        setError(tr("Wait until the machine has stopped"));
        return;
    }
    // The deadlines restart when a status report shows the hold has ended.
    emit sendCommand(QByteArray("~"), CommandPriority::Realtime);
    subscribeStatusUpdate();
}

void GrblEngine::stop()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to stop, serial engine is null";
        return;
    }
    if (busy()) {
        abortOperation(tr("Operation stopped"));
        return;
    }
    // A console move or Return to 0: hold, then reset once stopped, as a
    // cancelled session does. M5/M0 would only run after the planned motion
    // (protocol_buffer_synchronize()), and 0x85 cancels only a jog.
    m_serialEngine->clearCommandQueue();
    if (!m_stopping && m_serialEngine->isConnected()) {
        // Until the reset, nothing else may reach GRBL (endStop() releases).
        m_serialEngine->claim(this);
        beginStop();
    }
}

void GrblEngine::returnToZero()
{
    if (m_serialEngine.isNull()) {
        qCritical() << "Unable to resume, serial engine is null";
        return;
    }
    // Lift by 5 mm whatever the modal units: in G20 "G0 Z5" would be 5 inches
    // (127 mm) and could hit the Z limit. G21/G90 are modal, so put back the
    // units and distance mode in effect before, when the $G report is known.
    QByteArrayList commands{ "G21 G90", "G0 Z5", "G0 Y0 X0", "G0 Z0" };
    if (m_gcodeState->isValid()) {
        QByteArrayList restore;
        if (m_gcodeState->unitsMode() == GrblGCodeState::Inches)
            restore << "G20";
        if (m_gcodeState->distanceMode() == GrblGCodeState::IncrementalProgramming)
            restore << "G91";
        if (!restore.isEmpty())
            commands << restore.join(' ');
    }
    emit sendCommand(commands, CommandPriority::Front);
}

void GrblEngine::reset()
{
    if (busy())
        abortOperation(tr("Controller reset"));
    endStop(); // The user's reset replaces the one awaiting the stop.
    m_expectOwnBanner = false;
    m_probe->setEnabled(false);
    emit sendCommand(QByteArray("\x18"), CommandPriority::Realtime);
}

void GrblEngine::resetAlarm()
{
    emit sendCommand(QByteArray("$X"), CommandPriority::Front);
}

void GrblEngine::updateGCodeState()
{
    m_gcodeState->clear();
    emit sendCommand(QByteArray("$G"), CommandPriority::Front);
}

void GrblEngine::refreshGCodeState()
{
    // Keep the displayed state until the reply replaces it.
    if (!busy() && m_serialEngine && m_serialEngine->isConnected())
        emit sendCommand(QByteArray("$G"), CommandPriority::Front);
}

void GrblEngine::subscribeStatusUpdate()
{
    m_pollingRequested = true;
    updatePolling();
}

void GrblEngine::unsubscribeStatusUpdate()
{
    m_pollingRequested = false;
    updatePolling();
}

// Polling runs while anyone needs it: the UI (connected), a session's
// watchdog or a stop waiting for its hold. One ending must not stop it for
// the others.
void GrblEngine::updatePolling()
{
    if (m_pollingRequested || m_watchPolling || m_stopPolling) {
        if (!m_statusTimer.isActive())
            m_statusTimer.start();
    } else {
        m_statusTimer.stop();
    }
}

void GrblEngine::requestSettings()
{
    m_settingsPending = true;
    emit sendCommand(QByteArray("$$"), CommandPriority::Front);
}

void GrblEngine::clearSettings()
{
    m_settings->clear();
}
