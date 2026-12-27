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

#include "toolkit.h"

#include "grbllanguage.h"
#include "toolfile.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

#include <algorithm>

namespace QtGrbl {

namespace {

constexpr int MaximumBackups = 1000;

// What is no number is a value not entered.
Tool toTool(const QVariantMap &map)
{
    Tool tool;
    tool.id = map.value(QStringLiteral("id")).toString();
    tool.type = toolTypeFromName(map.value(QStringLiteral("type")).toString());
    tool.name = map.value(QStringLiteral("name")).toString();
    tool.milling = map.value(QStringLiteral("milling")).toBool();
    tool.drilling = map.value(QStringLiteral("drilling")).toBool();
    const QVariantMap values = map.value(QStringLiteral("values")).toMap();
    for (auto value = values.begin(); value != values.end(); ++value) {
        bool ok = false;
        const double number = value->toDouble(&ok);
        if (ok && value->isValid() && !value->isNull())
            tool.values.insert(value.key(), number);
    }
    return tool;
}

QVariantMap toMap(const Tool &tool)
{
    QVariantMap values;
    for (auto value = tool.values.begin(); value != tool.values.end(); ++value)
        values.insert(value.key(), value.value());
    return {
        { QStringLiteral("id"),       tool.id                 },
        { QStringLiteral("type"),     toolTypeName(tool.type) },
        { QStringLiteral("name"),     tool.name               },
        { QStringLiteral("milling"),  tool.milling            },
        { QStringLiteral("drilling"), tool.drilling           },
        { QStringLiteral("values"),   values                  },
    };
}

// Renames the file to a free name; an earlier backup is never replaced.
bool putAside(const QString &path)
{
    const QString backup = path + QLatin1StringView(".bad");
    if (QFile::rename(path, backup))
        return true;
    for (int i = 1; i < MaximumBackups; ++i) {
        const QString numbered = backup + u'.' + QString::number(i);
        if (QFileInfo::exists(numbered) || QFileInfo(numbered).isSymLink())
            continue;
        return QFile::rename(path, numbered);
    }
    return false;
}

} // namespace

Toolkit *Toolkit::instance()
{
    // Beside appearance.ini. Outlives the QML engine, as GrblLanguage does.
    static Toolkit *toolkit = new Toolkit(QFileInfo(GrblLanguage::settingsPath()).path()
                                          + QLatin1StringView("/toolkit.json"));
    return toolkit;
}

Toolkit::Toolkit(const QString &path, QObject *parent) : QAbstractListModel(parent), m_path(path)
{
    load();
    connect(GrblLanguage::instance(), &GrblLanguage::languageChanged, this, [this] {
        emit errorChanged();
        if (!m_tools.isEmpty())
            emit dataChanged(index(0), index(count() - 1), { SummaryRole });
    });
}

int Toolkit::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant Toolkit::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid))
        return { };
    const Tool &tool = m_tools.at(index.row());
    switch (role) {
    case IdRole:
        return tool.id;
    case Qt::DisplayRole:
    case NameRole:
        return tool.name;
    case TypeRole:
        return toolTypeName(tool.type);
    case SummaryRole:
        return toolSummary(tool);
    default:
        return { };
    }
}

QHash<int, QByteArray> Toolkit::roleNames() const
{
    return {
        { IdRole,      "toolId"  },
        { NameRole,    "name"    },
        { TypeRole,    "type"    },
        { SummaryRole, "summary" }
    };
}

QVariantList Toolkit::parameters(const QString &type) const
{
    QVariantList result;
    for (const ToolParameter &parameter : toolParameters(toolTypeFromName(type))) {
        result.append(QVariantMap{
            { QStringLiteral("code"), QString::fromUtf8(parameter.code) },
            { QStringLiteral("label"), QCoreApplication::translate("Toolkit", parameter.label) },
            { QStringLiteral("unit"),
             *parameter.unit ? QCoreApplication::translate("Toolkit", parameter.unit)
                              : QString() },
            { QStringLiteral("minimum"), parameter.minimum },
            { QStringLiteral("maximum"), parameter.maximum },
            { QStringLiteral("whole"), parameter.whole },
            { QStringLiteral("marker"), parameter.marker },
        });
    }
    return result;
}

QVariantMap Toolkit::tool(const QString &id) const
{
    const std::optional<Tool> tool = find(id);
    return tool ? toMap(*tool) : QVariantMap();
}

QVariantMap Toolkit::startMarks(const QString &type) const
{
    Tool tool;
    tool.type = toolTypeFromName(type);
    tool = withStartMarks(tool);
    return {
        { QStringLiteral("milling"),  tool.milling  },
        { QStringLiteral("drilling"), tool.drilling }
    };
}

QVariantMap Toolkit::problems(const QVariantMap &tool) const
{
    QVariantMap result;
    const QMap<QString, QString> problems = toolProblems(toTool(tool));
    for (auto problem = problems.begin(); problem != problems.end(); ++problem)
        result.insert(problem.key(), problem.value());
    return result;
}

QString Toolkit::suggestedName(const QVariantMap &tool) const
{
    return suggestedToolName(toTool(tool));
}

QString Toolkit::save(const QVariantMap &map)
{
    Tool tool = toTool(map);
    if (!writable() || !toolProblems(tool).isEmpty())
        return { };
    tool = normalizedTool(tool);
    QList<Tool> tools = m_tools;
    if (tool.id.isEmpty()) {
        if (tools.size() >= MaximumTools)
            return { };
        tool.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        tools.append(tool);
    } else {
        const auto old = std::find_if(tools.begin(), tools.end(),
                                      [&](const Tool &known) { return known.id == tool.id; });
        if (old == tools.end() || old->type != tool.type)
            return { };
        *old = tool;
    }
    return store(tools) ? tool.id : QString();
}

bool Toolkit::remove(const QString &id)
{
    if (!writable())
        return false;
    QList<Tool> tools = m_tools;
    if (tools.removeIf([&](const Tool &tool) { return tool.id == id; }) == 0)
        return false;
    return store(tools);
}

QString Toolkit::error() const
{
    switch (m_state) {
    case State::Ok:
        break;
    case State::Damaged:
        return tr("The toolkit file was damaged. It was kept beside the new one, with .bad in its "
                  "name.");
    case State::DamagedInPlace:
        return tr("The toolkit file is damaged and could not be put aside. Tools cannot be saved.");
    case State::Newer:
        return tr("The toolkit file is of a newer version of the app. Tools cannot be saved.");
    case State::Unreadable:
        return tr("The toolkit file cannot be read. Tools cannot be saved.");
    case State::NotWritten:
        return tr("The toolkit file could not be written. The last change is not saved.");
    }
    return { };
}

std::optional<Tool> Toolkit::find(const QString &id) const
{
    const auto tool = std::find_if(m_tools.begin(), m_tools.end(),
                                   [&](const Tool &known) { return known.id == id; });
    return tool == m_tools.end() ? std::nullopt : std::optional<Tool>(*tool);
}

QList<Tool> Toolkit::suitable(Use use) const
{
    QList<Tool> result;
    std::copy_if(m_tools.begin(), m_tools.end(), std::back_inserter(result),
                 [use](const Tool &tool) {
                     switch (use) {
                     case Use::Isolation:
                         return tool.milling && tool.type != ToolType::Drill;
                     case Use::Outline:
                         return tool.milling && tool.type == ToolType::EndMill;
                     case Use::Drilling:
                         return tool.drilling;
                     }
                     return false;
                 });
    return result;
}

void Toolkit::load()
{
    ToolFileResult file = readToolFile(m_path);
    switch (file.state) {
    case ToolFileResult::State::Ok:
        m_tools = file.tools;
        std::sort(m_tools.begin(), m_tools.end(), toolLess);
        break;
    case ToolFileResult::State::Damaged:
        m_state = putAside(m_path) ? State::Damaged : State::DamagedInPlace;
        break;
    case ToolFileResult::State::Newer:
        m_state = State::Newer;
        break;
    case ToolFileResult::State::Unreadable:
        m_state = State::Unreadable;
        break;
    }
}

bool Toolkit::store(const QList<Tool> &tools)
{
    QList<Tool> sorted = tools;
    std::sort(sorted.begin(), sorted.end(), toolLess);
    QString reason;
    if (!writeToolFile(m_path, sorted, &reason)) {
        qWarning("Toolkit: %s", qPrintable(reason));
        setState(State::NotWritten);
        return false;
    }
    beginResetModel();
    m_tools = sorted;
    endResetModel();
    setState(State::Ok);
    emit changed();
    return true;
}

void Toolkit::setState(State state)
{
    if (state == m_state)
        return;
    m_state = state;
    emit errorChanged();
}

} // namespace QtGrbl
