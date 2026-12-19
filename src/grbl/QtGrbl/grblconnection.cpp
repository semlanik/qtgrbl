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

void GrblConnection::attach(GrblSerial *serial)
{
    if (m_serial)
        disconnect(m_serial, nullptr, this, nullptr);
    m_serial = serial;
    m_status = Status(serial->status());
    m_connected = serial->isConnected();
    m_errorCode = serial->errorCode();
    m_alarmCode = serial->alarmCode();
    connect(serial, &GrblSerial::statusChanged, this, [this](GrblSerial::Status status) {
        if (std::exchange(m_status, Status(status)) != Status(status))
            emit statusChanged();
    });
    // A change of our own requests is announced when the last one is done
    // (portRequestDone()); others (a lost port) at once.
    connect(serial, &GrblSerial::isConnectedChanged, this, [this](bool connected) {
        if (m_portRequests > 0)
            return;
        m_connected = connected;
        emit isConnectedChanged();
    });
    // The code mappers are QML singletons: use them in this thread only.
    connect(serial, &GrblSerial::errorCodeChanged, this, [this](int code) {
        if (code != 0) {
            qCritical("%s. %s", qPrintable(GrblErrorCodeMapper::instance()->getString(code)),
                      qPrintable(GrblErrorCodeMapper::instance()->getDetails(code)));
        }
        if (std::exchange(m_errorCode, code) != code)
            emit errorCodeChanged();
    });
    connect(serial, &GrblSerial::alarmCodeChanged, this, [this](int code) {
        if (code != 0) {
            qCritical("%s. %s", qPrintable(GrblAlarmCodeMapper::instance()->getString(code)),
                      qPrintable(GrblAlarmCodeMapper::instance()->getDetails(code)));
        }
        if (std::exchange(m_alarmCode, code) != code)
            emit alarmCodeChanged();
    });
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
    requestPort([name](GrblSerial *serial) { serial->connectPortName(name); }, true);
}

void GrblConnection::disconnectPort()
{
    requestPort([](GrblSerial *serial) { serial->disconnectPort(); }, false);
}

template<typename Request>
void GrblConnection::requestPort(Request &&request, bool attempt)
{
    if (!m_serial) {
        if (attempt)
            emit isConnectedChanged();
        return;
    }
    ++m_portRequests;
    // The answer is queued after the transport's own signals for the request.
    QMetaObject::invokeMethod(m_serial.data(),
                              [this, serial = m_serial.data(), request, attempt] {
                                  request(serial);
                                  QMetaObject::invokeMethod(
                                          this,
                                          [this, connected = serial->isConnected(), attempt] {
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
    toSerial([serial = m_serial.data()] { serial->clearError(); });
}

void GrblConnection::clearAlarm()
{
    toSerial([serial = m_serial.data()] { serial->clearAlarm(); });
}

void GrblConnection::setSelectedPort(int selectedPort)
{
    if (m_selectedPort == selectedPort)
        return;

    m_selectedPort = selectedPort;
    emit selectedPortChanged(m_selectedPort);
}

// Wave 0 stubs (contract only).

void GrblConnection::attach(MachineBackend *) { }

void GrblConnection::detach() { }

} // namespace QtGrbl
