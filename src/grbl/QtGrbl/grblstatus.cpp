/*
 * MIT License
 *
 * Copyright (c) 2021 Alexey Edelev <semlanik@gmail.com>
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

#include "grblstatus.h"

#include "ProbeControl/grblnumeric.h"
#include "machine/grbldialects.h"
#include "machine/grblparsers.h"

#include <QDebug>

Q_STATIC_LOGGING_CATEGORY(StatusParsing, "qtgrbl.status.parsing")
#define dumpParsing qCDebug(StatusParsing)

namespace QtGrbl {

qreal GrblCoordinates::x() const
{
    return m_coord[GrblCoordinates::X];
}

qreal GrblCoordinates::y() const
{
    return m_coord[GrblCoordinates::Y];
}

qreal GrblCoordinates::z() const
{
    return m_coord[GrblCoordinates::Z];
}

bool GrblCoordinates::update(QByteArrayView data)
{
    Numeric::Position parsed;
    if (!Numeric::triplet(data.toByteArray(), parsed))
        return false;
    bool changed = false;
    for (size_t i = 0; i < 3; ++i) {
        changed |= m_coord[i] != parsed[i];
        m_coord[i] = parsed[i];
    }
    return changed;
}

QDebug operator<<(QDebug debug, const GrblCoordinates &coord)
{
    const QDebugStateSaver save(debug);
    debug.nospace().noquote();
    debug << "GrblCoordinates(x: " << coord.m_coord[GrblCoordinates::X]
          << ", y: " << coord.m_coord[GrblCoordinates::Y]
          << ", z: " << coord.m_coord[GrblCoordinates::Z] << ')';
    return debug;
}

GrblStatus::GrblStatus()
{
    connect(this, &GrblStatus::grblStateChanged, this, &GrblStatus::grblStateStringChanged);
    // The state text reads "-" while invalid, so it changes with isValid.
    // isValidChanged follows every report; re-announce only on a real change.
    connect(this, &GrblAbstractDataModel::isValidChanged, this, [this] {
        if (m_wasValid == isValid())
            return;
        m_wasValid = isValid();
        emit grblStateChanged();
        emit posChanged();
    });
}

void GrblStatus::parseData(const QByteArray &data)
{
    dumpParsing << "GrblStatus::parseData" << data;
    apply(GrblParsers::parseStatus(data, grbl11Dialect()));
}

void GrblStatus::apply(const MachineStatus &status)
{
    // The machine state decides whether the report is usable.
    if (status.state == MachineState::Invalid) {
        setValid(false);
        setGrblState(GrblState::Invalid);
        emit isValidChanged();
        return;
    }

    setValid(true);
    setGrblState(GrblState(status.state));
    // Positions are recomputed from this report's fields and announced once.
    const auto oldMPos = m_mPos;
    const auto oldWPos = m_wPos;
    const bool oldKnown = m_wcoKnown;
    const bool oldLastMPos = m_lastUpdateMPos;
    const bool oldPosKnown = m_posKnown;
    const auto coordinates = [](const Numeric::Position &position) {
        return GrblCoordinates(position[0], position[1], position[2]);
    };
    if (status.machinePosition || status.workPosition)
        m_posKnown = true;
    if (status.workOffset) {
        m_wCO = coordinates(*status.workOffset);
        m_wcoKnown = true;
    }
    if (status.machinePosition) {
        m_lastUpdateMPos = true;
        m_mPos = coordinates(*status.machinePosition);
    } else if (status.workPosition) {
        m_lastUpdateMPos = false;
        m_wPos = coordinates(*status.workPosition);
    }
    if (m_lastUpdateMPos)
        m_wPos = m_mPos - m_wCO;
    else
        m_mPos = m_wPos + m_wCO;
    if (!(m_mPos == oldMPos) || !(m_wPos == oldWPos) || m_wcoKnown != oldKnown
        || m_lastUpdateMPos != oldLastMPos || m_posKnown != oldPosKnown)
        emit posChanged();
    if (status.feed)
        setFeedSpeed(*status.feed);
    emit isValidChanged();
}

void GrblStatus::resetData()
{
    m_mPos = { };
    m_wPos = { };
    m_wCO = { };
    m_wcoKnown = false;
    m_posKnown = false;
    m_lastUpdateMPos = false;
    setFeedSpeed(0);
    setGrblState(GrblState::Invalid);
    emit posChanged();
}

QString GrblStatus::grblStateString() const
{
    if (!isValid())
        return QStringLiteral("-");
    // GRBL's state names, shown to the user.
    switch (m_grblState) {
    case GrblState::Idle:
        return tr("Idle");
    case GrblState::Run:
        return tr("Run");
    case GrblState::Hold:
        return tr("Hold", "machine state");
    case GrblState::Jog:
        return tr("Jog");
    case GrblState::Alarm:
        return tr("Alarm");
    case GrblState::Door:
        return tr("Door");
    case GrblState::Check:
        return tr("Check");
    case GrblState::Home:
        return tr("Home");
    case GrblState::Sleep:
        return tr("Sleep");
    case GrblState::Invalid:
        break;
    }
    return QStringLiteral("-");
}

void GrblStatus::setFeedSpeed(qreal newFeedSpeed)
{
    if (qFuzzyCompare(m_feedSpeed, newFeedSpeed))
        return;
    m_feedSpeed = newFeedSpeed;
    emit feedSpeedChanged();
}

} // namespace QtGrbl
