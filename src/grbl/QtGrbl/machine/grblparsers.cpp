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

#include "grblparsers.h"

#include "qtgrblcommon.h"

// Wave 0: the parsers are stubs (plan task I1); the WCS words and the job line check are
// implemented, so job rules (plan task I3) do not wait for I1.

namespace QtGrbl::GrblParsers {

MachineStatus parseStatus(QByteArrayView, const GrblDialect &) { return {}; }
std::optional<ModalState> parseModalState(QByteArrayView, const GrblDialect &) { return std::nullopt; }
std::optional<SettingValue> parseSetting(QByteArrayView) { return std::nullopt; }
BuildInfo parseBuildInfo(const QList<QByteArray> &) { return {}; }
std::optional<SettingDescriptor> parseSettingDescription(QByteArrayView) { return std::nullopt; }
std::optional<SettingGroup> parseSettingGroup(QByteArrayView) { return std::nullopt; }
std::optional<std::pair<int, CodeText>> parseCodeDescription(QByteArrayView, char)
{
    return std::nullopt;
}
QByteArray formatJog(const JogRequest &) { return {}; }

QByteArray wcsWord(int system)
{
    if (system >= 54 && system <= 59)
        return 'G' + QByteArray::number(system);
    if (system >= 591 && system <= 593)
        return "G59." + QByteArray::number(system - 590);
    return {};
}

std::optional<int> wcsFromWord(QByteArrayView word)
{
    if (word.startsWith('G') || word.startsWith('g'))
        word = word.sliced(1);
    if (word.size() == 2 && word.at(0) == '5' && word.at(1) >= '4' && word.at(1) <= '9')
        return 50 + (word.at(1) - '0');
    if (word.size() == 4 && word.startsWith("59.") && word.at(3) >= '1' && word.at(3) <= '3')
        return 590 + (word.at(3) - '0');
    return std::nullopt;
}

bool jobLineRefused(const QByteArray &raw, const QByteArray &cleaned, const JobRules &rules)
{
    return cleaned.size() + 1 > qsizetype(rules.commandLimit)
            || grblEffectiveLength(cleaned) > rules.lineLimit || raw.contains('\0');
}

} // namespace QtGrbl::GrblParsers
