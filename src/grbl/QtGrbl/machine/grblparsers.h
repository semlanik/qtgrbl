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

#include "machinetypes.h"

#include <QByteArrayView>

#include <utility>

namespace QtGrbl {

class GrblDialect;

// Stateless parsers and writers of the GRBL-family protocol, shared by the backend,
// MachineSnapshot and the tests (design §6 Reports).
namespace GrblParsers {

// A status report "<State|field:...>". Unknown state names give state Invalid; positions
// take XYZ from three or more values.
MachineStatus parseStatus(QByteArrayView line, const GrblDialect &dialect);
// The letters of a status report's A: field (S C F M, grblHAL's T and E); empty: all off.
Accessories parseAccessories(QByteArrayView letters);
// A parser state report "[GC:...]"; nullopt when it is not one or is malformed.
std::optional<ModalState> parseModalState(QByteArrayView line, const GrblDialect &dialect);
// "$<id>=<value>".
std::optional<SettingValue> parseSetting(QByteArrayView line);

// $I replies: [VER:], [OPT:], [NEWOPT:], [FIRMWARE:], [AXS:].
struct BuildInfo
{
    QString version;
    QString build;
    QString info;
    QStringList options;
    QString firmware; // [FIRMWARE:] value, empty without one
    QString axes; // [AXS:] letters, empty without one
};
BuildInfo parseBuildInfo(const QList<QByteArray> &lines);

// grblHAL enumerations.
std::optional<SettingDescriptor> parseSettingDescription(QByteArrayView line); // [SETTING:]
std::optional<SettingGroup> parseSettingGroup(QByteArrayView line); // [SETTINGGROUP:]
// [ALARMCODE:] (kind 'A') or [ERRORCODE:] (kind 'E').
std::optional<std::pair<int, CodeText>> parseCodeDescription(QByteArrayView line, char kind);

// The jog command for a request, byte-identical to the lines GrblJogController and
// planPositionTravel() wrote before the backend boundary.
QByteArray formatJog(const JogRequest &request);

// "G54".."G59", "G59.1".."G59.3" for 54-59 and 591-593; empty otherwise.
QByteArray wcsWord(int system);
// The inverse, for a word with or without the leading 'G'.
std::optional<int> wcsFromWord(QByteArrayView word);

// A job line the backend refuses: longer than the rules allow or holding a NUL byte.
// cleaned is grblLine(raw).
bool jobLineRefused(const QByteArray &raw, const QByteArray &cleaned, const JobRules &rules);

} // namespace GrblParsers
} // namespace QtGrbl
