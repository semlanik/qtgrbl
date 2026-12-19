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

#include "grblfamilybackend.h"

#include "grbldialects.h"

// Wave 0 stub (contract only); plan task I6 moves GrblController here.

namespace QtGrbl {

GrblFamilyBackend::GrblFamilyBackend(QObject *parent) : MachineBackend(parent) { }

GrblFamilyBackend::~GrblFamilyBackend() = default;

bool GrblFamilyBackend::connectPort(const QString &)
{
    emit connectedChanged(false);
    return false;
}

void GrblFamilyBackend::disconnectPort() { }

bool GrblFamilyBackend::isConnected() const
{
    return false;
}

TransportStatus GrblFamilyBackend::transportStatus() const
{
    return TransportStatus::Unknown;
}

int GrblFamilyBackend::errorCode() const
{
    return 0;
}

int GrblFamilyBackend::alarmCode() const
{
    return 0;
}

void GrblFamilyBackend::clearError() { }

void GrblFamilyBackend::clearAlarm() { }

void GrblFamilyBackend::sendConsoleCommand(const QString &, CommandPriority) { }

void GrblFamilyBackend::sendLines(const QByteArrayList &, CommandPriority) { }

void GrblFamilyBackend::setDialectChoice(const QString &) { }

void GrblFamilyBackend::identify() { }

void GrblFamilyBackend::requestSettings() { }

void GrblFamilyBackend::refreshModalState() { }

void GrblFamilyBackend::subscribeStatusUpdate() { }

void GrblFamilyBackend::unsubscribeStatusUpdate() { }

void GrblFamilyBackend::home() { }

void GrblFamilyBackend::unlock() { }

void GrblFamilyBackend::applySettings(const QList<SettingValue> &) { }

void GrblFamilyBackend::jog(const JogRequest &) { }

void GrblFamilyBackend::cancelJog() { }

void GrblFamilyBackend::startFile(const QString &, double) { }

void GrblFamilyBackend::startProbing(const ProbeSettings &) { }

void GrblFamilyBackend::findZero(const ProbeSettings &) { }

void GrblFamilyBackend::travel(const QList<JogRequest> &, const QList<Numeric::Position> &) { }

void GrblFamilyBackend::cancelOperation() { }

void GrblFamilyBackend::hold() { }

void GrblFamilyBackend::resume() { }

void GrblFamilyBackend::stop() { }

void GrblFamilyBackend::reset() { }

void GrblFamilyBackend::shutdown() { }

ProbeSession *GrblFamilyBackend::probeSession() const
{
    return nullptr;
}

GrblSerial *GrblFamilyBackend::serial() const
{
    return nullptr;
}

const GrblDialect &GrblFamilyBackend::dialect() const
{
    return grbl11Dialect();
}

} // namespace QtGrbl
