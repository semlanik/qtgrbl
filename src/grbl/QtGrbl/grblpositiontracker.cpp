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

#include "grblpositiontracker.h"

#include "grblresponse.h"
#include "qtgrblcommon.h"

#include <QLoggingCategory>
#include <QRegularExpression>

#include <utility>

Q_STATIC_LOGGING_CATEGORY(PositionTraces, "qtgrbl.position.traces")

namespace QtGrbl {

GrblPositionTracker::GrblPositionTracker(QObject *parent) : QObject(parent) { }

void GrblPositionTracker::receiveReply(const GrblResponse &reply)
{
    switch (reply.kind()) {
    case GrblResponse::Kind::Status: {
        // Entering Alarm, or any other state change (leaving it).
        const auto state = reply.stateName().toByteArray();
        if (state != m_state) {
            m_state = state;
            update(state == "Alarm" ? MachineReferenceEvent::AlarmEntered
                                    : MachineReferenceEvent::NotInAlarm);
        }
        break;
    }
    case GrblResponse::Kind::Setting: {
        // $22=<0|1> from $$: homing enabled. A change asks for homing again.
        const auto line = reply.line();
        if (line.startsWith("$22=")) {
            bool ok = false;
            const int value = line.mid(4).toInt(&ok);
            // GRBL reports the flag as 0 or 1 (report.c); like the settings
            // model, ignore anything else.
            if (ok && (value == 0 || value == 1))
                setHomingEnabled(value == 1);
        }
        break;
    }
    case GrblResponse::Kind::Banner:
        // After the engine's own hold-then-reset the position survived. Any
        // other reset may have hit a moving machine.
        if (!std::exchange(m_expectOwnBanner, false))
            emit compensationLost();
        break;
    case GrblResponse::Kind::Alarm: {
        // Even an alarm that keeps the position stops the job the map was for.
        emit compensationLost();
        // A failed probe (ALARM:4/5) or a soft limit (ALARM:2, held first)
        // keeps the position, and so the found zero.
        const bool keeps = reply.codeValid() && alarmKeepsPosition(reply.code());
        update(keeps ? MachineReferenceEvent::AlarmKeepsPosition
                     : MachineReferenceEvent::AlarmLosesPosition);
        if (!keeps)
            emit positionLost();
        break;
    }
    case GrblResponse::Kind::Message:
        // Sleep turns the steppers off ("position can't be guaranteed",
        // protocol.c) and ends in an alarm lock with no ALARM: line.
        // $RST=$/#/* restores steps/mm or the offsets, then resets with a
        // banner GrblSerial expects, so no reboot is reported.
        if (reply.message() == "Sleeping" || reply.message() == "Restoring defaults")
            emit positionLost();
        break;
    default:
        break;
    }
}

void GrblPositionTracker::commandAcknowledged(const QByteArray &command, bool success)
{
    if (!success)
        return;
    // GRBL acknowledges $H when the cycle has ended. Homing redefines the
    // machine position a found zero is stored in.
    if (grblHomingLine(command)) {
        update(MachineReferenceEvent::HomingDone);
        emit homingCompleted();
        return;
    }
    if (grblUnlockLine(command)) {
        update(MachineReferenceEvent::Unlocked);
        return;
    }
    // Steps/mm rescale every machine position (MPos = steps / $100-$102).
    static const QRegularExpression StepsPerMm(QStringLiteral("^\\$10[0-2]="));
    if (StepsPerMm.match(QString::fromLatin1(command.trimmed())).hasMatch())
        emit positionLost();
}

void GrblPositionTracker::controllerRebooted()
{
    update(MachineReferenceEvent::Rebooted);
    emit positionLost();
}

void GrblPositionTracker::disconnected()
{
    m_expectOwnBanner = false;
    // The models clear: no state is reported and $22 is unknown.
    if (!std::exchange(m_state, { }).isEmpty())
        update(MachineReferenceEvent::NotInAlarm);
    setHomingEnabled(false);
    emit compensationLost();
    emit positionLost();
}

void GrblPositionTracker::alarmDuringStop()
{
    emit compensationLost();
    emit positionLost();
}

void GrblPositionTracker::expectOwnReset()
{
    m_expectOwnBanner = true;
}

void GrblPositionTracker::userReset()
{
    m_expectOwnBanner = false;
    emit compensationLost();
}

void GrblPositionTracker::setHomingEnabled(bool enabled)
{
    if (m_homingEnabled == enabled)
        return;
    m_homingEnabled = enabled;
    apply(MachineReferenceEvent::HomingSettingChanged);
    emit referenceChanged(); // homingEnabled() changed, homed() perhaps too.
}

void GrblPositionTracker::update(MachineReferenceEvent event)
{
    if (apply(event))
        emit referenceChanged();
}

bool GrblPositionTracker::apply(MachineReferenceEvent event)
{
    const auto next = nextMachineReference(m_reference, event);
    if (next == m_reference)
        return false;
    qCDebug(PositionTraces, "Machine reference %s -> %s on %s", name(m_reference), name(next),
            name(event));
    const bool wasHomed = homed();
    m_reference = next;
    return homed() != wasHomed;
}

} // namespace QtGrbl
