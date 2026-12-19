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

#include <cctype>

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
void GrblConsole::addRecord(GrblConsoleRecord::Type type, bool sent, bool serial,
                            const QString &log)
{
    if (m_records.size() >= MaxRecords) {
        beginRemoveRows(QModelIndex(), 0, TrimRecords - 1);
        m_records.erase(m_records.begin(), m_records.begin() + TrimRecords);
        endRemoveRows();
    }
    const int row = count();
    beginInsertRows(QModelIndex(), row, row);
    m_records.push_back({ type, sent, serial, QDateTime::currentDateTime(), log });
    endInsertRows();
    emit countChanged();
}

// Serial bytes are kept as Latin-1, so serialize() gets them back unchanged.
void GrblConsole::writeCommand(const QByteArray &command, bool isStatus)
{
    if (isStatus && m_noStatus)
        return;
    addRecord(isStatus ? GrblConsoleRecord::Status : GrblConsoleRecord::Command, true, true,
              QString::fromLatin1(command));
}

void GrblConsole::writeResponse(const QByteArray &response, bool isStatus)
{
    if (isStatus && m_noStatus)
        return;
    addRecord(isStatus ? GrblConsoleRecord::Status : GrblConsoleRecord::Response, false, true,
              QString::fromLatin1(response));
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
        out += record.sent ? " > " : " < ";
        // Serial records hold the bytes as Latin-1. Realtime commands (0x18,
        // 0x85...) and stray CRs would break the one-record-per-line format,
        // so every byte outside printable ASCII is written as \xNN. The app's
        // notes are translated text: their printable characters (ä, ß too) are
        // written as UTF-8, their control characters as \xNN.
        // ASCII whitespace only: QString::trimmed() would also drop 0x85 (NEL).
        const auto codes = record.log.toUcs4();
        const auto blank = [](uint code) { return code <= 0x7f && std::isspace(int(code)); };
        auto begin = codes.cbegin();
        auto end = codes.cend();
        while (begin != end && blank(*begin))
            ++begin;
        while (end != begin && blank(*(end - 1)))
            --end;
        for (auto it = begin; it != end; ++it) {
            const char32_t code = *it;
            if (code >= 0x20 && code < 0x7f) {
                out += char(code);
            } else if (code <= 0xff && (record.serial || !QChar::isPrint(code))) {
                out += "\\x";
                out += QByteArray::number(uint(code), 16).rightJustified(2, '0').toUpper();
            } else {
                out += QString::fromUcs4(&code, 1).toUtf8();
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

    // Typed lines go first; the backend sends the controller's realtime
    // characters typed on their own as such.
    if (m_backend) {
        QMetaObject::invokeMethod(m_backend.data(), [backend = m_backend.data(), command] {
            backend->sendConsoleCommand(command, CommandPriority::Front);
        });
    }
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

void GrblConsole::attach(MachineBackend *backend)
{
    detach();
    m_backend = backend;
    if (!backend)
        return;
    connect(backend, &MachineBackend::commandSent, this, &GrblConsole::writeCommand);
    connect(backend, &MachineBackend::responseReceived, this, &GrblConsole::writeResponse);
}

void GrblConsole::detach()
{
    if (m_backend)
        m_backend->disconnect(this);
    m_backend = nullptr;
}

// Shown as a received line: nothing goes to the controller, and noStatus does not hide it.
void GrblConsole::writeNote(const QString &text)
{
    addRecord(GrblConsoleRecord::Response, false, false, text);
}
