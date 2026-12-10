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

#include <memory>

#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QTimer>

#include "JogControl/grbljogcontroller.h"
#include "ProbeControl/grblprobecontroller.h"
#include "grblgcodestate.h"
#include "grblpositiontracker.h"
#include "grblresponse.h"
#include "grblsettingsmodel.h"
#include "grblstatus.h"
#include "pausabletimer.h"
#include "qmlsingletonebase.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

class GrblSerial;

class GrblEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QtGrbl::GrblProbeController *probe READ probe CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(double jobProgress READ jobProgress NOTIFY jobProgressChanged)
    Q_PROPERTY(QString filePath READ filePath WRITE setFilePath NOTIFY filePathChanged)
    Q_PROPERTY(QtGrbl::GrblGCodeState *gcodeState READ gcodeState CONSTANT)
    Q_PROPERTY(QtGrbl::GrblStatus *grblStatus READ grblStatus CONSTANT)
    Q_PROPERTY(QtGrbl::GrblSettingsModel *settings READ settings CONSTANT)
    Q_PROPERTY(QtGrbl::GrblSettingsSortingModel *settingsProxy READ settingsProxy CONSTANT)
    Q_PROPERTY(QtGrbl::GrblJogController *jog READ jog CONSTANT)
public:
    explicit GrblEngine(QObject *parent = nullptr);
    virtual ~GrblEngine();

    static GrblEngine *instance()
    {
        static GrblEngine instance;
        return &instance;
    }

    void attach(GrblSerial *serialEngine);
    Q_INVOKABLE void start();
    Q_INVOKABLE void startProbing();
    // Probes down at the current XY and sets the active WCS's Z zero there
    // (GrblProbeController::beginFindZero()).
    Q_INVOKABLE void findZero();
    Q_INVOKABLE void cancelOperation();
    GrblProbeController *probe() const { return m_probe.get(); }
    bool busy() const { return m_operation != Operation::None; }
    QString error() const { return m_error; }
    double jobProgress() const { return m_job.isEmpty() ? 0 : double(m_jobIndex) / m_job.size(); }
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

    QString filePath() const { return QFileInfo(m_file).absoluteFilePath(); }

    GrblGCodeState *gcodeState() const { return m_gcodeState.get(); }

    void setFilePath(const QString &fileUrl);

    QtGrbl::GrblStatus *grblStatus() const { return m_grblStatus.get(); }

    QtGrbl::GrblSettingsModel *settings() const { return m_settings.get(); }

    GrblSettingsSortingModel *settingsProxy() const { return m_settingsProxy.get(); }

    QtGrbl::GrblJogController *jog() const { return m_jog.get(); }

    // What the controller's events mean for homing, a found zero and the map.
    GrblPositionTracker *positionTracker() const { return m_positionTracker.get(); }

    Q_INVOKABLE void resetState();
    // Before the application quits: hold a machine that may be moving and
    // close the port once the '!' is written. Never resets (that would raise
    // ALARM:3 mid-motion); GRBL keeps its position in the hold.
    void shutdown();

    Q_INVOKABLE void applySettings();
    Q_INVOKABLE void saveSettings(const QUrl &fileUrl) const;
    // Drops jog lines still waiting in the transport queue; returns how many.
    int withdrawQueuedJogs();

signals:
    void busyChanged();
    void errorChanged();
    void jobProgressChanged();
    void operationCompleted();
    void consoleOutputChanged();
    void filePathChanged();

    void sendCommand(const QByteArray &command, QtGrbl::CommandPriority prio);
    void sendCommand(const QByteArrayList &command, QtGrbl::CommandPriority prio);
    void gcodeStateChanged();
    void grblStateChanged();
    // Every acknowledged line (ok or error), session or not.
    void commandAcknowledged(const QByteArray &command, bool success);
    // Every ALARM:<code> line GRBL sends.
    void alarmReceived(int code);
    // GRBL started up without a reset of ours: its position is lost.
    void controllerRebooted();

private:
    enum class Operation { None, StartProbe, StartZero, StartFile, Probe, Stream, Finish };
    // The snapshot query awaiting its reply: $$, $G and $# each wait for their
    // ok, then a status report must say the machine is idle.
    enum class SnapshotStep : uint8_t { Settings, Modal, Parameters, Status };
    // An aborted session that may be moving is held first and reset only once
    // GRBL reports it stopped; the transport stays owned until then.
    // HoldingSawJog: a Jog report came, so an Idle one means the hold
    // cancelled the jog (only then does a stop end in Idle).
    enum class StopState : uint8_t { None, Holding, HoldingSawJog };
    // Reading $$, $G, $# and a status before a session's first line.
    bool acquiringSnapshot() const
    {
        return m_operation == Operation::StartProbe || m_operation == Operation::StartZero
            || m_operation == Operation::StartFile;
    }
    void initStatusUpdates();
    void beginOperation(Operation operation);
    void prepareOperation();
    void receiveReply(const GrblResponse &reply);
    void receiveOperationResponse(const GrblResponse &reply);
    void refreshGCodeState();
    void commandFinished(const QByteArray &command, bool success);
    void sendNextLine();
    void finishOperation();
    // Ends the session without a stop: the controller left GRBL idle at
    // clearance with its modes restored, having failed for `error`.
    void endOperationWithError(const QString &error);
    void abortOperation(const QString &reason, bool controllerStopped = false);
    // A running session (probing, streaming, finishing) watches GRBL.
    bool watching() const
    {
        return m_operation == Operation::Probe || m_operation == Operation::Stream
            || m_operation == Operation::Finish;
    }
    bool stopping() const { return m_stopState != StopState::None; }
    void startWatch();
    void watchResponse(const GrblResponse &reply);
    void startLineTimeout();
    void updatePolling();
    void endWatch();
    void beginStop();
    void receiveStopResponse(const GrblResponse &reply);
    void resetStoppedMachine();
    void endStop();
    void setError(const QString &error);
    QString automaticMapPath() const;
    Operation m_operation = Operation::None;
    MachineSnapshot m_snapshot;
    SnapshotStep m_snapshotStep = SnapshotStep::Settings;
    bool m_sessionCommands = false;
    QString m_error;
    QByteArrayList m_job;
    qsizetype m_jobIndex = 0;
    // A snapshot query's reply deadline, then the current line's
    // acknowledgement deadline: paused while GRBL reports Hold or Door.
    PausableTimer m_operationTimeout;
    // Running sessions: a silence watchdog fed by every reply.
    QTimer m_silenceTimeout;
    // GRBL answers status requests while it runs, holds, dwells or waits for
    // planner space (protocol_execute_realtime() in its loops), so a running
    // session hears from it every StatusUpdateInterval. Silence this long
    // means it has gone away.
    int m_silenceLimit = 30000;
    int m_lineTimeout = 300000;
    bool m_homing = false;
    StopState m_stopState = StopState::None;
    bool m_resyncing = false; // After a snapshot query timed out.
    bool m_pollingRequested = false; // subscribeStatusUpdate() (the UI).
    bool m_settingsPending = false; // requestSettings() not yet acknowledged.
    QTimer m_stopTimeout;
    std::unique_ptr<GrblProbeController> m_probe;

    QFile m_file;
    QPointer<GrblSerial> m_serialEngine;
    std::unique_ptr<GrblGCodeState> m_gcodeState;
    std::unique_ptr<GrblStatus> m_grblStatus;
    std::unique_ptr<GrblSettingsModel> m_settings;
    std::unique_ptr<GrblSettingsSortingModel> m_settingsProxy;
    // Before m_jog, which reads it.
    std::unique_ptr<GrblPositionTracker> m_positionTracker;
    QTimer m_statusTimer;
    inline static QJSEngine *s_engine = nullptr;
    std::unique_ptr<QtGrbl::GrblJogController> m_jog;
};

class QmlGrblEngine : public QmlSingletoneBase<GrblEngine>
{
    Q_GADGET
    QML_FOREIGN(GrblEngine)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblEngine)
};

} // namespace QtGrbl

//Q_DECLARE_METATYPE(QtGrbl::GrblEngine)
