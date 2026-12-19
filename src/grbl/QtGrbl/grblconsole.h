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

#include <QAbstractListModel>
#include <QDateTime>
#include <QPointer>
#include <QUrl>

#include <deque>
#include <list>

#include "grblconsolerecord.h"
#include "machine/machinebackend.h"
#include "qmlsingletonebase.h"
#include "qtgrblcommon.h"

namespace QtGrbl {

class GrblConsole : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool noStatus READ noStatus WRITE setNoStatus NOTIFY noStatusChanged)
    Q_PROPERTY(QString recentInput READ recentInput WRITE setUserInput NOTIFY recentInputChanged)
public:
    enum Role { TypeRole = Qt::UserRole + 1, TimestampRole, LogRole };

    GrblConsole(QObject *parent = nullptr);
    ~GrblConsole() override = default;

    int rowCount(const QModelIndex &parent = { }) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const { return int(m_records.size()); }

    static GrblConsole *instance()
    {
        static GrblConsole instance;
        return &instance;
    }

    //! Writes the records the console holds, oldest first, one per line as
    //! "<timestamp> <direction> <text>" (">" sent, "<" received); bytes
    //! outside printable ASCII are written as \xNN.
    //! Returns false if the file could not be written.
    Q_INVOKABLE bool save(const QUrl &fileUrl) const;
    QByteArray serialize() const;
    Q_INVOKABLE void clear();
    Q_INVOKABLE void sendCommand(const QString &command);

    // Sends the input to backend and records its traffic from now on.
    void attach(QtGrbl::MachineBackend *backend);
    void detach();
    // Records as the backend classifies them: isStatus is a status poll or
    // report, shown only when noStatus is off.
    void writeCommand(const QByteArray &command, bool isStatus);
    void writeResponse(const QByteArray &response, bool isStatus);
    // A record of the app's own (the dialect mismatch warning), not sent to the controller.
    void writeNote(const QString &text);

    Q_INVOKABLE QString moveHistoryUp();
    Q_INVOKABLE QString moveHistoryDown();

    QString recentInput() const { return m_recentInput; }

    bool noStatus() const { return m_noStatus; }

public slots:
    void setUserInput(const QString &recentInput);
    void setNoStatus(bool noStatus);

signals:
    void countChanged();
    void recentInputChanged(QString recentInput);

    void noStatusChanged(bool noStatus);

private:
    static constexpr int MaxRecords = 5000;
    static constexpr int TrimRecords = 500; // Dropped at once, oldest first.
    static constexpr size_t MaxHistory = 500;
    struct Record
    {
        GrblConsoleRecord::Type type;
        bool sent; // To the controller: a Status record can be either way.
        // Serial bytes (as Latin-1), else an app's note (translated text).
        bool serial;
        QDateTime timestamp;
        QString log;
    };
    void addRecord(GrblConsoleRecord::Type type, bool sent, bool serial, const QString &log);
    std::deque<Record> m_records;
    std::list<QString> m_inputHistory;
    std::list<QString>::const_iterator m_inputHistoryPointer;
    QString m_recentInput;
    bool m_noStatus = true;
    QPointer<MachineBackend> m_backend;
};

class QmlGrblConsole : public QmlSingletoneBase<GrblConsole>
{
    Q_GADGET
    QML_FOREIGN(GrblConsole)
    QML_SINGLETON
    QML_NAMED_ELEMENT(GrblConsole)
};

} // namespace QtGrbl
