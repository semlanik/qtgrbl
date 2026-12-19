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

#pragma once

#include "machine/machinetypes.h"

#include <QAbstractListModel>
#include <QCoreApplication>
#include <QMetaObject>
#include <QString>
#include <QtQmlIntegration>
#include <QtTypes>

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace QtGrbl {

struct SettingBase
{
    Q_GADGET
    Q_PROPERTY(int code MEMBER m_code CONSTANT FINAL)
    Q_PROPERTY(QString name READ name CONSTANT FINAL)
public:
    SettingBase(int code, std::string_view name) : m_code(code), m_name(name) { }
    // Names and units are marked for lupdate in grblsettingsmodel.cpp.
    QString name() const { return QCoreApplication::translate("GrblSettingsModel", m_name.data()); }
    int code() const { return m_code; }

private:
    int m_code; // $<id>; grblHAL ids exceed 255.
    std::string_view m_name;
};

template <typename T>
struct Setting : public SettingBase
{
    Setting(int code_, std::string_view name_, T default_)
        : SettingBase(code_, name_), value(default_)
    {
    }

    T value;
};

template <typename T>
struct UnitSetting : public Setting<T>
{
    UnitSetting(int code_, std::string_view name_, T default_, std::string_view unit_)
        : Setting<T>(code_, name_, default_), m_unit(unit_)
    {
    }
    std::string_view m_unit;
};

struct BoolSetting : public Setting<bool>
{
    Q_GADGET
    QML_VALUE_TYPE(boolSetting)

    Q_PROPERTY(bool value MEMBER value FINAL)
public:
    BoolSetting() : Setting(-1, "", false) { }
    BoolSetting(int code_, std::string_view name_, bool default_) : Setting(code_, name_, default_)
    {
    }
};

struct IntSetting : public UnitSetting<int>
{
    Q_GADGET
    QML_VALUE_TYPE(intSetting)

    Q_PROPERTY(QString unit READ unit CONSTANT FINAL)
    Q_PROPERTY(int value MEMBER value FINAL)
public:
    IntSetting() : UnitSetting(-1, "", 0, "") { }
    IntSetting(int code_, std::string_view name_, int default_, std::string_view unit_)
        : UnitSetting(code_, name_, default_, unit_)
    {
    }

    QString unit() const { return QCoreApplication::translate("GrblSettingsModel", m_unit.data()); }
};

struct FloatSetting : public UnitSetting<qreal>
{
    Q_GADGET
    QML_VALUE_TYPE(floatSetting)

    Q_PROPERTY(QString unit READ unit CONSTANT FINAL)
    Q_PROPERTY(qreal value MEMBER value FINAL)
public:
    FloatSetting() : UnitSetting(-1, "", 0, "") { }
    FloatSetting(int code_, std::string_view name_, qreal default_, std::string_view unit_)
        : UnitSetting(code_, name_, default_, unit_)
    {
    }

    QString unit() const { return QCoreApplication::translate("GrblSettingsModel", m_unit.data()); }
};

struct MaskSetting : public Setting<int>
{
    Q_GADGET
    QML_VALUE_TYPE(maskSetting)

    Q_PROPERTY(int value MEMBER value FINAL)
public:
    MaskSetting() : Setting(-1, "", 0) { }
    MaskSetting(int code_, std::string_view name_, int default_) : Setting(code_, name_, default_)
    {
    }
};

struct SettingsRawData;
class GrblSettingsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Can be only created in C++")

    Q_PROPERTY(bool hasChanges READ hasChanges NOTIFY hasChangesChanged FINAL)
public:
    // The "type" role: SettingDescriptor::Type's values (static_assert below). Int, Float
    // and Mask are the former names, kept until plan task I4 updates the delegates.
    enum class SettingType : uint8_t {
        Bool,
        Bitfield,
        ExclusiveBitfield,
        RadioButtons,
        AxisMask,
        Integer,
        Decimal,
        String,
        Password,
        IPv4,
        Int = Integer,
        Float = Decimal,
        Mask = Bitfield
    };
    Q_ENUM(SettingType)

    enum class SerializeMode : uint8_t {
        All, // If the value is changed serializes it, otherwise serializes saved value
        Saved, // Ignores changes and serializes only saved values
        Changed // Serializes only changed values, the unchanged values are ignored
    };

    GrblSettingsModel();
    ~GrblSettingsModel() override;

    Q_DISABLE_COPY_MOVE(GrblSettingsModel)

    QHash<int, QByteArray> roleNames() const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    // GRBL's value of $code, or nothing while it is unknown (not yet read,
    // or after clear()).
    std::optional<double> value(int code) const;

    QList<QByteArray> serialize(SerializeMode mode = SerializeMode::All) const;

    bool parseItemData(const QByteArray &data);
    void clear();
    // Wave 0 stubs (plan I4): rows from descriptors, values from reports, edits as changes.
    void setDescriptors(const QList<QtGrbl::SettingDescriptor> &settings,
                        const QList<QtGrbl::SettingGroup> &groups);
    void applySetting(const QtGrbl::SettingValue &value);
    QList<QtGrbl::SettingValue> changes() const;

    Q_INVOKABLE void resetChanges();
    bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;

    bool hasChanges() const;
    // Names and units are translated when read: refresh every row.
    void retranslate();

signals:
    void hasChangesChanged();
    void settingUpdated(int code);

private:
    std::unique_ptr<SettingsRawData> m_data;
};
} // namespace QtGrbl

static_assert(int(QtGrbl::GrblSettingsModel::SettingType::IPv4)
                      == int(QtGrbl::SettingDescriptor::Type::IPv4)
                      && int(QtGrbl::GrblSettingsModel::SettingType::Integer)
                      == int(QtGrbl::SettingDescriptor::Type::Integer)
                      && int(QtGrbl::GrblSettingsModel::SettingType::Bitfield)
                      == int(QtGrbl::SettingDescriptor::Type::Bitfield),
              "GrblSettingsModel::SettingType must equal SettingDescriptor::Type");
