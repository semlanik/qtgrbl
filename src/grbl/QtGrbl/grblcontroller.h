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

#pragma once

#include "grblactivity.h"
#include <memory>

#include <QObject>
#include <QPointer>
#include <QTimer>

#include "JogControl/grbljogsequencer.h"
#include "ProbeControl/grblmachinesnapshot.h"
#include "ProbeControl/grblprobesession.h"
#include "grblpositiontracker.h"
#include "grblresponse.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

class GrblSerial;

// Everything that talks to GRBL beyond single lines: file jobs, probing
// sessions, the hold-then-reset stop, status polling and its deadlines, the
// machine snapshot before a session, settings read-back, jog sequencing and
// what the replies mean for positions. It lives in the transport's thread,
// so a busy GUI never delays a stop or a deadline. GrblEngine, in the GUI
// thread, calls it only through queued invocations and shows its state from
// its signals, which carry values only.
class GrblController : public QObject
{
    Q_OBJECT
public:
    explicit GrblController(QObject *parent = nullptr);
    ~GrblController() override;

    void attach(GrblSerial *serial);
    GrblProbeSession *probeSession() const { return m_probeSession.get(); }

    bool busy() const { return m_operation != Operation::None; }
    bool stopping() const { return m_stopState != StopState::None; }
    QString error() const { return m_error; }

    // Requests from GrblEngine.
    // A G-code job from the file at path (empty: none selected). Jobs are
    // compensated with the probe session's map while it compensates.
    void startFile(const QString &path, double maximumSegmentLength);
    void startProbing(const QtGrbl::ProbeSettings &settings);
    // Probes down at the current XY and sets the active WCS's Z zero there
    // (GrblProbeSession::beginFindZero()).
    void findZero(const QtGrbl::ProbeSettings &settings);
    // Travel to a saved position (planPositionTravel()): one $J= line and its
    // machine target (mm) per step, Z up to the top, then XY. Each step ends
    // on an Idle report at its target; a cancel or stop sends the jog cancel
    // (0x85), with no hold and no reset.
    void travel(const QByteArrayList &lines, const QList<QtGrbl::Numeric::Position> &targets);
    void cancelOperation();
    void hold();
    void resume();
    void stop();
    void reset();
    // Before the application quits: hold a machine that may be moving, reset
    // it once the hold completes (up to 3 s) so no Resume can run the rest,
    // and close the port. A hold still decelerating then is left held: a
    // reset mid-motion would raise ALARM:3 and lose the position.
    void shutdown();
    void subscribeStatusUpdate();
    void unsubscribeStatusUpdate();
    void requestSettings();
    // The changed settings as $N=value lines, then a $$ to read them back.
    void applySettings(const QByteArrayList &settings);
    // A $J= line from GrblJogController, and the release of its button.
    void jog(const QByteArray &command);
    void cancelJog();

signals:
    // An operation began (its activity) or ended (None).
    void activityChanged(QtGrbl::GrblActivity::Activity activity);
    // Every error the controller sets, even an unchanged one: GrblEngine shows
    // errors of its own between them.
    void errorChanged(const QString &error);
    void jobProgressChanged(double progress);
    // Estimated seconds of the job lines run so far and of the whole job, at
    // the programmed feeds and the max rates ($110-$112). With each ok.
    void jobEstimateChanged(double doneSeconds, double totalSeconds);
    void operationCompleted();
    void referenceChanged(bool homed, bool homingEnabled);
    // Status reports, $G and $$ lines, for the models GrblEngine shows.
    void reportReceived(const QtGrbl::GrblResponse &reply);

private:
    enum class Operation {
        None,
        StartProbe,
        StartZero,
        StartFile,
        StartTravel,
        Probe,
        Stream,
        Finish,
        Travel,
    };
    // The activity an operation reports from its first step (StartFile,
    // StartProbe, StartZero, StartTravel) to its end; later steps keep it.
    static GrblActivity::Activity startActivity(Operation operation);
    // The snapshot query awaiting its reply: $$, $G and $# each wait for their
    // ok, then a status report must say the machine is idle.
    enum class SnapshotStep : uint8_t { Settings, Modal, Parameters, Status };
    // An aborted session that may be moving is held first and reset only once
    // GRBL reports it stopped; the transport stays owned until then.
    // HoldingSawJog: a Jog report came, so an Idle one means the hold
    // cancelled the jog (only then does a stop end in Idle).
    enum class StopState : uint8_t { None, Holding, HoldingSawJog };
    // The jog a travel runs: up to the top, then XY there.
    enum class TravelStep : uint8_t { Raise, Move };
    static constexpr int TravelSteps = 2;
    // How far GRBL has got with the step's jog. GRBL sets Jog before it
    // writes the jog's ok (jog.c), so only a report sent before the ok may
    // still say Idle where the jog started; after it, Idle away from the
    // target means the jog stopped short.
    enum class TravelProgress : uint8_t { AwaitingOk, Planned };
    // Reading $$, $G, $# and a status before a session's first line.
    bool acquiringSnapshot() const
    {
        return m_operation == Operation::StartProbe || m_operation == Operation::StartZero
            || m_operation == Operation::StartFile || m_operation == Operation::StartTravel;
    }
    // A running session (probing, streaming, finishing, travelling) watches GRBL.
    bool watching() const
    {
        return m_operation == Operation::Probe || m_operation == Operation::Stream
            || m_operation == Operation::Finish || m_operation == Operation::Travel;
    }
    bool connected() const;
    void send(const QByteArray &command, CommandPriority priority);
    bool mayBeginOperation();
    void beginOperation(Operation operation);
    void prepareOperation();
    void prepareJob();
    void prepareTravel();
    void sendTravelStep();
    void receiveTravelStatus(const GrblResponse &reply);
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
    void setJobIndex(qsizetype index);
    double jobDoneSeconds() const;
    double jobTotalSeconds() const { return m_jobSeconds.isEmpty() ? 0 : m_jobSeconds.last(); }
    double jobProgress() const;

    Operation m_operation = Operation::None;
    QByteArray m_state; // The last reported GRBL state name; empty when unknown.
    MachineSnapshot m_snapshot;
    SnapshotStep m_snapshotStep = SnapshotStep::Settings;
    bool m_sessionCommands = false;
    QString m_error;
    QString m_jobPath;
    double m_maximumSegmentLength = 1;
    ProbeSettings m_probeSettings; // Copied when an operation starts.
    QByteArrayList m_job;
    // Estimated seconds from the job's start to the end of each m_job line.
    QList<double> m_jobSeconds;
    qsizetype m_jobIndex = 0;
    // A travel's lines and machine targets, one per TravelStep.
    QByteArrayList m_travelLines;
    QList<Numeric::Position> m_travelTargets;
    TravelStep m_travelStep = TravelStep::Raise;
    TravelProgress m_travelProgress = TravelProgress::AwaitingOk;
    // A snapshot query's reply deadline, then the current line's
    // acknowledgement deadline: restarted by each Hold or Door report.
    QTimer m_operationTimeout;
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
    QTimer m_statusTimer;
    QPointer<GrblSerial> m_serial;
    std::unique_ptr<GrblProbeSession> m_probeSession;
    std::unique_ptr<GrblPositionTracker> m_positionTracker;
    GrblJogSequencer m_jog;
};

} // namespace QtGrbl
