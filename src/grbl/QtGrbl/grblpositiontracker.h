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

#include "JogControl/grblmachinereference.h"
#include "machine/grbldialects.h"
#include "machine/machinetypes.h"

#include <QByteArray>
#include <QObject>

namespace QtGrbl {

class GrblResponse;

// Decides, in one place, what the controller's events mean for positions:
// - whether the machine is homed (jogs may run to the envelope's margins),
//   following grblmachinereference.h;
// - when a position measured earlier (the found Z zero) no longer holds;
// - when the height map may no longer apply to the work (compensation off).
// It reads only what GRBL sends (status reports, the settings' parameters)
// and what it acknowledges, so it runs beside the transport. Owned by
// GrblFamilyBackend.
class GrblPositionTracker : public QObject
{
    Q_OBJECT

public:
    explicit GrblPositionTracker(QObject *parent = nullptr);

    MachineReference reference() const { return m_reference; }
    // A $H was acknowledged and nothing since lost the position.
    bool homed() const { return m_reference != MachineReference::NotHomed; }
    // The settings enable homing (MachineParameters::homingEnabled).
    bool homingEnabled() const { return m_homingEnabled; }

    // Every line from GRBL: status reports, alarms, banners, sleep and $RST
    // messages.
    void receiveReply(const GrblResponse &reply);
    // Which alarms keep the position. GRBL 1.1 until the backend sets the
    // dialect in effect.
    void setDialect(const QtGrbl::GrblDialect &dialect) { m_dialect = &dialect; }
    // What the reported settings mean, after each $n= line.
    void setParameters(const QtGrbl::MachineParameters &parameters);
    // Every acknowledged line: $H, $X and steps/mm writes.
    void commandAcknowledged(const QByteArray &command, bool success);
    // A startup banner no reset asked for: GRBL restarted, MPos is 0 again.
    void controllerRebooted();
    // Another controller may answer next; its state and $22 are unknown.
    void disconnected();
    // A stop found GRBL in Alarm: its ALARM: line may have been lost.
    void alarmDuringStop();
    // The engine's own stop resets a stopped machine: the banner that follows
    // keeps the position, and with it the height map.
    void expectOwnReset();
    // The user's reset may hit a moving machine.
    void userReset();

signals:
    // homed() or homingEnabled() changed.
    void referenceChanged();
    // Positions measured before (the found Z zero) no longer hold: the
    // machine position or its scale may have changed.
    void positionLost();
    // $H redefined the machine position.
    void homingCompleted();
    // The height map may no longer match the work: turn compensation off.
    void compensationLost();

private:
    void update(MachineReferenceEvent event);
    bool apply(MachineReferenceEvent event); // True if homed() changed.
    void setHomingEnabled(bool enabled);

    MachineReference m_reference = MachineReference::NotHomed;
    QByteArray m_state; // The last reported state name; empty when unknown.
    bool m_homingEnabled = false;
    bool m_expectOwnBanner = false;
    const GrblDialect *m_dialect = &grbl11Dialect();
};

} // namespace QtGrbl
