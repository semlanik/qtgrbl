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

#include "grbljogcontroller.h"

#include "grblengine.h"
#include "grblsettingsmodel.h"
#include "grblstatus.h"
#include "qtgrblcommon.h"

#include <QScopeGuard>

#include <algorithm>
#include <utility>

Q_STATIC_LOGGING_CATEGORY(JogTraces, "qtgbl.jog.traces")

namespace {
inline QByteArray valueToGCode(QLatin1StringView gCodeTemplate, double value)
{
    return QString(gCodeTemplate).arg(value, 0, 'f', 3).toLatin1();
}

// GRBL applies the modal units to jog targets. Limits and feed are millimetres,
// so select G21 for the jog itself; GRBL restores the modal state afterwards.
constexpr QByteArrayView jogGCode("$J=G21G53");
// The jog buttons move relative to where the machine is: before homing its
// machine coordinates are only where it was powered up (MPos 0).
constexpr QByteArrayView relativeJogGCode("$J=G21G91");
// A button jog runs until released. Unknown travel: a bounded step.
constexpr double UnknownTravelStep = 10.0;
// Jog feed until $25 (homing seek rate) is known.
constexpr double DefaultFeedRate = 250.0;
// Homed: stop this far inside GRBL's envelope [-travel, 0], off the switches.
// A short axis keeps half its travel between the two margins.
double envelopeMargin(double travel)
{
    return std::min(1.0, travel / 4);
}
constexpr QLatin1StringView xGCode(" X%1");
constexpr QLatin1StringView yGCode(" Y%1");
constexpr QLatin1StringView zGCode(" Z%1");
constexpr QLatin1StringView feedGCode(" F%1");
} // namespace

namespace QtGrbl {

GrblJogController::GrblJogController(GrblSettingsModel *settings, GrblEngine *engine,
                                     QObject *parent)
    : QObject(parent), m_engine(engine)
{
    Q_ASSERT(settings != nullptr);
    Q_ASSERT(engine != nullptr);
    // Whether the machine is homed is GrblPositionTracker's to say, and when
    // a jog may go out GrblJogSequencer's: both beside the transport.
    connect(settings, &GrblSettingsModel::settingUpdated, this, [settings, this](int code) {
        decltype(&GrblJogController::setXLimits) setter = nullptr;
        switch (code) {
        case 130:
            setter = &GrblJogController::setXLimits;
            break;
        case 131:
            setter = &GrblJogController::setYLimits;
            break;
        case 132:
            setter = &GrblJogController::setZLimits;
            break;
        case 25: {
            // Unknown (after a disconnect) or 0: GRBL rejects a jog at F0.
            const auto feed = settings->value(code).value_or(0);
            setFeedRate(feed > 0 ? feed : DefaultFeedRate);
            return;
        }
        case 13:
        case 20: {
            const bool value = settings->value(code).value_or(0) != 0;
            if (code == 20) {
                m_softLimits = value;
            } else if (m_reportInches != value) {
                m_reportInches = value;
                emit reportInchesChanged();
            }
            return;
        }
        default:
            return;
        }

        if (setter) {
            qDebug() << "settingUpdated" << code;
            const auto travel = settings->value(code).value_or(0);
            // No travel ($13x=0, or unknown) is no envelope, not a 1 mm one.
            // Stay 1 mm off the home switch, or half a shorter travel: the
            // envelope is never empty or inverted.
            if (!(travel > 0)) {
                (this->*setter)(0.0, 0.0);
            } else {
                (this->*setter)(-travel, -envelopeMargin(travel));
            }
        }
    });
}

bool GrblJogController::jog(QString x, QString y, QString z)
{
    // Machine coordinates within a travel that is not known yet: refuse.
    if (!limitsKnown())
        return false;
    // Plain numbers only: "1,500" (a decimal comma) must not jog to 0.
    bool okX = false;
    bool okY = false;
    bool okZ = false;
    const double targetX = x.toDouble(&okX);
    const double targetY = y.toDouble(&okY);
    const double targetZ = z.toDouble(&okZ);
    if (!okX || !okY || !okZ) {
        qWarning() << "Refusing a jog to an invalid target" << x << y << z;
        return false;
    }
    return jogImpl(targetX, targetY, targetZ);
}

bool GrblJogController::jog(JogDirections directions)
{
    qDebug() << "Jog" << directions;
    if (directions.testFlags({ JogDirection::Front, JogDirection::Back })
        || directions.testFlags({ JogDirection::Left, JogDirection::Right })
        || directions.testFlags({ JogDirection::Up, JogDirection::Down })) {
        qCritical() << "Invalid jog motion in oposite directions" << directions;
        return false;
    }

    const auto *status = m_engine->grblStatus();
    const auto mPos = status->mPos();
    // How far an axis may move in direction sign: its travel, or the room
    // left inside GRBL's envelope [-travel, 0] when homed, or whenever soft
    // limits are on: GRBL then refuses any jog target outside it, homed or
    // not (jog.c). MPos is reported in inches when $13 is set.
    const bool envelope = m_softLimits || (m_engine->homingEnabled() && m_engine->homed());
    const auto distance = [&](double upperLimit, double position, double sign) {
        const double travel = -upperLimit;
        if (!(travel > 0))
            return UnknownTravelStep;
        if (!envelope || !status->mPosKnown())
            return travel;
        const double mm = m_reportInches ? position * 25.4 : position;
        const double margin = envelopeMargin(travel);
        const double room = sign > 0 ? -margin - mm : mm + travel - margin;
        return std::min(travel, room);
    };
    QByteArray gcode(relativeJogGCode);
    bool moves = false;
    const auto axis = [&](QLatin1StringView word, double upperLimit, double position,
                          double sign) {
        const double d = distance(upperLimit, position, sign);
        if (d < 0.001)
            return; // At the edge of the envelope already.
        gcode.append(valueToGCode(word, sign * d));
        moves = true;
    };
    if (directions.testFlag(JogDirection::Left))
        axis(xGCode, m_xUpperLimit, mPos.x(), -1);
    else if (directions.testFlag(JogDirection::Right))
        axis(xGCode, m_xUpperLimit, mPos.x(), 1);

    // Back (the up arrow) moves toward +Y, as the work-envelope view draws Y+ up.
    if (directions.testFlag(JogDirection::Back))
        axis(yGCode, m_yUpperLimit, mPos.y(), 1);
    else if (directions.testFlag(JogDirection::Front))
        axis(yGCode, m_yUpperLimit, mPos.y(), -1);

    if (directions.testFlag(JogDirection::Down))
        axis(zGCode, m_zUpperLimit, mPos.z(), -1);
    else if (directions.testFlag(JogDirection::Up))
        axis(zGCode, m_zUpperLimit, mPos.z(), 1);
    if (!moves)
        return false;

    // Use hald of Homing seek rate by now. If setting is not received from machine fall back to 250 mm/min.
    gcode.append(valueToGCode(feedGCode, m_feedRate));

    return jogImpl(gcode);
}

bool GrblJogController::jogImpl(qreal x, qreal y, qreal z)
{
    QByteArray gcode(jogGCode);
    gcode.append(valueToGCode(xGCode, x));
    gcode.append(valueToGCode(yGCode, y));
    gcode.append(valueToGCode(zGCode, z));
    gcode.append(valueToGCode(feedGCode, m_feedRate));
    return jogImpl(gcode);
}

bool GrblJogController::jogImpl(const QByteArray &command)
{
    // Refused unless GRBL jogs or idles, as last shown; the controller checks
    // again with the state it has when the request arrives.
    const auto state = m_engine->grblStatus()->grblState();
    if (state != GrblStatus::GrblState::Jog && state != GrblStatus::GrblState::Idle) {
        qCDebug(JogTraces) << "Jog is disabled in " << state << " state";
        return false;
    }
    qCDebug(JogTraces) << "Start jogging in " << state << " state";
    m_engine->sendJog(command);
    return true;
}

bool GrblJogController::cancel()
{
    m_engine->cancelJog();
    return true;
}

qreal GrblJogController::xUpperLimit() const
{
    return m_xUpperLimit;
}

qreal GrblJogController::xLowerLimit() const
{
    return m_xLowerLimit;
}

qreal GrblJogController::yUpperLimit() const
{
    return m_yUpperLimit;
}

qreal GrblJogController::yLowerLimit() const
{
    return m_yLowerLimit;
}

qreal GrblJogController::zUpperLimit() const
{
    return m_zUpperLimit;
}

qreal GrblJogController::zLowerLimit() const
{
    return m_zLowerLimit;
}

void GrblJogController::setXLimits(qreal upper, qreal lower)
{
    const bool wasKnown = limitsKnown();
    const auto notify = qScopeGuard([this, wasKnown] {
        if (limitsKnown() != wasKnown)
            emit limitsKnownChanged();
    });
    qCDebug(JogTraces) << "setXLimits" << upper << "," << lower;

    if (m_xUpperLimit != upper) {
        m_xUpperLimit = upper;
        emit xUpperLimitChanged();
    }

    if (m_xLowerLimit != lower) {
        m_xLowerLimit = lower;
        emit xLowerLimitChanged();
    }
}

void GrblJogController::setYLimits(qreal upper, qreal lower)
{
    const bool wasKnown = limitsKnown();
    const auto notify = qScopeGuard([this, wasKnown] {
        if (limitsKnown() != wasKnown)
            emit limitsKnownChanged();
    });
    qCDebug(JogTraces) << "setYLimits" << upper << "," << lower;
    if (m_yUpperLimit != upper) {
        m_yUpperLimit = upper;
        emit yUpperLimitChanged();
    }

    if (m_yLowerLimit != lower) {
        m_yLowerLimit = lower;
        emit yLowerLimitChanged();
    }
}

void GrblJogController::setZLimits(qreal upper, qreal lower)
{
    const bool wasKnown = limitsKnown();
    const auto notify = qScopeGuard([this, wasKnown] {
        if (limitsKnown() != wasKnown)
            emit limitsKnownChanged();
    });
    qCDebug(JogTraces) << "setZLimits" << upper << "," << lower;
    if (m_zUpperLimit != upper) {
        m_zUpperLimit = upper;
        emit zUpperLimitChanged();
    }

    if (m_zLowerLimit != lower) {
        m_zLowerLimit = lower;
        emit zLowerLimitChanged();
    }
}

qreal GrblJogController::feedRate() const
{
    return m_feedRate;
}

void GrblJogController::setFeedRate(qreal newFeedRate)
{
    if (!(newFeedRate > 0)) // GRBL rejects a jog without a positive feed.
        return;
    if (qFuzzyCompare(m_feedRate, newFeedRate))
        return;
    m_feedRate = newFeedRate;
    emit feedRateChanged();
}

} // namespace QtGrbl
