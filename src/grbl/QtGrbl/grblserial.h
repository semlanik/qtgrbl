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

#include <QObject>
#include <QQueue>
#include <QSerialPort>
#include <QStringList>
#include <memory>

#include "grblresponse.h"
#include "qmlsingletonebase.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

class GrblSerial : public QObject
{
    Q_OBJECT
    QML_SINGLETON
    Q_PROPERTY(QStringList portList READ portList NOTIFY portListChanged)
    Q_PROPERTY(int selectedPort READ selectedPort WRITE setSelectedPort NOTIFY selectedPortChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool isConnected READ isConnected NOTIFY isConnectedChanged)
    Q_PROPERTY(int errorCode READ errorCode NOTIFY errorCodeChanged)
    Q_PROPERTY(int alarmCode READ alarmCode NOTIFY alarmCodeChanged)
public:
    enum class Status : uint8_t {
        Unknown, //! Not connected
        Idle, //! No command is sent, no response awaiting
        Busy, //! Command is sent, awating for response
        Error, //! Error occured, clear error is required
        Alarm //! Alarm message is received, soft reset is required
    };
    Q_ENUM(Status)
    virtual ~GrblSerial();

    Q_DISABLE_COPY_MOVE(GrblSerial)

    static GrblSerial *instance()
    {
        static GrblSerial instance;
        return &instance;
    }

    Q_INVOKABLE void updatePortList();
    Q_INVOKABLE void connectPort();
    Q_INVOKABLE void connectPort(int portIndex);
    Q_INVOKABLE void disconnectPort();
    // Waits up to msecs for written bytes to leave, then disconnects.
    void flushAndDisconnect(int msecs);
    Q_INVOKABLE void clearError();
    Q_INVOKABLE void clearAlarm();
    // Ask GRBL for the reply the active command still awaits (see .cpp).
    void resync();

    void clearCommandQueue();
    bool connectPortName(const QString &name);
    bool acquire(QObject *owner);
    // Ownership whatever the state, for a stop: only realtime bytes from
    // others pass until release(). False if another owner holds it.
    bool claim(QObject *owner);
    void release(QObject *owner);
    void sendOwnedCommand(QObject *owner, const QByteArray &command);
    void discardPendingCommands(bool keepActive = false);
    // Drops unsent queued lines that start with prefix; returns how many.
    int withdrawQueued(const QByteArray &prefix);
    bool hasPendingCommands() const { return !m_queue.isEmpty() || !m_activeCommand.isEmpty(); }

    void sendCommand(const QString &command,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);
    void sendCommand(const QByteArray &command,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);
    void sendCommand(QByteArrayList commands,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);

    QStringList portList() const { return m_portList; }
    Status status() const { return m_status; }
    bool isConnected() const;
    int errorCode() const { return m_errorCode; };
    int alarmCode() const { return m_alarmCode; }
    int selectedPort() const { return m_selectedPort; }

    void setStatus(Status status);
    void setErrorCode(int code);
    void setAlarmCode(int code);
    void setSelectedPort(int selectedPort);

signals:
    // Every line from GRBL, as received (the console logs these).
    void responseReceived(const QByteArray &response);
    // The same line, classified once; emitted right after responseReceived.
    void replyReceived(const QtGrbl::GrblResponse &reply);
    void commandFinished(const QByteArray &command, bool success);
    void queueCleared();
    void commandSent(const QByteArray &command);

    void portListChanged();
    void statusChanged();
    void isConnectedChanged();
    void selectedPortChanged(int selectedPort);
    void errorCodeChanged();

    void alarmCodeChanged();
    // A startup banner no reset of ours asked for: GRBL rebooted (power,
    // board reset, or the port opening), so its machine position is lost.
    void controllerRebooted();

private:
    GrblSerial();

    void processQueue();
    bool write(const QByteArray &buffer);
    void enqueue(QObject *owner, QByteArrayList commands, QtGrbl::CommandPriority priority);
    void onError(QSerialPort::SerialPortError error);

    QStringList m_portList;
    Status m_status = Status::Unknown; // Sending status

    std::unique_ptr<QSerialPort> m_port;
    QQueue<QByteArray> m_queue; // Pending messages queue
    QByteArray m_activeCommand;
    int m_selectedPort = -1;
    int m_errorCode = 0;
    int m_alarmCode = 0;
    // A reset is under way whose startup banner has not arrived: our 0x18,
    // or one GRBL makes itself (after ALARM:3/6-9, $C off or $RST).
    bool m_bannerExpected = false;
    QPointer<QObject> m_owner;
};

class QmlGrblSerial : public QmlSingletoneBase<GrblSerial>
{
    Q_GADGET
    QML_FOREIGN(GrblSerial)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblSerial)
};

} // namespace QtGrbl
