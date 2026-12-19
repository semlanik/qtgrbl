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
#include <QMap>
#include <QObject>
#include <QSocketNotifier>
#include <fcntl.h>
#include <limits>
#include <memory>
#include <pty.h>
#include <unistd.h>
#include <utility>

// A GRBL 1.1h on a local pseudo-terminal: the transport opens portName as its serial port.
// The defaults are GRBL 1.1h's (3 axes, no banner until a reset); dialect GrblHal answers as
// grblHAL does at compatibility level 0 (banner, $I, $EA/$EE/$EG/$ES; see the research notes
// of the selectable-backend design).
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
    // The startup banner of the dialect.
    QByteArray banner() const
    {
        return dialect == Dialect::GrblHal ? "GrblHAL 1.1f ['$' or '$HELP' for help]\r\n"
                                           : "Grbl 1.1h ['$' for help]\r\n";
    }
    // Call after the transport opened the port: a board that resets when its port opens
    // (an AVR GRBL, through DTR) sends its banner; a native-USB board stays silent.
    void portOpened()
    {
        if (resetsOnOpen)
            reply(banner());
    }
    // A reboot nobody asked for (power, reset button): the banner, everything forgotten.
    void reboot()
    {
        held = false;
        jogging = false;
        injectedState.clear();
        pending.clear();
        heldLines.clear();
        reply(banner());
    }
    // An alarm the controller raises by itself: the ALARM line, then Alarm reports
    // ("Alarm:<code>" on grblHAL, which reports the code as a substate) until a reset.
    void raiseAlarm(int code)
    {
        const auto number = QByteArray::number(code);
        injectedState = dialect == Dialect::GrblHal ? "Alarm:" + number : "Alarm";
        reply("ALARM:" + number + "\r\n");
    }
    // Answers the lines held by heldReplies, in arrival order, and holds no more.
    void releaseReplies()
    {
        heldReplies.clear();
        const auto lines = std::exchange(heldLines, { });
        for (const auto &line : lines)
            answer(line);
    }
    enum class Dialect { Grbl11, GrblHal };
    Dialect dialect = Dialect::Grbl11;
    // portOpened() sends the banner.
    bool resetsOnOpen = false;
    // Values per position in status, $# and [PRB:] reports (XYZ, then 0 for the others).
    int axes = 3;
    // Non-zero: $I is answered error:<code> instead of the build info.
    int identifyError = 0;
    // Lines recorded but not answered until releaseReplies() (a reset or reboot drops them).
    QByteArrayList heldReplies;
    // Reported instead of the simulated state while set ("Tool", "Alarm:11", "Jog");
    // a reset or reboot clears it.
    QByteArray injectedState;
    // Every line and realtime byte but '?' received, in arrival order (commands: lines only,
    // which tests clear).
    QByteArrayList transcript;
    // $<id>=<value> writes: $$ reports them instead of the same ids in settings.
    QMap<int, QByteArray> written;
    QString portName;
    QByteArrayList commands;
    QtGrbl::Numeric::Position position{ 0, 0, 5 };
    bool pauseProbe = false;
    bool failProbe = false;
    bool respond = true;
    // False: '?' is not answered (line replies still are).
    bool answerStatus = true;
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
    // Appended to every status report before '>', e.g. "|Ov:100,100,100|A:F".
    QByteArray statusExtra;
    // With an injectedState, answer $$, $G, $# and $I as GRBL 1.1h does in that state
    // (system.c): Hold, Door, Sleep and Home block the main loop (no reply; the line is
    // recorded); Run refuses $$, $# and $I with error:8; Jog and Check refuse $# and $I.
    // $G is answered in Run, Jog and Check; Idle and Alarm answer everything.
    bool realQueryStates = false;

private:
    void readInput()
    {
        char bytes[4096];
        ssize_t count;
        while ((count = ::read(master, bytes, sizeof(bytes))) > 0)
            for (ssize_t i = 0; i < count; ++i) {
                char c = bytes[i];
                if (c == '?') {
                    if (respond && answerStatus)
                        reportStatus();
                } else if (c == '\x18') {
                    transcript.append(QByteArray(1, c));
                    ++resetCount;
                    held = false;
                    pending.clear();
                    injectedState.clear();
                    heldLines.clear();
                    reply(banner());
                } else if (c == '\x85') {
                    transcript.append(QByteArray(1, c));
                    ++jogCancels;
                    jogging = false; // Stops where it is.
                } else if (c == '!' || c == '~') {
                    transcript.append(QByteArray(1, c));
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
        if (!injectedState.isEmpty()) {
            reply(statusLine(injectedState));
            return;
        }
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
            + reported(position[1] - 20) + "," + reported(position[2] + 30) + extraAxes()
            + "|WCO:" + reported(10) + "," + reported(-20) + "," + reported(30) + extraAxes()
            + "|FS:0,0" + statusExtra + ">\r\n";
    }
    // ",0" for each axis after Z.
    QByteArray extraAxes() const { return QByteArray(",0").repeated(qMax(0, axes - 3)); }
    QByteArray axisLetters() const { return QByteArray("XYZABCUV").left(axes); }
    // The $$ report: settings, with written ids replaced, then $13.
    QByteArray settingsReport() const
    {
        QByteArray result;
        for (const auto &line : settings.split('\n')) {
            const auto trimmed = line.trimmed();
            if (trimmed.isEmpty())
                continue;
            const auto id = trimmed.mid(1, trimmed.indexOf('=') - 1).toInt();
            if (!written.contains(id))
                result += trimmed + "\r\n";
        }
        for (auto it = written.cbegin(); it != written.cend(); ++it)
            result += "$" + QByteArray::number(it.key()) + "=" + it.value() + "\r\n";
        return result + (inches ? "$13=1\r\n" : "$13=0\r\n");
    }
    // A $<id>=<value> line's id, or -1 for any other line.
    static int settingWrite(const QByteArray &line)
    {
        const auto equals = line.indexOf('=');
        if (!line.startsWith('$') || equals < 2)
            return -1;
        bool ok = false;
        const int id = line.mid(1, equals - 1).toInt(&ok);
        return ok ? id : -1;
    }
    // $I as GRBL 1.1h (report.c) or grblHAL (extended, level 0) answer it.
    QByteArray buildInfo() const
    {
        if (dialect == Dialect::Grbl11)
            return "[VER:1.1h.20190825:]\r\n[OPT:V,15,128]\r\n";
        const auto count = QByteArray::number(axes);
        return "[VER:1.1f.20250101:]\r\n[OPT:VNMSL,35,1024," + count + ",0]\r\n[AXS:" + count
            + ":" + axisLetters() + "]\r\n[NEWOPT:ENUMS,RT+,HOME,TC]\r\n[FIRMWARE:grblHAL]\r\n";
    }
    // grblHAL's enumerations ($EA, $EE, $EG, $ES): a few entries, in its formats.
    static QByteArray enumeration(const QByteArray &line)
    {
        if (line == "$EA") {
            return "[ALARMCODE:1|Hard limit|Hard limit has been triggered.]\r\n"
                   "[ALARMCODE:11|Homing required|Homing cycle required before motion.]\r\n"
                   "[ALARMCODE:19|Modbus exception|A Modbus exception occurred.]\r\n";
        }
        if (line == "$EE") {
            return "[ERRORCODE:1|Expected command letter|Letter was not found.]\r\n"
                   "[ERRORCODE:14|Line length exceeded|Line was not executed.]\r\n"
                   "[ERRORCODE:60|SD Card|SD Card mount failed.]\r\n";
        }
        if (line == "$EG") {
            return "[SETTINGGROUP:1|0|General]\r\n[SETTINGGROUP:3|0|Limits]\r\n"
                   "[SETTINGGROUP:5|0|Homing]\r\n[SETTINGGROUP:24|0|Axis]\r\n"
                   "[SETTINGGROUP:60|0|Networking]\r\n";
        }
        // <id>|<group>|<name>|<unit>|<datatype>|<format>|<min>|<max>|<reboot>|<null allowed>
        return "[SETTING:13|1|Report in inches||0||||0|0]\r\n"
               "[SETTING:20|3|Soft limits enable||0||||0|0]\r\n"
               "[SETTING:22|5|Homing cycle||1|Enable,Enable single axis commands,"
               "Homing on startup required,Set machine origin to 0,"
               "Two switches shares one input pin,Allow manual,Override locks,"
               "Keep homed status on reset|||0|0]\r\n"
               "[SETTING:110|24|X-axis maximum rate|mm/min|6|#####0.000|||0|0]\r\n"
               "[SETTING:130|24|X-axis maximum travel|mm|6|#####0.000|||0|0]\r\n"
               "[SETTING:300|60|Hostname||7|x(64)|||1|0]\r\n";
    }
    void execute(const QByteArray &line)
    {
        commands.append(line);
        transcript.append(line);
        if (!respond)
            return;
        if (heldReplies.contains(line)) {
            heldLines.append(line);
            return;
        }
        if (realQueryStates && !injectedState.isEmpty()
            && (line == "$$" || line == "$G" || line == "$#" || line == "$I")) {
            if (injectedState.startsWith("Hold") || injectedState.startsWith("Door")
                || injectedState.startsWith("Sleep") || injectedState.startsWith("Home")) {
                return;
            }
            const bool run = injectedState.startsWith("Run");
            const bool refused = line == "$#" || line == "$I" || (run && line == "$$");
            if (!injectedState.startsWith("Idle") && !injectedState.startsWith("Alarm") && refused) {
                reply("error:8\r\n");
                return;
            }
        }
        answer(line);
    }
    void answer(const QByteArray &line)
    {
        if (line == "$$") {
            reply(settingsReport() + "ok\r\n");
        } else if (line == "$G") {
            // grblHAL below compatibility level 10 adds G49, G98 and G50 words (research).
            const QByteArray extra = dialect == Dialect::GrblHal ? "G49 G98 G50 " : "";
            reply("[GC:G0 G54 G17 G21 G90 G94 " + extra + accessories + " T0 F120 S0]\r\nok\r\n");
        } else if (line == "$#") {
            reply("[G54:" + reported(10) + "," + reported(-20) + "," + reported(30) + extraAxes()
                  + "]\r\n[G92:0,0,0" + extraAxes() + "]\r\n[TLO:0]\r\n[PRB:0,0,0" + extraAxes()
                  + ":0]\r\nok\r\n");
        } else if (line == "$I") {
            if (identifyError != 0)
                reply("error:" + QByteArray::number(identifyError) + "\r\n");
            else
                reply(buildInfo() + "ok\r\n");
        } else if (line == "$EA" || line == "$EE" || line == "$EG" || line == "$ES") {
            // GRBL 1.1 has none: an unknown $ command is error:3 (system.c).
            if (dialect == Dialect::GrblHal)
                reply(enumeration(line) + "ok\r\n");
            else
                reply("error:3\r\n");
        } else if (settingWrite(line) >= 0) {
            written.insert(settingWrite(line), line.mid(line.indexOf('=') + 1));
            reply("ok\r\n");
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
                reply("ALARM:5\r\n[PRB:" + machineXY + TestSupport::number(target) + extraAxes()
                      + ":0]\r\n");
                return;
            }
            position[2] = surfaceMz - 30 - 0.05; // Stops a little past the contact.
            reply("[PRB:" + machineXY + TestSupport::number(surfaceMz) + extraAxes() + ":1]\r\n");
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
                reply("[PRB:" + machineXY + TestSupport::number(surfaceMz) + extraAxes()
                      + ":1]\r\nok\r\n");
                return;
            }
            position[2] = target - 30;
            reply("[PRB:" + machineXY + TestSupport::number(target) + extraAxes()
                  + ":0]\r\nok\r\n");
        } else if (line.startsWith("G90 G53 G0 Z")) {
            position[2] = TestSupport::word(line, 'Z') - 30;
            reply("ok\r\n");
        } else if (line.startsWith("G38.2")) {
            ++probes;
            if (failProbe) {
                reply("ALARM:5\r\n[PRB:0,0,0" + extraAxes() + ":0]\r\n");
                return;
            }
            position[2] = TestSupport::plane(position[0], position[1]);
            reply("[PRB:" + TestSupport::number(position[0] + 10) + ","
                  + TestSupport::number(position[1] - 20) + ","
                  + TestSupport::number(position[2] + 30) + extraAxes() + ":1]\r\n");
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
    QByteArrayList heldLines; // Held by heldReplies, unanswered.
};
