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

#pragma once

#include <QPointer>
#include <QTimer>

#include <functional>
#include <memory>
#include <optional>


#include "JobControl/grbljobfile.h"
#include "JobControl/grbljobrecovery.h"
#include "JogControl/grbljogcontroller.h"
#include "JogControl/grblpositionlist.h"
#include "JogControl/grblpositiontravel.h"
#include "ProbeControl/grblprobecontroller.h"
#include "machine/machinebackend.h"
#include "grblgcodestate.h"
#include "grblsettingsmodel.h"
#include "grblstatus.h"
#include "qmlsingletonebase.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

// The machine for QML: its models (status, modal state, settings), the jog
// and probe controllers, the selected file and the running operation. All
// talking to the controller is the MachineBackend's, which may run in another
// thread: the engine asks it through queued invocations and shows what it
// reports.
class GrblEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QtGrbl::GrblProbeController *probe READ probe CONSTANT)
    // Job recovery (design 2026-12-20 §5.7).
    Q_PROPERTY(QtGrbl::GrblJobRecovery *recovery READ recovery CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QtGrbl::GrblActivity::Activity activity READ activity NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(double jobProgress READ jobProgress NOTIFY jobProgressChanged)
    // Since the running (or last) operation started; ticks each second.
    Q_PROPERTY(int elapsedSeconds READ elapsedSeconds NOTIFY elapsedChanged)
    // Estimated time left of the running job or grid scan, or -1 while there
    // is none (no estimate yet, Find Z 0, travel, nothing running).
    Q_PROPERTY(double remainingSeconds READ remainingSeconds NOTIFY elapsedChanged)
    Q_PROPERTY(QString filePath READ filePath WRITE setFilePath NOTIFY filePathChanged)
    Q_PROPERTY(QtGrbl::GrblJobFile *job READ job CONSTANT)
    Q_PROPERTY(QtGrbl::GrblGCodeState *gcodeState READ gcodeState CONSTANT)
    Q_PROPERTY(QtGrbl::GrblStatus *grblStatus READ grblStatus CONSTANT)
    Q_PROPERTY(QtGrbl::GrblSettingsModel *settings READ settings CONSTANT)
    Q_PROPERTY(QtGrbl::GrblJogController *jog READ jog CONSTANT)
    Q_PROPERTY(QtGrbl::GrblPositionList *positions READ positions CONSTANT)
    Q_PROPERTY(bool homed READ homed NOTIFY homedChanged)
    // Homing is enabled ($22 as the dialect reads it); the job-recovery dialog's homing gate.
    Q_PROPERTY(bool homingEnabled READ homingEnabled NOTIFY homingEnabledChanged)
    // Laser mode ($32=1) as the controller last reported it; false while unknown.
    Q_PROPERTY(bool laserMode READ laserMode NOTIFY laserModeChanged)
    // The X, Y and Z max rates, mm/min; 0 while unknown.
    Q_PROPERTY(QList<double> maxRates READ maxRates NOTIFY maxRatesChanged)
    // Changes whenever travelError() may answer differently: bind to it.
    Q_PROPERTY(int travelRevision READ travelRevision NOTIFY travelInputsChanged)
    // The connected controller identified itself; its firmware's display name.
    Q_PROPERTY(bool identified READ identified NOTIFY identifiedChanged)
    Q_PROPERTY(QString firmware READ firmware NOTIFY identifiedChanged)
    // The settings read of this connection was acknowledged.
    Q_PROPERTY(bool settingsLoaded READ settingsLoaded NOTIFY settingsLoadedChanged)
public:
    explicit GrblEngine(QObject *parent = nullptr);
    virtual ~GrblEngine();

    static GrblEngine *instance()
    {
        static GrblEngine instance;
        return &instance;
    }

    // Asks backend from now on and shows what it reports; its probing
    // session goes to the probe controller. Call before backend moves to
    // another thread. Detached, requests are dropped.
    void attach(QtGrbl::MachineBackend *backend);
    void detach();
    Q_INVOKABLE void identify();
    bool identified() const { return m_identified; }
    QString firmware() const { return m_firmware; }
    bool settingsLoaded() const { return m_settingsLoaded; }
    // The backend's MachineParameters: max rates, travel inputs, jog limits and feed.
    void setParameters(const QtGrbl::MachineParameters &parameters);
    Q_INVOKABLE void start();
    // The selected file with these start options (a resume or a recovery, design 2026-12-20).
    void startFrom(const QtGrbl::JobStart &start);
    GrblJobRecovery *recovery() const { return m_recovery.get(); }
    Q_INVOKABLE void startProbing();
    // Probes down at the current XY and sets the active WCS's Z zero there
    // (GrblProbeSession::beginFindZero()).
    Q_INVOKABLE void findZero();
    // Saves the reported machine position (mm, whatever the report units) as a new
    // entry of positions. Homed, idle and not busy only: a moving machine's
    // report is already behind. Returns the new row, or -1 with the reason
    // in error.
    Q_INVOKABLE int savePosition();
    // Travels to the saved position at row: Z up to the top, then XY
    // (planPositionTravel()). False, with the reason in error, when refused.
    Q_INVOKABLE bool goToPosition(int row);
    // After goToPosition(row), with the tool at the top above the entry:
    // descends at the jog feed to the approach height (a G38.3 probe: a
    // contact on the way ends it back at the top, with the reason in error),
    // then Find Z 0 from there, never below the saved Z - 1 mm
    // (planPositionTravel()). False, with the reason in error, when refused.
    Q_INVOKABLE bool findZeroAtPosition(int row);
    // Why goToPosition(row) would be refused by planPositionTravel() now
    // (not homed, limits unknown, outside the envelope or above the top, Z
    // homing down, no room above the plate...), or empty. Busy and machine
    // state are the caller's to check. Re-read on travelInputsChanged.
    Q_INVOKABLE QString travelError(int row) const;
    int travelRevision() const { return m_travelRevision; }
    QList<double> maxRates() const;
    Q_INVOKABLE void cancelOperation();
    GrblProbeController *probe() const { return m_probe.get(); }
    bool busy() const { return m_activity != GrblActivity::None; }
    GrblActivity::Activity activity() const { return m_activity; }
    QString error() const { return m_error; }
    double jobProgress() const { return m_jobProgress; }
    int elapsedSeconds() const { return int(elapsedMs() / 1000); }
    double remainingSeconds() const;
    // Replaces the monotonic clock (ms) the times are measured with.
    void setClockForTest(std::function<qint64()> msecNow) { m_clock = std::move(msecNow); }
    Q_INVOKABLE void home();
    Q_INVOKABLE void returnToZero();
    Q_INVOKABLE void resetToZero();
    Q_INVOKABLE void hold();
    Q_INVOKABLE void resume();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void reset();
    Q_INVOKABLE void resetAlarm();
    Q_INVOKABLE void updateGCodeState();
    Q_INVOKABLE void subscribeStatusUpdate();
    Q_INVOKABLE void unsubscribeStatusUpdate();
    Q_INVOKABLE void requestSettings();
    Q_INVOKABLE void clearSettings();

    QString filePath() const { return m_filePath; }
    // The selected file's statistics and lines, for the job panel.
    GrblJobFile *job() const { return m_job.get(); }

    GrblGCodeState *gcodeState() const { return m_gcodeState.get(); }

    void setFilePath(const QString &fileUrl);

    QtGrbl::GrblStatus *grblStatus() const { return m_grblStatus.get(); }

    QtGrbl::GrblSettingsModel *settings() const { return m_settings.get(); }


    QtGrbl::GrblJogController *jog() const { return m_jog.get(); }

    QtGrbl::GrblPositionList *positions() const { return m_positions.get(); }

    // As the backend last reported: homing completed and nothing since lost
    // the position; homing is enabled.
    bool homed() const { return m_homed; }
    bool homingEnabled() const { return m_homingEnabled; }
    bool laserMode() const;

    Q_INVOKABLE void resetState();
    // Before the application quits: the backend leaves a moving machine safe
    // and closes the port (MachineBackend::shutdown()). Waits for it when it
    // runs in another thread.
    void shutdown();
    // After the backend has shut down (MachineBackendHost::shutdown(), shutdown()): the
    // facades' own last work, the recovery checkpoint's final write.
    void shutdownFacade();

    Q_INVOKABLE void applySettings();
    Q_INVOKABLE void saveSettings(const QUrl &fileUrl) const;
    // GrblJogController's jogs and button releases.
    void sendJog(const QtGrbl::JogRequest &request);
    void cancelJog();

signals:
    void busyChanged();
    void errorChanged();
    void jobProgressChanged();
    void elapsedChanged();
    void operationCompleted();
    void filePathChanged();
    void homedChanged();
    void homingEnabledChanged();
    void laserModeChanged();
    void travelInputsChanged();
    void maxRatesChanged();
    void identifiedChanged();
    void settingsLoadedChanged();

private:
    // Calls request(backend) in the backend's thread: at once when it is
    // this one. Dropped while detached.
    template<typename Request>
    void toBackend(Request &&request)
    {
        if (!m_backend)
            return;
        QMetaObject::invokeMethod(m_backend.data(),
                                  [backend = m_backend.data(),
                                   request = std::forward<Request>(request)] { request(backend); });
    }
    void setActivity(GrblActivity::Activity activity);
    void setIdentity(const QtGrbl::MachineIdentity &identity);
    // Disconnected: no identity, loaded settings or connection code texts.
    void forgetConnection();
    void setSettingsLoaded(bool loaded);
    void newTravelRevision();
    void setError(const QString &error);
    QString automaticMapPath() const;
    // The recovery facade's inputs and outputs that do not come from the backend.
    void connectRecovery();
    // The last reported position, in mm, to the job recovery.
    void reportRecoveryPosition();
    // mm per reported unit.
    double reportScale() const;
    // ProbeSettings::ceilingZ for Find Z 0's retract: NaN unless homed.
    double retractCeiling() const;
    // The last reported MPos in mm, whatever $13 says.
    Numeric::Position machinePosition() const;
    // planPositionTravel() from the GUI models.
    TravelPlan planTravel(const SavedPosition &position) const;
    // The plan for the saved position at row, checked for goToPosition() and
    // findZeroAtPosition(): not busy, the row exists (missing is the error
    // otherwise), the machine position is known and the planner accepts it.
    // Empty, with the reason in error, when refused.
    std::optional<TravelPlan> positionPlan(int row, const QString &missing);
    // The operation clock follows the activity and GRBL's Hold/Door state.
    void startClock();
    void stopClock();
    void updatePause();
    qint64 clockEnd() const;
    qint64 elapsedMs() const;
    // Elapsed minus the time in Hold or Door.
    qint64 runMs() const;

    QPointer<MachineBackend> m_backend;
    MachineParameters m_parameters;
    GrblActivity::Activity m_activity = GrblActivity::None;
    QString m_error;
    double m_jobProgress = 0;
    // MachineBackend::jobEstimateChanged().
    double m_jobDoneSeconds = 0;
    double m_jobTotalSeconds = 0;
    std::function<qint64()> m_clock;
    qint64 m_startedAt = 0;
    std::optional<qint64> m_endedAt = 0; // Empty while an operation runs.
    qint64 m_pausedMs = 0; // Closed Hold/Door periods.
    std::optional<qint64> m_pausedAt; // The open one's start.
    QTimer m_elapsedTick;
    bool m_homed = false;
    bool m_homingEnabled = false;
    int m_travelRevision = 0;
    std::unique_ptr<GrblProbeController> m_probe;
    std::unique_ptr<GrblJobRecovery> m_recovery;

    // The selected job, absolute; empty when none.
    QString m_filePath;
    std::unique_ptr<GrblJobFile> m_job;
    std::unique_ptr<GrblGCodeState> m_gcodeState;
    std::unique_ptr<GrblStatus> m_grblStatus;
    std::unique_ptr<GrblSettingsModel> m_settings;
    std::unique_ptr<QtGrbl::GrblJogController> m_jog;
    std::unique_ptr<GrblPositionList> m_positions;
    bool m_identified = false;
    QString m_firmware;
    bool m_settingsLoaded = false;
};

class QmlGrblEngine : public QmlSingletoneBase<GrblEngine>
{
    Q_GADGET
    QML_FOREIGN(GrblEngine)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblEngine)
};

} // namespace QtGrbl
