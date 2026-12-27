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

#include "pcbjob.h"
#include "referenceboard.h"

#include <QFile>
#include <QTemporaryDir>

#include <algorithm>

// The reference board as a job, and what a result says.
namespace PcbCam {

inline Sources reference(Side side = Side::Front)
{
    Sources sources;
    sources.copper = boardFile(side == Side::Front ? "F_Cu.gtl" : "B_Cu.gbl");
    sources.outline = boardFile("Edge_Cuts.gm1");
    sources.drills = { boardFile("PTH.drl"), boardFile("NPTH.drl") };
    sources.side = side;
    return sources;
}

inline int count(const Result &result, Diagnostic::Severity severity)
{
    return int(std::count_if(result.diagnostics.begin(), result.diagnostics.end(),
                             [&](const Diagnostic &d) { return d.severity == severity; }));
}

inline int errors(const Result &result)
{
    return count(result, Diagnostic::Severity::Error);
}

inline int warnings(const Result &result)
{
    return count(result, Diagnostic::Severity::Warning);
}

// Writes a file into the folder and returns its path.
inline QString write(const QTemporaryDir &folder, const QString &name, const QByteArray &data)
{
    QFile file(folder.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size())
        return QString();
    return file.fileName();
}

} // namespace PcbCam
