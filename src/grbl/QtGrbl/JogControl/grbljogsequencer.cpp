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

#include "grbljogsequencer.h"

#include <QLoggingCategory>

#include <utility>

Q_STATIC_LOGGING_CATEGORY(JogSequenceTraces, "qtgbl.jog.traces")

namespace QtGrbl {

GrblJogSequencer::GrblJogSequencer(Send send, Withdraw withdraw)
    : m_send(std::move(send)), m_withdraw(std::move(withdraw))
{
}

void GrblJogSequencer::jog(const QByteArray &command, QByteArrayView state)
{
    if (state == "Jog") {
        // GRBL flushes its planner when a jog cancel completes (plan_reset()
        // in protocol.c), dropping any jog accepted before then. Send this one
        // once the cancel has finished and GRBL reports Idle.
        qCDebug(JogSequenceTraces, "Another jog is active cancel it");
        sendCancel();
        m_pendingJog = command;
        return;
    }
    if (state != "Idle") {
        qCDebug(JogSequenceTraces, "Jog is disabled in %s state",
                state.toByteArray().constData());
        return;
    }
    // Released before GRBL acknowledged it: GRBL may still be parsing that
    // jog and would drop a cancel sent now. Send this one after the repeated
    // cancel, from acknowledged(); GRBL parses it once that cancel has ended.
    // The window is one line parse; an unanswered jog expires after 1 s.
    if (m_cancelOnAck && m_unackedSince.isValid() && m_unackedSince.elapsed() < 1000) {
        qCDebug(JogSequenceTraces, "Previous jog not acknowledged yet, waiting");
        m_pendingJog = command;
        return;
    }
    m_pendingJog.clear();
    qCDebug(JogSequenceTraces, "Make jog with following GCode %s", command.constData());
    send(command);
}

void GrblJogSequencer::stateChanged(QByteArrayView state)
{
    // A jog requested while the previous one was still cancelling goes out
    // once GRBL reports Idle; any other state (alarm, door...) drops it.
    if (m_pendingJog.isEmpty() || state == "Jog")
        return;
    const auto command = std::exchange(m_pendingJog, { });
    if (state == "Idle") {
        qCDebug(JogSequenceTraces, "Previous jog cancelled, sending %s", command.constData());
        send(command);
    }
}

void GrblJogSequencer::send(const QByteArray &command)
{
    m_unackedJog = command;
    m_unackedSince.start();
    m_cancelOnAck = false;
    m_send(command, CommandPriority::Back);
}

void GrblJogSequencer::acknowledged(const QByteArray &command, bool success)
{
    if (m_unackedJog.isEmpty() || command.trimmed() != m_unackedJog)
        return;
    m_unackedJog.clear();
    if (!std::exchange(m_cancelOnAck, false))
        return;
    if (success) {
        qCDebug(JogSequenceTraces, "Jog acknowledged after its release, cancel again");
        sendCancel();
    }
    // Pressed again meanwhile and still held.
    if (const auto pending = std::exchange(m_pendingJog, { }); !pending.isEmpty()) {
        qCDebug(JogSequenceTraces, "Sending the jog pressed before the acknowledgement");
        send(pending);
    }
}

void GrblJogSequencer::reset()
{
    m_pendingJog.clear();
    m_unackedJog.clear();
    m_unackedSince.invalidate();
    m_cancelOnAck = false;
}

void GrblJogSequencer::cancel()
{
    m_pendingJog.clear(); // A released button also withdraws a queued jog.
    // A jog may wait in the transport queue behind a line awaiting its "ok"
    // (a G4 dwell reports Idle). GRBL drops 0x85 outside Jog, so withdraw it.
    if (m_withdraw() > 0)
        m_unackedJog.clear(); // Never sent, so never acknowledged.
    sendCancel();
    // Sent but not yet parsed: GRBL may drop this 0x85, so repeat it on the ok.
    m_cancelOnAck = !m_unackedJog.isEmpty();
}

void GrblJogSequencer::sendCancel()
{
    qCDebug(JogSequenceTraces, "Jog cancel");
    // Realtime, so the cancel reaches GRBL even while a line awaits its "ok".
    m_send("\x85", CommandPriority::Realtime);
}

} // namespace QtGrbl
