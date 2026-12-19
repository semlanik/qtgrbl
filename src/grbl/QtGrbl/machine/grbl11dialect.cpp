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

// Wave 0 stub (contract only); the dialect is implemented by plan task I2.

namespace QtGrbl {
namespace {

class Grbl11Dialect final : public GrblDialect
{
public:
    QString id() const override { return QStringLiteral("grbl"); }
    QString displayName() const override { return QStringLiteral("GRBL 1.1"); }
    bool ownsBanner(QByteArrayView) const override { return false; }
    bool ownsBuildInfo(const QList<QByteArray> &) const override { return false; }
    MachineIdentity identity(const QList<QByteArray> &) const override { return {}; }
    MachineCapabilities capabilities(const MachineIdentity &) const override { return {}; }
    MachineState state(QByteArrayView) const override { return MachineState::Invalid; }
    bool holdsMotion(QByteArrayView, int) const override { return false; }
    bool stoppedForReset(QByteArrayView, int) const override { return false; }
    bool ignoresStatusField(QByteArrayView) const override { return false; }
    bool ignoresModalWord(QByteArrayView) const override { return false; }
    QList<SettingDescriptor> builtInSettings() const override { return {}; }
    QList<SettingValue> writeOrder(QList<SettingValue> changes) const override { return changes; }
    MachineParameters parameters(const QHash<int, QString> &) const override { return {}; }
    std::optional<CodeText> errorText(int) const override { return std::nullopt; }
    std::optional<CodeText> alarmText(int) const override { return std::nullopt; }
    AlarmEffect alarmEffect(int) const override { return AlarmEffect::PositionLost; }
    bool alarmResetsController(int) const override { return false; }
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
