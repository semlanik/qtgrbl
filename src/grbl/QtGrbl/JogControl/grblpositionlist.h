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

#include "grblnumeric.h"

#include <QAbstractListModel>
#include <QString>

#include <optional>
#include <vector>

namespace QtGrbl {

struct SavedPosition
{
    QString name;
    Numeric::Position machine; // MPos, mm
    bool persistent = false;
};

// Named machine positions. Rows pinned as persistent are kept in the
// "positions" array of an ini file; the others live for the session only.
class GrblPositionList : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role { NameRole = Qt::UserRole + 1, XRole, YRole, ZRole, PersistentRole };
    // The most persistent entries read back: a corrupt array size in the
    // file must not stall the start-up.
    static constexpr int MaximumPersisted = 1000;

    explicit GrblPositionList(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = { }) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    // Appends "Position N" at the given machine position (mm). Returns the new
    // row, or -1 and adds nothing when a value is not finite.
    Q_INVOKABLE int add(double x, double y, double z);
    Q_INVOKABLE void remove(int row);
    Q_INVOKABLE void rename(int row, const QString &name);
    Q_INVOKABLE void setPersistent(int row, bool on);
    std::optional<SavedPosition> at(int row) const;

    // Loads the persistent entries from the file and keeps it up to date.
    void setSettingsPath(const QString &path);

private:
    bool valid(int row) const;
    void save() const;
    QString nextName();

    std::vector<SavedPosition> m_positions;
    QString m_path;
    int m_counter = 0;
};

} // namespace QtGrbl
