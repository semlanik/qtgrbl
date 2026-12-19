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

#include "grbllanguage.h"
#include "grblserial.h"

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
    : QObject(parent), m_controller(std::make_unique<GrblFamilyBackend>()),
      m_probe(std::make_unique<GrblProbeController>()),
      m_job(std::make_unique<GrblJobFile>()),
      m_gcodeState(std::make_unique<GrblGCodeState>()),
      m_grblStatus(std::make_unique<GrblStatus>()),
      m_settings(std::make_unique<GrblSettingsModel>()),
      m_jog(std::make_unique<GrblJogController>(m_settings.get(), this)),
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
    connect(m_settings.get(), &GrblSettingsModel::settingUpdated, this, [this](int code) {
        if (code >= 110 && code <= 112)
            emit maxRatesChanged();
    });
    m_positions->setSettingsPath(GrblLanguage::settingsPath());
    // planTravel()'s inputs, for travelError(): homing, the settings ($23,
    // $110-$112, $130-$132; the jog limits follow them first, connected in
    // the jog controller's constructor), the jog feed, the probe distance,
    // plate and clearance, and the language of the message.
    const auto newTravelRevision = [this] {
        ++m_travelRevision;
        emit travelInputsChanged();
    };
    connect(this, &GrblEngine::homedChanged, this, newTravelRevision);
    connect(m_settings.get(), &GrblSettingsModel::settingUpdated, this, newTravelRevision);
    connect(m_jog.get(), &GrblJogController::feedRateChanged, this, newTravelRevision);
    connect(m_probe.get(), &GrblProbeController::configurationChanged, this, newTravelRevision);
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, newTravelRevision);
    // Model text is translated when read: re-announce it in the new language.
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        m_gcodeState->retranslate();
        m_grblStatus->retranslate();
        m_settings->retranslate();
        m_job->retranslate();
    });

    // Each selection, the same file again included, is scanned afresh.
    connect(this, &GrblEngine::filePathChanged, this, [this] { m_job->load(m_filePath); });

    // What the controller reports. Queued when it runs in another thread, in
    // the order it was emitted.
    auto *controller = m_controller.get();
    connect(controller, &GrblFamilyBackend::activityChanged, this,
            [this](GrblActivity::Activity activity) {
        const auto previous = std::exchange(m_activity, activity);
        if (previous == GrblActivity::None && activity != GrblActivity::None)
            startClock();
        else if (previous != GrblActivity::None && activity == GrblActivity::None)
            stopClock();
        emit busyChanged();
    });
    connect(controller, &GrblFamilyBackend::errorChanged, this, &GrblEngine::setError);
    connect(controller, &GrblFamilyBackend::jobProgressChanged, this, [this](double progress) {
        m_jobProgress = progress;
        emit jobProgressChanged();
    });
    connect(controller, &GrblFamilyBackend::jobEstimateChanged, this,
            [this](double doneSeconds, double totalSeconds) {
        m_jobDoneSeconds = doneSeconds;
        m_jobTotalSeconds = totalSeconds;
        emit elapsedChanged();
    });
    connect(controller, &GrblFamilyBackend::operationCompleted, this,
            &GrblEngine::operationCompleted);
    connect(controller, &GrblFamilyBackend::referenceChanged, this,
            [this](bool homed, bool homingEnabled) {
                m_homingEnabled = homingEnabled;
                if (m_homed != homed) {
                    m_homed = homed;
                    emit homedChanged();
                }
            });
    connect(controller, &GrblFamilyBackend::reportReceived, this, &GrblEngine::receiveReport);

    m_probe->attach(controller->probeSession());
    // A scan's map is here (mapProbed) before the controller ends the
    // operation.
    connect(m_probe.get(), &GrblProbeController::mapProbed, this, [this] {
        const auto path = automaticMapPath();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())
            || !m_probe->save(QUrl::fromLocalFile(path))) {
            setError(tr("Map is available in memory but automatic saving failed: %1")
                         .arg(m_probe->error()));
        }
    });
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

void GrblEngine::attach(GrblSerial *serialEngine)
{
    if (m_attached) {
        qCritical() << "Already attached to serial engine";
        return;
    }
    // The controller owns the transport the engine's lines go to.
    Q_ASSERT(serialEngine == m_controller->serial());
    m_attached = true;
    connect(this, qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            serialEngine,
            qOverload<const QByteArray &, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
    connect(this,
            qOverload<const QByteArrayList &, QtGrbl::CommandPriority>(&GrblEngine::sendCommand),
            serialEngine,
            qOverload<QByteArrayList, QtGrbl::CommandPriority>(&GrblSerial::sendCommand));
}

void GrblEngine::receiveReport(const GrblResponse &reply)
{
    switch (reply.kind()) {
    case GrblResponse::Kind::GCodeState:
        m_gcodeState->parseRawData(reply.raw());
        break;
    case GrblResponse::Kind::Status:
        m_grblStatus->parseRawData(reply.raw());
        break;
    case GrblResponse::Kind::Setting:
        if (!m_settings->parseItemData(reply.raw()))
            qDebug() << "Unknown setting received" << reply.raw();
        break;
    default:
        break;
    }
}

void GrblEngine::shutdown()
{
    auto *controller = m_controller.get();
    // The controller holds a moving machine and closes the port; the event
    // loop is about to end, so wait for it.
    QMetaObject::invokeMethod(controller, [controller] { controller->shutdown(); },
                              controller->thread() == QThread::currentThread()
                                      ? Qt::DirectConnection
                                      : Qt::BlockingQueuedConnection);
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

void GrblEngine::sendJog(const QByteArray &command)
{
    toController([controller = m_controller.get(), command] { controller->jog(command); });
}

void GrblEngine::cancelJog()
{
    toController([controller = m_controller.get()] { controller->cancelJog(); });
}

void GrblEngine::resetState()
{
    m_grblStatus->clear();
    m_gcodeState->clear();
}

void GrblEngine::applySettings()
{
    // The controller refuses them unless GRBL is idle; the changes stay
    // shown until the $$ read-back replaces them.
    const auto settings = m_settings->serialize(QtGrbl::GrblSettingsModel::SerializeMode::Changed);
    toController([controller = m_controller.get(), settings] {
        controller->applySettings(settings);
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
    toController([controller = m_controller.get(), path = m_filePath,
                  segment = m_probe->maximumSegmentLength()] {
        controller->startFile(path, segment);
    });
}
void GrblEngine::startProbing()
{
    toController([controller = m_controller.get(), settings = m_probe->settings()] {
        controller->startProbing(settings);
    });
}
void GrblEngine::findZero()
{
    auto settings = m_probe->settings();
    settings.ceilingZ = retractCeiling();
    toController([controller = m_controller.get(), settings] { controller->findZero(settings); });
}
double GrblEngine::retractCeiling() const
{
    // Homed with $130-$132 known: the jog envelope's top, off the Z-top
    // switch (zLowerLimit: GrblJogController names limits by magnitude).
    return m_homed && m_jog->limitsKnown() ? double(m_jog->zLowerLimit()) : qQNaN();
}
double GrblEngine::reportScale() const
{
    // Reported in inches with $13=1; saved positions and settings are mm.
    return m_jog->reportInches() ? 25.4 : 1;
}
Numeric::Position GrblEngine::machinePosition() const
{
    const double scale = reportScale();
    const auto mPos = m_grblStatus->mPos();
    return { mPos.x() * scale, mPos.y() * scale, mPos.z() * scale };
}
QList<double> GrblEngine::maxRates() const
{
    QList<double> rates;
    for (int code = 110; code <= 112; ++code)
        rates.append(m_settings->value(code).value_or(0));
    return rates;
}
TravelPlan GrblEngine::planTravel(const SavedPosition &position) const
{
    const auto setting = [this](int code) { return m_settings->value(code).value_or(0); };
    TravelInputs inputs;
    inputs.target = position.machine;
    inputs.current = machinePosition();
    // The top of the Z envelope, -envelopeMargin(): GrblJogController's
    // limits are named by magnitude, so this is zLowerLimit (zUpperLimit is
    // -$132, the bottom).
    inputs.topZ = m_jog->zLowerLimit();
    inputs.maxTravel = { setting(130), setting(131), setting(132) };
    inputs.limitsKnown = m_jog->limitsKnown();
    inputs.homed = m_homed;
    // $23 bit 2: Z homes toward its negative end. A mask is 0-255.
    const double homingMask = setting(23);
    inputs.zHomesDown = homingMask >= 0 && homingMask < 256 && (int(homingMask) & 4) != 0;
    const double xRate = setting(110);
    const double yRate = setting(111);
    inputs.xyRate = xRate > 0 && yRate > 0 ? std::min(xRate, yRate) : 0;
    inputs.zRate = setting(112);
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
    const QByteArrayList lines{ plan->raise, plan->move };
    const QList<Numeric::Position> targets{ plan->raiseTarget, plan->moveTarget };
    toController([controller = m_controller.get(), lines, targets] {
        controller->travel(lines, targets);
    });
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
    // is the probe session's: report rounding plus half a step ($100-$102).
    const double scale = reportScale();
    const auto current = machinePosition();
    for (int axis = 0; axis < 3; ++axis) {
        const double steps = m_settings->value(100 + axis).value_or(0);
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
    toController([controller = m_controller.get(), settings] { controller->findZero(settings); });
    return true;
}
void GrblEngine::cancelOperation()
{
    toController([controller = m_controller.get()] { controller->cancelOperation(); });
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
    if (!m_attached) {
        qCritical() << "Unable to home, serial engine is null";
        return;
    }
    emit sendCommand(QByteArray("$H"), CommandPriority::Back);
}

void GrblEngine::resetToZero()
{
    if (!m_attached) {
        qCritical() << "Unable to reset the current position to zero, serial engine is null";
        return;
    }

    // A changed Z offset is caught by the next scan's snapshot (begin()).
    emit sendCommand(QByteArray("G92 X0 Y0 Z0"), CommandPriority::Back);
}

void GrblEngine::hold()
{
    if (!m_attached) {
        qCritical() << "Unable to hold, serial engine is null";
        return;
    }
    toController([controller = m_controller.get()] { controller->hold(); });
}

void GrblEngine::resume()
{
    if (!m_attached) {
        qCritical() << "Unable to resume, serial engine is null";
        return;
    }
    toController([controller = m_controller.get()] { controller->resume(); });
}

void GrblEngine::stop()
{
    if (!m_attached) {
        qCritical() << "Unable to stop, serial engine is null";
        return;
    }
    toController([controller = m_controller.get()] { controller->stop(); });
}

void GrblEngine::returnToZero()
{
    if (!m_attached) {
        qCritical() << "Unable to return to zero, serial engine is null";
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
    toController([controller = m_controller.get()] { controller->reset(); });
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

void GrblEngine::subscribeStatusUpdate()
{
    toController([controller = m_controller.get()] { controller->subscribeStatusUpdate(); });
}

void GrblEngine::unsubscribeStatusUpdate()
{
    toController([controller = m_controller.get()] { controller->unsubscribeStatusUpdate(); });
}

void GrblEngine::requestSettings()
{
    toController([controller = m_controller.get()] { controller->requestSettings(); });
}

void GrblEngine::clearSettings()
{
    m_settings->clear();
}

// Wave 0 stubs (contract only).

void GrblEngine::attach(MachineBackend *) { }

void GrblEngine::detach() { }

void GrblEngine::identify() { }

void GrblEngine::setParameters(const MachineParameters &) { }
