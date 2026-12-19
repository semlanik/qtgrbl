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

#include "grbldialect.h"
#include "machinebackend.h"

namespace QtGrbl {

class GrblSerial;

// The MachineBackend of the GRBL family: one transport and controller, a GrblDialect for what
// differs between GRBL 1.1 and grblHAL (design §4). Lives in the hardware thread.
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
    void startFile(const QString &path, double maximumSegmentLength) override;
    void startProbing(const QtGrbl::ProbeSettings &settings) override;
    void findZero(const QtGrbl::ProbeSettings &settings) override;
    void travel(const QList<QtGrbl::JogRequest> &steps,
                const QList<QtGrbl::Numeric::Position> &targets) override;
    void cancelOperation() override;
    void hold() override;
    void resume() override;
    void stop() override;
    void reset() override;
    void shutdown() override;
    ProbeSession *probeSession() const override;

    // For tests: the transport (simulated port), and the dialect in effect.
    GrblSerial *serial() const;
    const GrblDialect &dialect() const;
};

} // namespace QtGrbl
