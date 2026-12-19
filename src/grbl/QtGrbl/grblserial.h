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

#include "machine/grbldialects.h"
#include "machine/machinetypes.h"

#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSerialPort>
#include <memory>

#include "grblresponse.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

// The serial port and its line queue: one line in flight, each paired with its
// ok/error, realtime bytes at once, and ownership for sessions and stops. It
// may run in its own thread with GrblFamilyBackend; its signals carry values, so
// GrblConnection (the port for QML) and the console follow it from the GUI.
class GrblSerial : public QObject
{
    Q_OBJECT
public:
    enum class Status : uint8_t {
        Unknown, //! Not connected
        Idle, //! No command is sent, no response awaiting
        Busy, //! Command is sent, awating for response
        Error, //! Error occured, clear error is required
        Alarm //! Alarm message is received, soft reset is required
    };
    Q_ENUM(Status)
    // Owned by GrblFamilyBackend, its parent.
    explicit GrblSerial(QObject *parent = nullptr);
    ~GrblSerial() override;

    Q_DISABLE_COPY_MOVE(GrblSerial)

    void disconnectPort();
    // Waits up to msecs for written bytes to leave, then disconnects.
    void flushAndDisconnect(int msecs);
    void clearError();
    void clearAlarm();
    // Ask GRBL for the reply the active command still awaits (see .cpp).
    void resync();
    // The longest line the controller keeps (effective characters, as
    // grblEffectiveLength() counts them) and the most bytes of a command; a
    // longer queued line fails as error:11. GRBL 1.1's 79/126 until the backend
    // sets the dialect's JobRules limits. Call from the serial's thread.
    void setLineLimits(int line, int command);
    // Which alarms make the controller reset itself (a banner follows, no
    // reboot). GRBL 1.1 until the backend sets the dialect in effect; a
    // static that outlives the serial. Call from the serial's thread.
    void setDialect(const QtGrbl::GrblDialect &dialect) { m_dialect = &dialect; }

    void clearCommandQueue();
    // An attempt to open emits isConnectedChanged() either way, so a failure
    // is seen too.
    bool connectPortName(const QString &name);
    bool acquire(QObject *owner);
    // Ownership whatever the state, for a stop: only realtime bytes from
    // others pass until release(). False if another owner holds it.
    bool claim(QObject *owner);
    void release(QObject *owner);
    void sendOwnedCommand(QObject *owner, const QByteArray &command);
    void discardPendingCommands(bool keepActive = false);
    // Drops one unsent queued line whose trimmed text equals line.
    bool withdrawQueuedLine(const QByteArray &line);
    bool isOwned() const { return !m_owner.isNull(); }
    bool hasPendingCommands() const { return !m_queue.isEmpty() || !m_activeCommand.isEmpty(); }

    void sendCommand(const QString &command,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);
    void sendCommand(const QByteArray &command,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);
    void sendCommand(QByteArrayList commands,
                     QtGrbl::CommandPriority prio = QtGrbl::CommandPriority::Back);

    Status status() const { return m_status; }
    bool isConnected() const;
    int errorCode() const { return m_errorCode; };
    int alarmCode() const { return m_alarmCode; }

    void setStatus(Status status);
    void setErrorCode(int code);
    void setAlarmCode(int code);

signals:
    // Every line from GRBL, as received (the console logs these).
    void responseReceived(const QByteArray &response);
    // The same line, classified once; emitted right after responseReceived.
    void replyReceived(const QtGrbl::GrblResponse &reply);
    void commandFinished(const QByteArray &command, bool success);
    void queueCleared();
    void commandSent(const QByteArray &command);

    void statusChanged(QtGrbl::GrblSerial::Status status);
    // Also after a failed attempt to connect, with the value unchanged.
    void isConnectedChanged(bool connected);
    void errorCodeChanged(int code);
    void alarmCodeChanged(int code);
    // A startup banner no reset of ours asked for: GRBL rebooted (power,
    // board reset, or the port opening), so its machine position is lost.
    void controllerRebooted();

private:
    void processQueue();
    bool write(const QByteArray &buffer);
    void enqueue(QObject *owner, QByteArrayList commands, QtGrbl::CommandPriority priority);
    void onError(QSerialPort::SerialPortError error);

    Status m_status = Status::Unknown; // Sending status

    std::unique_ptr<QSerialPort> m_port;
    QQueue<QByteArray> m_queue; // Pending messages queue
    QByteArray m_activeCommand;
    int m_errorCode = 0;
    int m_alarmCode = 0;
    // A reset is under way whose startup banner has not arrived: our 0x18,
    // or one the controller makes itself (after the alarms the dialect
    // names, $C off or $RST).
    bool m_bannerExpected = false;
    QPointer<QObject> m_owner;
    int m_lineLimit = GrblLineBufferChars;
    int m_commandLimit = int(GrblMaxCommandLineSize);
    const GrblDialect *m_dialect = &grbl11Dialect();
};

} // namespace QtGrbl

static_assert(int(QtGrbl::GrblSerial::Status::Unknown) == int(QtGrbl::TransportStatus::Unknown)
              && int(QtGrbl::GrblSerial::Status::Idle) == int(QtGrbl::TransportStatus::Idle)
              && int(QtGrbl::GrblSerial::Status::Busy) == int(QtGrbl::TransportStatus::Busy)
              && int(QtGrbl::GrblSerial::Status::Error) == int(QtGrbl::TransportStatus::Error)
              && int(QtGrbl::GrblSerial::Status::Alarm) == int(QtGrbl::TransportStatus::Alarm),
              "GrblSerial::Status must equal TransportStatus");
