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

#include <QByteArray>
#include <QList>
#include <QString>
#include <string_view>

namespace QtGrbl {
enum CommandPriority {
    Back, //! Push to end of queue(default)
    Front, //! Push to front of queue
    Realtime //! Realtime send command without avaiting of previous acknowledge
};

constexpr unsigned int GrblMaxCommandLineSize = 128 - 2; //Allow sending realtime commands anytime
// GRBL keeps 79 characters of a line (LINE_BUFFER_SIZE 80, protocol.h); the
// 80th is error:11 and the line does not run.
constexpr int GrblLineBufferChars = 79;

// The largest G-code file GrblController reads for a job, and the most lines
// it streams in one.
constexpr qint64 GrblMaximumJobFileSize = 32 * 1024 * 1024;
constexpr qsizetype GrblMaximumJobLines = 200000;

// The characters of a line GRBL keeps in its line buffer: it drops spaces,
// control characters and '/' (block delete), and comments (removed by
// grblLine() before this is called).
inline int grblEffectiveLength(const QByteArray &cleaned)
{
    int count = 0;
    for (const char c : cleaned)
        count += (uchar(c) > ' ' && c != '/') ? 1 : 0;
    return count;
}

// A homing line ($H, $HX...). GRBL drops spaces and uppercases, so "$h" and
// "$ H" home too.
inline bool grblHomingLine(QByteArray line)
{
    line.replace(' ', "").replace('\t', "");
    return line.toUpper().startsWith("$H");
}
inline bool grblUnlockLine(QByteArray line)
{
    line.replace(' ', "").replace('\t', "").replace('\r', "").replace('\n', "");
    return line.toUpper() == "$X";
}

// Splits text into lines as GRBL does: '\r' and '\n' both end a line
// (protocol.c). CRLF counts once, so line numbers match an editor's.
inline QList<QByteArray> grblLines(QByteArray text)
{
    text.replace("\r\n", "\n");
    text.replace('\r', '\n');
    return text.split('\n');
}

// Returns the line as GRBL's line buffer would keep it, minus everything that
// would also act on the controller. GRBL picks '?', '!', '~', 0x18 and every
// byte >= 0x80 out of the serial stream wherever they appear, comments
// included: "(Careful!)" holds the feed and the UTF-8 of "ф" (0xD1 0x84) is
// the safety door. So drop comments the way GRBL does ("(" to ")" or to the
// end of an unclosed comment, ";" to the end of the line), then drop those
// bytes and other control characters. The result is trimmed, and empty for a
// line that holds only a comment. Cleaning a clean line changes nothing.
inline QByteArray grblLine(const QByteArray &line)
{
    QByteArray result;
    result.reserve(line.size());
    bool comment = false;
    for (const char c : line) {
        const auto byte = static_cast<unsigned char>(c);
        if (comment) {
            comment = c != ')';
        } else if (c == '(') {
            comment = true;
        } else if (c == ';') {
            break;
        } else if (byte == '\t') {
            result.append(' ');
        } else if (byte >= 0x20 && byte < 0x7F && c != '?' && c != '!' && c != '~') {
            result.append(c);
        }
    }
    return result.trimmed();
}

// A job line GrblController does not stream: one GRBL would only answer "ok"
// (empty after grblLine(), or a '%' program delimiter). cleaned is
// grblLine(raw).
inline bool grblJobLineSkipped(const QByteArray &cleaned)
{
    return cleaned.isEmpty() || cleaned == "%";
}

// A job line GrblController refuses, so Start refuses the whole file: longer
// than GRBL's line buffer or the transport's command size, or holding a NUL
// byte. cleaned is grblLine(raw). GRBL 1.1's rules only: it decides as
// GrblParsers::jobLineRefused(raw, cleaned, grbl11JobRules()) (tests/jobrules),
// which follows the active dialect and is what new code calls. Kept here, not
// as a call to it, because machine/ includes this header.
inline bool grblJobLineRefused(const QByteArray &raw, const QByteArray &cleaned)
{
    return cleaned.size() + 1 > qsizetype(GrblMaxCommandLineSize)
            || grblEffectiveLength(cleaned) > GrblLineBufferChars || raw.contains('\0');
}

constexpr std::string_view GCodeStatePrefix = "[GC:";
constexpr std::string_view GCodeStatePostfix = "]";

constexpr std::string_view GrblStatusPrefix = "<";
} // namespace QtGrbl
