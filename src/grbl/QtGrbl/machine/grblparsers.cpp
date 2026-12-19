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

#include "grbldialects.h"
#include "qtgrblcommon.h"

#include <QDebug>
#include <QLoggingCategory>

#include <cmath>

Q_STATIC_LOGGING_CATEGORY(ParserTrace, "qtgrbl.parsers", QtWarningMsg)

namespace QtGrbl::GrblParsers {

namespace {

// Until I2a: the GRBL 1.1 dialect is still a stub that knows no state and ignores nothing, so
// the app's GRBL path (parseRawData()) answers from GRBL 1.1's own tables here. Any other
// dialect is asked.
bool isGrbl11Stub(const GrblDialect &dialect)
{
    return &dialect == &grbl11Dialect();
}

// Until I2a: GRBL 1.1's states (report.c report_realtime_status()).
MachineState stateOf(QByteArrayView name, const GrblDialect &dialect)
{
    if (!isGrbl11Stub(dialect))
        return dialect.state(name);
    struct Entry
    {
        const char *name;
        MachineState state;
    };
    static constexpr Entry States[] = {
        { "Idle", MachineState::Idle },   { "Run", MachineState::Run },
        { "Hold", MachineState::Hold },   { "Jog", MachineState::Jog },
        { "Alarm", MachineState::Alarm }, { "Door", MachineState::Door },
        { "Check", MachineState::Check }, { "Home", MachineState::Home },
        { "Sleep", MachineState::Sleep },
    };
    for (const auto &entry : States) {
        if (name == QByteArrayView(entry.name))
            return entry.state;
    }
    return MachineState::Invalid;
}

// Until I2a: GRBL 1.1's fields the app does not use (buffer, line number, pins, overrides).
bool ignoresStatusField(QByteArrayView key, const GrblDialect &dialect)
{
    if (!isGrbl11Stub(dialect))
        return dialect.ignoresStatusField(key);
    return key == "Bf" || key == "Ln" || key == "Pn" || key == "Ov";
}

// Until I2a: the only modes GRBL has (cutter compensation off, incremental arc centres):
// GRBL 1.1 does not report them, other firmware may.
bool ignoresModalWord(QByteArrayView word, const GrblDialect &dialect)
{
    if (!isGrbl11Stub(dialect))
        return dialect.ignoresModalWord(word);
    return word == "G40" || word == "G91.1";
}

// "[<prefix>...]" without the prefix and the closing bracket; nullopt for another line or
// one cut short.
std::optional<QByteArrayView> bracketed(QByteArrayView line, QByteArrayView prefix)
{
    line = line.trimmed();
    if (!line.startsWith(prefix) || !line.endsWith(']'))
        return std::nullopt;
    return line.sliced(prefix.size(), line.size() - prefix.size() - 1);
}

std::optional<int> integer(QByteArrayView text)
{
    bool ok = false;
    const int value = text.toInt(&ok);
    if (!ok)
        return std::nullopt;
    return value;
}

std::optional<double> finiteNumber(QByteArrayView text)
{
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok || !std::isfinite(value))
        return std::nullopt;
    return value;
}

// XYZ from a position field. Builds with more axes (grblHAL, 4-axis GRBL) send extra values
// after Z; those are ignored rather than rejecting X/Y/Z.
std::optional<Numeric::Position> xyz(QByteArrayView value)
{
    // Parsed in place: no split, join or copy of the report text.
    Numeric::Position parsed;
    qsizetype start = 0;
    for (size_t i = 0; i < parsed.size(); ++i) {
        qsizetype end = value.indexOf(',', start);
        if (end < 0) {
            if (i < 2)
                return std::nullopt;
            end = value.size();
        }
        const auto number = finiteNumber(value.sliced(start, end - start));
        if (!number)
            return std::nullopt;
        parsed[i] = *number;
        start = end + 1;
    }
    return parsed;
}

void parseStatusField(QByteArrayView field, const GrblDialect &dialect, MachineStatus &status)
{
    // grblHAL sends some keys without a value ("AR").
    const auto colon = field.indexOf(':');
    const auto key = colon < 0 ? field : field.first(colon);
    const auto value = colon < 0 ? QByteArrayView() : field.sliced(colon + 1);
    if (key.isEmpty()) {
        qWarning() << "Invalid grbl status field, skipped: " << field;
        return;
    }

    if (key == "MPos" || key == "WPos" || key == "WCO") {
        const auto position = xyz(value);
        if (!position) {
            qWarning() << "Invalid grbl position field, skipped: " << field;
            return;
        }
        if (key == "MPos")
            status.machinePosition = position;
        else if (key == "WPos")
            status.workPosition = position;
        else
            status.workOffset = position;
    } else if (key == "FS" || key == "F") {
        // "FS:feed,speed" with variable spindle, "F:feed" without.
        const auto comma = value.indexOf(',');
        const auto feed = finiteNumber(comma < 0 ? value : value.first(comma));
        if (!feed || *feed < 0) {
            qWarning() << "Invalid grbl feed field, skipped: " << field;
            return;
        }
        status.feed = feed;
        if (comma >= 0) {
            const auto spindle = finiteNumber(value.sliced(comma + 1));
            if (spindle && *spindle >= 0)
                status.spindle = spindle;
        }
    } else if (key == "A") {
        Accessories accessories;
        for (const char letter : value) {
            switch (letter) {
            case 'S':
                accessories.spindleCw = true;
                break;
            case 'C':
                accessories.spindleCcw = true;
                break;
            case 'F':
                accessories.flood = true;
                break;
            case 'M':
                accessories.mist = true;
                break;
            case 'T': // grblHAL: a manual tool change is pending.
                accessories.toolChangePending = true;
                break;
            default: // grblHAL's E (encoder error), unused.
                break;
            }
        }
        status.accessories = accessories;
    } else if (ignoresStatusField(key, dialect)) {
        qCDebug(ParserTrace) << "Ignored status field" << key;
    } else {
        qWarning() << "Unhandled status field: " << key;
    }
}

// The modal group a [GC:] word sets, and the value it sets it to. The values are
// GrblGCodeState's enums, which ModalState's fields name (tests/dialect pins them).
enum class Field : uint8_t {
    Motion,
    Plane,
    Distance,
    FeedRateMode,
    Units,
    Program,
    Spindle,
    Coolant,
};
struct Word
{
    const char *code;
    Field field;
    int value;
};
// clang-format off: one word per line, kept as a table.
constexpr Word Words[] = {
    { "G0",    Field::Motion,       0 }, // RapidPositioning
    { "G1",    Field::Motion,       1 }, // LinearInterpolation
    { "G2",    Field::Motion,       2 }, // CircularInterpolationCW
    { "G3",    Field::Motion,       3 }, // CircularInterpolationCCW
    { "G80",   Field::Motion,       4 }, // CancelCannedCycle
    { "G38.2", Field::Motion,       5 }, // ProbeToward
    { "G38.3", Field::Motion,       6 }, // ProbeTowardNoError
    { "G38.4", Field::Motion,       7 }, // ProbeAway
    { "G38.5", Field::Motion,       8 }, // ProbeAwayNoError
    { "G17",   Field::Plane,        0 }, // XYPlane
    { "G18",   Field::Plane,        1 }, // ZXPlane
    { "G19",   Field::Plane,        2 }, // YZPlane
    { "G90",   Field::Distance,     0 }, // AbsoluteProgramming
    { "G91",   Field::Distance,     1 }, // IncrementalProgramming
    { "G93",   Field::FeedRateMode, 0 }, // InverseTime
    { "G94",   Field::FeedRateMode, 1 }, // PerMinute
    { "G20",   Field::Units,        0 }, // Inches
    { "G21",   Field::Units,        1 }, // Millimeters
    { "M0",    Field::Program,      1 }, // CompulsoryStop
    { "M1",    Field::Program,      2 }, // OptionalStop
    { "M2",    Field::Program,      3 }, // EndOfProgram
    { "M30",   Field::Program,      4 }, // EndOfProgramWithReturn
    { "M3",    Field::Spindle,      0 }, // SpindleOnCW
    { "M4",    Field::Spindle,      1 }, // SpindleOnCCW
    { "M5",    Field::Spindle,      2 }, // SpindleStop
    { "M7",    Field::Coolant,      0 }, // CoolantMist
    { "M8",    Field::Coolant,      1 }, // CoolantFlood
    { "M9",    Field::Coolant,      2 }, // CoolantOff
};
// clang-format on
constexpr int CoolantMist = 0;
constexpr int CoolantFlood = 1;
constexpr int CoolantOff = 2;
constexpr int CoolantMistAndFlood = 3;

const Word *findWord(QByteArrayView code)
{
    for (const auto &word : Words) {
        if (code == QByteArrayView(word.code))
            return &word;
    }
    return nullptr;
}

// A value word (S, F, T); false for any other word. A bad number is skipped with a warning
// and leaves its field at the default.
bool parseValueWord(QByteArrayView word, ModalState &state)
{
    const char letter = word.front();
    if (letter != 'S' && letter != 'F' && letter != 'T')
        return false;
    const auto digits = word.sliced(1);
    if (letter == 'T') {
        if (const auto tool = integer(digits))
            state.toolNumber = *tool;
        else
            qWarning() << "Invalid tool number received from machine: " << word;
        return true;
    }
    const auto number = finiteNumber(digits);
    if (!number) {
        qWarning() << (letter == 'S' ? "Invalid spindle speed value received from machine: "
                                     : "Invalid feed rate value received from machine: ")
                   << word;
        return true;
    }
    if (letter == 'S')
        state.spindleSpeed = *number;
    else
        state.feedRate = *number;
    return true;
}

QList<QByteArrayView> splitParts(QByteArrayView body)
{
    QList<QByteArrayView> parts;
    qsizetype start = 0;
    for (;;) {
        const auto end = body.indexOf('|', start);
        if (end < 0) {
            parts.append(body.sliced(start));
            return parts;
        }
        parts.append(body.sliced(start, end - start));
        start = end + 1;
    }
}

// Field index of an enumeration line, empty past the last one: trailing fields are optional.
QByteArrayView part(const QList<QByteArrayView> &parts, qsizetype index)
{
    return index < parts.size() ? parts.at(index) : QByteArrayView();
}

QString text(QByteArrayView bytes)
{
    return QString::fromUtf8(bytes);
}

// "x(64)": the longest string a setting holds; 0 when unlimited.
int maximumLength(QByteArrayView format)
{
    if (!format.startsWith("x(") || !format.endsWith(')'))
        return 0;
    const auto length = integer(format.sliced(2, format.size() - 3));
    return length && *length > 0 ? *length : 0;
}

// "#####0.000": the decimals a value shows.
int decimals(QByteArrayView format)
{
    const auto point = format.indexOf('.');
    return point < 0 ? 0 : int(format.size() - point - 1);
}

// GrblJogController's valueToGCode(): " X%1" with three decimals.
QByteArray interactiveWord(char letter, double value)
{
    return QStringLiteral(" %1%2").arg(QLatin1Char(letter)).arg(value, 0, 'f', 3).toLatin1();
}

} // namespace

MachineStatus parseStatus(QByteArrayView line, const GrblDialect &dialect)
{
    MachineStatus status;
    line = line.trimmed();
    if (!line.startsWith('<') || !line.endsWith('>') || line.size() < 3)
        return status;
    const auto data = line.sliced(1, line.size() - 2);
    qCDebug(ParserTrace) << "parseStatus" << data;

    qsizetype end = data.indexOf('|');
    if (end < 0)
        end = data.size();
    const auto stateField = data.first(end);
    const auto colon = stateField.indexOf(':');
    const auto name = colon < 0 ? stateField : stateField.first(colon);
    status.stateName = name.toByteArray();
    if (colon >= 0)
        status.subState = integer(stateField.sliced(colon + 1)).value_or(-1);
    status.state = stateOf(name, dialect);
    // The machine state decides whether the report is usable: none of its fields apply.
    if (status.state == MachineState::Invalid) {
        qWarning() << "Invalid grbl state: " << stateField;
        return status;
    }

    // A malformed optional field is skipped with a warning.
    for (qsizetype start = end + 1; start < data.size(); start = end + 1) {
        end = data.indexOf('|', start);
        if (end < 0)
            end = data.size();
        parseStatusField(data.sliced(start, end - start), dialect, status);
    }
    return status;
}

std::optional<ModalState> parseModalState(QByteArrayView line, const GrblDialect &dialect)
{
    line = line.trimmed();
    if (!line.startsWith(GCodeStatePrefix))
        return std::nullopt;
    // A complete report ends with ']': a line cut short by a noisy link would otherwise lose
    // the last character of its last value.
    if (!line.endsWith(GCodeStatePostfix)) {
        qWarning() << "Incomplete G-code state report" << line;
        return std::nullopt;
    }
    const auto words = line.sliced(GCodeStatePrefix.size(),
                                   line.size() - qsizetype(GCodeStatePrefix.size())
                                           - qsizetype(GCodeStatePostfix.size()));
    if (words.trimmed().isEmpty())
        return std::nullopt;

    ModalState state;
    state.valid = true;
    // Words GRBL leaves out when not in effect: program flow (M0/M1/M2/M30, else running)
    // and the coolant pair (M7 and M8 can both be on; M9 when neither is).
    bool mist = false;
    bool flood = false;
    qsizetype start = 0;
    while (start < words.size()) {
        qsizetype end = words.indexOf(' ', start);
        if (end < 0)
            end = words.size();
        const auto word = words.sliced(start, end - start);
        start = end + 1;
        if (word.isEmpty() || parseValueWord(word, state))
            continue;
        if (word.startsWith('G')) {
            if (const auto system = wcsFromWord(word)) {
                state.coordinateSystem = *system;
                continue;
            }
        }
        // grblHAL's scaling word carries its axes ("G51:XYZ"): the dialect knows the code.
        const auto colon = word.indexOf(':');
        const auto code = colon < 0 ? word : word.first(colon);
        const auto *known = findWord(code);
        if (!known) {
            if (!ignoresModalWord(code, dialect))
                qWarning() << "Unknown token in G-code state report" << word;
            continue;
        }
        switch (known->field) {
        case Field::Motion:
            state.motionMode = known->value;
            break;
        case Field::Plane:
            state.planeSelect = known->value;
            break;
        case Field::Distance:
            state.distanceMode = known->value;
            break;
        case Field::FeedRateMode:
            state.feedRateMode = known->value;
            break;
        case Field::Units:
            state.unitsMode = known->value;
            break;
        case Field::Program:
            state.programMode = known->value;
            break;
        case Field::Spindle:
            state.spindleState = known->value;
            break;
        case Field::Coolant:
            mist = mist || known->value == CoolantMist;
            flood = flood || known->value == CoolantFlood;
            break;
        }
    }
    if (mist && flood)
        state.coolantState = CoolantMistAndFlood;
    else if (mist)
        state.coolantState = CoolantMist;
    else if (flood)
        state.coolantState = CoolantFlood;
    else
        state.coolantState = CoolantOff;
    return state;
}

std::optional<SettingValue> parseSetting(QByteArrayView line)
{
    line = line.trimmed();
    const auto equals = line.indexOf('=');
    if (!line.startsWith('$') || equals < 2)
        return std::nullopt;
    const auto id = line.sliced(1, equals - 1);
    for (const char digit : id) {
        if (digit < '0' || digit > '9')
            return std::nullopt;
    }
    const auto number = integer(id);
    if (!number)
        return std::nullopt;
    return SettingValue{ *number, text(line.sliced(equals + 1)) };
}

BuildInfo parseBuildInfo(const QList<QByteArray> &lines)
{
    BuildInfo info;
    for (const auto &line : lines) {
        if (const auto version = bracketed(line, "[VER:")) {
            // "1.1h.20190825:<info>": the version holds a dot too, so the build follows the
            // last dot before the colon.
            const auto colon = version->indexOf(':');
            const auto numbers = colon < 0 ? *version : version->first(colon);
            const auto dot = numbers.lastIndexOf('.');
            info.version = text(dot < 0 ? numbers : numbers.first(dot));
            info.build = dot < 0 ? QString() : text(numbers.sliced(dot + 1));
            info.info = colon < 0 ? QString() : text(version->sliced(colon + 1));
        } else if (const auto options = bracketed(line, "[OPT:")) {
            // Letters, then the block and buffer sizes (and grblHAL's axes and tools).
            const auto comma = options->indexOf(',');
            for (const char letter : comma < 0 ? *options : options->first(comma))
                info.options.append(QString(QLatin1Char(letter)));
        } else if (const auto extra = bracketed(line, "[NEWOPT:")) {
            for (const auto &token : extra->toByteArray().split(',')) {
                if (!token.isEmpty())
                    info.options.append(text(token));
            }
        } else if (const auto firmware = bracketed(line, "[FIRMWARE:")) {
            info.firmware = text(*firmware);
        } else if (const auto axes = bracketed(line, "[AXS:")) {
            // "<count>:<letters>"
            const auto colon = axes->indexOf(':');
            if (colon >= 0)
                info.axes = text(axes->sliced(colon + 1));
        }
    }
    return info;
}

std::optional<SettingDescriptor> parseSettingDescription(QByteArrayView line)
{
    // <id>|<group>|<name>|<unit>|<type>|<format>|<min>|<max>|<reboot>|<null allowed>; the
    // fields after the type are optional.
    const auto body = bracketed(line, "[SETTING:");
    if (!body)
        return std::nullopt;
    const auto parts = splitParts(*body);
    const auto id = integer(part(parts, 0));
    const auto group = integer(part(parts, 1));
    if (parts.size() < 5 || !id || !group)
        return std::nullopt;

    using Type = SettingDescriptor::Type;
    SettingDescriptor descriptor;
    descriptor.id = *id;
    descriptor.group = *group;
    descriptor.name = text(parts.at(2));
    descriptor.unit = text(parts.at(3));
    // An unknown data type stays a string: it never gets a meaning it does not name.
    const auto type = integer(parts.at(4));
    if (type && *type >= int(Type::Bool) && *type <= int(Type::IPv4))
        descriptor.type = Type(*type);
    const auto format = part(parts, 5);
    switch (descriptor.type) {
    case Type::Bitfield:
    case Type::ExclusiveBitfield:
    case Type::RadioButtons:
        // The format lists the option labels.
        if (!format.isEmpty()) {
            for (const auto &label : format.toByteArray().split(','))
                descriptor.options.append(text(label));
        }
        break;
    case Type::Decimal:
        descriptor.decimals = decimals(format);
        break;
    case Type::String:
    case Type::Password:
    case Type::IPv4:
        descriptor.maximumLength = maximumLength(format);
        break;
    case Type::Bool:
    case Type::AxisMask:
    case Type::Integer:
        break;
    }
    // A bad limit is dropped, not the line.
    descriptor.minimum = finiteNumber(part(parts, 6));
    descriptor.maximum = finiteNumber(part(parts, 7));
    descriptor.rebootRequired = part(parts, 8) == "1";
    return descriptor;
}

std::optional<SettingGroup> parseSettingGroup(QByteArrayView line)
{
    // <id>|<parent>|<name>
    const auto body = bracketed(line, "[SETTINGGROUP:");
    if (!body)
        return std::nullopt;
    const auto parts = splitParts(*body);
    const auto id = integer(part(parts, 0));
    const auto parent = integer(part(parts, 1));
    if (parts.size() < 3 || !id || !parent)
        return std::nullopt;
    return SettingGroup{ *id, *parent, text(parts.at(2)) };
}

std::optional<std::pair<int, CodeText>> parseCodeDescription(QByteArrayView line, char kind)
{
    // <code>|<message>|<description>; the description may be left out.
    if (kind != 'A' && kind != 'E')
        return std::nullopt;
    const auto body = bracketed(line, kind == 'A' ? "[ALARMCODE:" : "[ERRORCODE:");
    if (!body)
        return std::nullopt;
    const auto bar = body->indexOf('|');
    const auto code = integer(bar < 0 ? *body : body->first(bar));
    if (!code)
        return std::nullopt;
    CodeText description;
    if (bar >= 0) {
        // The description is the rest of the line: it may hold a bar of its own.
        const auto rest = body->sliced(bar + 1);
        const auto next = rest.indexOf('|');
        description.message = text(next < 0 ? rest : rest.first(next));
        if (next >= 0)
            description.details = text(rest.sliced(next + 1));
    }
    return std::make_pair(*code, description);
}

QByteArray formatJog(const JogRequest &request)
{
    // GRBL applies the modal units to jog targets; the request is in mm, so the jog selects
    // G21 itself and GRBL restores the modal state afterwards.
    QByteArray line(request.mode == JogRequest::Mode::Incremental ? "$J=G21G91" : "$J=G21G53");
    static constexpr char Letters[] = { 'X', 'Y', 'Z' };
    const bool interactive = request.kind == JogRequest::Kind::Interactive;
    for (size_t i = 0; i < request.axes.size(); ++i) {
        if (!request.axes[i])
            continue;
        if (interactive) {
            line += interactiveWord(Letters[i], *request.axes[i]);
            continue;
        }
        // planPositionTravel(): Numeric::format(), no spaces; a value it cannot format gives
        // no command.
        const auto value = Numeric::format(*request.axes[i]);
        if (value.isEmpty())
            return {};
        line += Letters[i] + value;
    }
    if (interactive)
        return line + interactiveWord('F', request.feed);
    const auto feed = Numeric::format(request.feed);
    if (feed.isEmpty())
        return {};
    return line + 'F' + feed;
}

QByteArray wcsWord(int system)
{
    return Numeric::wcsWord(system);
}

std::optional<int> wcsFromWord(QByteArrayView word)
{
    return Numeric::wcsFromWord(word);
}

bool jobLineRefused(const QByteArray &raw, const QByteArray &cleaned, const JobRules &rules)
{
    return cleaned.size() + 1 > qsizetype(rules.commandLimit)
            || grblEffectiveLength(cleaned) > rules.lineLimit || raw.contains('\0');
}

} // namespace QtGrbl::GrblParsers
