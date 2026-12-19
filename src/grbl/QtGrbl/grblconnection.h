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

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QtQmlIntegration>

#include "machine/machinebackend.h"
#include "qmlsingletonebase.h"

namespace QtGrbl {

// The serial port as QML sees it (the GrblSerial singleton): the ports to
// choose from, connecting and the transport's status, error and alarm. The
// MachineBackend may run in another thread: this mirrors what it reports and
// passes requests to it with queued invocations.
class GrblConnection : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList portList READ portList NOTIFY portListChanged)
    Q_PROPERTY(int selectedPort READ selectedPort WRITE setSelectedPort NOTIFY selectedPortChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool isConnected READ isConnected NOTIFY isConnectedChanged)
    Q_PROPERTY(int errorCode READ errorCode NOTIFY errorCodeChanged)
    Q_PROPERTY(int alarmCode READ alarmCode NOTIFY alarmCodeChanged)
public:
    // As TransportStatus, for QML.
    enum class Status : uint8_t {
        Unknown = uint8_t(TransportStatus::Unknown), //! Not connected
        Idle = uint8_t(TransportStatus::Idle), //! No command is sent, no response awaiting
        Busy = uint8_t(TransportStatus::Busy), //! Command is sent, awating for response
        Error = uint8_t(TransportStatus::Error), //! Error occured, clear error is required
        Alarm = uint8_t(TransportStatus::Alarm) //! An alarm is reported, a reset is required
    };
    Q_ENUM(Status)

    static GrblConnection *instance()
    {
        static GrblConnection instance;
        return &instance;
    }

    // Follows backend's transport from now on, starting from its current
    // state. Call before it moves to another thread.
    void attach(QtGrbl::MachineBackend *backend);
    void detach();

    Q_INVOKABLE void updatePortList();
    Q_INVOKABLE void connectPort();
    Q_INVOKABLE void connectPort(int portIndex);
    void connectPortName(const QString &name);
    Q_INVOKABLE void disconnectPort();
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void clearAlarm();

    QStringList portList() const { return m_portList; }
    int selectedPort() const { return m_selectedPort; }
    void setSelectedPort(int selectedPort);
    Status status() const { return m_status; }
    bool isConnected() const { return m_connected; }
    int errorCode() const { return m_errorCode; }
    int alarmCode() const { return m_alarmCode; }

signals:
    void portListChanged();
    void selectedPortChanged(int selectedPort);
    void statusChanged();
    // Also after a failed attempt to connect.
    void isConnectedChanged();
    void errorCodeChanged();
    void alarmCodeChanged();

private:
    GrblConnection();
    // Calls request(backend) in the backend's thread: at once when it is
    // this one.
    template<typename Request>
    void toBackend(Request &&request)
    {
        if (m_backend) {
            QMetaObject::invokeMethod(m_backend.data(),
                                      [backend = m_backend.data(),
                                       request = std::forward<Request>(request)] {
                                          request(backend);
                                      });
        }
    }

    // Runs a connect or disconnect in the backend's thread, then reports the
    // port's state back with portRequestDone().
    template<typename Request>
    void requestPort(Request &&request, bool attempt);
    void portRequestDone(bool connected, bool attempt);
    void setErrorCode(int code);
    void setAlarmCode(int code);

    QPointer<MachineBackend> m_backend;
    // Connects and disconnects not yet done in the backend's thread. Until
    // the last is done, the transport's connection changes are those of
    // requests already superseded (Connect, Cancel, Connect): not announced.
    int m_portRequests = 0;
    QStringList m_portList;
    int m_selectedPort = -1;
    Status m_status = Status::Unknown;
    bool m_connected = false;
    int m_errorCode = 0;
    int m_alarmCode = 0;
};

class QmlGrblConnection : public QmlSingletoneBase<GrblConnection>
{
    Q_GADGET
    QML_FOREIGN(GrblConnection)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblSerial)
};

} // namespace QtGrbl
