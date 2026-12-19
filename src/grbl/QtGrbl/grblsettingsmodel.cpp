/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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
#include "grblsettingsmodel.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace {
using Type = QtGrbl::GrblSettingsModel::SettingType;

// A GRBL 1.1 setting as the model shows it. Names and units are translated
// when read (context "GrblSettingsModel").
struct Descriptor
{
    int code;
    Type type;
    const char *name;
    const char *unit;
    double defaultValue;
};

// clang-format off: one setting per line, kept as a table.
// Sorted by $ code: the rows of the model, in the order GRBL lists them.
constexpr Descriptor Descriptors[] = {
    { 0, Type::Int, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step pulse time"), QT_TRANSLATE_NOOP("GrblSettingsModel", "µs"), 10 },
    { 1, Type::Int, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step idle delay"), QT_TRANSLATE_NOOP("GrblSettingsModel", "ms"), 255 },
    { 2, Type::Mask, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step port invert"), nullptr, 0 },
    { 3, Type::Mask, QT_TRANSLATE_NOOP("GrblSettingsModel", "Direction port invert"), nullptr, 0 },
    { 4, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step enable invert"), nullptr, 0 },
    { 5, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Limit pins invert"), nullptr, 0 },
    { 6, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Probe pin invert"), nullptr, 0 },
    { 10, Type::Mask, QT_TRANSLATE_NOOP("GrblSettingsModel", "Status report"), nullptr, 0 },
    { 11, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Junction deviation"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 0.010 },
    { 12, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Arc tolerance"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 0.002 },
    { 13, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Report inches"), nullptr, 0 },
    { 20, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Soft limits"), nullptr, 0 },
    { 21, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Hard limits"), nullptr, 1 },
    { 22, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing cycle"), nullptr, 1 },
    { 23, Type::Mask, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing dir invert"), nullptr, 0 },
    { 24, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing feed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min"), 25.0 },
    { 25, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing seek"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min"), 500.0 },
    { 26, Type::Int, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing debounce"), QT_TRANSLATE_NOOP("GrblSettingsModel", "ms"), 10 },
    { 27, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing pulloff"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 1.0 },
    { 30, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max spindle speed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM"), 1000.0 },
    { 31, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Min spindle speed"), QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM"), 0.0 },
    { 32, Type::Bool, QT_TRANSLATE_NOOP("GrblSettingsModel", "Laser mode"), nullptr, 0 },
    { 100, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm"), 250.0 },
    { 101, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm"), 250.0 },
    { 102, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm"), 250.0 },
    { 110, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min"), 500.0 },
    { 111, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min"), 500.0 },
    { 112, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min"), 500.0 },
    { 120, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²"), 10.0 },
    { 121, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²"), 10.0 },
    { 122, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²"), 10.0 },
    { 130, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel X"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 200.0 },
    { 131, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Y"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 200.0 },
    { 132, Type::Float, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Z"), QT_TRANSLATE_NOOP("GrblSettingsModel", "mm"), 200.0 },
};
// clang-format on
constexpr int SettingsSize = int(std::size(Descriptors));

constexpr bool sortedByCode()
{
    for (int i = 1; i < SettingsSize; ++i) {
        if (Descriptors[i - 1].code >= Descriptors[i].code)
            return false;
    }
    return true;
}
static_assert(sortedByCode(), "rows are listed in $ code order");

// SettingBase keeps the code in a byte and the name and unit as string views
// (null is undefined behaviour for those).
constexpr bool wellFormed()
{
    for (const auto &d : Descriptors) {
        if (d.code < 0 || d.code > 255 || !d.name)
            return false;
        if ((d.type == Type::Int || d.type == Type::Float) && !d.unit)
            return false;
    }
    return true;
}
static_assert(wellFormed(), "codes fit a byte; every row has a name, numeric rows a unit");

// The rows in the order they are written to GRBL: by code, except $22
// (homing) before $20 (soft limits). GRBL refuses $20=1 while homing is off
// (error:10, settings.c), and that error drops the rest of the batch, so
// enabling both in one Apply needs homing first. $22=0 also turns soft limits
// off there, so homing first is right either way.
constexpr std::array<int, SettingsSize> writeOrder()
{
    std::array<int, SettingsSize> order {};
    int softLimits = -1;
    int homing = -1;
    for (int row = 0; row < SettingsSize; ++row) {
        order[row] = row;
        if (Descriptors[row].code == 20)
            softLimits = row;
        else if (Descriptors[row].code == 22)
            homing = row;
    }
    // Rotate $22 into $20's place; $21 follows $20.
    for (int row = homing; row > softLimits; --row)
        order[row] = order[row - 1];
    order[softLimits] = homing;
    return order;
}
constexpr auto WriteOrder = writeOrder();

enum SettingModelRoles {
    ControlType = Qt::UserRole + 1,
    Data,
    Valid,
    Changed,
    UserValue,
};

// GRBL's numbers: '.' for the decimal point and no grouping. The C locale
// alone reads "1,500" as 1500, so a decimal comma would write 1000x the value.
QLocale numberLocale()
{
    QLocale locale = QLocale::c();
    locale.setNumberOptions(QLocale::RejectGroupSeparator);
    return locale;
}

bool isInRange(int row)
{
    return row >= 0 && row < SettingsSize;
}

int rowOf(int code)
{
    const auto *end = std::end(Descriptors);
    const auto *it = std::find_if(std::begin(Descriptors), end,
                                  [code](const Descriptor &d) { return d.code == code; });
    return it == end ? -1 : int(it - std::begin(Descriptors));
}

// The row's setting as the QML delegates read it, with the given value.
QVariant settingData(int row, double value)
{
    const auto &d = Descriptors[row];
    switch (d.type) {
    case Type::Bool:
        return QVariant::fromValue(QtGrbl::BoolSetting(d.code, d.name, value != 0));
    case Type::Int:
        return QVariant::fromValue(QtGrbl::IntSetting(d.code, d.name, int(value), d.unit));
    case Type::Float:
        return QVariant::fromValue(QtGrbl::FloatSetting(d.code, d.name, value, d.unit));
    case Type::Mask:
        return QVariant::fromValue(QtGrbl::MaskSetting(d.code, d.name, int(value)));
    }
    return { };
}

// GRBL reports $30/$31 (spindle speeds) without decimals, others with 3
// (report.c); an edit is kept, compared and sent at that precision.
int decimals(int row)
{
    const auto code = Descriptors[row].code;
    return code == 30 || code == 31 ? 0 : 3;
}

double roundToDecimals(double value, int decimals)
{
    return QString::number(value, 'f', decimals).toDouble();
}

// Whether two values of a row are the same setting value, as GRBL reports it.
bool sameValue(int row, double a, double b)
{
    if (Descriptors[row].type == Type::Float)
        return QString::number(a, 'f', decimals(row)) == QString::number(b, 'f', decimals(row));
    return a == b;
}

// The edited text as the setting's value, or nothing when it is not a
// complete, valid value. GRBL rejects negative values (settings.c) and stores
// every non-axis setting through a byte, so $1=256 would become 0; $0 below 3
// is error:6. Empty or half-typed text must never be applied as 0.
std::optional<double> typedUserValue(int row, const QVariant &value)
{
    if (value.isNull())
        return std::nullopt;
    const auto &d = Descriptors[row];
    if (d.type == Type::Bool) {
        if (value.typeId() == QMetaType::Bool)
            return value.toBool() ? 1 : 0;
        const auto text = value.toString().trimmed();
        if (text == u"0" || text == u"1")
            return text == u"1" ? 1 : 0;
        return std::nullopt;
    }
    const auto text = value.toString().trimmed();
    bool ok = false;
    if (d.type == Type::Float) {
        const double number = numberLocale().toDouble(text, &ok);
        if (ok && std::isfinite(number) && number >= 0)
            return roundToDecimals(number, decimals(row));
        return std::nullopt;
    }
    const int number = numberLocale().toInt(text, &ok);
    const int minimum = d.code == 0 ? 3 : 0; // $0: step pulse time
    if (ok && number >= minimum && number <= 255)
        return number;
    return std::nullopt;
}

} // namespace

namespace QtGrbl {

struct SettingsRawData
{
    SettingsRawData()
    {
        for (int row = 0; row < SettingsSize; ++row)
            values[row] = Descriptors[row].defaultValue;
    }

    // GRBL's value of each row, the default until reported.
    std::array<double, SettingsSize> values;
    // The line GRBL reported, empty while unknown.
    std::array<QByteArray, SettingsSize> grblValues;
    // The user's edit, if any.
    std::array<std::optional<double>, SettingsSize> userValues;

    QByteArray serializeUserValue(int row) const;
};

QByteArray SettingsRawData::serializeUserValue(int row) const
{
    if (!isInRange(row) || !userValues[row])
        return { };
    const auto value = *userValues[row];
    // At GRBL's reported precision: $30=1000, $100=80.000.
    const auto text = Descriptors[row].type == Type::Float
            ? QString::number(value, 'f', decimals(row))
            : QString::number(int(value));
    return QStringLiteral("$%1=%2").arg(Descriptors[row].code).arg(text).toLatin1();
}

GrblSettingsModel::GrblSettingsModel() : m_data(std::make_unique<SettingsRawData>()) { }

GrblSettingsModel::~GrblSettingsModel() = default;

QHash<int, QByteArray> GrblSettingsModel::roleNames() const
{
    static const QHash<int, QByteArray> roles = {
        { SettingModelRoles::ControlType, "type"      },
        { SettingModelRoles::Data,        "data"      },
        { SettingModelRoles::Valid,       "isValid"   },
        { SettingModelRoles::Changed,     "isChanged" },
        { SettingModelRoles::UserValue,   "userValue" }
    };
    return roles;
}

void GrblSettingsModel::retranslate()
{
    emit dataChanged(index(0), index(rowCount() - 1), { SettingModelRoles::Data });
}

int GrblSettingsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : SettingsSize;
}

QVariant GrblSettingsModel::data(const QModelIndex &index, int role) const
{
    const auto row = index.row();
    if (!isInRange(row))
        return { };
    switch (role) {
    case SettingModelRoles::Data:
        // An edit shows in place of the controller's value, with the same
        // name and unit.
        return settingData(row, m_data->userValues[row].value_or(m_data->values[row]));
    case SettingModelRoles::ControlType:
        return QVariant::fromValue(Descriptors[row].type);
    case SettingModelRoles::Valid:
        return !m_data->grblValues[row].isEmpty();
    case SettingModelRoles::UserValue:
        Q_ASSERT_X(false, "GrblSettingsModel::data",
                   "Write only role userValue is attempted to read");
        return { };
    case SettingModelRoles::Changed:
        return m_data->userValues[row].has_value()
            && !sameValue(row, *m_data->userValues[row], m_data->values[row]);
    }
    return { };
}

std::optional<double> GrblSettingsModel::value(int code) const
{
    const auto row = rowOf(code);
    if (!isInRange(row) || m_data->grblValues[row].isEmpty())
        return std::nullopt;
    return m_data->values[row];
}

QList<QByteArray> GrblSettingsModel::serialize(SerializeMode mode) const
{
    QList<QByteArray> result;
    result.reserve(SettingsSize);
    for (const int row : WriteOrder) {
        const bool edited = m_data->userValues[row].has_value();
        const bool known = !m_data->grblValues[row].isEmpty();
        switch (mode) {
        case SerializeMode::All:
            if (edited)
                result.append(m_data->serializeUserValue(row));
            else if (known)
                result.append(m_data->grblValues[row]);
            break;
        case SerializeMode::Saved:
            if (known)
                result.append(m_data->grblValues[row]);
            break;
        case SerializeMode::Changed:
            if (edited)
                result.append(m_data->serializeUserValue(row));
            break;
        }
    }
    return result;
}

bool GrblSettingsModel::parseItemData(const QByteArray &data)
{
    // The whole line: "$100=80.000", nothing before or after.
    static const QRegularExpression settingRegex("^\\$(\\d{1,3})=(\\S+)\\s*$");
    const auto match = settingRegex.match(QString::fromUtf8(data));
    if (!match.hasMatch())
        return false;
    const int code = match.captured(1).toInt();
    const int row = rowOf(code);
    if (!isInRange(row))
        return false; // Not a GRBL 1.1 setting: the caller reports it.

    // Convert into a local first: a malformed value changes nothing.
    const auto text = match.captured(2);
    bool ok = false;
    double value = 0;
    if (Descriptors[row].type == Type::Float) {
        value = numberLocale().toDouble(text, &ok);
        ok = ok && std::isfinite(value) && value >= 0;
    } else {
        const int number = numberLocale().toInt(text, &ok);
        ok = ok && number >= 0 && number <= (Descriptors[row].type == Type::Bool ? 1 : 255);
        value = number;
    }
    if (!ok) {
        qWarning() << "Ignoring malformed setting" << data;
        return false;
    }
    m_data->values[row] = value;
    // The readback confirms an edit (at GRBL's reported precision).
    const auto &edit = m_data->userValues[row];
    const bool clearUserValue = edit && sameValue(row, *edit, value);
    // Without the line ending, so serialized lines join cleanly.
    m_data->grblValues[row] = data.trimmed();
    // Clear a confirmed edit first: views and listeners refreshing on these
    // signals must already see GRBL's value, not the edit.
    if (clearUserValue)
        m_data->userValues[row].reset();
    emit dataChanged(index(row), index(row),
                     { SettingModelRoles::Data, SettingModelRoles::Valid,
                       SettingModelRoles::Changed });
    emit settingUpdated(code);
    if (clearUserValue)
        emit hasChangesChanged();
    return true;
}

void GrblSettingsModel::clear()
{
    // A new connection may be another machine: forget its values and any
    // edits staged for this one, and tell listeners (jog limits, feed) the
    // values are unknown again.
    const bool hadChanges = hasChanges();
    m_data->grblValues.fill({ });
    m_data->userValues.fill(std::nullopt);
    emit dataChanged(index(0), index(SettingsSize - 1),
                     { SettingModelRoles::Data, SettingModelRoles::Valid,
                       SettingModelRoles::Changed });
    if (hadChanges)
        emit hasChangesChanged();
    for (const auto &descriptor : Descriptors)
        emit settingUpdated(descriptor.code);
}

bool GrblSettingsModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    const auto row = index.row();
    if (role != SettingModelRoles::UserValue || !isInRange(row))
        return false;

    // Invalid text counts as no edit: Apply leaves that setting alone.
    auto typed = typedUserValue(row, value);
    if (!value.isNull() && !typed)
        qDebug() << "Ignoring incomplete or invalid value" << value;
    // The controller's own value is no edit (once it is known).
    if (typed && !m_data->grblValues[row].isEmpty()
        && sameValue(row, *typed, m_data->values[row])) {
        typed.reset();
    }
    if (m_data->userValues[row] != typed) {
        m_data->userValues[row] = typed;
        auto roles = QList<int>{ SettingModelRoles::Changed };
        // A reset shows the controller's value again. Invalid text does not:
        // refreshing the field would overwrite what is being typed.
        if (value.isNull())
            roles << SettingModelRoles::Data;
        emit dataChanged(index, index, roles);
        emit hasChangesChanged();
        return true;
    }
    if (!typed) {
        emit dataChanged(index, index, { SettingModelRoles::Changed });
        emit hasChangesChanged();
        return true;
    }
    return false;
}

void GrblSettingsModel::resetChanges()
{
    m_data->userValues.fill(std::nullopt);
    emit dataChanged(index(0), index(SettingsSize - 1),
                     { SettingModelRoles::Data, SettingModelRoles::Changed });
    emit hasChangesChanged();
}

bool GrblSettingsModel::hasChanges() const
{
    return std::any_of(m_data->userValues.cbegin(), m_data->userValues.cend(),
                       [](const auto &edit) { return edit.has_value(); });
}

// Wave 0 stubs (contract only).

void GrblSettingsModel::setDescriptors(const QList<SettingDescriptor> &,
                                       const QList<SettingGroup> &)
{
}

void GrblSettingsModel::applySetting(const SettingValue &) { }

QList<SettingValue> GrblSettingsModel::changes() const
{
    return {};
}

} // namespace QtGrbl
