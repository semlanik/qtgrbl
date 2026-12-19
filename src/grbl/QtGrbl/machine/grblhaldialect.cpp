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

#include "grbldialects.h"

#include "grblbuiltinsettings.h"
#include "grblcodetexts.h"
#include "grbljobrules.h"
#include "grblparsers.h"

#include "../JogControl/grblmachinereference.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace QtGrbl {
namespace {

// [FIRMWARE:] value and the identity's firmware name.
constexpr QLatin1StringView GrblHalFirmware("grblHAL");

// grblHAL speaks GRBL 1.1 with additions (research.md "grblHAL"): what it shares with GRBL
// the GRBL 1.1 dialect answers, only the differences live here.
const GrblDialect &grbl()
{
    return grbl11Dialect();
}

// A manual tool change is pending (gc_state.flags.tool_change).
bool isTool(QByteArrayView name)
{
    return name == "Tool";
}

// "SP<n>": one key per extra spindle, n >= 1 (report.c report_realtime_status()).
bool isExtraSpindleKey(QByteArrayView key)
{
    if (key.size() < 3 || !key.startsWith("SP") || key.at(2) == '0')
        return false;
    const auto number = key.sliced(2);
    return std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; });
}

template <std::size_t N>
bool listed(const char *const (&list)[N], QByteArrayView value)
{
    return std::any_of(std::begin(list), std::end(list),
                       [value](const char *entry) { return value == QByteArrayView(entry); });
}

class GrblHalDialect final : public GrblDialect
{
public:
    QString id() const override { return QStringLiteral("grblhal"); }
    QString displayName() const override { return QStringLiteral("grblHAL"); }

    // Compatibility level 0 (the default) says "GrblHAL"; at level >= 1 the banner is
    // GRBL's own "Grbl 1.1f", which alone does not tell grblHAL apart (design §8).
    bool ownsBanner(QByteArrayView line) const override
    {
        return line.trimmed().startsWith("GrblHAL ");
    }

    bool ownsBuildInfo(const QList<QByteArray> &lines) const override
    {
        return GrblParsers::parseBuildInfo(lines).firmware == GrblHalFirmware;
    }

    MachineIdentity identity(const QList<QByteArray> &buildInfo) const override
    {
        const auto info = GrblParsers::parseBuildInfo(buildInfo);
        MachineIdentity identity;
        identity.dialectId = id();
        // Only grblHAL's own [FIRMWARE:] is a detection; whose a compatibility-level reply
        // is, the backend decides across the dialects (design §6).
        if (info.firmware == GrblHalFirmware)
            identity.detectedDialectId = id();
        identity.firmware = info.firmware;
        identity.version = info.version;
        identity.build = info.build;
        identity.options = info.options;
        if (!info.axes.isEmpty())
            identity.axes = info.axes;
        return identity;
    }

    MachineCapabilities capabilities(const MachineIdentity &identity) const override
    {
        MachineCapabilities capabilities;
        capabilities.coordinateSystems = 9; // G54-G59, G59.1-G59.3
        capabilities.jogCancel = true;
        // $ES/$EG and $EA/$EE come with the ENUMS build option ([NEWOPT:]).
        const bool enumerations = identity.options.contains(QStringLiteral("ENUMS"));
        capabilities.settingDescriptions = enumerations;
        capabilities.codeDescriptions = enumerations;
        capabilities.job = grblHalJobRules(identity);
        return capabilities;
    }

    // Tool holds the machine like a feed hold (D9).
    MachineState state(QByteArrayView name) const override
    {
        return isTool(name) ? MachineState::Hold : grbl().state(name);
    }

    bool holdsMotion(QByteArrayView name, int subState) const override
    {
        return isTool(name) || grbl().holdsMotion(name, subState);
    }

    // Nothing moves while a tool change is pending, so a reset keeps the position.
    bool stoppedForReset(QByteArrayView name, int subState) const override
    {
        return isTool(name) || grbl().stoppedForReset(name, subState);
    }

    // Every key report_realtime_status() (core report.c) can send that the app does not use;
    // research.md "grblHAL status fields (verified)".
    bool ignoresStatusField(QByteArrayView key) const override
    {
        static constexpr const char *Fields[] = { "Bf",  "Ln", "DTG", "S",   "Pn", "Ov",
                                                  "WCS", "Sc", "AR",  "MPG", "H",  "D",
                                                  "T",   "P",  "TLR", "In",  "FW", "$C" };
        return listed(Fields, key) || isExtraSpindleKey(key);
    }

    // Every word report_gcode_modes() (core report.c) can send beyond what GrblGCodeState
    // shows; research.md "grblHAL [GC:] words (verified)". The parser passes "G51:<axes>"
    // without its axes.
    bool ignoresModalWord(QByteArrayView word) const override
    {
        static constexpr const char *Words[] = { "G92", "G7",    "G8",    "G66", "G95",   "G96",
                                                 "G97", "G40",   "G41",   "G42", "G41.1", "G42.1",
                                                 "G43", "G43.1", "G43.2", "G49", "G98",   "G99",
                                                 "G50", "G51",   "M60",   "M6",  "M50",   "M51",
                                                 "M53", "M56" };
        return listed(Words, word);
    }

    // GRBL's table; with ENUMS the settings model overlays the $ES descriptors (design §6).
    QList<SettingDescriptor> builtInSettings() const override { return grblBuiltInSettings(); }

    // $22 before $20: soft limits are refused while homing is off, as on GRBL.
    QList<SettingValue> writeOrder(QList<SettingValue> changes) const override
    {
        return grbl().writeOrder(std::move(changes));
    }

    // GRBL's meaning except $22, a bitfield on grblHAL: bit 0 enables homing, the other bits
    // are homing options (single-axis commands, homing on startup, ...).
    MachineParameters parameters(const QHash<int, QString> &settings) const override
    {
        auto parameters = grbl().parameters(settings);
        bool ok = false;
        const int homing = settings.value(22).toInt(&ok);
        parameters.homingEnabled = ok && (homing & 1) != 0;
        return parameters;
    }

    // Errors 1-38 except 18-19 and alarms 1-9 mean what they mean on GRBL (research.md);
    // the others differ (alarm 10 is E-stop) or are grblHAL's own, so the connection's
    // enumerated text ($EE/$EA) applies.
    std::optional<CodeText> errorText(int code) const override
    {
        if (code < 1 || code > 38 || code == 18 || code == 19)
            return std::nullopt;
        return grblErrorText(code);
    }

    std::optional<CodeText> alarmText(int code) const override
    {
        if (code < 1 || code > 9)
            return std::nullopt;
        return grblAlarmText(code);
    }

    // Design §5.3: as GRBL for 1-9; kept 12 (limits engaged), 13 (probe protect),
    // 14 (spindle); lost 10 (E-stop), 11, 15-18 and unknown codes.
    AlarmEffect alarmEffect(int code) const override
    {
        const bool kept = code >= 1 && code <= 9 ? alarmKeepsPosition(code)
                                                 : code >= 12 && code <= 14;
        return kept ? AlarmEffect::PositionKept : AlarmEffect::PositionLost;
    }

    // GRBL's 3 and 6-9; grblHAL's 10 is E-stop, not GRBL's dual-axis homing fail (design
    // §5.3; unverified on hardware, and an unexpected banner is handled as a reboot).
    bool alarmResetsController(int code) const override
    {
        return code == 3 || (code >= 6 && code <= 9);
    }
};

} // namespace

const GrblDialect &grblHalDialect()
{
    static const GrblHalDialect dialect;
    return dialect;
}

} // namespace QtGrbl
