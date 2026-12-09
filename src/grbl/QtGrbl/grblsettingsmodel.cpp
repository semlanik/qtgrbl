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
#include <QStringLiteral>

#include <array>
#include <cmath>

namespace {
// clang-format off: one setting per line, kept as a table.
std::array IntSettings {
    QtGrbl::IntSetting{0, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step pulse time"), 10, QT_TRANSLATE_NOOP("GrblSettingsModel", "µs")},
    QtGrbl::IntSetting{1, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step idle delay"), 255, QT_TRANSLATE_NOOP("GrblSettingsModel", "ms")},
    QtGrbl::IntSetting{26, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing debounce"), 10, QT_TRANSLATE_NOOP("GrblSettingsModel", "ms")},
};

std::array FloatSettings {
    QtGrbl::FloatSetting {11, QT_TRANSLATE_NOOP("GrblSettingsModel", "Junction deviation"), 0.010, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
    QtGrbl::FloatSetting {12, QT_TRANSLATE_NOOP("GrblSettingsModel", "Arc tolerance"), 0.002, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
    QtGrbl::FloatSetting {24, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing feed"), 25.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min")},
    QtGrbl::FloatSetting {25, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing seek"), 500.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min")},
    QtGrbl::FloatSetting {27, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing pulloff"), 1.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
    QtGrbl::FloatSetting {30, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max spindle speed"), 1000.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM")},
    QtGrbl::FloatSetting {31, QT_TRANSLATE_NOOP("GrblSettingsModel", "Min spindle speed"), 0.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "RPM")},
    QtGrbl::FloatSetting {100, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter X"), 250.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm")},
    QtGrbl::FloatSetting {101, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Y"), 250.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm")},
    QtGrbl::FloatSetting {102, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step per millimeter Z"), 250.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "steps/mm")},
    QtGrbl::FloatSetting {110, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate X"), 500.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min")},
    QtGrbl::FloatSetting {111, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Y"), 500.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min")},
    QtGrbl::FloatSetting {112, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max rate Z"), 500.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/min")},
    QtGrbl::FloatSetting {120, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration X"), 10.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²")},
    QtGrbl::FloatSetting {121, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Y"), 10.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²")},
    QtGrbl::FloatSetting {122, QT_TRANSLATE_NOOP("GrblSettingsModel", "Acceleration Z"), 10.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm/s²")},
    QtGrbl::FloatSetting {130, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel X"), 200.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
    QtGrbl::FloatSetting {131, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Y"), 200.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
    QtGrbl::FloatSetting {132, QT_TRANSLATE_NOOP("GrblSettingsModel", "Max travel Z"), 200.0, QT_TRANSLATE_NOOP("GrblSettingsModel", "mm")},
};

std::array BoolSettings {
    QtGrbl::BoolSetting {4, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step enable invert"), false},
    QtGrbl::BoolSetting {5, QT_TRANSLATE_NOOP("GrblSettingsModel", "Limit pins invert"), false},
    QtGrbl::BoolSetting {6, QT_TRANSLATE_NOOP("GrblSettingsModel", "Probe pin invert"), false},
    QtGrbl::BoolSetting {13, QT_TRANSLATE_NOOP("GrblSettingsModel", "Report inches"), false},
    QtGrbl::BoolSetting {20, QT_TRANSLATE_NOOP("GrblSettingsModel", "Soft limits"), false},
    QtGrbl::BoolSetting {21, QT_TRANSLATE_NOOP("GrblSettingsModel", "Hard limits"), true},
    QtGrbl::BoolSetting {22, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing cycle"), true},
    QtGrbl::BoolSetting {32, QT_TRANSLATE_NOOP("GrblSettingsModel", "Laser mode"), false},
};

std::array MaskSettings {
    QtGrbl::MaskSetting {2, QT_TRANSLATE_NOOP("GrblSettingsModel", "Step port invert"), 0},
    QtGrbl::MaskSetting {3, QT_TRANSLATE_NOOP("GrblSettingsModel", "Direction port invert"), 0},
    QtGrbl::MaskSetting {10, QT_TRANSLATE_NOOP("GrblSettingsModel", "Status report"), 0},
    QtGrbl::MaskSetting {23, QT_TRANSLATE_NOOP("GrblSettingsModel", "Homing dir invert"), 0},
};
// clang-format on

constexpr size_t SettingsSize = IntSettings.size() + FloatSettings.size() + BoolSettings.size()
    + MaskSettings.size();
constexpr size_t IntSettintgsStartIndex = 0;
constexpr size_t FloatSettingsStartIndex = IntSettintgsStartIndex + IntSettings.size();
constexpr size_t BoolSettingsStartIndex = FloatSettingsStartIndex + FloatSettings.size();
constexpr size_t MaskSettingsStartIndex = BoolSettingsStartIndex + BoolSettings.size();

enum SettingModelRoles {
    ControlType = Qt::UserRole + 1,
    Data,
    Valid,
    Changed,
    UserValue,
};

std::optional<int> codeByIndex(int row)
{
    std::optional<int> result = std::nullopt;
    if (row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
        result.emplace(IntSettings.at(row - IntSettintgsStartIndex).code());
    } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        result.emplace(FloatSettings.at(row - FloatSettingsStartIndex).code());
    } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        result.emplace(BoolSettings.at(row - BoolSettingsStartIndex).code());
    } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
        result.emplace(MaskSettings.at(row - MaskSettingsStartIndex).code());
    }
    return result;
}

QVariant valueByIndex(int row)
{
    if (row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
        return QVariant::fromValue(IntSettings.at(row - IntSettintgsStartIndex).value);
    } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        return QVariant::fromValue(FloatSettings.at(row - FloatSettingsStartIndex).value);
    } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        return QVariant::fromValue(BoolSettings.at(row - BoolSettingsStartIndex).value);
    } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
        return QVariant::fromValue(MaskSettings.at(row - MaskSettingsStartIndex).value);
    }
    return { };
}

QVariant dataByIndex(int row)
{
    if (row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
        return QVariant::fromValue(IntSettings.at(row - IntSettintgsStartIndex));
    } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        return QVariant::fromValue(FloatSettings.at(row - FloatSettingsStartIndex));
    } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        return QVariant::fromValue(BoolSettings.at(row - BoolSettingsStartIndex));
    } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
        return QVariant::fromValue(MaskSettings.at(row - MaskSettingsStartIndex));
    }
    return { };
}

// The row's setting with an edited value in place of the controller's, so a
// redrawn delegate still has the name and unit.
QVariant dataWithValue(int row, const QVariant &value)
{
    if (row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
        auto setting = IntSettings.at(row - IntSettintgsStartIndex);
        setting.value = value.toInt();
        return QVariant::fromValue(setting);
    } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        auto setting = FloatSettings.at(row - FloatSettingsStartIndex);
        setting.value = value.toDouble();
        return QVariant::fromValue(setting);
    } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        auto setting = BoolSettings.at(row - BoolSettingsStartIndex);
        setting.value = value.toBool();
        return QVariant::fromValue(setting);
    } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
        auto setting = MaskSettings.at(row - MaskSettingsStartIndex);
        setting.value = value.toInt();
        return QVariant::fromValue(setting);
    }
    return { };
}

inline bool isInRange(int row)
{
    return row >= 0 && row < SettingsSize;
}

// The edited text as the setting's type, or a null QVariant when it is not a
// complete, valid value. GRBL rejects negative values (settings.c) and stores
// every non-axis setting through a byte, so $1=256 would become 0; $0 below 3
// is error:6. Empty or half-typed text must never be applied as 0.
// GRBL reports $30/$31 (spindle speeds) without decimals, others with 3
// (report.c); an edit is kept, compared and sent at that precision.
int decimalsByIndex(int row)
{
    const auto code = codeByIndex(row);
    return code && (*code == 30 || *code == 31) ? 0 : 3;
}

double roundToDecimals(double value, int decimals)
{
    return QString::number(value, 'f', decimals).toDouble();
}

// Whether two values of a row are the same setting value, as GRBL reports it.
bool sameValue(int row, const QVariant &a, const QVariant &b)
{
    if (a.isNull() || b.isNull())
        return a.isNull() == b.isNull();
    if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        return QString::number(a.toDouble(), 'f', decimalsByIndex(row))
            == QString::number(b.toDouble(), 'f', decimalsByIndex(row));
    }
    if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex)
        return a.toBool() == b.toBool();
    return a.toInt() == b.toInt();
}

QVariant typedUserValue(int row, const QVariant &value)
{
    if (value.isNull())
        return { };
    if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        if (value.typeId() == QMetaType::Bool)
            return value;
        const auto text = value.toString().trimmed();
        if (text == u"0" || text == u"1")
            return text == u"1";
        return { };
    }
    const auto text = value.toString().trimmed();
    bool ok = false;
    if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        const double number = QLocale::c().toDouble(text, &ok);
        if (ok && std::isfinite(number) && number >= 0)
            return roundToDecimals(number, decimalsByIndex(row));
        return { };
    }
    const int number = QLocale::c().toInt(text, &ok);
    const int minimum = codeByIndex(row) == 0 ? 3 : 0; // $0: step pulse time
    if (ok && number >= minimum && number <= 255)
        return number;
    return { };
}

} // namespace

namespace QtGrbl {

struct SettingsRawData
{
    QByteArray grblValues[SettingsSize];
    QVariant userValues[SettingsSize];

    QByteArray serializeUserValue(int row);
};

QByteArray SettingsRawData::serializeUserValue(int row)
{
    if (!isInRange(row) || userValues[row].isNull())
        return { };

    const auto code = QString::number(*codeByIndex(row));
    const QString baseString("$%1=%2");
    if (row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
        return baseString.arg(code, QString::number(userValues[row].toInt())).toLatin1();
    } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
        return baseString.arg(code, QString::number(userValues[row].toDouble(), 'f', 3)).toLatin1();
    } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
        return baseString.arg(code, QString::number(userValues[row].toInt())).toLatin1();
    } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
        return baseString.arg(code, QString::number(userValues[row].toInt())).toLatin1();
    }
    return { };
}

GrblSettingsModel::GrblSettingsModel()
{
    m_data = new SettingsRawData;
}

GrblSettingsModel::~GrblSettingsModel()
{
    delete m_data;
}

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
    return SettingsSize;
}

QVariant GrblSettingsModel::data(const QModelIndex &index, int role) const
{
    if (const auto row = index.row(); isInRange(row)) {
        switch (role) {
        case SettingModelRoles::Data:
            if (!m_data->userValues[row].isNull())
                return dataWithValue(row, m_data->userValues[row]);
            else
                return dataByIndex(row);
            break;
        case SettingModelRoles::ControlType:
            if (const auto row = index.row();
                row >= IntSettintgsStartIndex && row < FloatSettingsStartIndex) {
                return QVariant::fromValue(GrblSettingsModel::SettingType::Int);
            } else if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
                return QVariant::fromValue(GrblSettingsModel::SettingType::Float);
            } else if (row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex) {
                return QVariant::fromValue(GrblSettingsModel::SettingType::Bool);
            } else if (row >= MaskSettingsStartIndex && row < SettingsSize) {
                return QVariant::fromValue(GrblSettingsModel::SettingType::Mask);
            }
            break;
        case SettingModelRoles::Valid:
            return QVariant::fromValue(!m_data->grblValues[row].isEmpty());
        case SettingModelRoles::UserValue:
            Q_ASSERT_X(false, "GrblSettingsModel::data",
                       "Write only role userValue is attempted to read");
            return { };
        case SettingModelRoles::Changed:
            return QVariant::fromValue(!m_data->userValues[row].isNull()
                                       && !sameValue(row, m_data->userValues[row],
                                                     valueByIndex(row)));
        }
    }
    return { };
}

const SettingBase *GrblSettingsModel::setting(int code) const
{
    SettingBase *result = nullptr;
    int row = -1;
    const auto compare = [code](const QtGrbl::SettingBase &v) -> bool { return v.code() == code; };
    if (auto it = std::find_if(IntSettings.begin(), IntSettings.end(), compare);
        it != IntSettings.end()) {
        row = IntSettintgsStartIndex + std::distance(IntSettings.begin(), it);
        if (!m_data->grblValues[row].isEmpty())
            result = it;
    } else if (auto it = std::find_if(FloatSettings.begin(), FloatSettings.end(), compare);
               it != FloatSettings.end()) {
        row = FloatSettingsStartIndex + std::distance(FloatSettings.begin(), it);
        if (!m_data->grblValues[row].isEmpty())
            result = it;
    } else if (auto it = std::find_if(BoolSettings.begin(), BoolSettings.end(), compare);
               it != BoolSettings.cend()) {
        row = BoolSettingsStartIndex + std::distance(BoolSettings.begin(), it);
        if (!m_data->grblValues[row].isEmpty())
            result = it;
    } else if (auto it = std::find_if(MaskSettings.begin(), MaskSettings.end(), compare);
               it != MaskSettings.end()) {
        row = MaskSettingsStartIndex + std::distance(MaskSettings.begin(), it);
        if (!m_data->grblValues[row].isEmpty())
            result = it;
    }

    return result;
}

QList<QByteArray> GrblSettingsModel::serialize(SerializeMode mode) const
{
    QList<QByteArray> result;
    result.reserve(SettingsSize);
    for (int i = 0; i < SettingsSize; ++i) {
        switch (mode) {
        case SerializeMode::All:
            if (!m_data->userValues[i].isNull())
                result.append(m_data->serializeUserValue(i));
            else if (!m_data->grblValues[i].isEmpty())
                result.append(m_data->grblValues[i]);
            break;
        case SerializeMode::Saved:
            if (!m_data->grblValues[i].isEmpty())
                result.append(m_data->grblValues[i]);
            break;
        case SerializeMode::Changed:
            if (!m_data->userValues[i].isNull())
                result.append(m_data->serializeUserValue(i));
            break;
        }
    }
    return result;
}

bool GrblSettingsModel::parseItemData(const QByteArray &data)
{
    qDebug() << "parseItemData" << data;
    // The whole line: "$100=80.000", nothing before or after.
    static const QRegularExpression settingRegex("^\\$(\\d{1,3})=(\\S+)\\s*$");
    bool result = false;
    int row = -1;
    int code = 0;
    bool clearUserValue = false;
    if (const auto match = settingRegex.match(QString::fromUtf8(data)); match.hasMatch()) {
        qDebug() << "Has match";
        code = match.captured(1).toInt(&result);
        if (!result)
            return result;

        const auto compare = [code](const QtGrbl::SettingBase &v) -> bool {
            return v.code() == code;
        };
        // Find the row first, then convert into a local: a malformed value
        // changes nothing.
        if (auto it = std::find_if(IntSettings.begin(), IntSettings.end(), compare);
            it != IntSettings.end())
            row = IntSettintgsStartIndex + std::distance(IntSettings.begin(), it);
        else if (auto it = std::find_if(FloatSettings.begin(), FloatSettings.end(), compare);
                 it != FloatSettings.end())
            row = FloatSettingsStartIndex + std::distance(FloatSettings.begin(), it);
        else if (auto it = std::find_if(BoolSettings.begin(), BoolSettings.end(), compare);
                 it != BoolSettings.end())
            row = BoolSettingsStartIndex + std::distance(BoolSettings.begin(), it);
        else if (auto it = std::find_if(MaskSettings.begin(), MaskSettings.end(), compare);
                 it != MaskSettings.end())
            row = MaskSettingsStartIndex + std::distance(MaskSettings.begin(), it);
        if (!isInRange(row))
            return false; // Not a GRBL 1.1 setting: the caller reports it.
        const auto text = match.captured(2);
        QVariant value;
        if (row >= FloatSettingsStartIndex && row < BoolSettingsStartIndex) {
            const double number = QLocale::c().toDouble(text, &result);
            result = result && std::isfinite(number) && number >= 0;
            value = number;
        } else {
            const int number = QLocale::c().toInt(text, &result);
            const bool isBool = row >= BoolSettingsStartIndex && row < MaskSettingsStartIndex;
            result = result && number >= 0 && number <= (isBool ? 1 : 255);
            value = number;
        }
        if (!result) {
            qWarning() << "Ignoring malformed setting" << data;
            return false;
        }
        if (row < FloatSettingsStartIndex)
            IntSettings[row - IntSettintgsStartIndex].value = value.toInt();
        else if (row < BoolSettingsStartIndex)
            FloatSettings[row - FloatSettingsStartIndex].value = value.toDouble();
        else if (row < MaskSettingsStartIndex)
            BoolSettings[row - BoolSettingsStartIndex].value = value.toInt() != 0;
        else
            MaskSettings[row - MaskSettingsStartIndex].value = value.toInt();
        // The readback confirms an edit (at GRBL's reported precision).
        clearUserValue = !m_data->userValues[row].isNull()
            && sameValue(row, m_data->userValues[row], valueByIndex(row));

        qDebug() << "Row: " << row;
    }
    if (isInRange(row)) {
        // Without the line ending, so serialized lines join cleanly.
        m_data->grblValues[row] = data.trimmed();
        // Clear a confirmed edit first: views and listeners refreshing on
        // these signals must already see GRBL's value, not the edit.
        if (clearUserValue)
            m_data->userValues[row].clear();
        emit dataChanged(index(row), index(row),
                         { SettingModelRoles::Data, SettingModelRoles::Valid,
                           SettingModelRoles::Changed });
        emit settingUpdated(code);
        if (clearUserValue)
            emit hasChangesChanged();
    }

    return result;
}

void GrblSettingsModel::clear()
{
    // A new connection may be another machine: forget its values and any
    // edits staged for this one, and tell listeners (jog limits, feed) the
    // values are unknown again.
    const bool hadChanges = hasChanges();
    for (auto &setting : m_data->grblValues)
        setting.clear();
    for (auto &value : m_data->userValues)
        value.clear();
    emit dataChanged(index(0), index(SettingsSize - 1),
                     { SettingModelRoles::Data, SettingModelRoles::Valid,
                       SettingModelRoles::Changed });
    if (hadChanges)
        emit hasChangesChanged();
    for (int row = 0; row < SettingsSize; ++row)
        if (const auto code = codeByIndex(row))
            emit settingUpdated(*code);
}

bool GrblSettingsModel::setData(const QModelIndex &index, const QVariant &value, int role)
{
    if (role != SettingModelRoles::UserValue)
        return false;

    if (const auto row = index.row(); isInRange(row)) {
        qDebug() << "set value" << row << value;
        // Invalid text counts as no edit: Apply leaves that setting alone.
        auto typed = typedUserValue(row, value);
        if (!value.isNull() && typed.isNull())
            qDebug() << "Ignoring incomplete or invalid value" << value;
        // The controller's own value is no edit (once it is known).
        if (!typed.isNull() && !m_data->grblValues[row].isEmpty()
            && sameValue(row, typed, valueByIndex(row)))
            typed = QVariant();
        if (m_data->userValues[row] != typed) {
            m_data->userValues[row] = typed;
            auto roles = QList<int>{ SettingModelRoles::Changed };
            // A reset shows the controller's value again. Invalid text does
            // not: refreshing the field would overwrite what is being typed.
            if (value.isNull())
                roles << SettingModelRoles::Data;

            emit dataChanged(index, index, roles);
            emit hasChangesChanged();
            return true;
        } else if (typed.isNull()) {

            emit dataChanged(index, index, { SettingModelRoles::Changed });
            emit hasChangesChanged();
            return true;
        }
    }
    return false;
}

void GrblSettingsModel::resetChanges()
{
    for (auto &setting : m_data->userValues)
        setting.clear();
    emit dataChanged(index(0), index(SettingsSize - 1),
                     { SettingModelRoles::Data, SettingModelRoles::Changed });
    emit hasChangesChanged();
}

GrblSettingsSortingModel::GrblSettingsSortingModel(QObject *parent) : QSortFilterProxyModel(parent)
{
}

bool GrblSettingsSortingModel::lessThan(const QModelIndex &sourceLeft,
                                        const QModelIndex &sourceRight) const
{
    const auto codeLeft = codeByIndex(sourceLeft.row());
    const auto codeRight = codeByIndex(sourceRight.row());
    return *codeLeft < *codeRight;
}

bool GrblSettingsModel::hasChanges() const
{
    for (const auto &userValue : m_data->userValues) {
        if (!userValue.isNull())
            return true;
    }

    return false;
}

} // namespace QtGrbl
