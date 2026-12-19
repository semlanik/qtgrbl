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

#include "../machine/machinetypes.h"

#include <QObject>
#include <QtQmlIntegration>

#include <cstdint>

namespace QtGrbl {

class GrblEngine;

class GrblJogController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the active GrblEngine")

    Q_PROPERTY(qreal xUpperLimit READ xUpperLimit NOTIFY xUpperLimitChanged)
    Q_PROPERTY(qreal xLowerLimit READ xLowerLimit NOTIFY xLowerLimitChanged)

    Q_PROPERTY(qreal yUpperLimit READ yUpperLimit NOTIFY yUpperLimitChanged)
    Q_PROPERTY(qreal yLowerLimit READ yLowerLimit NOTIFY yLowerLimitChanged)

    Q_PROPERTY(qreal zUpperLimit READ zUpperLimit NOTIFY zUpperLimitChanged)
    Q_PROPERTY(qreal zLowerLimit READ zLowerLimit NOTIFY zLowerLimitChanged)

    // Every axis travel ($130-$132) is known and positive.
    Q_PROPERTY(bool limitsKnown READ limitsKnown NOTIFY limitsKnownChanged FINAL)
    // $13: GRBL reports positions in inches (the limits stay in mm).
    Q_PROPERTY(bool reportInches READ reportInches NOTIFY reportInchesChanged FINAL)
    Q_PROPERTY(qreal feedRate READ feedRate WRITE setFeedRate NOTIFY feedRateChanged FINAL)

public:
    enum class JogDirection : uint8_t {
        None = 0,
        Left = 1u << 1,
        Right = 1u << 2,
        Front = 1u << 3,
        Back = 1u << 4,
        Up = 1u << 5,
        Down = 1u << 6,
    };
    Q_ENUM(JogDirection)

    Q_DECLARE_FLAGS(JogDirections, JogDirection)
    Q_FLAG(JogDirections)

    explicit GrblJogController(GrblEngine *engine, QObject *parent = nullptr);

    // The machine's parameters as the backend reads them: the travel gives
    // the limits, the homing seek rate the jog feed (when it changes), and
    // soft limits and inch reports what jog() may ask for.
    void setParameters(const QtGrbl::MachineParameters &parameters);

    // True when a jog was built and handed to the controller. The
    // controller decides in the hardware thread, after this returns, whether
    // it goes out: it ignores a press while a jog is still being cancelled
    // and refuses one while the transport is busy, owned or in error.
    Q_INVOKABLE bool jog(JogDirections directions);
    Q_INVOKABLE bool jog(const QString x, const QString y, const QString z);
    // Always true: the release is handed to the controller, which sends at
    // most one 0x85 per jog.
    Q_INVOKABLE bool cancel();

    qreal xUpperLimit() const;
    qreal xLowerLimit() const;

    qreal yUpperLimit() const;
    qreal yLowerLimit() const;

    qreal zUpperLimit() const;
    qreal zLowerLimit() const;

    void setXLimits(qreal upper, qreal lower);
    void setYLimits(qreal upper, qreal lower);
    void setZLimits(qreal upper, qreal lower);

    qreal feedRate() const;
    bool reportInches() const { return m_parameters.reportInches; }
    bool limitsKnown() const
    {
        return m_xUpperLimit != m_xLowerLimit && m_yUpperLimit != m_yLowerLimit
            && m_zUpperLimit != m_zLowerLimit;
    }
    void setFeedRate(qreal newFeedRate);

signals:
    void xUpperLimitChanged();
    void xLowerLimitChanged();

    void yUpperLimitChanged();
    void yLowerLimitChanged();

    void zUpperLimitChanged();
    void zLowerLimitChanged();

    void feedRateChanged();
    void reportInchesChanged();
    void limitsKnownChanged();

private:
    bool jogImpl(const QtGrbl::JogRequest &request);

    qreal m_xUpperLimit = 0.0;
    qreal m_xLowerLimit = 0.0;
    qreal m_yUpperLimit = 0.0;
    qreal m_yLowerLimit = 0.0;
    qreal m_zUpperLimit = 0.0;
    qreal m_zLowerLimit = 0.0;
    qreal m_feedRate = 250.0; // DefaultFeedRate in the .cpp
    GrblEngine *m_engine = nullptr;
    // softLimits: GRBL refuses (error:15) a jog whose target leaves
    // [-travel, 0], homed or not. reportInches: status positions are in
    // inches. homingSeekRate: the jog feed it last gave.
    MachineParameters m_parameters;
};

} // namespace QtGrbl
