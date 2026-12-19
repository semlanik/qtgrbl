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
#include <QSaveFile>

using namespace QtGrbl;

GrblConsole::GrblConsole(QObject *parent)
    : QAbstractListModel(parent), m_inputHistoryPointer(m_inputHistory.end())
{
}

int GrblConsole::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant GrblConsole::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return { };
    const Record &record = m_records[size_t(index.row())];
    switch (role) {
    case TypeRole:
        return record.type;
    case TimestampRole:
        return record.timestamp;
    case LogRole:
        return record.log;
    default:
        return { };
    }
}

QHash<int, QByteArray> GrblConsole::roleNames() const
{
    return { { TypeRole, "type" }, { TimestampRole, "timestamp" }, { LogRole, "log" } };
}

// Keeps the newest MaxRecords records: with status reports shown a session
// would otherwise grow the log without limit. A deque drops the oldest
// TrimRecords without moving the rest.
void GrblConsole::addRecord(GrblConsoleRecord::Type type, const QByteArray &buffer)
{
    if (m_records.size() >= MaxRecords) {
        beginRemoveRows(QModelIndex(), 0, TrimRecords - 1);
        m_records.erase(m_records.begin(), m_records.begin() + TrimRecords);
        endRemoveRows();
    }
    const int row = count();
    beginInsertRows(QModelIndex(), row, row);
    m_records.push_back({ type, QDateTime::currentDateTime(), QString::fromLatin1(buffer) });
    endInsertRows();
    emit countChanged();
}

void GrblConsole::writeCommand(const QByteArray &buffer)
{
    if (buffer == "?")
        return;
    addRecord(GrblConsoleRecord::Command, buffer);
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
    addRecord(type, buffer);
}

void GrblConsole::clear()
{
    beginResetModel();
    m_records.clear();
    endResetModel();
    emit countChanged();
}

QByteArray GrblConsole::serialize() const
{
    QByteArray out;
    out.reserve(qsizetype(m_records.size()) * 64);
    for (const Record &record : m_records) {
        out += record.timestamp.toString(u"yyyy-MM-dd hh:mm:ss.zzz").toLatin1();
        out += record.type == GrblConsoleRecord::Command ? " > " : " < ";
        // Records hold the serial bytes as Latin-1. Realtime commands (0x18,
        // 0x85...) and stray CRs would break the one-record-per-line format,
        // so every byte outside printable ASCII is written as \xNN.
        for (const char c : record.log.toLatin1().trimmed()) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte >= 0x20 && byte < 0x7f) {
                out += c;
            } else {
                out += "\\x";
                out += QByteArray::number(byte, 16).rightJustified(2, '0').toUpper();
            }
        }
        out += '\n';
    }
    return out;
}

bool GrblConsole::save(const QUrl &fileUrl) const
{
    if (!fileUrl.isLocalFile()) {
        qWarning() << "Only local files are supported:" << fileUrl;
        return false;
    }

    // QSaveFile: a failed write leaves an existing file untouched.
    QSaveFile file(fileUrl.toLocalFile());
    const QByteArray bytes = serialize();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        qWarning() << "Unable to save the work log to" << file.fileName() << file.errorString();
        return false;
    }
    return true;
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

// Wave 0 stubs (contract only).

void GrblConsole::attach(MachineBackend *) { }

void GrblConsole::detach() { }

void GrblConsole::writeCommand(const QByteArray &, bool) { }

void GrblConsole::writeResponse(const QByteArray &, bool) { }

// Shown as a received line: nothing goes to the controller, and noStatus does not hide it.
// addRecord() keeps serial bytes as Latin-1, so the (translated) text replaces the log after.
void GrblConsole::writeNote(const QString &text)
{
    addRecord(GrblConsoleRecord::Response, { });
    const int row = count() - 1;
    m_records.back().log = text;
    emit dataChanged(index(row), index(row), { LogRole });
}
