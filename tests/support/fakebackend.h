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

#include "machinebackend.h"
#include "probesession.h"

#include <QStringList>
#include <QVariantList>

namespace TestSupport {

// A probe session that records requests; tests emit its signals directly.
class FakeProbeSession : public QtGrbl::ProbeSession
{
    Q_OBJECT
public:
    using QtGrbl::ProbeSession::ProbeSession;
    void setCompensation(bool enabled, const QtGrbl::StoredHeightMap &map = {}) override
    {
        calls << QStringLiteral("setCompensation");
        compensation = enabled;
        lastMap = map;
    }
    void setZeroReference(const QtGrbl::ProbeZeroReference &reference) override
    {
        calls << QStringLiteral("setZeroReference");
        zeroReference = reference;
    }
    void forgetZero() override { calls << QStringLiteral("forgetZero"); }
    void rebindCompensation(const QtGrbl::StoredHeightMap &map) override
    {
        calls << QStringLiteral("rebindCompensation");
        lastMap = map;
    }

    QStringList calls;
    bool compensation = false;
    QtGrbl::StoredHeightMap lastMap;
    QtGrbl::ProbeZeroReference zeroReference;
};

// A MachineBackend that records every request by name, with its arguments in `arguments`
// (same index as `calls`), and answers the state getters from public fields. Tests drive
// the facades by emitting its signals.
class FakeBackend : public QtGrbl::MachineBackend
{
    Q_OBJECT
public:
    explicit FakeBackend(QObject *parent = nullptr)
        : QtGrbl::MachineBackend(parent), probe(new FakeProbeSession(this))
    {
    }

    QString id() const override { return QStringLiteral("fake"); }

    bool connectPort(const QString &name) override
    {
        record("connectPort", { name });
        connected = connectSucceeds;
        emit connectedChanged(connected);
        return connected;
    }
    void disconnectPort() override
    {
        record("disconnectPort");
        connected = false;
        emit connectedChanged(false);
    }
    bool isConnected() const override { return connected; }
    QtGrbl::TransportStatus transportStatus() const override { return status; }
    int errorCode() const override { return error; }
    int alarmCode() const override { return alarm; }
    void clearError() override { record("clearError"); }
    void clearAlarm() override { record("clearAlarm"); }
    void sendConsoleCommand(const QString &command, QtGrbl::CommandPriority priority) override
    {
        record("sendConsoleCommand", { command, int(priority) });
    }
    void sendLines(const QByteArrayList &lines, QtGrbl::CommandPriority priority) override
    {
        QStringList text;
        for (const auto &line : lines)
            text << QString::fromLatin1(line);
        record("sendLines", { text, int(priority) });
    }
    void setDialectChoice(const QString &choice) override
    {
        record("setDialectChoice", { choice });
    }
    void identify() override { record("identify"); }
    void requestSettings() override { record("requestSettings"); }
    void refreshModalState() override { record("refreshModalState"); }
    void subscribeStatusUpdate() override { record("subscribeStatusUpdate"); }
    void unsubscribeStatusUpdate() override { record("unsubscribeStatusUpdate"); }
    void home() override { record("home"); }
    void unlock() override { record("unlock"); }
    void applySettings(const QList<QtGrbl::SettingValue> &changes) override
    {
        QVariantList values;
        for (const auto &change : changes)
            values << QVariant(QVariantList{ change.id, change.value });
        record("applySettings", { values });
        appliedSettings = changes;
    }
    void jog(const QtGrbl::JogRequest &request) override
    {
        record("jog");
        jogs << request;
    }
    void cancelJog() override { record("cancelJog"); }
    void startFile(const QString &path, double maximumSegmentLength,
                   const QtGrbl::JobStart &start) override
    {
        record("startFile", { path, maximumSegmentLength });
        jobStart = start;
    }
    void startProbing(const QtGrbl::ProbeSettings &settings) override
    {
        record("startProbing");
        probeSettings = settings;
    }
    void findZero(const QtGrbl::ProbeSettings &settings) override
    {
        record("findZero");
        probeSettings = settings;
    }
    void travel(const QList<QtGrbl::JogRequest> &steps,
                const QList<QtGrbl::Numeric::Position> &targets) override
    {
        record("travel");
        travelSteps = steps;
        travelTargets = targets;
    }
    void cancelOperation() override { record("cancelOperation"); }
    void hold() override { record("hold"); }
    void resume() override { record("resume"); }
    void stop() override { record("stop"); }
    void reset() override { record("reset"); }
    void shutdown() override { record("shutdown"); }
    QtGrbl::ProbeSession *probeSession() const override { return probing ? probe : nullptr; }

    // How many calls named name were made.
    int count(const QString &name) const { return int(calls.count(name)); }
    void clearCalls()
    {
        calls.clear();
        arguments.clear();
    }

    QStringList calls;
    QList<QVariantList> arguments;
    bool connectSucceeds = true;
    bool connected = false;
    bool probing = true;
    QtGrbl::TransportStatus status = QtGrbl::TransportStatus::Unknown;
    int error = 0;
    int alarm = 0;
    QList<QtGrbl::SettingValue> appliedSettings;
    QList<QtGrbl::JogRequest> jogs;
    QtGrbl::JobStart jobStart; // The last startFile() start.
    QtGrbl::ProbeSettings probeSettings;
    QList<QtGrbl::JogRequest> travelSteps;
    QList<QtGrbl::Numeric::Position> travelTargets;
    FakeProbeSession *probe;

private:
    void record(const char *name, const QVariantList &args = {})
    {
        calls << QString::fromLatin1(name);
        arguments << args;
    }
};

} // namespace TestSupport
