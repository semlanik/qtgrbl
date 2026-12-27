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

#include "tool.h"

#include <QByteArray>
#include <QList>

// toolkit.json: { "format": 1, "tools": [ { "id", "type": "vbit" | "endmill" | "drill", "name",
// "milling", "drilling", "values": { "BT": 0.1 } } ] }
namespace QtGrbl {

constexpr qsizetype MaximumTools = 10000;

struct ToolFileResult
{
    enum class State {
        Ok, // also without a file: no tools
        Damaged, // not this format
        Newer, // of a later version of the app
        Unreadable // the file is there but cannot be read
    };
    State state = State::Ok;
    QList<Tool> tools; // empty unless Ok
};

QByteArray toolsToJson(const QList<Tool> &tools);
// All or nothing: one bad tool must not make itself vanish at the next save. Damaged as well: an
// invalid tool, a code in "values" that its type does not have, an id that is empty or used twice,
// more than MaximumTools.
ToolFileResult toolsFromJson(const QByteArray &data);
// Over 16 MiB is Damaged.
ToolFileResult readToolFile(const QString &path);
// Replaces the file whole or not at all and makes its folder; error gets the reason.
bool writeToolFile(const QString &path, const QList<Tool> &tools, QString *error);

} // namespace QtGrbl
