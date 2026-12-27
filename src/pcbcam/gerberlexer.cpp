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

#include "gerberlexer.h"

#include "translation.h"

namespace {

using namespace PcbCam;

Parsed<QList<GerberBlock>> errorAt(int line, const QString &message)
{
    return {
        { },
        ParseError{ message, line }
    };
}

} // namespace

namespace PcbCam {

Parsed<QList<GerberBlock>> gerberBlocks(const QByteArray &data)
{
    QList<GerberBlock> blocks;
    bool extended = false;
    bool first = false;
    QByteArray text;
    int start = 0;
    int opened = 0;
    int line = 1;

    for (qsizetype i = 0; i < data.size(); ++i) {
        const char c = data.at(i);

        if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < data.size() && data.at(i + 1) == '\n') {
                ++i;
            }
            ++line;
            continue;
        }

        if (c == '*') {
            if (!text.isEmpty()) {
                blocks.append({ text, start, extended, extended && first });
                text.clear();
                first = false;
            }
            continue;
        }

        if (c == '%') {
            if (!text.isEmpty()) {
                return errorAt(start, Tr::tr("'%' inside a command."));
            }

            extended = !extended;
            if (extended) {
                first = true;
                opened = line;
            }
            continue;
        }

        if (text.isEmpty()) {
            if (c == ' ' || c == '\t') {
                continue;
            }
            start = line;
        }
        text.append(c);
    }

    if (!text.isEmpty()) {
        return errorAt(start, Tr::tr("A command is not ended by '*'."));
    }
    if (extended) {
        return errorAt(opened, Tr::tr("A '%' block is not closed."));
    }

    return { blocks, std::nullopt };
}

} // namespace PcbCam
