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

#include <QVariant>

#include <cstdint>
#include <memory>
#include <optional>

namespace QtGrbl {

// A row's setting as the QML delegates read it ("data" role).
struct SettingData
{
    Q_GADGET
    QML_VALUE_TYPE(settingData)

    Q_PROPERTY(int id READ id CONSTANT FINAL)
    // The former name of id.
    Q_PROPERTY(int code READ id CONSTANT FINAL)
    Q_PROPERTY(QString name READ name CONSTANT FINAL)
    Q_PROPERTY(QString unit READ unit CONSTANT FINAL)
    // A bool for Bool rows, else the text: the edit, else the controller's value, else empty.
    Q_PROPERTY(QVariant value READ value CONSTANT FINAL)
public:
    SettingData() = default;
    SettingData(const SettingDescriptor &descriptor, const QVariant &value)
        : m_descriptor(descriptor), m_value(value)
    {
    }

    int id() const { return m_descriptor.id; }
    QString name() const { return text(m_descriptor.name); }
    QString unit() const { return text(m_descriptor.unit); }
    QVariant value() const { return m_value; }

private:
    // Built-in names and units are source texts (grblbuiltinsettings.cpp), translated when
    // read so a language change applies to the rows already listed.
    QString text(const QString &source) const
    {
        if (!m_descriptor.translated || source.isEmpty())
            return source;
        return QCoreApplication::translate("GrblSettingsModel", source.toUtf8().constData());
    }

    SettingDescriptor m_descriptor;
    QVariant m_value;
};

struct SettingsRawData;
class GrblDialect;
class GrblSettingsModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Can be only created in C++")

    Q_PROPERTY(bool hasChanges READ hasChanges NOTIFY hasChangesChanged FINAL)
public:
    // The "type" role: SettingDescriptor::Type's values (static_assert below).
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
        IPv4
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

    // The controller's value of $id as a number, or nothing while it is unknown (not yet
    // read, or after clear()) or not a number.
    std::optional<double> value(int id) const;

    // "$<id>=<value>" lines in the dialect's write order.
    QList<QByteArray> serialize(SerializeMode mode = SerializeMode::All) const;
    // The connected controller's dialect; nullptr: GRBL 1.1's.
    void setDialect(const QtGrbl::GrblDialect *dialect);

    // A "$<id>=<value>" line, applied as applySetting(); false when it is malformed.
    bool parseItemData(const QByteArray &data);
    // Forgets the values and edits (a new connection may be another machine) and the rows
    // of ids without a descriptor.
    void clear();
    // The rows, in the given order. Values of ids still listed are kept; edits are dropped.
    // Ids of GRBL's table described without translation take the built-in name and unit.
    void setDescriptors(const QList<QtGrbl::SettingDescriptor> &settings,
                        const QList<QtGrbl::SettingGroup> &groups);
    // The controller's value; an id without a descriptor becomes a String row "$<id>".
    void applySetting(const QtGrbl::SettingValue &value);
    // The edits that differ from the controller's values, at the setting's precision.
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
    bool store(const QtGrbl::SettingValue &value);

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
