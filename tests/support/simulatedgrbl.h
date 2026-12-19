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

#include "../testsupport.h"
#include <QByteArrayList>
#include <QObject>
#include <QSocketNotifier>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <pty.h>
#include <unistd.h>

// A GRBL 1.1h on a local pseudo-terminal: the transport opens portName as its serial port.
class SimulatedGrbl : public QObject
{
public:
    SimulatedGrbl()
    {
        char name[256]{ };
        int slave = -1;
        if (openpty(&master, &slave, name, nullptr, nullptr) != 0)
            return;
        portName = QString::fromLocal8Bit(name);
        ::close(slave);
        fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
        notifier = std::make_unique<QSocketNotifier>(master, QSocketNotifier::Read);
        connect(notifier.get(), &QSocketNotifier::activated, this, [this] { readInput(); });
    }
    ~SimulatedGrbl()
    {
        notifier.reset();
        if (master >= 0)
            ::close(master);
    }
    void reply(const QByteArray &data)
    {
        const auto written = ::write(master, data.constData(), size_t(data.size()));
        Q_ASSERT(written == data.size());
    }
    void releaseBarrier()
    {
        pauseBarrier = false;
        reply("ok\r\n");
    }
    void acknowledgeProbe()
    {
        pauseProbe = false;
        reply("ok\r\n");
    }
    QString portName;
    QByteArrayList commands;
    QtGrbl::Numeric::Position position{ 0, 0, 5 };
    bool pauseProbe = false;
    bool failProbe = false;
    bool respond = true;
    bool pauseBarrier = false;
    int barriers = 0;
    int resetCount = 0;
    int probes = 0;
    int jogCancels = 0;
    int feedHolds = 0;
    bool held = false;
    // Find Z 0: the surface at this machine Z; a probe already touching
    // raises ALARM:4, one that does not reach the surface ALARM:5.
    double surfaceMz = 33.5;
    bool probeTouching = false;
    int zeroProbes = 0;
    int descents = 0; // G38.3 lines.
    // The spindle and coolant words of the $G report.
    QByteArray accessories = "M5 M9";
    // $J= lines: each reports Jog, then moves to its target and reports Idle.
    // Jogs past the first completeJogs stay in Jog; a zero-length jog never
    // reports Jog (GRBL plans no motion). The first staleReports polls after
    // each jog still say Idle at the old position, as a report in flight
    // before its ok would (holdJogOk: GRBL sets Jog before the ok).
    QByteArrayList jogLines;
    int completeJogs = std::numeric_limits<int>::max();
    int staleReports = 0;
    bool holdJogOk = false; // The test sends the ok of the next $J=.
    int staleServed = 0;
    int jogReports = 0;
    bool jogging = false;
    QtGrbl::Numeric::Position jogTarget{ };
    // $13=1: $$ says so, and the status and $# reports are in inches (the
    // positions only; jogs and probes still take mm).
    bool inches = false;
    // More $$ lines, e.g. the max rates $110-$112.
    QByteArray settings;

private:
    void readInput()
    {
        char bytes[4096];
        ssize_t count;
        while ((count = ::read(master, bytes, sizeof(bytes))) > 0)
            for (ssize_t i = 0; i < count; ++i) {
                char c = bytes[i];
                if (c == '?') {
                    if (respond)
                        reportStatus();
                } else if (c == '\x18') {
                    ++resetCount;
                    held = false;
                    pending.clear();
                    reply("Grbl 1.1h ['$' for help]\r\n");
                } else if (c == '\x85') {
                    ++jogCancels;
                    jogging = false; // Stops where it is.
                } else if (c == '!' || c == '~') {
                    held = c == '!'; // A feed hold reports Hold:0 until resumed or reset.
                    feedHolds += held;
                } else if (c == '\n') {
                    const auto command = pending.trimmed();
                    pending.clear();
                    execute(command);
                } else if (c != '\r') {
                    pending += c;
                }
            }
    }
    void reportStatus()
    {
        QByteArray state = held ? "Hold:0" : "Idle";
        if (jogging && staleLeft > 0) {
            --staleLeft;
            ++staleServed;
        } else if (jogging) {
            state = "Jog";
            ++jogReports;
            if (jogLines.size() <= completeJogs) {
                jogging = false;
                // Reports Jog from where it was, then arrives.
                reply(statusLine(state));
                position = jogTarget;
                return;
            }
        }
        reply(statusLine(state));
    }
    QByteArray reported(double mm) const { return TestSupport::number(inches ? mm / 25.4 : mm); }
    QByteArray statusLine(const QByteArray &state) const
    {
        return "<" + state + "|MPos:" + reported(position[0] + 10) + ","
            + reported(position[1] - 20) + "," + reported(position[2] + 30) + "|WCO:"
            + reported(10) + "," + reported(-20) + "," + reported(30) + "|FS:0,0>\r\n";
    }
    void execute(const QByteArray &line)
    {
        commands.append(line);
        if (!respond)
            return;
        if (line == "$$") {
            reply(settings + (inches ? "$13=1\r\nok\r\n" : "$13=0\r\nok\r\n"));
        } else if (line == "$G") {
            reply("[GC:G0 G54 G17 G21 G90 G94 " + accessories + " T0 F120 S0]\r\nok\r\n");
        } else if (line == "$#") {
            reply("[G54:" + reported(10) + "," + reported(-20) + "," + reported(30)
                  + "]\r\n[G92:0,0,0]\r\n[TLO:0]\r\n[PRB:0,0,0:0]\r\nok\r\n");
        } else if (line == "G4 P0") {
            ++barriers;
            if (!pauseBarrier)
                reply("ok\r\n");
        } else if (line.startsWith("G91 G38.2")) {
            ++probes;
            ++zeroProbes;
            const double start = position[2] + 30;
            const double target = start + TestSupport::word(line, 'Z');
            const auto machineXY = TestSupport::number(position[0] + 10) + ","
                + TestSupport::number(position[1] - 20) + ",";
            if (probeTouching) {
                reply("ALARM:4\r\n");
                return;
            }
            if (target > surfaceMz) {
                position[2] = target - 30;
                // motion_control.c reports the alarm before the probe result.
                reply("ALARM:5\r\n[PRB:" + machineXY + TestSupport::number(target) + ":0]\r\n");
                return;
            }
            position[2] = surfaceMz - 30 - 0.05; // Stops a little past the contact.
            reply("[PRB:" + machineXY + TestSupport::number(surfaceMz) + ":1]\r\n");
            if (!pauseProbe)
                reply("ok\r\n");
        } else if (line.startsWith("$J=")) {
            // Machine targets (G53); the WCO is (10, -20, 30).
            static constexpr QtGrbl::Numeric::Position Offset{ 10, -20, 30 };
            jogLines.append(line);
            for (int axis = 0; axis < 3; ++axis) {
                const double machine = position[axis] + Offset[axis];
                jogTarget[axis] = TestSupport::word(line, "XYZ"[axis], machine) - Offset[axis];
            }
            jogging = jogTarget != position;
            staleLeft = staleReports;
            if (!holdJogOk)
                reply("ok\r\n");
        } else if (line.startsWith("G90 G38.3")) {
            // Find Z 0's descent to an approach height, in work Z (G54 Z 30):
            // it stops on the surface if that is in the way. GRBL always
            // reports the probe, then acknowledges (motion_control.c).
            ++descents;
            const double target = TestSupport::word(line, 'Z') + 30;
            const auto machineXY = TestSupport::number(position[0] + 10) + ","
                + TestSupport::number(position[1] - 20) + ",";
            if (probeTouching) {
                reply("ALARM:4\r\n");
                return;
            }
            if (pauseProbe)
                return;
            if (surfaceMz >= target && surfaceMz <= position[2] + 30) {
                position[2] = surfaceMz - 30;
                reply("[PRB:" + machineXY + TestSupport::number(surfaceMz) + ":1]\r\nok\r\n");
                return;
            }
            position[2] = target - 30;
            reply("[PRB:" + machineXY + TestSupport::number(target) + ":0]\r\nok\r\n");
        } else if (line.startsWith("G90 G53 G0 Z")) {
            position[2] = TestSupport::word(line, 'Z') - 30;
            reply("ok\r\n");
        } else if (line.startsWith("G38.2")) {
            ++probes;
            if (failProbe) {
                reply("ALARM:5\r\n[PRB:0,0,0:0]\r\n");
                return;
            }
            position[2] = TestSupport::plane(position[0], position[1]);
            reply("[PRB:" + TestSupport::number(position[0] + 10) + ","
                  + TestSupport::number(position[1] - 20) + ","
                  + TestSupport::number(position[2] + 30) + ":1]\r\n");
            if (!pauseProbe)
                reply("ok\r\n");
        } else {
            if (line.startsWith("G0 ") || line.startsWith("G1 ")) {
                for (int axis = 0; axis < 3; ++axis)
                    position[axis] = TestSupport::word(line, "XYZ"[axis], position[axis]);
            }
            reply("ok\r\n");
        }
    }
    int master = -1;
    std::unique_ptr<QSocketNotifier> notifier;
    QByteArray pending;
    int staleLeft = 0;
};
