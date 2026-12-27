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

#include "toolfile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>

#include <cmath>

namespace QtGrbl {

namespace {

constexpr int Format = 1;
constexpr qint64 MaxFileSize = 16 * 1024 * 1024;

QJsonObject toolToJson(const Tool &tool)
{
    QJsonObject values;
    for (auto it = tool.values.cbegin(); it != tool.values.cend(); ++it)
        values.insert(it.key(), it.value());
    return {
        { QStringLiteral("id"),       tool.id                 },
        { QStringLiteral("type"),     toolTypeName(tool.type) },
        { QStringLiteral("name"),     tool.name               },
        { QStringLiteral("milling"),  tool.milling            },
        { QStringLiteral("drilling"), tool.drilling           },
        { QStringLiteral("values"),   values                  },
    };
}

ToolFileResult damaged()
{
    ToolFileResult result;
    result.state = ToolFileResult::State::Damaged;
    return result;
}

} // namespace

QByteArray toolsToJson(const QList<Tool> &tools)
{
    QJsonArray array;
    for (const Tool &tool : tools)
        array.append(toolToJson(tool));
    const QJsonObject root = {
        { QStringLiteral("format"), Format },
        { QStringLiteral("tools"),  array  },
    };
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

ToolFileResult toolsFromJson(const QByteArray &data)
{
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return damaged();

    const QJsonObject root = document.object();
    const QJsonValue format = root.value(QStringLiteral("format"));
    if (!format.isDouble())
        return damaged();
    const double version = format.toDouble();
    if (!std::isfinite(version) || std::floor(version) != version)
        return damaged();
    if (version > Format)
        return { ToolFileResult::State::Newer, { } };
    if (version < Format)
        return damaged();

    const QJsonValue toolsValue = root.value(QStringLiteral("tools"));
    if (!toolsValue.isArray())
        return damaged();

    const QJsonArray array = toolsValue.toArray();
    if (array.size() > MaximumTools)
        return damaged();

    QList<Tool> tools;
    QSet<QString> ids;
    for (const QJsonValue &value : array) {
        if (!value.isObject())
            return damaged();
        const QJsonObject object = value.toObject();
        const QJsonValue id = object.value(QStringLiteral("id"));
        const QJsonValue type = object.value(QStringLiteral("type"));
        const QJsonValue name = object.value(QStringLiteral("name"));
        const QJsonValue milling = object.value(QStringLiteral("milling"));
        const QJsonValue drilling = object.value(QStringLiteral("drilling"));
        const QJsonValue values = object.value(QStringLiteral("values"));
        if (!id.isString() || !type.isString() || !name.isString() || !milling.isBool()
            || !drilling.isBool() || !values.isObject())
            return damaged();

        Tool tool;
        tool.id = id.toString();
        tool.type = toolTypeFromName(type.toString());
        if (tool.type == ToolType::None)
            return damaged();
        tool.name = name.toString();
        tool.milling = milling.toBool();
        tool.drilling = drilling.toBool();

        const QJsonObject objectValues = values.toObject();
        for (auto it = objectValues.cbegin(); it != objectValues.cend(); ++it) {
            if (!it.value().isDouble())
                return damaged();
            tool.values.insert(it.key(), it.value().toDouble());
        }

        if (tool.id.isEmpty() || ids.contains(tool.id) || !toolProblems(tool).isEmpty()
            || normalizedTool(tool).values != tool.values)
            return damaged();
        ids.insert(tool.id);
        tools.append(normalizedTool(tool));
    }

    return { ToolFileResult::State::Ok, tools };
}

ToolFileResult readToolFile(const QString &path)
{
    const QFileInfo info(path);
    // A link to nothing: its file may be back later.
    if (!info.exists() && !info.isSymLink())
        return { };
    // Before open(): opening a FIFO would wait for a writer.
    if (!info.isFile())
        return { ToolFileResult::State::Unreadable, { } };
    if (info.size() > MaxFileSize)
        return damaged();

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return { ToolFileResult::State::Unreadable, { } };
    const QByteArray data = file.read(MaxFileSize + 1);
    if (file.error() != QFileDevice::NoError)
        return { ToolFileResult::State::Unreadable, { } };
    if (data.size() > MaxFileSize)
        return damaged();
    return toolsFromJson(data);
}

bool writeToolFile(const QString &path, const QList<Tool> &tools, QString *error)
{
    const auto fail = [error](const QString &reason) {
        if (error)
            *error = reason;
        return false;
    };

    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath()))
        return fail(QStringLiteral("Cannot create the folder %1").arg(info.absolutePath()));

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(file.errorString());
    const QByteArray data = toolsToJson(tools);
    if (file.write(data) != data.size())
        return fail(file.errorString());
    if (!file.commit())
        return fail(file.errorString());
    return true;
}

} // namespace QtGrbl
