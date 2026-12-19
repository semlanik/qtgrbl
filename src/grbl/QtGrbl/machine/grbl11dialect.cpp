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

#include "../JogControl/grblmachinereference.h"
#include "grblbuiltinsettings.h"
#include "grblcodetexts.h"
#include "grbljobrules.h"
#include "grblparsers.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace QtGrbl {
namespace {

// GRBL 1.1's build info: a [VER:] without grblHAL's [FIRMWARE:] (report.c
// report_build_info()). grblHAL at compatibility level >= 1 sends the same and is treated as
// GRBL (design §8).
bool isGrblBuildInfo(const GrblParsers::BuildInfo &info)
{
    return !info.version.isEmpty() && info.firmware.isEmpty();
}

// A setting's number; nullopt when missing or not a finite number.
std::optional<double> number(const QHash<int, QString> &settings, int id)
{
    bool ok = false;
    const double value = settings.value(id).toDouble(&ok);
    if (!ok || !std::isfinite(value))
        return std::nullopt;
    return value;
}

// GRBL reports its flag settings as 0 or 1 (report.c report_util_uint8_setting()); anything
// else is not GRBL's and reads as off (GrblPositionTracker used to ignore such a value).
bool flag(const QHash<int, QString> &settings, int id)
{
    return number(settings, id) == 1.0;
}

// An axis mask setting ($23): a byte of axis bits (settings.c reads it as uint8_t). A
// value that is no whole number in [0, 255] is not one: 0 (no axis), never a conversion
// of an out-of-range double.
int axisMask(const QHash<int, QString> &settings, int id)
{
    const auto value = number(settings, id);
    if (!value || *value < 0 || *value > 255 || std::trunc(*value) != *value)
        return 0;
    return int(*value);
}

// X, Y and Z of an axis setting group ($100-$102, ...); 0 (unknown) when missing.
std::array<double, 3> axisValues(const QHash<int, QString> &settings, int firstId)
{
    std::array<double, 3> values{};
    for (int axis = 0; axis < 3; ++axis)
        values[axis] = number(settings, firstId + axis).value_or(0);
    return values;
}

class Grbl11Dialect final : public GrblDialect
{
public:
    QString id() const override { return QStringLiteral("grbl"); }
    QString displayName() const override { return QStringLiteral("GRBL 1.1"); }

    // "Grbl 1.1h ['$' for help]" (report.c report_init_message()), the prefix GrblResponse
    // classifies a banner by; grblHAL's own "GrblHAL ..." does not match.
    bool ownsBanner(QByteArrayView line) const override
    {
        return line.trimmed().startsWith("Grbl ");
    }

    bool ownsBuildInfo(const QList<QByteArray> &lines) const override
    {
        return isGrblBuildInfo(GrblParsers::parseBuildInfo(lines));
    }

    // This dialect is in use whatever the build info says (a forced choice may run it on
    // other firmware); the detected id is GRBL's only for GRBL's own build info. Other
    // firmware, or none ($I refused), is the backend's to detect (other dialects, banner).
    MachineIdentity identity(const QList<QByteArray> &buildInfo) const override
    {
        const auto info = GrblParsers::parseBuildInfo(buildInfo);
        MachineIdentity identity;
        identity.dialectId = id();
        if (isGrblBuildInfo(info))
            identity.detectedDialectId = id();
        identity.firmware = info.firmware.isEmpty() ? QStringLiteral("Grbl") : info.firmware;
        identity.version = info.version;
        identity.build = info.build;
        identity.options = info.options;
        if (!info.axes.isEmpty())
            identity.axes = info.axes;
        return identity;
    }

    MachineCapabilities capabilities(const MachineIdentity &) const override
    {
        MachineCapabilities capabilities;
        capabilities.coordinateSystems = 6;
        capabilities.jogCancel = true;
        capabilities.settingDescriptions = false;
        capabilities.codeDescriptions = false;
        capabilities.job = grbl11JobRules();
        return capabilities;
    }

    // report.c report_realtime_status().
    MachineState state(QByteArrayView name) const override
    {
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

    bool holdsMotion(QByteArrayView name, int) const override
    {
        return name == "Hold" || name == "Door";
    }

    // Hold:0 is a completed hold, Door:0/1 a closed door or a finished retract; nothing moves
    // in Check or Sleep (GrblFamilyBackend::receiveStopResponse()).
    bool stoppedForReset(QByteArrayView name, int subState) const override
    {
        if (name == "Hold")
            return subState == 0;
        if (name == "Door")
            return subState == 0 || subState == 1;
        return name == "Check" || name == "Sleep";
    }

    // Buffer, line number, pins and overrides: reported, not used.
    bool ignoresStatusField(QByteArrayView key) const override
    {
        return key == "Bf" || key == "Ln" || key == "Pn" || key == "Ov";
    }

    // The only modes GRBL has in these groups (cutter compensation off, incremental arc
    // centres); GrblGCodeState does not show them.
    bool ignoresModalWord(QByteArrayView word) const override
    {
        return word == "G40" || word == "G91.1";
    }

    // Source texts marked translated: the settings model translates them when shown.
    QList<SettingDescriptor> builtInSettings() const override { return grblBuiltInSettings(); }

    // $22 (homing) right before $20 (soft limits): GRBL refuses $20=1 while homing is off
    // (settings.c, error:10, which drops the rest of the batch), and $22=0 turns soft limits
    // off, so homing first is right either way. Otherwise the order is kept.
    QList<SettingValue> writeOrder(QList<SettingValue> changes) const override
    {
        const auto byId = [](int id) {
            return [id](const SettingValue &setting) { return setting.id == id; };
        };
        const auto softLimits = std::find_if(changes.cbegin(), changes.cend(), byId(20));
        const auto homing = std::find_if(changes.cbegin(), changes.cend(), byId(22));
        if (softLimits != changes.cend() && homing != changes.cend() && homing > softLimits) {
            const auto from = std::distance(changes.cbegin(), homing);
            const auto to = std::distance(changes.cbegin(), softLimits);
            changes.move(from, to);
        }
        return changes;
    }

    MachineParameters parameters(const QHash<int, QString> &settings) const override
    {
        MachineParameters parameters;
        parameters.reportInches = flag(settings, 13);
        parameters.softLimits = flag(settings, 20);
        parameters.homingEnabled = flag(settings, 22);
        parameters.homingDirectionMask = axisMask(settings, 23);
        parameters.homingSeekRate = number(settings, 25).value_or(0);
        parameters.stepsPerMm = axisValues(settings, 100);
        parameters.maxRate = axisValues(settings, 110);
        parameters.maxTravel = axisValues(settings, 130);
        return parameters;
    }

    std::optional<CodeText> errorText(int code) const override { return grblErrorText(code); }
    std::optional<CodeText> alarmText(int code) const override { return grblAlarmText(code); }

    AlarmEffect alarmEffect(int code) const override
    {
        return alarmKeepsPosition(code) ? AlarmEffect::PositionKept : AlarmEffect::PositionLost;
    }

    // Abort in motion (3) and the homing failures (6-10, limits.c) end in mc_reset(): a
    // banner follows.
    bool alarmResetsController(int code) const override
    {
        return code == 3 || (code >= 6 && code <= 10);
    }
};

} // namespace

const GrblDialect &grbl11Dialect()
{
    static const Grbl11Dialect dialect;
    return dialect;
}

const GrblDialect *grblDialect(const QString &id)
{
    if (id == grbl11Dialect().id())
        return &grbl11Dialect();
    if (id == grblHalDialect().id())
        return &grblHalDialect();
    return nullptr;
}

} // namespace QtGrbl
