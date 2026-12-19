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

#include "grblbuiltinsettings.h"

#include <QCoreApplication>

#include <iterator>

namespace {
using Type = QtGrbl::SettingDescriptor::Type;

// A GRBL 1.1 setting. Names and units are source texts, translated when shown (context
// "GrblSettingsModel"), so a language change applies to rows already listed.
struct BuiltIn
{
    int id;
    Type type;
    const char *name;
    const char *unit;
};

// clang-format off: one setting per line, kept as a table.
// Sorted by $ id, the order GRBL lists them in.
constexpr BuiltIn BuiltIns[] = {
    { 0, Type::Integer, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step pulse time"), QT_TRANSLATE_NOOP("GrblSettingsModel", "µs") },
    { 1, Type::Integer, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step idle delay"), QT_TRANSLATE_NOOP("GrblSettingsModel", "ms") },
    { 2, Type::Bitfield, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step port invert"), nullptr },
    { 3, Type::Bitfield, QT_TRANSLATE_NOOP("GrblSettingsModel", "Direction port invert"), nullptr },
    { 4, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step enable invert"), nullptr },
    { 5, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Limit pins invert"), nullptr },
    { 6, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Probe pin invert"), nullptr },
    { 10, Type::Bitfield, QT_TRANSLATE_NOOP("GrblSettingsModel", "Status report"), nullptr },
    { 11, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Junction deviation"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
    { 12, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Arc tolerance"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
    { 13, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Report inches"), nullptr },
    { 20, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Soft limits"), nullptr },
    { 21, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Hard limits"), nullptr },
    { 22, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing cycle"), nullptr },
    { 23, Type::Bitfield, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing dir invert"), nullptr },
    { 24, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing feed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min") },
    { 25, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing seek"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min") },
    { 26, Type::Integer, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing debounce"), QT_TRANSLATE_NOOP("GrblSettingsModel", "ms") },
    { 27, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing pulloff"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
    { 30, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max spindle speed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM") },
    { 31, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Min spindle speed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM") },
    { 32, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Laser mode"), nullptr },
    { 100, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm") },
    { 101, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm") },
    { 102, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm") },
    { 110, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min") },
    { 111, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min") },
    { 112, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min") },
    { 120, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²") },
    { 121, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²") },
    { 122, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²") },
    { 130, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
    { 131, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
    { 132, Type::Decimal, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm") },
};
// clang-format on

constexpr bool sortedById()
{
    for (std::size_t i = 1; i < std::size(BuiltIns); ++i) {
        if (BuiltIns[i - 1].id >= BuiltIns[i].id)
            return false;
    }
    return true;
}
static_assert(sortedById(), "rows are listed in $ id order");

// GRBL's limits (settings.c): no negative values; every non-axis setting is stored in a
// byte, so $1=256 would become 0; $0 below 3 µs is error:6. $30/$31 are reported without
// decimals, other decimals with 3 (report.c).
QtGrbl::SettingDescriptor descriptor(const BuiltIn &builtIn)
{
    QtGrbl::SettingDescriptor result;
    result.id = builtIn.id;
    result.type = builtIn.type;
    result.name = QString::fromUtf8(builtIn.name);
    if (builtIn.unit)
        result.unit = QString::fromUtf8(builtIn.unit);
    result.translated = true;
    switch (builtIn.type) {
    case Type::Integer:
    case Type::Bitfield:
        result.minimum = builtIn.id == 0 ? 3 : 0;
        result.maximum = 255;
        break;
    case Type::Decimal:
        result.minimum = 0;
        result.decimals = builtIn.id == 30 || builtIn.id == 31 ? 0 : 3;
        break;
    default:
        break;
    }
    return result;
}

} // namespace

namespace QtGrbl {

QList<SettingDescriptor> grblBuiltInSettings()
{
    QList<SettingDescriptor> result;
    result.reserve(qsizetype(std::size(BuiltIns)));
    for (const auto &builtIn : BuiltIns)
        result.append(descriptor(builtIn));
    return result;
}

} // namespace QtGrbl
