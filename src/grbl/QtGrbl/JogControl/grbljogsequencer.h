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

#include "qtgrblcommon.h"

#include <QByteArray>
#include <QElapsedTimer>

#include <functional>

namespace QtGrbl {

// Puts jogs on the wire the way GRBL can follow them: a jog pressed while
// another is still cancelling waits for Idle, and a cancel that may arrive
// before GRBL has parsed its jog is repeated once the jog is acknowledged.
// Runs beside the transport (GrblController); GrblJogController builds the
// jog lines.
class GrblJogSequencer
{
public:
    using Send = std::function<void(const QByteArray &command, CommandPriority priority)>;
    // Drops the jog lines still waiting in the transport queue; returns how many.
    using Withdraw = std::function<int()>;

    GrblJogSequencer(Send send, Withdraw withdraw);

    // A $J= line; state is the last reported GRBL state name.
    void jog(const QByteArray &command, QByteArrayView state);
    void cancel();
    // Every reported state change.
    void stateChanged(QByteArrayView state);
    // Every acknowledged line.
    void acknowledged(const QByteArray &command, bool success);
    // Forgets the waiting jog and the unacknowledged one: on a hold, stop,
    // reset, reboot or disconnect, where no jog may go out afterwards.
    void reset();

private:
    void send(const QByteArray &command);
    void sendCancel();

    Send m_send;
    Withdraw m_withdraw;
    QByteArray m_pendingJog; // Waits for the previous jog's cancel to complete.
    // The last $J= sent, until GRBL acknowledges it; GRBL enters Jog only when
    // it parses the line, and drops a 0x85 that arrives before then.
    QByteArray m_unackedJog;
    QElapsedTimer m_unackedSince;
    bool m_cancelOnAck = false;
};

} // namespace QtGrbl
