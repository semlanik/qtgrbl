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

#include "machine/grblparsers.h"

#include "machine/grblbuiltinsettings.h"
#include "machine/grbldialects.h"
#include "qtgrblcommon.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {
using QtGrbl::SettingDescriptor;
using Type = SettingDescriptor::Type;

enum SettingModelRoles {
    ControlType = Qt::UserRole + 1,
    Data,
    Valid,
    Changed,
    UserValue,
    Group,
    GroupName,
    RebootRequired,
    Options,
    Decimals,
    Minimum,
    Maximum,
};

// The controller's numbers: '.' for the decimal point and no grouping. The C locale
// alone reads "1,500" as 1500, so a decimal comma would write 1000x the value.
QLocale numberLocale()
{
    QLocale locale = QLocale::c();
    locale.setNumberOptions(QLocale::RejectGroupSeparator);
    return locale;
}

// GRBL's table by id, for the names and units of described ids.
const QHash<int, SettingDescriptor> &builtInSettings()
{
    static const auto table = [] {
        QHash<int, SettingDescriptor> result;
        for (const auto &setting : QtGrbl::grblBuiltInSettings())
            result.insert(setting.id, setting);
        return result;
    }();
    return table;
}

// A reported id without a descriptor: shown and written back as text.
SettingDescriptor undescribed(int id)
{
    SettingDescriptor result;
    result.id = id;
    result.name = QStringLiteral("$%1").arg(id);
    result.type = Type::String;
    return result;
}

bool isIntegral(Type type)
{
    switch (type) {
    case Type::Bitfield:
    case Type::ExclusiveBitfield:
    case Type::RadioButtons:
    case Type::AxisMask:
    case Type::Integer:
        return true;
    default:
        return false;
    }
}

// The value as the setting's text: "0"/"1" for Bool, decimals at the setting's precision
// (GRBL: $30=1000, $100=80.000), integers without grouping; nothing when it is not a
// complete value of that type. Empty or half-typed text must never be applied as 0.
std::optional<QString> canonical(const SettingDescriptor &setting, const QVariant &value)
{
    if (value.isNull())
        return std::nullopt;
    if (setting.type == Type::Bool) {
        if (value.typeId() == QMetaType::Bool)
            return value.toBool() ? QStringLiteral("1") : QStringLiteral("0");
        const auto text = value.toString().trimmed();
        if (text == u"0" || text == u"1")
            return text;
        return std::nullopt;
    }
    if (setting.type == Type::Decimal) {
        bool ok = false;
        const double number = numberLocale().toDouble(value.toString().trimmed(), &ok);
        if (!ok || !std::isfinite(number))
            return std::nullopt;
        const double rounded = QString::number(number, 'f', setting.decimals).toDouble();
        // No "-0.000".
        return QString::number(rounded == 0 ? 0.0 : rounded, 'f', setting.decimals);
    }
    if (isIntegral(setting.type)) {
        bool ok = false;
        const qlonglong number = numberLocale().toLongLong(value.toString().trimmed(), &ok);
        if (!ok)
            return std::nullopt;
        return QString::number(number);
    }
    return value.toString();
}

// Edited by a choice in the view (a switch, labelled bits or buttons), not typed text.
bool isChoice(const SettingDescriptor &setting)
{
    return setting.type == Type::Bool || !setting.options.isEmpty();
}

bool isIPv4(const QString &text)
{
    static const QRegularExpression address(
            QStringLiteral("^(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})$"));
    const auto match = address.match(text);
    if (!match.hasMatch())
        return false;
    for (int part = 1; part <= 4; ++part) {
        if (match.captured(part).toInt() > 255)
            return false;
    }
    return true;
}

// Text the transport sends as typed: printable ASCII that grblLine() leaves alone. It
// would cut a comment or ';' off and drop realtime characters ('?', '!', '~'), and the
// controller would store another value than the one shown.
bool transmittable(const QString &text)
{
    for (const QChar c : text) {
        if (c.unicode() < 0x20 || c.unicode() >= 0x7f)
            return false;
    }
    const auto bytes = text.toLatin1();
    return QtGrbl::grblLine(bytes) == bytes;
}

// Whether the controller accepts the canonical text: the descriptor's limits (GRBL: $0 at
// least 3, bytes at most 255), a radio button's index, a string's length, an address.
bool acceptable(const SettingDescriptor &setting, const QString &text)
{
    switch (setting.type) {
    case Type::Bool:
        return true;
    case Type::String:
    case Type::Password:
        return transmittable(text)
                && (setting.maximumLength <= 0 || text.size() <= setting.maximumLength);
    case Type::IPv4:
        return transmittable(text) && isIPv4(text);
    default:
        break;
    }
    const double number = numberLocale().toDouble(text);
    if (setting.minimum && number < *setting.minimum)
        return false;
    if (setting.maximum && number > *setting.maximum)
        return false;
    if (setting.type == Type::RadioButtons && !setting.options.isEmpty())
        return number >= 0 && number < setting.options.size();
    return true;
}

} // namespace

namespace QtGrbl {

struct SettingRow
{
    SettingDescriptor descriptor;
    // The controller's text, as reported.
    std::optional<QString> reported;
    // The user's edit, canonical, if any.
    std::optional<QString> edit;

    // Whether the canonical text is the controller's value (at the setting's precision).
    bool isReported(const QString &text) const
    {
        return reported && canonical(descriptor, *reported) == text;
    }
    QVariant shownValue() const
    {
        const auto &text = edit ? edit : reported;
        if (descriptor.type == Type::Bool)
            return text && canonical(descriptor, *text) == u"1";
        return text.value_or(QString());
    }
};

struct SettingsRawData
{
    QList<SettingRow> rows;
    QHash<int, int> rowOf; // id → row
    QHash<int, QString> groupNames;
    // Rows from descriptors come first; the rows after them are reported ids without one.
    int described = 0;
    // The controller's dialect orders the writes. Immutable and shared: read in this thread.
    const GrblDialect *dialect = &grbl11Dialect();

    int append(const SettingDescriptor &descriptor)
    {
        rowOf.insert(descriptor.id, int(rows.size()));
        rows.append({ descriptor, std::nullopt, std::nullopt });
        return int(rows.size()) - 1;
    }
    bool isInRange(int row) const { return row >= 0 && row < rows.size(); }
};

GrblSettingsModel::GrblSettingsModel() : m_data(std::make_unique<SettingsRawData>())
{
    // GRBL 1.1's table until a backend describes its own.
    setDescriptors(grblBuiltInSettings(), { });
}

GrblSettingsModel::~GrblSettingsModel() = default;

QHash<int, QByteArray> GrblSettingsModel::roleNames() const
{
    static const QHash<int, QByteArray> roles = {
        { SettingModelRoles::ControlType,    "type"           },
        { SettingModelRoles::Data,           "data"           },
        { SettingModelRoles::Valid,          "isValid"        },
        { SettingModelRoles::Changed,        "isChanged"      },
        { SettingModelRoles::UserValue,      "userValue"      },
        { SettingModelRoles::Group,          "group"          },
        { SettingModelRoles::GroupName,      "groupName"      },
        { SettingModelRoles::RebootRequired, "rebootRequired" },
        { SettingModelRoles::Options,        "options"        },
        { SettingModelRoles::Decimals,       "decimals"       },
        { SettingModelRoles::Minimum,        "minimum"        },
        { SettingModelRoles::Maximum,        "maximum"        }
    };
    return roles;
}

void GrblSettingsModel::retranslate()
{
    if (rowCount() > 0)
        emit dataChanged(index(0), index(rowCount() - 1), { SettingModelRoles::Data });
}

int GrblSettingsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_data->rows.size());
}

QVariant GrblSettingsModel::data(const QModelIndex &index, int role) const
{
    const auto row = index.row();
    if (!m_data->isInRange(row))
        return { };
    const auto &setting = m_data->rows.at(row);
    const auto &descriptor = setting.descriptor;
    switch (role) {
    case SettingModelRoles::Data:
        // An edit shows in place of the controller's value, with the same name and unit.
        return QVariant::fromValue(SettingData(descriptor, setting.shownValue()));
    case SettingModelRoles::ControlType:
        return QVariant::fromValue(SettingType(descriptor.type));
    case SettingModelRoles::Valid:
        return setting.reported.has_value();
    case SettingModelRoles::UserValue:
        Q_ASSERT_X(false, "GrblSettingsModel::data",
                   "Write only role userValue is attempted to read");
        return { };
    case SettingModelRoles::Changed:
        return setting.edit.has_value() && !setting.isReported(*setting.edit);
    case SettingModelRoles::Group:
        return descriptor.group;
    case SettingModelRoles::GroupName:
        return m_data->groupNames.value(descriptor.group);
    case SettingModelRoles::RebootRequired:
        return descriptor.rebootRequired;
    case SettingModelRoles::Options:
        return descriptor.options;
    case SettingModelRoles::Decimals:
        return descriptor.decimals;
    case SettingModelRoles::Minimum:
        return descriptor.minimum ? QVariant(*descriptor.minimum) : QVariant();
    case SettingModelRoles::Maximum:
        return descriptor.maximum ? QVariant(*descriptor.maximum) : QVariant();
    }
    return { };
}

std::optional<double> GrblSettingsModel::value(int id) const
{
    const int row = m_data->rowOf.value(id, -1);
    if (!m_data->isInRange(row) || !m_data->rows.at(row).reported)
        return std::nullopt;
    bool ok = false;
    const double number = numberLocale().toDouble(*m_data->rows.at(row).reported, &ok);
    if (!ok || !std::isfinite(number))
        return std::nullopt;
    return number;
}

void GrblSettingsModel::setDialect(const GrblDialect *dialect)
{
    m_data->dialect = dialect ? dialect : &grbl11Dialect();
}

QList<QByteArray> GrblSettingsModel::serialize(SerializeMode mode) const
{
    QList<SettingValue> values;
    values.reserve(m_data->rows.size());
    for (const auto &setting : std::as_const(m_data->rows)) {
        std::optional<QString> text;
        switch (mode) {
        case SerializeMode::All:
            text = setting.edit ? setting.edit : setting.reported;
            break;
        case SerializeMode::Saved:
            text = setting.reported;
            break;
        case SerializeMode::Changed:
            text = setting.edit;
            break;
        }
        if (text)
            values.append({ setting.descriptor.id, *text });
    }
    // In the order a write must take, as Apply sends them (GRBL: $22 before $20).
    QList<QByteArray> result;
    result.reserve(values.size());
    for (const auto &value : m_data->dialect->writeOrder(std::move(values)))
        result.append(QStringLiteral("$%1=%2").arg(value.id).arg(value.value).toUtf8());
    return result;
}

bool GrblSettingsModel::parseItemData(const QByteArray &data)
{
    // The whole line: "$100=80.000", nothing before or after.
    const auto setting = GrblParsers::parseSetting(data);
    return setting && store(*setting);
}

void GrblSettingsModel::applySetting(const SettingValue &value)
{
    store(value);
}

bool GrblSettingsModel::store(const SettingValue &value)
{
    if (value.id < 0)
        return false;
    int row = m_data->rowOf.value(value.id, -1);
    if (row < 0) {
        const int last = int(m_data->rows.size());
        beginInsertRows({ }, last, last);
        row = m_data->append(undescribed(value.id));
        endInsertRows();
    }
    auto &setting = m_data->rows[row];
    // A malformed value changes nothing.
    if (!canonical(setting.descriptor, value.value)) {
        qWarning() << "Ignoring malformed setting" << value.id << value.value;
        return false;
    }
    setting.reported = value.value;
    // The readback confirms an edit (at the setting's precision). Clear it first: views
    // and listeners refreshing on these signals must already see the controller's value.
    const bool confirmed = setting.edit && setting.isReported(*setting.edit);
    if (confirmed)
        setting.edit.reset();
    emit dataChanged(index(row), index(row),
                     { SettingModelRoles::Data, SettingModelRoles::Valid,
                       SettingModelRoles::Changed });
    emit settingUpdated(value.id);
    if (confirmed)
        emit hasChangesChanged();
    return true;
}

void GrblSettingsModel::setDescriptors(const QList<SettingDescriptor> &settings,
                                       const QList<SettingGroup> &groups)
{
    const bool hadChanges = hasChanges();
    QList<std::pair<int, QString>> reported;
    for (const auto &setting : std::as_const(m_data->rows)) {
        if (setting.reported)
            reported.append({ setting.descriptor.id, *setting.reported });
    }
    beginResetModel();
    m_data->rows.clear();
    m_data->rowOf.clear();
    m_data->groupNames.clear();
    for (const auto &group : groups)
        m_data->groupNames.insert(group.id, group.name);
    const auto &builtIns = builtInSettings();
    for (auto descriptor : settings) {
        if (descriptor.id < 0 || m_data->rowOf.contains(descriptor.id))
            continue;
        // grblHAL's $ES text is English only: GRBL's ids take the translated table's name
        // and unit; type, options, decimals and limits stay as described.
        const auto builtIn = builtIns.constFind(descriptor.id);
        if (!descriptor.translated && builtIn != builtIns.cend()) {
            descriptor.name = builtIn->name;
            descriptor.unit = builtIn->unit;
            descriptor.translated = true;
        }
        m_data->append(descriptor);
    }
    m_data->described = int(m_data->rows.size());
    for (const auto &[id, text] : std::as_const(reported)) {
        int row = m_data->rowOf.value(id, -1);
        if (row < 0)
            row = m_data->append(undescribed(id));
        m_data->rows[row].reported = text;
    }
    endResetModel();
    if (hadChanges)
        emit hasChangesChanged();
}

QList<SettingValue> GrblSettingsModel::changes() const
{
    QList<SettingValue> result;
    for (const auto &setting : std::as_const(m_data->rows)) {
        if (setting.edit)
            result.append({ setting.descriptor.id, *setting.edit });
    }
    return result;
}

void GrblSettingsModel::clear()
{
    // A new connection may be another machine: forget its values and any edits staged for
    // this one, and tell listeners (jog limits, feed) the values are unknown again.
    const bool hadChanges = hasChanges();
    const int described = m_data->described;
    if (m_data->rows.size() > described) {
        beginRemoveRows({ }, described, int(m_data->rows.size()) - 1);
        for (int row = described; row < m_data->rows.size(); ++row)
            m_data->rowOf.remove(m_data->rows.at(row).descriptor.id);
        m_data->rows.resize(described);
        endRemoveRows();
    }
    for (auto &setting : m_data->rows) {
        setting.reported.reset();
        setting.edit.reset();
    }
    if (rowCount() > 0) {
        emit dataChanged(index(0), index(rowCount() - 1),
                         { SettingModelRoles::Data, SettingModelRoles::Valid,
                           SettingModelRoles::Changed });
    }
    if (hadChanges)
        emit hasChangesChanged();
    for (const auto &setting : std::as_const(m_data->rows))
        emit settingUpdated(setting.descriptor.id);
}

bool GrblSettingsModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    const auto row = index.row();
    if (role != SettingModelRoles::UserValue || !m_data->isInRange(row))
        return false;

    auto &setting = m_data->rows[row];
    // Invalid text counts as no edit: Apply leaves that setting alone.
    auto typed = canonical(setting.descriptor, value);
    if (typed && !acceptable(setting.descriptor, *typed))
        typed.reset();
    if (!value.isNull() && !typed)
        qDebug() << "Ignoring incomplete or invalid value" << value;
    // The controller's own value is no edit (once it is known).
    if (typed && setting.isReported(*typed))
        typed.reset();
    if (setting.edit != typed) {
        setting.edit = typed;
        auto roles = QList<int>{ SettingModelRoles::Changed };
        // A reset shows the controller's value again, a choice (switch, labelled bits) the
        // edit. Typed text does not: refreshing the field would overwrite what is being
        // typed.
        if (value.isNull() || isChoice(setting.descriptor))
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
    for (auto &setting : m_data->rows)
        setting.edit.reset();
    if (rowCount() > 0) {
        emit dataChanged(index(0), index(rowCount() - 1),
                         { SettingModelRoles::Data, SettingModelRoles::Changed });
    }
    emit hasChangesChanged();
}

bool GrblSettingsModel::hasChanges() const
{
    return std::any_of(m_data->rows.cbegin(), m_data->rows.cend(),
                       [](const auto &setting) { return setting.edit.has_value(); });
}

} // namespace QtGrbl
