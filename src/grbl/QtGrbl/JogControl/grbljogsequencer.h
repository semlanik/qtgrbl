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
#include <QByteArrayView>

#include <cstdint>
#include <functional>

namespace QtGrbl {

// Puts jogs on the wire as an explicit per-jog state machine so GRBL never
// sees more than one 0x85 per jog:
//   - a release before ok waits for ok (~8 ms) and sends strictly one 0x85;
//   - once cancelling, further jog presses and releases are ignored (no second
//     0x85 and no delayed queued jog) until a fresh Idle status report confirms
//     GRBL has left Jog (and finished st_reset() / delay_ms($1)).
// Runs beside the transport (GrblFamilyBackend); GrblJogController builds the
// jog lines.
class GrblJogSequencer
{
public:
    enum class State : uint8_t {
        Idle,            // No jog in flight or cancelling.
        AwaitingAck,     // $J= sent, waiting for GRBL's ok/error.
        CancelBeforeAck, // $J= sent, cancelled before ok; will send 0x85 on ok.
        Active,          // Jog acknowledged (or external Jog reported), not yet cancelled.
        Cancelling,      // Post-ok 0x85 sent; waiting for GRBL to leave Jog.
    };

    using Send = std::function<void(const QByteArray &command, CommandPriority priority)>;
    // Drops one unsent copy of the exact jog line from the transport queue.
    using Withdraw = std::function<bool(const QByteArray &line)>;

    GrblJogSequencer(Send send, Withdraw withdraw);

    State state() const { return m_state; }

    // A $J= line; grblState is the last reported GRBL state name.
    void jog(const QByteArray &command, QByteArrayView grblState);
    void cancel(QByteArrayView grblState);
    // A $J= line an operation sent itself through the owned transport: it is
    // followed as one jog() sent, so cancel() sends at most one 0x85, and
    // only once GRBL has the line.
    void track(const QByteArray &command);
    // Feed hold ('!') sent: in GRBL, '!' during Jog runs the same jog-cancel
    // path as 0x85; keep cancelling without sending 0x85, and keep a pre-ok
    // jog armed to cancel if Resume later parses it.
    void hold(QByteArrayView grblState);
    // Transport cleared its queue (e.g. clearCommandQueue()): any unacked jog
    // will never receive an acknowledgement.
    void discarded();
    // Every reported GRBL status state name (including unchanged repeats).
    void statusReported(QByteArrayView grblState);
    // Every acknowledged line.
    void acknowledged(const QByteArray &command, bool success);
    // Forgets any active jog: on an alarm, stop, reset, reboot or disconnect.
    void reset();

private:
    void send(const QByteArray &command);
    void sendCancel();

    Send m_send;
    Withdraw m_withdraw;
    State m_state = State::Idle;
    QByteArray m_activeJog; // $J= awaiting its ok in AwaitingAck / CancelBeforeAck.
};

} // namespace QtGrbl
