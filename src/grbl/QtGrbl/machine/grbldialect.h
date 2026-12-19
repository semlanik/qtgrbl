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

#pragma once

#include "machinetypes.h"

#include <QByteArrayView>

namespace QtGrbl {

// What differs between the firmwares of the GRBL family (design §5.3). Instances are
// immutable statics (grbldialects.h) and may be read from any thread.
class GrblDialect
{
public:
    enum class AlarmEffect : uint8_t { PositionKept, PositionLost };

    virtual ~GrblDialect() = default;

    virtual QString id() const = 0; // "grbl", "grblhal"
    virtual QString displayName() const = 0; // "GRBL 1.1", "grblHAL"

    // Identification.
    virtual bool ownsBanner(QByteArrayView line) const = 0;
    virtual bool ownsBuildInfo(const QList<QByteArray> &lines) const = 0;
    virtual MachineIdentity identity(const QList<QByteArray> &buildInfo) const = 0;
    virtual MachineCapabilities capabilities(const MachineIdentity &identity) const = 0;

    // States. state(): Invalid for a name this dialect does not report.
    virtual MachineState state(QByteArrayView name) const = 0;
    // The machine is paused with its motion planned: the line deadline waits (Hold, Door, Tool).
    virtual bool holdsMotion(QByteArrayView name, int subState) const = 0;
    // A stop's hold has completed and a reset keeps the position: Hold:0, Door:0/1, Check,
    // Sleep (grblcontroller.cpp receiveStopResponse()), and grblHAL's Tool.
    virtual bool stoppedForReset(QByteArrayView name, int subState) const = 0;
    // Status fields and [GC:] words parsed silently as known but unused.
    virtual bool ignoresStatusField(QByteArrayView key) const = 0;
    virtual bool ignoresModalWord(QByteArrayView word) const = 0;

    // Settings.
    virtual QList<SettingDescriptor> builtInSettings() const = 0;
    virtual QList<SettingValue> writeOrder(QList<SettingValue> changes) const = 0;
    virtual MachineParameters parameters(const QHash<int, QString> &settings) const = 0;

    // Codes. Translated on demand; nullopt where the dialect has no text of its own, so the
    // connection's enumerated text applies.
    virtual std::optional<CodeText> errorText(int code) const = 0;
    virtual std::optional<CodeText> alarmText(int code) const = 0;
    virtual AlarmEffect alarmEffect(int code) const = 0; // Unknown codes: PositionLost.
    // The controller resets itself after this alarm: a banner follows.
    virtual bool alarmResetsController(int code) const = 0;
};

} // namespace QtGrbl
