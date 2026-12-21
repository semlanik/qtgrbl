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

#include "../JobControl/grblgcodestatistics.h"
#include "../JogControl/grbljogsequencer.h"
#include "../ProbeControl/grblmachinesnapshot.h"
#include "../ProbeControl/grblprobesession.h"
#include "../grblpositiontracker.h"
#include "../grblresponse.h"
#include "grbldialects.h"
#include "machinebackend.h"

#include <QTimer>

#include <memory>

namespace QtGrbl {

class GrblSerial;

// The MachineBackend of the GRBL family: one transport and controller, a GrblDialect for what
// differs between GRBL 1.1 and grblHAL (design §4). Everything that talks to GRBL beyond
// single lines: file jobs, probing sessions, the hold-then-reset stop, status polling and its
// deadlines, the machine snapshot before a session, settings read-back, jog sequencing and
// what the replies mean for positions. It lives in the transport's thread, so a busy GUI
// never delays a stop or a deadline. GrblEngine, in the GUI thread, calls it only through
// queued invocations and shows its state from its signals, which carry values only.
class GrblFamilyBackend : public MachineBackend
{
    Q_OBJECT
public:
    explicit GrblFamilyBackend(QObject *parent = nullptr);
    ~GrblFamilyBackend() override;

    QString id() const override { return QStringLiteral("grbl-family"); }

    bool connectPort(const QString &name) override;
    void disconnectPort() override;
    bool isConnected() const override;
    TransportStatus transportStatus() const override;
    int errorCode() const override;
    int alarmCode() const override;
    void clearError() override;
    void clearAlarm() override;
    void sendConsoleCommand(const QString &command, QtGrbl::CommandPriority priority) override;
    void sendLines(const QByteArrayList &lines, QtGrbl::CommandPriority priority) override;
    void setDialectChoice(const QString &choice) override;
    void identify() override;
    void requestSettings() override;
    void refreshModalState() override;
    void subscribeStatusUpdate() override;
    void unsubscribeStatusUpdate() override;
    void home() override;
    void unlock() override;
    void applySettings(const QList<QtGrbl::SettingValue> &changes) override;
    void jog(const QtGrbl::JogRequest &request) override;
    void cancelJog() override;
    // A G-code job from the file at path (empty: none selected). Jobs are
    // compensated with the probe session's map while it compensates.
    void startFile(const QString &path, double maximumSegmentLength,
                   const QtGrbl::JobStart &start) override;
    void startProbing(const QtGrbl::ProbeSettings &settings) override;
    // Probes down at the current XY and sets the active WCS's Z zero there
    // (GrblProbeSession::beginFindZero()).
    void findZero(const QtGrbl::ProbeSettings &settings) override;
    // Travel to a saved position (planPositionTravel()): one jog and its
    // machine target (mm) per step, Z up to the top, then XY. Each step ends
    // on an Idle report at its target; a cancel or stop sends the jog cancel
    // (0x85), with no hold and no reset.
    void travel(const QList<QtGrbl::JogRequest> &steps,
                const QList<QtGrbl::Numeric::Position> &targets) override;
    void cancelOperation() override;
    void hold() override;
    void resume() override;
    void stop() override;
    void reset() override;
    // Before the application quits: hold a machine that may be moving, reset
    // it once the hold completes (up to 3 s) so no Resume can run the rest,
    // and close the port. A hold still decelerating then is left held: a
    // reset mid-motion would raise ALARM:3 and lose the position.
    void shutdown() override;
    // Covariant: GrblEngine attaches GrblProbeController to the GRBL session.
    GrblProbeSession *probeSession() const override { return m_probeSession.get(); }

    // For tests: the transport (simulated port), and the dialect in effect.
    GrblSerial *serial() const;
    const GrblDialect &dialect() const;

    bool busy() const { return m_operation != Operation::None; }
    bool stopping() const { return m_stopState != StopState::None; }
    QString error() const { return m_error; }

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
    // The connection's identification (design §6): asked for but not sent yet,
    // since $I needs Idle or Alarm and an unowned transport (Pending); $I sent,
    // its build info collected until its ok (BuildInfo); grblHAL's $EA, $EE,
    // $EG and $ES read (Enumerations); the identity reported (Done).
    enum class IdentifyStep : uint8_t { None, Pending, BuildInfo, Enumerations, Done };
    // A refresh that waits for the identification, in the order it is sent.
    enum class Query : uint8_t { Settings, ModalState };
    bool identifying() const
    {
        return m_identifyStep == IdentifyStep::Pending
            || m_identifyStep == IdentifyStep::BuildInfo
            || m_identifyStep == IdentifyStep::Enumerations;
    }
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
    // needsIdle: also refuse a known state other than Idle before any query (design §6).
    bool mayBeginOperation(bool needsIdle = false);
    // A line queued now would be sent: connected, no operation or stop, the transport
    // not owned, the serial layer Idle or Busy (otherwise GrblSerial drops it).
    bool acceptsLines() const;
    // Asks $G again when a report's A: differs from the last [GC:] (design §6).
    void checkReportedOutputs(const QtGrbl::MachineStatus &status);
    void beginOperation(Operation operation);
    void prepareOperation();
    void prepareJob();
    // Fills m_job, m_jobSourceLines and m_jobReport's frame with the preamble and tail
    // of a recovery (design 2026-12-20 §6.1); false after abortOperation() with the refusal.
    // lines: grblLines(program).
    bool prepareRecovery(const QByteArray &program, const QList<QByteArray> &lines);
    // Append to m_job and m_jobSourceLines; false after abortOperation(). appendPlain():
    // lines from index first, prefix put before line prefixedLine (1-based; 0 none).
    bool appendPlain(const QList<QByteArray> &lines, qsizetype first, int prefixedLine,
                     const QByteArray &prefix);
    // program transformed against frame from start (unset: frame's state); its line n
    // is the file's line n + lineOffset.
    bool appendCompensated(const QByteArray &program, const MachineSnapshot &frame,
                           const std::optional<QtGrbl::GCodeModalState> &start,
                           int lineOffset);
    void prepareTravel();
    void sendTravelStep();
    void receiveTravelStatus(const GrblResponse &reply);
    void receiveReply(const GrblResponse &reply);
    void receiveSetting(const QtGrbl::SettingValue &setting);
    void setParameters(const QtGrbl::MachineParameters &parameters);
    // Sends $I once the identification is Pending and the machine can answer it.
    void sendIdentify();
    void finishIdentify();
    void receiveEnumeration(QByteArrayView line);
    void finishEnumerations();
    // Drops what an abandoned or a finished enumeration read, so a later
    // identification starts from nothing.
    void setIdentifyStep(IdentifyStep step);
    void clearEnumerations();
    // Records a query until the identification is Done, then sends the recorded ones.
    void waitFor(Query query);
    void sendWaitingQueries();
    void forgetConnection();
    // The dialect in effect, for the transport and the position tracker too.
    void useDialect(const GrblDialect &dialect);
    // A state name as the dialect in effect maps it; Invalid when unknown.
    MachineState stateOf(const GrblResponse &reply) const
    {
        return m_dialect->state(reply.stateName());
    }
    MachineState machineState() const { return m_dialect->state(m_state); }
    // The rules in effect: the transport's line limits follow them.
    void applyCapabilities(const QtGrbl::MachineCapabilities &capabilities);
    void receiveOperationResponse(const GrblResponse &reply);
    void refreshGCodeState();
    void commandFinished(const QByteArray &command, bool success);
    void sendNextLine();
    void finishOperation();
    // Ends the session without a stop: the controller left GRBL idle at
    // clearance with its modes restored, having failed for `error`.
    void endOperationWithError(const QString &error);
    // kind: why a running job (Stream, Finish) ended; jobInterrupted() is emitted first.
    void abortOperation(const QString &reason, bool controllerStopped = false,
                        QtGrbl::JobInterruption kind = QtGrbl::JobInterruption::ControllerError);
    bool streamingJob() const
    {
        return m_operation == Operation::Stream || m_operation == Operation::Finish;
    }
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
    // From m_jobIndex: emits jobLinesChanged() when the acked or resume line changed.
    void updateJobLines();
    double jobDoneSeconds() const;
    double jobTotalSeconds() const { return m_jobSeconds.isEmpty() ? 0 : m_jobSeconds.last(); }
    double jobProgress() const;

    Operation m_operation = Operation::None;
    QByteArray m_state; // The last reported GRBL state name; empty when unknown.
    // The outputs of the last [GC:], and those of the A: a $G was last asked for.
    std::optional<QtGrbl::OutputState> m_modalOutputs;
    std::optional<QtGrbl::OutputState> m_refreshedOutputs;
    MachineSnapshot m_snapshot;
    SnapshotStep m_snapshotStep = SnapshotStep::Settings;
    bool m_sessionCommands = false;
    QString m_error;
    QString m_jobPath;
    double m_maximumSegmentLength = 1;
    JobStart m_jobStart; // Copied when a job starts.
    ProbeSettings m_probeSettings; // Copied when an operation starts.
    QByteArrayList m_job;
    // The source line of each m_job line (grblLines() numbering); 0 for generated lines.
    QList<int> m_jobSourceLines;
    // The last jobLinesChanged() values.
    int m_ackedLine = 0;
    int m_resumeLine = 0;
    // Emitted as jobStarted() before the first line.
    JobStartReport m_jobReport;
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
    // An identification query's reply deadline, restarted by each line of it.
    QTimer m_identifyTimeout;
    // GRBL answers status requests while it runs, holds, dwells or waits for
    // planner space (protocol_execute_realtime() in its loops), so a running
    // session hears from it every StatusUpdateInterval. Silence this long
    // means it has gone away.
    int m_silenceLimit = 30000;
    int m_lineTimeout = 300000;
    bool m_homing = false;
    StopState m_stopState = StopState::None;
    bool m_resyncing = false; // After a snapshot or an identification query timed out.
    bool m_pollingRequested = false; // subscribeStatusUpdate() (the UI).
    bool m_settingsPending = false; // requestSettings() not yet acknowledged.
    QTimer m_stopTimeout;
    QTimer m_statusTimer;
    GrblSerial *m_serial = nullptr; // A child: it moves to the backend's thread with it.
    // "auto" or a forced dialect id (setDialectChoice()).
    QString m_dialectChoice = QStringLiteral("auto");
    const GrblDialect *m_dialect = &grbl11Dialect();
    MachineCapabilities m_capabilities;
    IdentifyStep m_identifyStep = IdentifyStep::None;
    QList<QByteArray> m_buildInfo; // $I's lines so far.
    QByteArray m_banner; // The last startup banner of this connection.
    // The enumerations queued and not yet acknowledged, and what they described so far.
    QByteArrayList m_enumerations;
    CodeDescriptions m_errorTexts;
    CodeDescriptions m_alarmTexts;
    QList<SettingDescriptor> m_settingDescriptors;
    QList<SettingGroup> m_settingGroups;
    // Refreshes asked for while identifying, sent once Done (Settings first, each once).
    QList<Query> m_waitingQueries;
    int m_axisCount = 3; // The identity's axes, for the snapshot ([G54:], [PRB:]).
    // The $n= values reported on this connection, and what they mean.
    QHash<int, QString> m_settingValues;
    MachineParameters m_parameters;
    std::unique_ptr<GrblProbeSession> m_probeSession;
    std::unique_ptr<GrblPositionTracker> m_positionTracker;
    GrblJogSequencer m_jog;
};

} // namespace QtGrbl
