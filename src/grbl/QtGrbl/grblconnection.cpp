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

#include "grblconnection.h"

#include "grblalarmcodemapper.h"
#include "grblerrorcodemapper.h"

#include <QDebug>
#include <QSerialPortInfo>

namespace QtGrbl {

GrblConnection::GrblConnection() : QObject()
{
    updatePortList();
}

void GrblConnection::attach(MachineBackend *backend)
{
    detach();
    m_backend = backend;
    if (!backend)
        return;
    // Its state now; changes are announced from here on.
    m_status = Status(backend->transportStatus());
    m_connected = backend->isConnected();
    m_errorCode = backend->errorCode();
    m_alarmCode = backend->alarmCode();
    const auto setStatus = [this](TransportStatus status) {
        if (std::exchange(m_status, Status(status)) != Status(status))
            emit statusChanged();
    };
    connect(backend, &MachineBackend::transportStatusChanged, this, setStatus);
    // A change of our own requests is announced when the last one is done
    // (portRequestDone()); others (a lost port) at once.
    connect(backend, &MachineBackend::connectedChanged, this, [this](bool connected) {
        if (m_portRequests > 0)
            return;
        m_connected = connected;
        emit isConnectedChanged();
    });
    connect(backend, &MachineBackend::errorCodeChanged, this, &GrblConnection::setErrorCode);
    connect(backend, &MachineBackend::alarmCodeChanged, this, &GrblConnection::setAlarmCode);
}

void GrblConnection::detach()
{
    if (m_backend)
        m_backend->disconnect(this);
    m_backend = nullptr;
}

// The code mappers are QML singletons: use them in this thread only.
void GrblConnection::setErrorCode(int code)
{
    if (code != 0) {
        qCritical("%s. %s", qPrintable(GrblErrorCodeMapper::instance()->getString(code)),
                  qPrintable(GrblErrorCodeMapper::instance()->getDetails(code)));
    }
    if (std::exchange(m_errorCode, code) != code)
        emit errorCodeChanged();
}

void GrblConnection::setAlarmCode(int code)
{
    if (code != 0) {
        qCritical("%s. %s", qPrintable(GrblAlarmCodeMapper::instance()->getString(code)),
                  qPrintable(GrblAlarmCodeMapper::instance()->getDetails(code)));
    }
    if (std::exchange(m_alarmCode, code) != code)
        emit alarmCodeChanged();
}

void GrblConnection::updatePortList()
{
    m_portList.clear();
    emit portListChanged();

    const auto ports = QSerialPortInfo::availablePorts();
    for (const auto &port : ports)
        m_portList.append(port.portName());
    emit portListChanged();
}

void GrblConnection::connectPort()
{
    connectPort(m_selectedPort);
}

void GrblConnection::connectPort(int portIndex)
{
    // The index is into the list the user picked from. Enumerating again here
    // could shift the index onto another port when one is plugged in or out.
    if (portIndex >= m_portList.size() || portIndex < 0) {
        qCritical() << "invalid port index" << portIndex;
        emit isConnectedChanged();
        return;
    }
    connectPortName(m_portList[portIndex]);
}

void GrblConnection::connectPortName(const QString &name)
{
    // Every attempt is answered with isConnectedChanged(), so the wait for it
    // ends.
    if (m_connected) {
        qCritical() << "Port is already opened";
        emit isConnectedChanged();
        return;
    }
    requestPort([name](MachineBackend *backend) { backend->connectPort(name); }, true);
}

void GrblConnection::disconnectPort()
{
    requestPort([](MachineBackend *backend) { backend->disconnectPort(); }, false);
}

template<typename Request>
void GrblConnection::requestPort(Request &&request, bool attempt)
{
    if (!m_backend) {
        if (attempt)
            emit isConnectedChanged();
        return;
    }
    ++m_portRequests;
    // The answer is queued after the backend's own signals for the request.
    QMetaObject::invokeMethod(m_backend.data(),
                              [this, backend = m_backend.data(), request, attempt] {
                                  request(backend);
                                  QMetaObject::invokeMethod(
                                          this,
                                          [this, connected = backend->isConnected(), attempt] {
                                              portRequestDone(connected, attempt);
                                          });
                              });
}

void GrblConnection::portRequestDone(bool connected, bool attempt)
{
    if (--m_portRequests > 0)
        return; // A later request decides.
    // A failed attempt is announced too: it ends the wait for it. Closing a
    // closed port announces nothing.
    if (std::exchange(m_connected, connected) != connected || attempt)
        emit isConnectedChanged();
}

void GrblConnection::clearError()
{
    toBackend([](MachineBackend *backend) { backend->clearError(); });
}

void GrblConnection::clearAlarm()
{
    toBackend([](MachineBackend *backend) { backend->clearAlarm(); });
}

void GrblConnection::setSelectedPort(int selectedPort)
{
    if (m_selectedPort == selectedPort)
        return;

    m_selectedPort = selectedPort;
    emit selectedPortChanged(m_selectedPort);
}

} // namespace QtGrbl
