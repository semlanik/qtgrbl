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
#include "grblstatus.h"
#include "qtgrblcommon.h"

#include <QScopeGuard>

#include <algorithm>
#include <utility>

Q_STATIC_LOGGING_CATEGORY(JogTraces, "qtgbl.jog.traces")

namespace {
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
} // namespace

namespace QtGrbl {

GrblJogController::GrblJogController(GrblEngine *engine, QObject *parent)
    : QObject(parent), m_engine(engine)
{
    // Whether the machine is homed is GrblPositionTracker's to say, and when
    // a jog may go out GrblJogSequencer's: both beside the transport.
    Q_ASSERT(engine != nullptr);
}

void GrblJogController::setParameters(const MachineParameters &parameters)
{
    const auto previous = std::exchange(m_parameters, parameters);
    // No travel (0, or unknown) is no envelope, not a 1 mm one. Stay 1 mm
    // off the home switch, or half a shorter travel: the envelope is never
    // empty or inverted.
    const auto limits = [](double travel) {
        return travel > 0 ? std::pair(-travel, -envelopeMargin(travel)) : std::pair(0.0, 0.0);
    };
    const auto x = limits(parameters.maxTravel[0]);
    const auto y = limits(parameters.maxTravel[1]);
    const auto z = limits(parameters.maxTravel[2]);
    setXLimits(x.first, x.second);
    setYLimits(y.first, y.second);
    setZLimits(z.first, z.second);
    // A feed typed meanwhile stays until the seek rate changes. Unknown
    // (after a disconnect) or 0: GRBL rejects a jog at F0.
    if (previous.homingSeekRate != parameters.homingSeekRate) {
        const double feed = parameters.homingSeekRate;
        setFeedRate(feed > 0 ? feed : DefaultFeedRate);
    }
    if (previous.reportInches != parameters.reportInches)
        emit reportInchesChanged();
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
    JogRequest request;
    request.mode = JogRequest::Mode::MachineAbsolute;
    request.axes = { targetX, targetY, targetZ };
    request.feed = m_feedRate;
    return jogImpl(request);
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
    const bool envelope = m_parameters.softLimits
            || (m_engine->homingEnabled() && m_engine->homed());
    const auto distance = [&](double upperLimit, double position, double sign) {
        const double travel = -upperLimit;
        if (!(travel > 0))
            return UnknownTravelStep;
        if (!envelope || !status->mPosKnown())
            return travel;
        const double mm = m_parameters.reportInches ? position * 25.4 : position;
        const double margin = envelopeMargin(travel);
        const double room = sign > 0 ? -margin - mm : mm + travel - margin;
        return std::min(travel, room);
    };
    JogRequest request; // Interactive, incremental.
    bool moves = false;
    const auto axis = [&](int index, double upperLimit, double position, double sign) {
        const double d = distance(upperLimit, position, sign);
        if (d < 0.001)
            return; // At the edge of the envelope already.
        request.axes[size_t(index)] = sign * d;
        moves = true;
    };
    if (directions.testFlag(JogDirection::Left))
        axis(0, m_xUpperLimit, mPos.x(), -1);
    else if (directions.testFlag(JogDirection::Right))
        axis(0, m_xUpperLimit, mPos.x(), 1);

    // Back (the up arrow) moves toward +Y, as the work-envelope view draws Y+ up.
    if (directions.testFlag(JogDirection::Back))
        axis(1, m_yUpperLimit, mPos.y(), 1);
    else if (directions.testFlag(JogDirection::Front))
        axis(1, m_yUpperLimit, mPos.y(), -1);

    if (directions.testFlag(JogDirection::Down))
        axis(2, m_zUpperLimit, mPos.z(), -1);
    else if (directions.testFlag(JogDirection::Up))
        axis(2, m_zUpperLimit, mPos.z(), 1);
    if (!moves)
        return false;

    // The homing seek rate until changed; 250 mm/min while it is unknown.
    request.feed = m_feedRate;
    return jogImpl(request);
}

bool GrblJogController::jogImpl(const JogRequest &request)
{
    // Refused unless GRBL jogs or idles, as last shown; the controller checks
    // again with the state it has when the request arrives.
    const auto state = m_engine->grblStatus()->grblState();
    if (state != GrblStatus::GrblState::Jog && state != GrblStatus::GrblState::Idle) {
        qCDebug(JogTraces) << "Jog is disabled in " << state << " state";
        return false;
    }
    qCDebug(JogTraces) << "Start jogging in " << state << " state";
    m_engine->sendJog(request);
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
