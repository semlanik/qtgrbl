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

void GrblJogSequencer::jog(const QByteArray &command, QByteArrayView grblState)
{
    switch (m_state) {
    case State::Idle:
        if (grblState == "Jog") {
            // An external jog (e.g. console $J=) is active; cancel it once and
            // ignore the new press until GRBL confirms Idle.
            qCDebug(JogSequenceTraces, "Another jog is active, cancelling it");
            m_state = State::Cancelling;
            sendCancel();
            return;
        }
        if (grblState != "Idle") {
            qCDebug(JogSequenceTraces, "Jog is disabled in %s state",
                    grblState.toByteArray().constData());
            return;
        }
        qCDebug(JogSequenceTraces, "Make jog with following GCode %s", command.constData());
        send(command);
        return;

    case State::AwaitingAck:
        // Still queued in the transport (e.g. behind a G4 dwell): withdraw and
        // replace directly without cancelling.
        if (m_withdraw(m_activeJog)) {
            qCDebug(JogSequenceTraces, "Replacing queued jog with %s", command.constData());
            send(command);
            return;
        }
        // Already on the wire: cancel it once on ok; user can press again once Idle.
        qCDebug(JogSequenceTraces, "Previous jog not acknowledged yet, cancelling it");
        m_state = State::CancelBeforeAck;
        return;

    case State::CancelBeforeAck:
        qCDebug(JogSequenceTraces, "Previous jog not acknowledged yet, ignoring");
        return;

    case State::Active:
        // Never trust a stale Idle report here: the acknowledged jog (e.g.
        // "Jog to") may still be running until a fresh post-ok Idle arrives.
        // Cancel it once; user can press again once Idle.
        qCDebug(JogSequenceTraces, "Another jog is active, cancelling it");
        m_state = State::Cancelling;
        sendCancel();
        return;

    case State::Cancelling:
        // Already cancelling: ignore further presses and never send a second
        // 0x85 (which could land in GRBL's st_reset()/delay_ms($1) window).
        qCDebug(JogSequenceTraces, "Previous jog is still cancelling, ignoring");
        return;
    }
}

void GrblJogSequencer::statusReported(QByteArrayView grblState)
{
    switch (m_state) {
    case State::Idle:
        if (grblState == "Jog")
            m_state = State::Active;
        return;

    case State::AwaitingAck:
        // The sequencer only sends from a confirmed non-Jog Idle, so a Jog
        // report proves GRBL already parsed the line even if ok was lost.
        if (grblState == "Jog") {
            m_activeJog.clear();
            m_state = State::Active;
        }
        return;

    case State::CancelBeforeAck:
        // Same: Jog proves GRBL parsed the line, so send the single 0x85 now
        // rather than letting a lost ok leave the jog running.
        if (grblState == "Jog") {
            m_activeJog.clear();
            m_state = State::Cancelling;
            sendCancel();
        }
        return;

    case State::Active:
    case State::Cancelling:
        // GRBL writes ok\r\n after entering STATE_JOG into a single FIFO TX
        // buffer, so any non-Jog status received here was produced after GRBL
        // left STATE_JOG and finished st_reset().
        if (grblState != "Jog")
            m_state = State::Idle;
        return;
    }
}

void GrblJogSequencer::send(const QByteArray &command)
{
    track(command);
    m_send(command, CommandPriority::Back);
}

void GrblJogSequencer::track(const QByteArray &command)
{
    m_activeJog = command;
    m_state = State::AwaitingAck;
}

void GrblJogSequencer::acknowledged(const QByteArray &command, bool success)
{
    const auto trimmed = command.trimmed();
    switch (m_state) {
    case State::AwaitingAck:
        if (!success) {
            // GrblSerial discards both the active command and its entire queue
            // on any failed command, so a queued $J= will never be acknowledged.
            m_activeJog.clear();
            m_state = State::Idle;
            return;
        }
        if (trimmed != m_activeJog)
            return;
        m_activeJog.clear();
        m_state = State::Active;
        return;

    case State::CancelBeforeAck:
        if (!success) {
            m_activeJog.clear();
            m_state = State::Idle;
            return;
        }
        if (trimmed != m_activeJog)
            return;
        m_activeJog.clear();
        qCDebug(JogSequenceTraces, "Jog acknowledged after its release, cancelling");
        m_state = State::Cancelling;
        sendCancel();
        return;

    case State::Idle:
        // A $J= sent outside GrblJogSequencer (e.g. console) started a jog.
        // Only promote from Idle so an external $J= ack cannot re-arm a
        // second 0x85 while Cancelling.
        if (success && trimmed.startsWith("$J="))
            m_state = State::Active;
        return;

    case State::Active:
    case State::Cancelling:
        return;
    }
}

void GrblJogSequencer::hold(QByteArrayView grblState)
{
    switch (m_state) {
    case State::Idle:
        if (grblState == "Jog")
            m_state = State::Cancelling;
        return;

    case State::AwaitingAck:
        if (m_withdraw(m_activeJog)) {
            m_activeJog.clear();
            m_state = State::Idle;
            return;
        }
        // Already on the wire: if '!' beat the line parse, Resume would execute
        // it, so keep CancelBeforeAck to cancel it on ok.
        m_state = State::CancelBeforeAck;
        return;

    case State::CancelBeforeAck:
    case State::Cancelling:
        return;

    case State::Active:
        // '!' during Jog triggers GRBL's SUSPEND_JOG_CANCEL/st_reset() path
        // itself; wait for a non-Jog report without emitting 0x85.
        m_state = State::Cancelling;
        return;
    }
}

void GrblJogSequencer::discarded()
{
    if (m_state == State::AwaitingAck || m_state == State::CancelBeforeAck) {
        m_activeJog.clear();
        m_state = State::Idle;
    }
}

void GrblJogSequencer::reset()
{
    m_state = State::Idle;
    m_activeJog.clear();
}

void GrblJogSequencer::cancel(QByteArrayView grblState)
{
    switch (m_state) {
    case State::Idle:
        // Only send 0x85 outside a tracked jog when GRBL actually reported Jog.
        if (grblState == "Jog") {
            m_state = State::Cancelling;
            sendCancel();
        }
        return;

    case State::AwaitingAck:
        // Still waiting in the transport queue behind a line awaiting its "ok"
        // (a G4 dwell reports Idle): withdraw the exact line so it never runs.
        if (m_withdraw(m_activeJog)) {
            m_activeJog.clear();
            m_state = State::Idle;
            return;
        }
        // Already written to GRBL: wait for its ok (~8 ms) or a Jog report and
        // send strictly one 0x85 once GRBL has entered Jog.
        m_state = State::CancelBeforeAck;
        return;

    case State::CancelBeforeAck:
        // Already scheduled to cancel on ok or Jog.
        return;

    case State::Active:
        m_state = State::Cancelling;
        sendCancel();
        return;

    case State::Cancelling:
        // Already cancelled: do not send another 0x85 while GRBL decelerates
        // and runs st_reset().
        return;
    }
}

void GrblJogSequencer::sendCancel()
{
    qCDebug(JogSequenceTraces, "Jog cancel");
    // Realtime, so the cancel reaches GRBL even while a line awaits its "ok".
    m_send("\x85", CommandPriority::Realtime);
}

} // namespace QtGrbl
