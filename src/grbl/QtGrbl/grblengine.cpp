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

#include "grblalarmcodemapper.h"
#include "grblconsole.h"
#include "grblerrorcodemapper.h"
#include "grbllanguage.h"
#include "machine/grbldialects.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <cmath>

using namespace QtGrbl;

GrblEngine::GrblEngine(QObject *parent)
    : QObject(parent), m_probe(std::make_unique<GrblProbeController>()),
      m_job(std::make_unique<GrblJobFile>()),
      m_gcodeState(std::make_unique<GrblGCodeState>()),
      m_grblStatus(std::make_unique<GrblStatus>()),
      m_settings(std::make_unique<GrblSettingsModel>()),
      m_jog(std::make_unique<GrblJogController>(this)),
      m_positions(std::make_unique<GrblPositionList>())
{
    m_clock = [] {
        static QElapsedTimer clock;
        if (!clock.isValid())
            clock.start();
        return clock.elapsed();
    };
    m_elapsedTick.setInterval(1000);
    connect(&m_elapsedTick, &QTimer::timeout, this, &GrblEngine::elapsedChanged);
    connect(m_grblStatus.get(), &GrblStatus::grblStateChanged, this, &GrblEngine::updatePause);
    connect(m_probe.get(), &GrblProbeController::progressChanged, this,
            &GrblEngine::elapsedChanged);
    connect(m_probe.get(), &GrblProbeController::busyChanged, this, &GrblEngine::elapsedChanged);
    m_positions->setSettingsPath(GrblLanguage::settingsPath());
    m_recovery = std::make_unique<GrblJobRecovery>(
            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
            + QLatin1StringView("/job-checkpoint.json"));
    // planTravel()'s inputs, for travelError(): homing, the parameters
    // (setParameters()), the jog feed, the probe distance, plate and
    // clearance, and the language of the message.
    connect(this, &GrblEngine::homedChanged, this, &GrblEngine::newTravelRevision);
    // Laser mode is setting 32 (GRBL 1.1 and grblHAL alike).
    connect(m_settings.get(), &GrblSettingsModel::settingUpdated, this, [this](int code) {
        if (code == 32)
            emit laserModeChanged();
    });
    connect(m_settings.get(), &QAbstractItemModel::modelReset, this,
            &GrblEngine::laserModeChanged);
    connect(m_jog.get(), &GrblJogController::feedRateChanged, this,
            &GrblEngine::newTravelRevision);
    connect(m_probe.get(), &GrblProbeController::configurationChanged, this,
            &GrblEngine::newTravelRevision);
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this,
            &GrblEngine::newTravelRevision);
    // Model text is translated when read: re-announce it in the new language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        m_gcodeState->retranslate();
        m_grblStatus->retranslate();
        m_settings->retranslate();
        m_job->retranslate();
    });

    // Each selection, the same file again included, is scanned afresh.
    connect(this, &GrblEngine::filePathChanged, this, [this] { m_job->load(m_filePath); });

    // A scan's map is here (mapProbed) before the backend ends the
    // operation; a re-bound map replaces it the same way.
    const auto saveMap = [this] {
        const auto path = automaticMapPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())
            || !m_probe->save(QUrl::fromLocalFile(path))) {
            setError(tr("Map is available in memory but automatic saving failed: %1")
                         .arg(m_probe->error()));
        }
    };
    connect(m_probe.get(), &GrblProbeController::mapProbed, this, saveMap);
    connect(m_probe.get(), &GrblProbeController::mapRebound, this, saveMap);
    connectRecovery();
    const auto path = automaticMapPath();
    if (QFile::exists(path))
        m_probe->load(QUrl::fromLocalFile(path));
}

GrblEngine::~GrblEngine() = default;

void GrblEngine::startClock()
{
    m_startedAt = m_clock();
    m_endedAt.reset();
    m_pausedMs = 0;
    m_pausedAt.reset();
    updatePause();
    m_elapsedTick.start();
    emit elapsedChanged();
}

void GrblEngine::stopClock()
{
    const qint64 now = m_clock();
    if (m_pausedAt) {
        m_pausedMs += now - *m_pausedAt;
        m_pausedAt.reset();
    }
    m_endedAt = now;
    m_elapsedTick.stop();
    emit elapsedChanged();
}

// Hold and Door stop the motion, by the user's or the door's choice: that
// time says nothing about how fast the job runs.
void GrblEngine::updatePause()
{
    if (m_endedAt)
        return;
    const auto state = m_grblStatus->grblState();
    const bool paused = state == GrblStatus::GrblState::Hold
            || state == GrblStatus::GrblState::Door;
    if (paused && !m_pausedAt) {
        m_pausedAt = m_clock();
    } else if (!paused && m_pausedAt) {
        m_pausedMs += m_clock() - *m_pausedAt;
        m_pausedAt.reset();
    }
}

qint64 GrblEngine::clockEnd() const
{
    return m_endedAt ? *m_endedAt : m_clock();
}

qint64 GrblEngine::elapsedMs() const
{
    return std::max<qint64>(clockEnd() - m_startedAt, 0);
}

qint64 GrblEngine::runMs() const
{
    const qint64 open = m_pausedAt ? clockEnd() - *m_pausedAt : 0;
    return std::max<qint64>(elapsedMs() - m_pausedMs - open, 0);
}

// The estimate of what is left, scaled by how long the done part really
// took: acceleration, overrides and unknown rapid rates are absorbed. Shown
// once the factor has some ground: 2 % done and 30 s run.
double GrblEngine::remainingSeconds() const
{
    constexpr double MinimumFraction = 0.02;
    constexpr double MinimumRunSeconds = 30;
    if (m_endedAt)
        return -1;
    const double run = runMs() / 1000.0;
    if (run < MinimumRunSeconds)
        return -1;
    double done = 0; // Of 1.
    switch (m_activity) {
    case GrblActivity::Job:
        if (m_jobTotalSeconds > 0)
            done = m_jobDoneSeconds / m_jobTotalSeconds;
        break;
    case GrblActivity::ProbeGrid:
        // Grid points take about the same time each. Until the session runs
        // (the snapshot is read first), progress is a stored map's.
        if (m_probe->busy())
            done = m_probe->progress();
        break;
    default:
        return -1;
    }
    if (!std::isfinite(done) || done < MinimumFraction)
        return -1;
    const double remaining = run * (1 - std::min(done, 1.0)) / done;
    return std::isfinite(remaining) ? remaining : -1;
}

void GrblEngine::shutdown()
{
    if (!m_backend)
        return;
    auto *backend = m_backend.data();
    // The backend leaves the machine safe and closes the port; the event
    // loop is about to end, so wait for it.
    QMetaObject::invokeMethod(backend, [backend] { backend->shutdown(); },
                              backend->thread() == QThread::currentThread()
                                      ? Qt::DirectConnection
                                      : Qt::BlockingQueuedConnection);
    shutdownFacade();
}

bool GrblEngine::laserMode() const
{
    const auto value = m_settings->value(32);
    return value && *value == 1;
}

void GrblEngine::shutdownFacade()
{
    m_recovery->flush();
}

void GrblEngine::connectRecovery()
{
    auto *recovery = m_recovery.get();
    if (const auto note = recovery->startupNote(); !note.isEmpty())
        GrblConsole::instance()->writeNote(note);
    connect(recovery, &GrblJobRecovery::noteRaised, GrblConsole::instance(),
            &GrblConsole::writeNote);
    connect(recovery, &GrblJobRecovery::startRequested, this,
            [this](const QString &path, const JobStart &start) {
                if (path != m_filePath)
                    setFilePath(QUrl::fromLocalFile(path).toString());
                if (path == m_filePath)
                    startFrom(start);
            });
    connect(this, &GrblEngine::filePathChanged, recovery,
            [this, recovery] { recovery->setSelectedFile(m_filePath); });
    connect(m_grblStatus.get(), &GrblStatus::posChanged, this,
            &GrblEngine::reportRecoveryPosition);
    recovery->setCoordinateSystem(m_gcodeState->coordinateSystem());
    connect(m_gcodeState.get(), &GrblGCodeState::coordinateSystemChanged, recovery,
            [this, recovery] { recovery->setCoordinateSystem(m_gcodeState->coordinateSystem()); });
    connect(m_probe.get(), &GrblProbeController::zeroEstablished, recovery,
            &GrblJobRecovery::zeroFound);
    const auto compensation = [this, recovery] {
        recovery->setCompensation(m_probe->enabled(), m_probe->map(), m_probe->referenceZ());
    };
    connect(m_probe.get(), &GrblProbeController::enabledChanged, recovery, compensation);
    connect(m_probe.get(), &GrblProbeController::mapChanged, recovery, compensation);
}

void GrblEngine::setFilePath(const QString &fileUrl)
{
    if (busy()) {
        setError(tr("Wait for the current operation before selecting a file"));
        return;
    }
    // A file: URL (the file dialog) or a plain local path, as filePath()
    // returns it, so the property can be written back.
    const QUrl url(fileUrl);
    const QString filePath = url.isLocalFile() ? url.toLocalFile() : fileUrl;
    m_filePath.clear();
    // No file: no job selected, and nothing to report.
    if (fileUrl.isEmpty()) {
        setError({ });
        emit filePathChanged();
        return;
    }
    if (!QFile::exists(filePath)) {
        qCritical() << "File doesn't exists" << filePath;
        setError(tr("File not found: %1").arg(filePath));
        emit filePathChanged();
        return;
    }
    // Only a check that it is a readable regular file: the job reopens it by
    // path when it starts (in the hardware thread). Keeping it open would stop
    // other programs replacing it (on Windows) while it is selected.
    QFile file(filePath);
    QString openError;
    if (!GrblJobFile::openRegular(file, openError)) {
        qCritical() << "Unable to open file" << filePath << openError;
        setError(openError);
        emit filePathChanged();
        return;
    }
    m_filePath = QFileInfo(filePath).absoluteFilePath();
    setError({ });
    emit filePathChanged();
}

void GrblEngine::sendJog(const JogRequest &request)
{
    toBackend([request](MachineBackend *backend) { backend->jog(request); });
}

void GrblEngine::cancelJog()
{
    toBackend([](MachineBackend *backend) { backend->cancelJog(); });
}

void GrblEngine::resetState()
{
    m_grblStatus->clear();
    m_gcodeState->clear();
}

void GrblEngine::applySettings()
{
    // The backend refuses them unless the machine is idle, and writes them
    // in the dialect's order; the changes stay shown until the read-back
    // replaces them.
    toBackend([changes = m_settings->changes()](MachineBackend *backend) {
        backend->applySettings(changes);
    });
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
    startFrom(JobStart{ });
}

void GrblEngine::startFrom(const JobStart &start)
{
    toBackend([path = m_filePath, segment = m_probe->maximumSegmentLength(),
               start](MachineBackend *backend) { backend->startFile(path, segment, start); });
}
void GrblEngine::startProbing()
{
    toBackend([settings = m_probe->settings()](MachineBackend *backend) {
        backend->startProbing(settings);
    });
}
void GrblEngine::findZero()
{
    auto settings = m_probe->settings();
    settings.ceilingZ = retractCeiling();
    toBackend([settings](MachineBackend *backend) { backend->findZero(settings); });
}
double GrblEngine::retractCeiling() const
{
    // Homed with the travel known: the jog envelope's top, off the Z-top
    // switch (zLowerLimit: GrblJogController names limits by magnitude).
    return m_homed && m_jog->limitsKnown() ? double(m_jog->zLowerLimit()) : qQNaN();
}
double GrblEngine::reportScale() const
{
    // Reported in inches when so set; saved positions and settings are mm.
    return m_parameters.reportInches ? 25.4 : 1;
}
Numeric::Position GrblEngine::machinePosition() const
{
    const double scale = reportScale();
    const auto mPos = m_grblStatus->mPos();
    return { mPos.x() * scale, mPos.y() * scale, mPos.z() * scale };
}
QList<double> GrblEngine::maxRates() const
{
    return { m_parameters.maxRate.cbegin(), m_parameters.maxRate.cend() };
}
TravelPlan GrblEngine::planTravel(const SavedPosition &position) const
{
    TravelInputs inputs;
    inputs.target = position.machine;
    inputs.current = machinePosition();
    // The top of the Z envelope, -envelopeMargin(): GrblJogController's
    // limits are named by magnitude, so this is zLowerLimit (zUpperLimit is
    // -$132, the bottom).
    inputs.topZ = m_jog->zLowerLimit();
    inputs.maxTravel = m_parameters.maxTravel;
    inputs.limitsKnown = m_jog->limitsKnown();
    inputs.homed = m_homed;
    // Homing direction bit 2: Z homes toward its negative end.
    inputs.zHomesDown = (m_parameters.homingDirectionMask & 4) != 0;
    const double xRate = m_parameters.maxRate[0];
    const double yRate = m_parameters.maxRate[1];
    inputs.xyRate = xRate > 0 && yRate > 0 ? std::min(xRate, yRate) : 0;
    inputs.zRate = m_parameters.maxRate[2];
    inputs.jogFeed = m_jog->feedRate();
    inputs.zeroDistance = m_probe->zeroDistance();
    inputs.plateThickness = m_probe->plateThickness();
    inputs.safeZ = m_probe->safeZ();
    return planPositionTravel(inputs);
}
QString GrblEngine::travelError(int row) const
{
    const auto position = m_positions->at(row);
    if (!position)
        return tr("No saved position to travel to");
    return planTravel(*position).error;
}
int GrblEngine::savePosition()
{
    if (!m_homed) {
        setError(tr("Home the machine before saving a position"));
        return -1;
    }
    if (busy() || m_grblStatus->grblState() != GrblStatus::GrblState::Idle) {
        setError(tr("Save a position while the machine is idle"));
        return -1;
    }
    if (!m_grblStatus->mPosKnown()) {
        setError(tr("The machine position is not known yet"));
        return -1;
    }
    const auto machine = machinePosition();
    const int row = m_positions->add(machine[0], machine[1], machine[2]);
    if (row < 0)
        setError(tr("Invalid machine position"));
    return row;
}
std::optional<TravelPlan> GrblEngine::positionPlan(int row, const QString &missing)
{
    if (busy()) {
        setError(tr("Wait for the current operation to finish"));
        return std::nullopt;
    }
    const auto position = m_positions->at(row);
    if (!position) {
        setError(missing);
        return std::nullopt;
    }
    // The travel keeps the current XY, and Find Z 0 checks the tool is above
    // the entry: the position must be known.
    if (!m_grblStatus->mPosKnown()) {
        setError(tr("The machine position is not known yet"));
        return std::nullopt;
    }
    auto plan = planTravel(*position);
    if (!plan.error.isEmpty()) {
        setError(plan.error);
        return std::nullopt;
    }
    return plan;
}
bool GrblEngine::goToPosition(int row)
{
    const auto plan = positionPlan(row, tr("No saved position to travel to"));
    if (!plan)
        return false;
    const QList<JogRequest> steps{ *plan->raise, *plan->move };
    const QList<Numeric::Position> targets{ plan->raiseTarget, plan->moveTarget };
    toBackend([steps, targets](MachineBackend *backend) { backend->travel(steps, targets); });
    return true;
}
bool GrblEngine::findZeroAtPosition(int row)
{
    const auto plan = positionPlan(row, tr("No saved position to probe at"));
    if (!plan)
        return false;
    // The descent runs at the jog feed: never F0 or a broken F.
    if (!std::isfinite(plan->approachFeed) || plan->approachFeed <= 0) {
        setError(tr("Set a positive jog feed for the descent"));
        return false;
    }
    // goToPosition() left the tool at the top above the entry. Anywhere else
    // (jogged since), descending would probe somewhere else. The tolerance
    // is the probe session's: report rounding plus half a step.
    const double scale = reportScale();
    const auto current = machinePosition();
    for (int axis = 0; axis < 3; ++axis) {
        const double steps = m_parameters.stepsPerMm[size_t(axis)];
        if (!(std::abs(current[axis] - plan->moveTarget[axis])
              <= MachineSnapshot::positionTolerance(scale, steps))) {
            setError(tr("Go to the saved position first: the tool is not at the top above it"));
            return false;
        }
    }
    auto settings = m_probe->settings();
    // The session checks its fresh snapshot against this XY too.
    settings.approachXY = QPointF(plan->moveTarget[0], plan->moveTarget[1]);
    settings.approachZ = plan->approachZ;
    settings.bottomZ = plan->bottomZ;
    settings.approachFeed = plan->approachFeed;
    // No ceilingZ: the session retracts no higher than this top anyway.
    toBackend([settings](MachineBackend *backend) { backend->findZero(settings); });
    return true;
}
void GrblEngine::cancelOperation()
{
    toBackend([](MachineBackend *backend) { backend->cancelOperation(); });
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

void GrblEngine::home()
{
    toBackend([](MachineBackend *backend) { backend->home(); });
}

void GrblEngine::resetToZero()
{
    // A changed Z offset is caught by the next scan's snapshot (begin()).
    toBackend([](MachineBackend *backend) {
        backend->sendLines({ "G92 X0 Y0 Z0" }, CommandPriority::Back);
    });
}

void GrblEngine::hold()
{
    toBackend([](MachineBackend *backend) { backend->hold(); });
}

void GrblEngine::resume()
{
    toBackend([](MachineBackend *backend) { backend->resume(); });
}

void GrblEngine::stop()
{
    toBackend([](MachineBackend *backend) { backend->stop(); });
}

void GrblEngine::returnToZero()
{
    // Lift by 5 mm whatever the modal units: in G20 "G0 Z5" would be 5 inches
    // (127 mm) and could hit the Z limit. G21/G90 are modal, so put back the
    // units and distance mode in effect before, when the modal state is known.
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
    toBackend([commands](MachineBackend *backend) {
        backend->sendLines(commands, CommandPriority::Front);
    });
}

void GrblEngine::reset()
{
    toBackend([](MachineBackend *backend) { backend->reset(); });
}

void GrblEngine::resetAlarm()
{
    toBackend([](MachineBackend *backend) { backend->unlock(); });
}

void GrblEngine::updateGCodeState()
{
    m_gcodeState->clear();
    toBackend([](MachineBackend *backend) { backend->refreshModalState(); });
}

void GrblEngine::subscribeStatusUpdate()
{
    toBackend([](MachineBackend *backend) { backend->subscribeStatusUpdate(); });
}

void GrblEngine::unsubscribeStatusUpdate()
{
    toBackend([](MachineBackend *backend) { backend->unsubscribeStatusUpdate(); });
}

void GrblEngine::requestSettings()
{
    // A new read: loaded again once the backend says so.
    setSettingsLoaded(false);
    toBackend([](MachineBackend *backend) { backend->requestSettings(); });
}

void GrblEngine::clearSettings()
{
    m_settings->clear();
}

void GrblEngine::identify()
{
    toBackend([](MachineBackend *backend) { backend->identify(); });
}

void GrblEngine::attach(MachineBackend *backend)
{
    detach();
    m_backend = backend;
    if (!backend)
        return;
    // What the backend reports. Queued when it runs in another thread, in
    // the order it was emitted.
    connect(backend, &MachineBackend::activityChanged, this, &GrblEngine::setActivity);
    connect(backend, &MachineBackend::errorChanged, this, &GrblEngine::setError);
    connect(backend, &MachineBackend::jobProgressChanged, this, [this](double progress) {
        m_jobProgress = progress;
        emit jobProgressChanged();
    });
    connect(backend, &MachineBackend::jobEstimateChanged, this,
            [this](double doneSeconds, double totalSeconds) {
        m_jobDoneSeconds = doneSeconds;
        m_jobTotalSeconds = totalSeconds;
        emit elapsedChanged();
    });
    connect(backend, &MachineBackend::operationCompleted, this, &GrblEngine::operationCompleted);
    connect(backend, &MachineBackend::referenceChanged, this,
            [this](bool homed, bool homingEnabled) {
                if (std::exchange(m_homingEnabled, homingEnabled) != homingEnabled)
                    emit homingEnabledChanged();
                if (m_homed != homed) {
                    m_homed = homed;
                    emit homedChanged();
                }
            });
    connect(backend, &MachineBackend::statusReported, m_grblStatus.get(), &GrblStatus::apply);
    // Directly to the facade, so that its flush() can deliver what is still queued.
    auto *recovery = m_recovery.get();
    connect(backend, &MachineBackend::jobStarted, recovery, &GrblJobRecovery::jobStarted);
    connect(backend, &MachineBackend::jobLinesChanged, recovery,
            &GrblJobRecovery::jobLinesChanged);
    connect(backend, &MachineBackend::jobInterrupted, recovery,
            &GrblJobRecovery::jobInterrupted);
    connect(backend, &MachineBackend::jobCompleted, recovery, &GrblJobRecovery::jobCompleted);
    connect(backend, &MachineBackend::modalStateReported, m_gcodeState.get(),
            &GrblGCodeState::apply);
    connect(backend, &MachineBackend::settingsDescribed, m_settings.get(),
            &GrblSettingsModel::setDescriptors);
    connect(backend, &MachineBackend::settingReported, m_settings.get(),
            &GrblSettingsModel::applySetting);
    connect(backend, &MachineBackend::settingsLoaded, this, [this] { setSettingsLoaded(true); });
    connect(backend, &MachineBackend::parametersChanged, this, &GrblEngine::setParameters);
    connect(backend, &MachineBackend::capabilitiesChanged, this,
            [this](const MachineCapabilities &capabilities) {
                m_job->setJobRules(capabilities.job);
                m_recovery->setJobRules(capabilities.job);
            });
    // The code mappers are QML singletons: used in this thread only.
    connect(backend, &MachineBackend::codesDescribed, this,
            [](const CodeDescriptions &errors, const CodeDescriptions &alarms) {
                GrblErrorCodeMapper::instance()->setDescriptions(errors);
                GrblAlarmCodeMapper::instance()->setDescriptions(alarms);
            });
    connect(backend, &MachineBackend::identified, this, &GrblEngine::setIdentity);
    connect(backend, &MachineBackend::connectedChanged, this, [this](bool connected) {
        if (!connected)
            forgetConnection();
    });
    m_probe->attach(backend->probeSession());
}

void GrblEngine::detach()
{
    if (!m_backend)
        return;
    m_backend->disconnect(this);
    m_backend->disconnect(m_grblStatus.get());
    m_backend->disconnect(m_recovery.get());
    m_recovery->backendDetached();
    m_backend->disconnect(m_gcodeState.get());
    m_backend->disconnect(m_settings.get());
    m_probe->attach(nullptr);
    m_backend = nullptr;
}

void GrblEngine::setActivity(GrblActivity::Activity activity)
{
    const auto previous = std::exchange(m_activity, activity);
    if (previous == GrblActivity::None && activity != GrblActivity::None)
        startClock();
    else if (previous != GrblActivity::None && activity == GrblActivity::None)
        stopClock();
    emit busyChanged();
}

void GrblEngine::setIdentity(const MachineIdentity &identity)
{
    // Both mappers follow the identified dialect: its own texts, then the
    // connection's enumerated ones, which come after this (codesDescribed). An
    // identification again (a reboot) may bring firmware without them.
    const auto *dialect = grblDialect(identity.dialectId);
    GrblErrorCodeMapper::instance()->setDialect(dialect);
    GrblErrorCodeMapper::instance()->clearDescriptions();
    GrblAlarmCodeMapper::instance()->setDialect(dialect);
    GrblAlarmCodeMapper::instance()->clearDescriptions();
    m_settings->setDialect(dialect);
    m_identified = true;
    m_firmware = QStringList{ identity.firmware, identity.version }.join(u' ').trimmed();
    emit identifiedChanged();
}

void GrblEngine::forgetConnection()
{
    GrblErrorCodeMapper::instance()->setDialect(nullptr);
    GrblErrorCodeMapper::instance()->clearDescriptions();
    GrblAlarmCodeMapper::instance()->setDialect(nullptr);
    GrblAlarmCodeMapper::instance()->clearDescriptions();
    m_settings->setDialect(nullptr);
    // No value of that connection survives, whichever state the handshake was in (the
    // state machine clears them only when leaving connected). After the backend's
    // offline descriptors, which keep the values of ids still listed.
    m_settings->clear();
    setSettingsLoaded(false);
    if (m_identified || !m_firmware.isEmpty()) {
        m_identified = false;
        m_firmware.clear();
        emit identifiedChanged();
    }
}

void GrblEngine::setSettingsLoaded(bool loaded)
{
    if (std::exchange(m_settingsLoaded, loaded) != loaded)
        emit settingsLoadedChanged();
}

// GrblStatus keeps the last WCO, so it derives whichever position was not reported.
void GrblEngine::reportRecoveryPosition()
{
    const double scale = reportScale();
    const auto inMm = [scale](const GrblCoordinates &position) {
        return Numeric::Position{ position.x() * scale, position.y() * scale,
                                  position.z() * scale };
    };
    std::optional<Numeric::Position> machine;
    std::optional<Numeric::Position> work;
    if (m_grblStatus->mPosKnown())
        machine = inMm(m_grblStatus->mPos());
    if (m_grblStatus->wPosKnown())
        work = inMm(m_grblStatus->wPos());
    m_recovery->positionReported(machine, work);
}

void GrblEngine::setParameters(const MachineParameters &parameters)
{
    const bool ratesChanged = m_parameters.maxRate != parameters.maxRate;
    const bool scaleChanged = m_parameters.reportInches != parameters.reportInches;
    m_parameters = parameters;
    // The last position was scaled with the old $13 and is not reported again until it moves.
    if (scaleChanged)
        reportRecoveryPosition();
    // The jog limits first: the travel inputs read them.
    m_jog->setParameters(parameters);
    if (ratesChanged)
        emit maxRatesChanged();
    newTravelRevision();
}

void GrblEngine::newTravelRevision()
{
    ++m_travelRevision;
    emit travelInputsChanged();
}
