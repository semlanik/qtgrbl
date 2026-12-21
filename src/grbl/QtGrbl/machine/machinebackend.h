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

#include "../grblactivity.h"
#include "../ProbeControl/grblprobetypes.h"
#include "machinetypes.h"
#include "qtgrblcommon.h"

#include <QObject>

namespace QtGrbl {

class ProbeSession;

// Everything the UI and the engine ask of a machine controller, and everything they learn
// from it (design §5.2). A backend lives in the hardware thread: its requests are called
// through QMetaObject::invokeMethod (queued across threads, direct in tests) and its signals
// carry values only. GrblFamilyBackend implements it for GRBL 1.1 and grblHAL.
class MachineBackend : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~MachineBackend() override = default;

    // Registry family id ("grbl-family", "fake").
    virtual QString id() const = 0;

    // Transport. Called in the backend's thread.
    // Opens the port; connectedChanged() follows either way.
    virtual bool connectPort(const QString &name) = 0;
    virtual void disconnectPort() = 0;
    virtual bool isConnected() const = 0;
    virtual TransportStatus transportStatus() const = 0;
    virtual int errorCode() const = 0;
    virtual int alarmCode() const = 0;
    virtual void clearError() = 0;
    virtual void clearAlarm() = 0;
    // A console line; the backend interprets the controller's realtime characters.
    virtual void sendConsoleCommand(const QString &command, QtGrbl::CommandPriority priority) = 0;
    // Plain G-code lines (Return to zero, G92).
    virtual void sendLines(const QByteArrayList &lines, QtGrbl::CommandPriority priority) = 0;

    // "auto" (identify), or a dialect id to force ("grbl", "grblhal"). Disconnected only;
    // emits capabilitiesChanged() and settingsDescribed() with the choice's defaults.
    virtual void setDialectChoice(const QString &choice) = 0;

    // The connection handshake (GrblStateMachine's connecting state).
    virtual void identify() = 0;
    // The settings ($ES descriptions first when the dialect has them); settingsLoaded() follows.
    virtual void requestSettings() = 0;
    virtual void refreshModalState() = 0;
    virtual void subscribeStatusUpdate() = 0;
    virtual void unsubscribeStatusUpdate() = 0;

    // Machine commands.
    virtual void home() = 0;
    virtual void unlock() = 0;
    // Writes the changed settings in the dialect's order, then reads them back.
    virtual void applySettings(const QList<QtGrbl::SettingValue> &changes) = 0;
    virtual void jog(const QtGrbl::JogRequest &request) = 0;
    virtual void cancelJog() = 0;

    // Operations; activityChanged() reports their start and end.
    // start: JobStart{} runs the whole file; a recovery resumes it (design 2026-12-20 §6.1).
    virtual void startFile(const QString &path, double maximumSegmentLength,
                           const QtGrbl::JobStart &start) = 0;
    virtual void startProbing(const QtGrbl::ProbeSettings &settings) = 0;
    virtual void findZero(const QtGrbl::ProbeSettings &settings) = 0;
    // One step per request (Travel kind) and its machine target (mm).
    virtual void travel(const QList<QtGrbl::JogRequest> &steps,
                        const QList<QtGrbl::Numeric::Position> &targets) = 0;
    virtual void cancelOperation() = 0;
    virtual void hold() = 0;
    virtual void resume() = 0;
    virtual void stop() = 0;
    virtual void reset() = 0;
    // Before the application quits: leave a moving machine safe and close the port.
    virtual void shutdown() = 0;

    // The probing session, or nullptr when the backend cannot probe. Owned by the backend.
    virtual ProbeSession *probeSession() const = 0;

signals:
    // Also after a failed attempt to connect, with the value unchanged.
    void connectedChanged(bool connected);
    void transportStatusChanged(QtGrbl::TransportStatus status);
    void errorCodeChanged(int code);
    void alarmCodeChanged(int code);
    // Console records. isStatus: a status poll or a status report.
    void commandSent(const QByteArray &command, bool isStatus);
    void responseReceived(const QByteArray &response, bool isStatus);

    void identified(const QtGrbl::MachineIdentity &identity,
                    const QtGrbl::MachineCapabilities &capabilities);
    // The rules and capabilities in effect changed: dialect choice, identification, disconnect.
    void capabilitiesChanged(const QtGrbl::MachineCapabilities &capabilities);
    void codesDescribed(const QtGrbl::CodeDescriptions &errors,
                        const QtGrbl::CodeDescriptions &alarms);
    void settingsDescribed(const QList<QtGrbl::SettingDescriptor> &settings,
                           const QList<QtGrbl::SettingGroup> &groups);
    // The settings read of requestSettings() was acknowledged.
    void settingsLoaded();

    void statusReported(const QtGrbl::MachineStatus &status);
    void modalStateReported(const QtGrbl::ModalState &state);
    void settingReported(const QtGrbl::SettingValue &value);
    void parametersChanged(const QtGrbl::MachineParameters &parameters);

    // An operation began (its activity) or ended (None).
    void activityChanged(QtGrbl::GrblActivity::Activity activity);
    // Every error the backend sets, even an unchanged one.
    void errorChanged(const QString &error);
    void jobProgressChanged(double progress);
    void jobEstimateChanged(double doneSeconds, double totalSeconds);
    void operationCompleted();
    // Jobs only (design 2026-12-20 §5.2). Just before the first line is sent.
    void jobStarted(const QtGrbl::JobStartReport &report);
    // Source lines (1-based) of the last acknowledged line and of the first line that may not
    // have run yet (rolled back by the planner depth); on every acknowledgement changing either.
    void jobLinesChanged(int ackedLine, int resumeLine);
    // Before activityChanged(None) when a job that sent lines ends unfinished.
    void jobInterrupted(QtGrbl::JobInterruption kind, const QString &reason);
    // Before activityChanged(None) and operationCompleted() when a job ran to its end.
    void jobCompleted();
    void referenceChanged(bool homed, bool homingEnabled);
};

} // namespace QtGrbl
