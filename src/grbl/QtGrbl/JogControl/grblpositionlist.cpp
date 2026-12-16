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

#include "grblpositionlist.h"

#include <QDebug>
#include <QSettings>

#include <algorithm>
#include <cmath>

namespace QtGrbl {

namespace {
constexpr auto ArrayName = "positions";
} // namespace

GrblPositionList::GrblPositionList(QObject *parent) : QAbstractListModel(parent) { }

int GrblPositionList::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_positions.size());
}

QVariant GrblPositionList::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || !valid(index.row()))
        return { };
    const auto &entry = m_positions[size_t(index.row())];
    switch (role) {
    case NameRole:
        return entry.name;
    case XRole:
        return entry.machine[0];
    case YRole:
        return entry.machine[1];
    case ZRole:
        return entry.machine[2];
    case PersistentRole:
        return entry.persistent;
    default:
        return { };
    }
}

QHash<int, QByteArray> GrblPositionList::roleNames() const
{
    return { { NameRole, "name" },
             { XRole, "x" },
             { YRole, "y" },
             { ZRole, "z" },
             { PersistentRole, "persistent" } };
}

bool GrblPositionList::valid(int row) const
{
    return row >= 0 && row < int(m_positions.size());
}

QString GrblPositionList::nextName()
{
    for (;;) {
        ++m_counter;
        const auto name = tr("Position %1").arg(m_counter);
        bool taken = false;
        for (const auto &entry : m_positions) {
            if (entry.name == name) {
                taken = true;
                break;
            }
        }
        if (!taken)
            return name;
    }
}

int GrblPositionList::add(double x, double y, double z)
{
    const Numeric::Position machine = { x, y, z };
    if (!Numeric::finite(machine))
        return -1;
    const int row = int(m_positions.size());
    SavedPosition entry;
    entry.name = nextName();
    entry.machine = machine;
    beginInsertRows({ }, row, row);
    m_positions.push_back(entry);
    endInsertRows();
    return row;
}

void GrblPositionList::remove(int row)
{
    if (!valid(row))
        return;
    const bool persistent = m_positions[size_t(row)].persistent;
    beginRemoveRows({ }, row, row);
    m_positions.erase(m_positions.begin() + row);
    endRemoveRows();
    if (persistent)
        save();
}

void GrblPositionList::rename(int row, const QString &name)
{
    if (!valid(row))
        return;
    auto &entry = m_positions[size_t(row)];
    if (entry.name == name)
        return;
    entry.name = name;
    emit dataChanged(index(row), index(row), { NameRole });
    if (entry.persistent)
        save();
}

void GrblPositionList::setPersistent(int row, bool on)
{
    if (!valid(row))
        return;
    auto &entry = m_positions[size_t(row)];
    if (entry.persistent == on)
        return;
    entry.persistent = on;
    emit dataChanged(index(row), index(row), { PersistentRole });
    save();
}

std::optional<SavedPosition> GrblPositionList::at(int row) const
{
    if (!valid(row))
        return std::nullopt;
    return m_positions[size_t(row)];
}

void GrblPositionList::setSettingsPath(const QString &path)
{
    m_path = path;
    QSettings settings(m_path, QSettings::IniFormat);
    const int size = settings.beginReadArray(ArrayName);
    const int count = std::min(size, MaximumPersisted);
    if (size > count) {
        qWarning() << "Reading only the first" << count << "of" << size << "saved positions in"
                   << m_path;
    }
    std::vector<SavedPosition> loaded;
    int skipped = 0;
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        SavedPosition entry;
        entry.persistent = true;
        bool good = settings.contains(QStringLiteral("name"));
        entry.name = settings.value(QStringLiteral("name")).toString();
        const QString keys[3] = { QStringLiteral("x"), QStringLiteral("y"), QStringLiteral("z") };
        for (size_t axis = 0; axis < 3 && good; ++axis) {
            bool ok = false;
            const double value = settings.value(keys[axis]).toString().toDouble(&ok);
            if (!ok || !std::isfinite(value))
                good = false;
            else
                entry.machine[axis] = value;
        }
        if (good)
            loaded.push_back(entry);
        else
            ++skipped;
    }
    settings.endArray();
    if (skipped > 0)
        qWarning() << "Skipping" << skipped << "malformed saved positions in" << m_path;

    beginResetModel();
    // Session-only rows survive the load; the persistent ones are replaced.
    std::vector<SavedPosition> kept;
    for (const auto &entry : m_positions) {
        if (!entry.persistent)
            kept.push_back(entry);
    }
    m_positions = loaded;
    m_positions.insert(m_positions.end(), kept.begin(), kept.end());
    endResetModel();
}

void GrblPositionList::save() const
{
    if (m_path.isEmpty())
        return;
    QSettings settings(m_path, QSettings::IniFormat);
    settings.remove(ArrayName);
    settings.beginWriteArray(ArrayName);
    int index = 0;
    for (const auto &entry : m_positions) {
        if (!entry.persistent)
            continue;
        settings.setArrayIndex(index);
        ++index;
        settings.setValue(QStringLiteral("name"), entry.name);
        // Shortest text that reads back the same double.
        settings.setValue(QStringLiteral("x"), QString::number(entry.machine[0], 'g', 17));
        settings.setValue(QStringLiteral("y"), QString::number(entry.machine[1], 'g', 17));
        settings.setValue(QStringLiteral("z"), QString::number(entry.machine[2], 'g', 17));
    }
    settings.endArray();
    settings.sync();
    if (settings.status() != QSettings::NoError)
        qWarning() << "Unable to save the saved positions to" << m_path;
}

} // namespace QtGrbl
