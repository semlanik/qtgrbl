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
#include "grblalarmcodemapper.h"
#include "grblerrorcodemapper.h"

#include <QDebug>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <qloggingcategory.h>
#include <utility>

Q_STATIC_LOGGING_CATEGORY(SerialDumps, "qtgrbl.serial.dump")
#define grblSerialDump(...) qCDebug(SerialDumps, __VA_ARGS__)

using namespace QtGrbl;

GrblSerial::GrblSerial() : QObject()
{
    updatePortList();
}

GrblSerial::~GrblSerial()
{
    disconnectPort();
}

void GrblSerial::updatePortList()
{
    m_portList.clear();
    emit portListChanged();

    auto ports = QSerialPortInfo::availablePorts();
    for (const auto &port : ports)
        m_portList.append(port.portName());
    emit portListChanged();
}

void GrblSerial::connectPort()
{
    GrblSerial::connectPort(m_selectedPort);
}

void GrblSerial::connectPort(int portIndex)
{
    if (m_port) {
        qCritical() << "Port is already opened" << m_port->portName();
        return;
    }

    // The index is into the list the user picked from. Enumerating again here
    // could shift the index onto another port when one is plugged in or out.
    if (portIndex >= m_portList.size() || portIndex < 0) {
        qCritical() << "invalid port index" << portIndex;
        emit isConnectedChanged();
        return;
    }
    connectPortName(m_portList[portIndex]);
}

bool GrblSerial::connectPortName(const QString &name)
{
    if (m_port)
        return false;
    m_port = std::make_unique<QSerialPort>(name);
    m_port->setBaudRate(QSerialPort::Baud115200);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    m_port->setDataBits(QSerialPort::Data8);
    m_port->setParity(QSerialPort::NoParity);
    m_port->setStopBits(QSerialPort::OneStop);

    if (!m_port->open(QSerialPort::ReadWrite)) {
        qCritical() << "Unable to open" << m_port->portName() << m_port->errorString();
        m_port.reset();
        emit isConnectedChanged();
        return false;
    }

    emit isConnectedChanged();
    setStatus(Status::Idle);

    QObject::connect(m_port.get(), &QSerialPort::readyRead, this, [this]() {
        while (m_port && m_port->canReadLine()) {
            QByteArray grblData = m_port->readLine();
            grblSerialDump("[I] Buffer: %s", qPrintable(grblData));
            grblSerialDump("[I] Hex: %s", qPrintable(grblData.toHex()));

            // GRBL resets itself (mc_reset(), then the banner) after these:
            // that banner is no reboot.
            if (grblData.startsWith("[MSG:Disabled]")
                || grblData.startsWith("[MSG:Restoring defaults]")) {
                m_bannerExpected = true;
            }
            emit responseReceived(grblData);
            if (grblData.trimmed() == "ok") {
                if (m_status == Status::Busy && !m_activeCommand.isEmpty()) {
                    const auto command = m_activeCommand;
                    m_activeCommand.clear();
                    setStatus(Status::Idle);
                    emit commandFinished(command, true);
                    processQueue();
                }
                continue;
            }
            if (grblData.startsWith("Grbl ")) {
                if (!std::exchange(m_bannerExpected, false))
                    emit controllerRebooted();
                discardPendingCommands();
                // A reset that follows an alarm (e.g. ALARM:3 after an abort
                // during motion) leaves GRBL locked: keep the alarm until it
                // is cleared, or its popup could no longer be dismissed.
                if (m_status != Status::Alarm)
                    setStatus(Status::Idle);
                continue;
            }

            static constexpr QByteArrayView AlarmIdentifier("ALARM:");
            if (grblData.startsWith(AlarmIdentifier)) {
                qCritical() << "Alarm occured: " << QString::fromLatin1(grblData)
                            << " active command: " << m_activeCommand;
                const int alarmCode = std::atoi(grblData.data() + AlarmIdentifier.size());
                qCritical("%s. %s",
                          qPrintable(GrblAlarmCodeMapper::instance()->getString(alarmCode)),
                          qPrintable(GrblAlarmCodeMapper::instance()->getDetails(alarmCode)));
                setStatus(Status::Alarm);
                setAlarmCode(alarmCode);
                // A failed homing (6-9) resets GRBL (limits.c), and ALARM:3
                // comes from a reset: a banner follows. A hard or soft limit
                // (1, 2) does not: GRBL cancels its reset and waits for ours
                // (protocol.c, "Reset to continue"), whose 0x18 expects the
                // banner. Nor does a probe failure (4, 5), nor may codes of
                // other firmware.
                if (alarmCode == 3 || (alarmCode >= 6 && alarmCode <= 9))
                    m_bannerExpected = true;
                const auto command = m_activeCommand;
                discardPendingCommands();
                emit commandFinished(command, false);
                continue;
            }

            static constexpr QByteArrayView ErrorIdentifier("error:");
            if (grblData.startsWith(ErrorIdentifier)) {
                qCritical("Error occured: %s Active command: %s", qPrintable(grblData),
                          qPrintable(m_activeCommand));
                const int errorCode = std::atoi(grblData.data() + ErrorIdentifier.size());
                qCritical("%s. %s",
                          qPrintable(GrblErrorCodeMapper::instance()->getString(errorCode)),
                          qPrintable(GrblErrorCodeMapper::instance()->getDetails(errorCode)));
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
                // (GrblEngine holds, then resets once stopped).
                emit commandFinished(command, false);
                continue;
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
        emit isConnectedChanged();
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
    m_sent.clear();
    if (!keepActive)
        m_activeCommand.clear();
}

int GrblSerial::withdrawQueued(const QByteArray &prefix)
{
    return int(m_queue.removeIf(
            [&prefix](const QByteArray &command) { return command.startsWith(prefix); }));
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

        command.append('\n'); /* TODO: add setting to switch carriage
                               * return symbol
                               */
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

void GrblSerial::processQueue()
{
    switch (m_status) {
    case Status::Idle:
        if (m_queue.size() > 0) {
            auto buffer = m_queue.takeFirst();
            if (buffer.size() > GrblMaxCommandLineSize
                || grblEffectiveLength(buffer) > GrblLineBufferChars) {
                qCritical() << "Invalid command size: " << buffer.size() << "Maximum command size"
                            << "is" << GrblMaxCommandLineSize << "bytes";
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
    const auto active = m_activeCommand.trimmed();
    if (m_status == Status::Busy
        && (active == "$$" || active == "$G" || active == "$#"))
        write("\n");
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
    m_sent.clear();
    sendCommand(QByteArray("\x85"), CommandPriority::Realtime);
}

void GrblSerial::setStatus(Status status)
{
    if (status != m_status) {
        m_status = status;
        emit statusChanged();
    }
}

void GrblSerial::setErrorCode(int code)
{
    if (m_errorCode == code)
        return;

    m_errorCode = code;
    emit errorCodeChanged();
}

void GrblSerial::setAlarmCode(int code)
{
    if (m_alarmCode == code)
        return;

    m_alarmCode = code;
    emit alarmCodeChanged();
}

void GrblSerial::setSelectedPort(int selectedPort)
{
    if (m_selectedPort == selectedPort)
        return;

    m_selectedPort = selectedPort;
    emit selectedPortChanged(m_selectedPort);
}
