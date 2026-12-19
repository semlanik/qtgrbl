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
#include "grblmachinesnapshot.h"
#include "grblprobecontroller.h"
#include "grblprobesession.h"
#include <QRegularExpression>
#include <cmath>

namespace QtGrbl {
class GrblFamilyBackend;
class GrblSerial;
} // namespace QtGrbl

namespace TestSupport {
// A probe controller with its own session in this thread, driven as
// GrblEngine drives the session: the operation's settings are the
// controller's, and the test plays GRBL.
class ProbeHarness : public QtGrbl::GrblProbeController
{
public:
    ProbeHarness() { attach(&m_session); }
    QtGrbl::GrblProbeSession *session() { return &m_session; }
    bool begin(const QtGrbl::MachineSnapshot &context)
    {
        return m_session.begin(settings(), context);
    }
    bool beginFindZero(const QtGrbl::MachineSnapshot &context)
    {
        return m_session.beginFindZero(settings(), context);
    }
    void receiveResponse(const QByteArray &response) { m_session.receiveResponse(response); }
    void commandFinished(const QByteArray &command, bool success)
    {
        m_session.commandFinished(command, success);
    }
    void abort(const QString &reason) { m_session.abort(reason); }

private:
    QtGrbl::GrblProbeSession m_session;
};
// The host's backend when it is the GRBL family's, else nullptr. Templates over the
// MachineBackendHost, so suites without the backend's headers can include this file; a
// caller includes grblfamilybackend.h and machinebackendhost.h.
template<typename Host>
QtGrbl::GrblFamilyBackend *familyBackend(const Host &host)
{
    return qobject_cast<QtGrbl::GrblFamilyBackend *>(host.backend());
}
// The transport of the host's GRBL family backend, else nullptr.
template<typename Host>
QtGrbl::GrblSerial *serial(const Host &host)
{
    auto *backend = familyBackend(host);
    return backend ? backend->serial() : nullptr;
}
inline QByteArray number(double value)
{
    return QByteArray::number(value, 'g', 17);
}
inline QtGrbl::MachineSnapshot snapshot(QtGrbl::Numeric::Position position = { 0, 0, 5 },
                                        bool inches = false,
                                        QByteArray modes = "G0 G54 G17 G21 G90 G94",
                                        double feed = 120,
                                        QByteArray accessories = "M5 M9")
{
    QtGrbl::MachineSnapshot state;
    const double scale = inches ? 25.4 : 1;
    state.consume(inches ? "$13=1" : "$13=0");
    state.consume("[GC:" + modes + " " + accessories + " T0 F" + number(feed / scale) + " S0]");
    QtGrbl::Numeric::Position offset{ 10.123, -20.765, 30.125 };
    state.consume("[G54:" + number(offset[0] / scale) + "," + number(offset[1] / scale) + ","
                  + number(offset[2] / scale) + "]");
    state.consume("[G92:0,0,0]");
    state.consume("[TLO:0]");
    state.consume("<Idle|MPos:" + number((position[0] + offset[0]) / scale) + ","
                  + number((position[1] + offset[1]) / scale) + ","
                  + number((position[2] + offset[2]) / scale) + ">");
    return state;
}
inline double word(const QByteArray &line, char letter, double fallback = 0)
{
    const QRegularExpression expression(QString("%1([+-]?[0-9.]+)").arg(QChar(letter)));
    const auto match = expression.match(QString::fromLatin1(line));
    return match.hasMatch() ? match.captured(1).toDouble() : fallback;
}
inline bool near(double a, double b, double tolerance = 1e-10)
{
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tolerance;
}
inline double plane(double x, double y)
{
    return 0.123456789012345 + 0.1 * x + 0.2 * y;
}
// Work X where plane() is 0 (at Y 0): a Find Z 0 there makes the scan's zero
// check read Z 0 on every simulated surface that follows plane().
inline constexpr double ZeroCheckX = -0.123456789012345 / 0.1;
// As a successful Find Z 0 at work (ZeroCheckX, 0) leaves it, for a machine
// whose total offset (WCS + G92 + TLO, mm) is `offset`.
inline void foundZero(QtGrbl::GrblProbeController &probe, const QtGrbl::Numeric::Position &offset,
                      int coordinateSystem = 54)
{
    probe.setZeroReference(
            { coordinateSystem, offset[2], QPointF(ZeroCheckX + offset[0], offset[1]) });
}
inline void foundZero(QtGrbl::GrblProbeController &probe, const QtGrbl::MachineSnapshot &state)
{
    foundZero(probe, state.offset, state.coordinateSystem);
}
// Finds the zero first unless the test already did.
inline bool completeScan(ProbeHarness &probe, const QtGrbl::MachineSnapshot &state,
                         QByteArrayList *transcript = nullptr)
{
    QByteArrayList requests;
    const auto connection = QObject::connect(probe.session(),
                                             &QtGrbl::GrblProbeSession::commandRequested,
                                             &probe, [&](const QByteArray &command) {
                                                 requests.append(command);
                                             });
    if (!probe.zeroFound())
        foundZero(probe, state);
    bool started = probe.begin(state);
    double x = state.position[0];
    double y = state.position[1];
    int next = 0;
    while (probe.busy() && next < requests.size() && next < 10000) {
        const auto command = requests[next++];
        if (command.startsWith("G0 X")) {
            x = word(command, 'X');
            y = word(command, 'Y');
        }
        if (command.startsWith("G38.2")) {
            probe.receiveResponse("[PRB:" + number((x + state.offset[0]) / state.reportScale) + ","
                                  + number((y + state.offset[1]) / state.reportScale) + ","
                                  + number((plane(x, y) + state.offset[2]) / state.reportScale)
                                  + ":1]");
        }
        probe.commandFinished(command, true);
    }
    QObject::disconnect(connection);
    if (transcript)
        *transcript = requests;
    return started && !probe.busy() && probe.hasMap();
}
inline QtGrbl::HeightMap map(QRectF rect = { 0, 0, 4, 4 }, QtGrbl::GridSize size = { 3, 3 },
                             bool flat = false)
{
    QtGrbl::HeightMap result;
    result.setRect(rect);
    result.setSize(size);
    for (int row = 0; row < size.rows; ++row)
        for (int column = 0; column < size.columns; ++column) {
            const auto p = result.position(column, row);
            result.setVertexHeight(column, row, flat ? 0 : plane(p.x(), p.y()));
        }
    return result;
}
} // namespace TestSupport
