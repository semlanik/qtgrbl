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

#include "grblconsole.h"

#include <QDateTime>

using namespace QtGrbl;

GrblConsole::GrblConsole(QObject *parent)
    : UniversalListModel({ }, parent), m_inputHistoryPointer(m_inputHistory.end())
{
}

// Appends in constant time and keeps the newest MaxRecords records: the base
// append() searches the whole list for a duplicate pointer on every call, and
// with status reports shown a session would grow the log without limit.
void GrblConsole::addRecord(GrblConsoleRecord *record)
{
    if (m_container.size() >= MaxRecords) {
        beginRemoveRows(QModelIndex(), 0, TrimRecords - 1);
        m_container.remove(0, TrimRecords);
        endRemoveRows();
    }
    beginInsertRows(QModelIndex(), m_container.size(), m_container.size());
    m_container.append(QSharedPointer<GrblConsoleRecord>(record));
    endInsertRows();
    emit countChanged();
}

void GrblConsole::writeCommand(const QByteArray &buffer)
{
    if (buffer == "?")
        return;
    addRecord(new GrblConsoleRecord(GrblConsoleRecord::Command, QDateTime::currentDateTime(),
                                    QString::fromLatin1(buffer)));
}

void GrblConsole::writeResponse(const QByteArray &buffer)
{
    auto type = GrblConsoleRecord::Response;
    if (buffer.startsWith(QtGrbl::GrblStatusPrefix)) {
        if (m_noStatus) {
            return;
        }
        type = GrblConsoleRecord::Status;
    }
    addRecord(new GrblConsoleRecord(type, QDateTime::currentDateTime(),
                                    QString::fromLatin1(buffer)));
}

void GrblConsole::clear()
{
    reset({ });
}

void GrblConsole::save(const QString &filePath)
{
    // TODO:
}

void GrblConsole::sendCommand(const QString &command)
{
    if (command.isEmpty()) {
        return;
    }

    m_recentInput.clear();
    m_inputHistory.push_back(command);
    if (m_inputHistory.size() > MaxHistory)
        m_inputHistory.pop_front();
    m_inputHistoryPointer = m_inputHistory.end();

    // GRBL's realtime commands typed on their own go out as realtime bytes:
    // inside a line they are removed (see grblLine).
    const auto trimmed = command.trimmed();
    if (trimmed == u"?" || trimmed == u"!" || trimmed == u"~") {
        emit sendCommand(trimmed, QtGrbl::CommandPriority::Realtime);
        return;
    }
    //For user command default priority is Front
    emit sendCommand(command, QtGrbl::CommandPriority::Front);
}

void GrblConsole::setSaveToFile(bool value)
{
    if (m_logFile.isOpen() && !value) {
        m_logFile.close();
    } else if (!m_logFile.isOpen() && value) {
        if (!m_logFile.open(QFile::WriteOnly)) {
            qCritical() << "Unable to open log file for writing";
        }
    }

    emit saveToFileChanged();
}

QString GrblConsole::moveHistoryUp()
{
    if (m_inputHistory.empty()) {
        return m_recentInput;
    }

    if (m_inputHistoryPointer != m_inputHistory.begin()) {
        return *--m_inputHistoryPointer;
    }
    return *m_inputHistoryPointer;
}

QString GrblConsole::moveHistoryDown()
{
    if (m_inputHistory.empty() || m_inputHistoryPointer == m_inputHistory.end()) {
        return m_recentInput;
    }

    if (m_inputHistoryPointer != --m_inputHistory.end()) {
        return *++m_inputHistoryPointer;
    }
    m_inputHistoryPointer++;
    return m_recentInput;
}

void GrblConsole::setUserInput(const QString &recentInput)
{
    if (m_recentInput == recentInput)
        return;

    m_recentInput = recentInput;
    emit recentInputChanged(m_recentInput);
}

void GrblConsole::setNoStatus(bool value)
{
    if (m_noStatus == value)
        return;

    m_noStatus = value;
    emit noStatusChanged(m_noStatus);
}
