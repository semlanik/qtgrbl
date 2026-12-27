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

#include "qmlsingletonebase.h"
#include "tool.h"

#include <QAbstractListModel>
#include <QVariantList>
#include <QVariantMap>
#include <QtQmlIntegration>

#include <optional>

namespace QtGrbl {

// The user's tools (design 2026-12-27), sorted by type and size, and their file. Every change is
// written at once; a change that cannot be written is not made. No machine access.
class Toolkit : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    // About the file: damaged, newer, unreadable, not writable. Translated.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // False: the file is of a newer version or cannot be read, and must not be replaced.
    Q_PROPERTY(bool writable READ writable NOTIFY errorChanged)
public:
    enum Role { IdRole = Qt::UserRole + 1, NameRole, TypeRole, SummaryRole };
    enum class Use { Isolation, Outline, Drilling };
    Q_ENUM(Use)

    static Toolkit *instance();
    // For tests: another file.
    explicit Toolkit(const QString &path, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = { }) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Types are "vbit", "endmill" and "drill". Each: code, label, unit, minimum, maximum, whole,
    // marker.
    Q_INVOKABLE QVariantList parameters(const QString &type) const;
    // { id, type, name, milling, drilling, values: { code: number } }; empty for an unknown id.
    Q_INVOKABLE QVariantMap tool(const QString &id) const;
    // { milling, drilling } a new tool of this type begins with.
    Q_INVOKABLE QVariantMap startMarks(const QString &type) const;
    // Code to message, see toolProblems().
    Q_INVOKABLE QVariantMap problems(const QVariantMap &tool) const;
    Q_INVOKABLE QString suggestedName(const QVariantMap &tool) const;
    // Adds the tool, or changes the one with its id (never the type). Returns the id, or nothing
    // when the tool is invalid or could not be written; the list is then as before.
    Q_INVOKABLE QString save(const QVariantMap &tool);
    // False when it could not be written; the tool is then still there.
    Q_INVOKABLE bool remove(const QString &id);

    int count() const { return int(m_tools.size()); }
    QString error() const;
    bool writable() const
    {
        return m_state == State::Ok || m_state == State::Damaged || m_state == State::NotWritten;
    }
    std::optional<Tool> find(const QString &id) const;
    // Isolation: V-bits and end mills for milling; Outline: end mills for milling; Drilling: every
    // tool for drilling. Sorted.
    QList<Tool> suitable(Use use) const;

signals:
    void changed();
    void errorChanged();

private:
    // Not the text: it follows the language.
    // Damaged: its file was put aside. DamagedInPlace: that failed, so it must not be replaced.
    enum class State { Ok, Damaged, DamagedInPlace, Newer, Unreadable, NotWritten };
    void load();
    bool store(const QList<Tool> &tools); // writes them, then takes them over
    void setState(State state);

    QString m_path;
    QList<Tool> m_tools;
    State m_state = State::Ok;
};

class QmlToolkit : public QmlSingletoneBase<Toolkit>
{
    Q_GADGET
    QML_FOREIGN(Toolkit)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Toolkit)
};

} // namespace QtGrbl
