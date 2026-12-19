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

#include "grblserial.h"

#include <QDebug>
#include <QSerialPort>
#include <algorithm>
#include <qloggingcategory.h>
#include <utility>

Q_STATIC_LOGGING_CATEGORY(SerialDumps, "qtgrbl.serial.dump")
#define grblSerialDump(...) qCDebug(SerialDumps, __VA_ARGS__)

using namespace QtGrbl;

GrblSerial::GrblSerial(QObject *parent) : QObject(parent) { }

GrblSerial::~GrblSerial()
{
    disconnectPort();
}

bool GrblSerial::connectPortName(const QString &name)
{
    if (m_port) {
        qCritical() << "Port is already opened" << m_port->portName();
        return false;
    }
    // A child: it moves with the transport to another thread.
    m_port = std::make_unique<QSerialPort>(name, this);
    m_port->setBaudRate(QSerialPort::Baud115200);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);

    if (!m_port->open(QSerialPort::ReadWrite)) {
        qCritical() << "Unable to open" << m_port->portName() << m_port->errorString();
        m_port.reset();
        emit isConnectedChanged(false);
        return false;
    }

    emit isConnectedChanged(true);
    setStatus(Status::Idle);

    QObject::connect(m_port.get(), &QSerialPort::readyRead, this, [this]() {
        while (m_port && m_port->canReadLine()) {
            QByteArray grblData = m_port->readLine();
            grblSerialDump("[I] Buffer: %s", qPrintable(grblData));
            grblSerialDump("[I] Hex: %s", qPrintable(grblData.toHex()));

            // GRBL resets itself (mc_reset(), then the banner) after these:
            // that banner is no reboot.
            const GrblResponse reply(grblData);
            if (reply.is(GrblResponse::Kind::Message)
                && (reply.message() == "Disabled" || reply.message() == "Restoring defaults")) {
                m_bannerExpected = true;
            }
            emit responseReceived(grblData);
            emit replyReceived(reply);
            switch (reply.kind()) {
            case GrblResponse::Kind::Ok:
                if (m_status == Status::Busy && !m_activeCommand.isEmpty()) {
                    const auto command = m_activeCommand;
                    m_activeCommand.clear();
                    setStatus(Status::Idle);
                    emit commandFinished(command, true);
                    processQueue();
                }
                break;
            case GrblResponse::Kind::Banner:
                if (!std::exchange(m_bannerExpected, false))
                    emit controllerRebooted();
                discardPendingCommands();
                // A reset that follows an alarm (e.g. ALARM:3 after an abort
                // during motion) leaves GRBL locked: keep the alarm until it
                // is cleared, or its popup could no longer be dismissed.
                if (m_status != Status::Alarm)
                    setStatus(Status::Idle);
                break;
            case GrblResponse::Kind::Alarm: {
                qCritical() << "Alarm occured: " << QString::fromLatin1(grblData)
                            << " active command: " << m_activeCommand;
                // Described by GrblConnection: the code mappers are QML
                // singletons of the GUI thread.
                const int alarmCode = reply.code();
                setStatus(Status::Alarm);
                setAlarmCode(alarmCode);
                // GRBL resets itself after a failed homing (6-10, limits.c)
                // and ALARM:3 comes from a reset: a banner follows. A hard or
                // soft limit (1, 2) does not: GRBL cancels its reset and waits
                // for ours (protocol.c, "Reset to continue"), whose 0x18
                // expects the banner. Nor does a probe failure (4, 5). The
                // dialect knows its firmware's codes.
                if (reply.codeValid() && m_dialect->alarmResetsController(alarmCode))
                    m_bannerExpected = true;
                const auto command = m_activeCommand;
                discardPendingCommands();
                emit commandFinished(command, false);
                break;
            }
            case GrblResponse::Kind::Error: {
                qCritical("Error occured: %s Active command: %s", qPrintable(grblData),
                          qPrintable(m_activeCommand));
                const int errorCode = reply.code();
                // During an alarm GRBL answers every command with error:9
                // (locked out). Keep the Alarm status: only the alarm's reset
                // unlocks the controller, so clearing this error must not.
                if (m_status != Status::Alarm)
                    setStatus(Status::Error);
                setErrorCode(errorCode);
                const auto command = m_activeCommand;
                discardPendingCommands();
                // No feed hold here: a rejected line while idle would leave
                // GRBL in Hold. A running job or scan is stopped by its owner
                // (GrblFamilyBackend holds, then resets once stopped).
                emit commandFinished(command, false);
                break;
            }
            default:
                break;
            }
        }
    });
    QObject::connect(m_port.get(), &QSerialPort::errorOccurred, this, &GrblSerial::onError);
    return true;
}

void GrblSerial::flushAndDisconnect(int msecs)
{
    if (m_port && m_port->isOpen()) {
        m_port->flush();
        m_port->waitForBytesWritten(msecs);
    }
    disconnectPort();
}

void GrblSerial::disconnectPort()
{
    if (m_port) {
        if (m_port->isOpen()) {
            m_port->close();
        }
        m_port.reset();
        emit isConnectedChanged(false);
    }
    discardPendingCommands();
    m_owner.clear();
    m_bannerExpected = false;
    setStatus(Status::Unknown);
    // The conditions belonged to that connection; the popup closes with them.
    setErrorCode(0);
    setAlarmCode(0);
}

bool GrblSerial::isConnected() const
{
    return m_port && m_port->isOpen();
}

void GrblSerial::onError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError)
        return;

    setStatus(Status::Error);
    qCritical() << "Error " << error << " occured on serial port. Closing it.";
    disconnectPort();
}

void GrblSerial::sendCommand(const QString &command, QtGrbl::CommandPriority prio)
{
    // UTF-8, not Latin-1: Latin-1 turns any other letter into '?', a status
    // request. Bytes >= 0x80 are dropped with the comment holding them.
    QByteArray buffer = command.trimmed().toUtf8();
    sendCommand(buffer, prio);
}

bool GrblSerial::acquire(QObject *owner)
{
    if (!owner || m_owner || !isConnected() || m_status != Status::Idle || hasPendingCommands())
        return false;
    m_owner = owner;
    return true;
}
bool GrblSerial::claim(QObject *owner)
{
    if (!owner || (m_owner && m_owner != owner))
        return false;
    m_owner = owner;
    return true;
}
void GrblSerial::release(QObject *owner)
{
    if (m_owner == owner)
        m_owner.clear();
}
void GrblSerial::sendOwnedCommand(QObject *owner, const QByteArray &command)
{
    if (owner && m_owner == owner)
        enqueue(owner, { command }, CommandPriority::Back);
}
void GrblSerial::discardPendingCommands(bool keepActive)
{
    m_queue.clear();
    if (!keepActive)
        m_activeCommand.clear();
}

bool GrblSerial::withdrawQueuedLine(const QByteArray &line)
{
    const auto trimmed = line.trimmed();
    if (trimmed.isEmpty())
        return false;
    for (qsizetype i = m_queue.size() - 1; i >= 0; --i) {
        if (m_queue.at(i).trimmed() == trimmed) {
            m_queue.removeAt(i);
            return true;
        }
    }
    return false;
}

void GrblSerial::sendCommand(QByteArrayList commands, QtGrbl::CommandPriority prio)
{
    enqueue(nullptr, std::move(commands), prio);
}

void GrblSerial::enqueue(QObject *owner, QByteArrayList commands, QtGrbl::CommandPriority prio)
{
    if (m_owner && m_owner != owner && prio != CommandPriority::Realtime) {
        qWarning() << "Command rejected: a probing/file session or a stop owns the transport";
        return;
    }
    if (!m_port || !m_port->isOpen()) {
        qCritical() << "Unable to send data. Port is not opened";
        return;
    }

    // GRBL ends a line at '\r' or '\n': a pasted multi-line console entry is
    // several lines, each awaiting its own ok.
    if (prio != QtGrbl::CommandPriority::Realtime) {
        QByteArrayList lines;
        for (const auto &command : std::as_const(commands))
            lines += grblLines(command);
        commands = std::move(lines);
    }
    if (prio == QtGrbl::CommandPriority::Front) {
        std::reverse(std::begin(commands), std::end(commands));
    }

    for (auto command : commands) {
        if (prio == QtGrbl::CommandPriority::Realtime) {
            if (command.isEmpty())
                continue;
            grblSerialDump("[O] realtime: %s", qPrintable(command.toHex()));
            if (command.contains('\x18')) {
                // GRBL empties its line buffer as soon as it resets: a line
                // written after 0x18 runs after the reset (G92 cleared, or
                // error:9 while locked), and an ok already sent pairs with the
                // wrong line. Drop everything, send nothing until the banner.
                discardPendingCommands();
                if (m_status != Status::Alarm)
                    setStatus(Status::Unknown);
                m_bannerExpected = true;
                write(command);
                return;
            }
            write(command);
            continue;
        }
        // Comments and realtime bytes must not reach GRBL inside a line.
        const auto original = command.trimmed();
        command = grblLine(original);
        if (command.isEmpty()) {
            if (!original.isEmpty())
                qDebug() << "Skip command: " << original;
            continue;
        }
        grblSerialDump("[O] command: %s Prio: %d", qPrintable(command), prio);

        command.append('\n'); // GRBL ends a line at '\n' or '\r' (protocol.c).
        if (prio == QtGrbl::CommandPriority::Front) {
            m_queue.push_front(command);
        } else {
            m_queue.push_back(command);
        }
    }
    processQueue();
}

void GrblSerial::sendCommand(const QByteArray &command, QtGrbl::CommandPriority prio)
{
    sendCommand(QByteArrayList() << command, prio);
}

void GrblSerial::setLineLimits(int line, int command)
{
    m_lineLimit = line;
    m_commandLimit = command;
}

void GrblSerial::processQueue()
{
    switch (m_status) {
    case Status::Idle:
        if (m_queue.size() > 0) {
            auto buffer = m_queue.takeFirst();
            if (buffer.size() > m_commandLimit || grblEffectiveLength(buffer) > m_lineLimit) {
                qCritical() << "Invalid command size: " << buffer.size() << "Maximum command size"
                            << "is" << m_commandLimit << "bytes," << m_lineLimit
                            << "effective characters";
                // Report it as GRBL reports its own line overflow (error:11),
                // so the error popup shows and clearing it resumes sending.
                discardPendingCommands();
                if (m_status != Status::Alarm)
                    setStatus(Status::Error);
                setErrorCode(11);
                emit commandFinished(buffer, false);
                return;
            }
            m_activeCommand = buffer;
            setStatus(Status::Busy);
            if (!write(buffer)) {
                discardPendingCommands();
                setStatus(Status::Error);
                emit commandFinished(buffer, false);
            }
        }
        break;
    case Status::Error:
        qCritical() << "Machine is in error state, user action required";
    default:
        break;
    }
}

bool GrblSerial::write(const QByteArray &buffer)
{
    if (!m_port || !m_port->isOpen()) {
        qCritical() << "Unable to write data. Port is not opened";
        return false;
    }

    grblSerialDump("[O] Buffer: %s", qPrintable(buffer));
    if (m_port->write(buffer) != buffer.size()) {
        qCritical() << "Unable to write command buffer";
        return false;
    }

    emit commandSent(buffer);
    return true;
}

void GrblSerial::resync()
{
    // GRBL answers an empty line with "ok", and a newline also ends a line
    // whose own newline was lost. Either way the awaited reply arrives.
    // Only for a query: a newline after a user's line could add a second ok.
    // The snapshot's queries, and the identification's ($I, grblHAL's $E*).
    static constexpr QByteArrayView Queries[] = { "$$", "$G", "$#", "$I",
                                                  "$EA", "$EE", "$EG", "$ES" };
    const auto active = m_activeCommand.trimmed();
    if (m_status == Status::Busy
        && std::find(std::begin(Queries), std::end(Queries), active) != std::end(Queries)) {
        write("\n");
    }
}

void GrblSerial::clearError()
{
    if (!isConnected()) {
        setErrorCode(0);
        return;
    }
    if (m_status == Status::Error) {
        qWarning() << "Manual error unlock triggered";
        setStatus(Status::Idle);
        setErrorCode(0);
        processQueue();
    } else {
        // An error raised during an alarm: dismiss it, the alarm stays.
        qWarning() << "Error dismissed; status stays" << m_status;
        setErrorCode(0);
    }
}

void GrblSerial::clearAlarm()
{
    if (!isConnected()) { // A late click on a popup: nothing to unlock.
        setErrorCode(0);
        setAlarmCode(0);
        return;
    }
    // An alarm code still set is an alarm still shown: always let it be cleared.
    if (m_status == Status::Alarm || m_alarmCode != 0) {
        qWarning() << "Manual alarm unlock triggered";
        setStatus(Status::Idle);
        // The soft reset also ends any error raised during the alarm; clear
        // it first so listeners see both conditions end, not the error left.
        setErrorCode(0);
        setAlarmCode(0);
        sendCommand(QByteArray("\x18"), QtGrbl::CommandPriority::Realtime);
    } else {
        qWarning() << "Manual alarm unlock triggered but status is: " << m_status;
    }
}

void GrblSerial::clearCommandQueue()
{
    emit queueCleared();
    m_queue.clear();
    sendCommand(QByteArray("\x85"), CommandPriority::Realtime);
}

void GrblSerial::setStatus(Status status)
{
    if (status != m_status) {
        m_status = status;
        emit statusChanged(m_status);
    }
}

void GrblSerial::setErrorCode(int code)
{
    if (m_errorCode == code)
        return;

    m_errorCode = code;
    emit errorCodeChanged(m_errorCode);
}

void GrblSerial::setAlarmCode(int code)
{
    if (m_alarmCode == code)
        return;

    m_alarmCode = code;
    emit alarmCodeChanged(m_alarmCode);
}
