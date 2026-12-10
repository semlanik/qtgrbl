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

#include <QObject>
#include <QTimer>

#include <utility>

namespace QtGrbl {

// A single-shot deadline that can be paused: while GRBL holds (feed hold,
// safety door) nothing completes, so a command deadline must not run out.
// Pausing stops it; resuming starts the full interval again, never the rest.
// start() while paused only arms it for the resume.
class PausableTimer
{
public:
    PausableTimer()
    {
        m_timer.setSingleShot(true);
        // Connected first, so it runs before the owner's handler.
        QObject::connect(&m_timer, &QTimer::timeout, [this] { m_armed = false; });
    }
    PausableTimer(const PausableTimer &) = delete;
    PausableTimer &operator=(const PausableTimer &) = delete;

    template<typename Functor>
    void onTimeout(const QObject *context, Functor &&functor)
    {
        QObject::connect(&m_timer, &QTimer::timeout, context, std::forward<Functor>(functor));
    }

    void start(int msec)
    {
        m_interval = msec;
        m_armed = true;
        if (!m_paused)
            m_timer.start(msec);
    }
    // Disarms it; a later resume does not start it.
    void stop()
    {
        m_armed = false;
        m_timer.stop();
    }
    void setPaused(bool paused)
    {
        if (m_paused == paused)
            return;
        m_paused = paused;
        if (paused)
            m_timer.stop();
        else if (m_armed)
            m_timer.start(m_interval);
    }
    bool isPaused() const { return m_paused; }
    bool isActive() const { return m_timer.isActive(); }
    int interval() const { return m_interval; }
    // Milliseconds left while it runs, else -1.
    int remainingTime() const { return m_timer.remainingTime(); }

private:
    QTimer m_timer;
    int m_interval = 0;
    bool m_armed = false; // Started and neither stopped nor timed out.
    bool m_paused = false;
};

} // namespace QtGrbl
