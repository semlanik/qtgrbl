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

#include "grblheightmap.h"
#include "grblheightmapstore.h"
#include "grblmachinesnapshot.h"
#include "grblresponse.h"

#include <QObject>
#include <QtNumeric>
#include <QTimer>
#include <QPointF>
#include <QRectF>

#include <cmath>

namespace QtGrbl {

// What a successful Find Z 0 left, in machine coordinates (mm): the active
// coordinate system, the machine Z of the new work Z 0 (contact minus plate
// thickness, with G92 Z at 0) and the contact's XY.
struct ProbeZeroReference
{
    int coordinateSystem = 54;
    double machineZ = 0;
    QPointF machineXY;
};

// The probing configuration a session runs with: GrblProbeController's
// values, copied when the operation starts.
struct ProbeSettings
{
    QRectF rect{ 0, 0, 10, 10 };
    GridSize size{ 3, 3 };
    double safeZ = 5;
    double probeDepth = -1;
    double feedRate = 100;
    double plateThickness = 0;
    double zeroDistance = 10;
    // Find Z 0 from a saved position (GrblEngine::findZeroAtPosition()), in
    // machine mm: descend to approachZ at approachFeed (mm/min) first, as a
    // probe that stops on contact (G38.3), then probe no lower than bottomZ.
    // NaN: Find Z 0 starts at the current height, as it always did. approachXY
    // is the machine XY the descent was planned above; the snapshot must match
    // it.
    QPointF approachXY{ qQNaN(), qQNaN() };
    double approachZ = qQNaN();
    double bottomZ = qQNaN();
    double approachFeed = 0;
    // Machine Z (mm) Find Z 0 retracts no higher than, unless it started
    // higher: the top of the jog envelope (GrblJogController::zLowerLimit(),
    // off the Z-top switch) when homed with the limits known; NaN otherwise.
    // GrblEngine::findZero() sets it; from a saved position the start (that
    // top) already caps the retract.
    double ceilingZ = qQNaN();
    // A grid scan can run with these: finite bounds, 2+ points per axis, a
    // positive feed and clearance above depth.
    bool valid() const;
};

// Whether a map probed against mapContext applies to a machine in context:
// the same coordinate system, report units and offsets.
bool probeContextMatches(const MachineSnapshot &mapContext, const MachineSnapshot &context);

// Runs probing against GRBL: the grid scan (which checks the found zero
// first) and Find Z 0, one command at a time, with their deadlines. It also
// holds what those runs leave that later commands depend on: the found Z
// zero and the height map that compensates jobs. It lives beside the
// transport (GrblController); GrblProbeController shows its state in QML and
// asks it for changes.
class GrblProbeSession : public QObject
{
    Q_OBJECT
public:
    // The scan re-probes the Find Z 0 spot first and aborts if it reads
    // further than this (plus report and step rounding) from work Z 0.
    static constexpr double ZeroCheckTolerance = 0.1;

    explicit GrblProbeSession(QObject *parent = nullptr);

    bool busy() const { return m_session != Session::None; }
    bool findingZero() const { return m_session == Session::FindZero; }
    QString error() const { return m_error; }
    int samples() const { return m_samples; }

    bool zeroFound() const { return m_zeroFound; }
    // A non-finite reference forgets the zero instead.
    void setZeroReference(const ProbeZeroReference &reference);
    // The position or the offsets may have changed: disconnect, reboot,
    // homing, an alarm that loses position.
    void forgetZero();

    // The map jobs are compensated with, while compensating().
    bool compensating() const { return m_compensating; }
    const StoredHeightMap &compensation() const { return m_compensation; }
    // Off at any time; on only with a valid map and no session running.
    void setCompensation(bool enabled, const QtGrbl::StoredHeightMap &map = { });
    bool compensationMatches(const MachineSnapshot &context) const
    {
        return m_compensating && probeContextMatches(m_compensation.context, context);
    }

    // Requires zeroFound(), a snapshot whose coordinate system and total Z
    // offset still match it, clearance above and depth below the check's
    // tolerance; probes the Find Z 0 spot before the grid. Turns
    // compensation off: the map it makes replaces the old one.
    bool begin(const ProbeSettings &settings, const MachineSnapshot &context);
    // Starts Find Z 0 at the current XY; from settings.approachZ when it is
    // not NaN (only downward; a contact on the way ends it, back where it
    // started, through endedWithError()). Leaves the height map and compensation alone;
    // the new offset makes compensationMatches() fail for a map probed
    // against the old one.
    bool beginFindZero(const ProbeSettings &settings, const MachineSnapshot &context);
    void receiveResponse(const GrblResponse &reply);
    void receiveResponse(const QByteArray &response) { receiveResponse(GrblResponse(response)); }
    void commandFinished(const QByteArray &command, bool success);
    void abort(const QString &reason);
    // A status report shows GRBL held (feed hold, safety door), where nothing
    // completes: the command deadline starts over.
    void holdReported();

signals:
    void commandRequested(const QByteArray &command);
    void abortRequested();
    // The scan finished: scanCompleted() came first, and compensation is on.
    void completed();
    void zeroSet(); // Find Z 0 completed: the active WCS holds the new Z zero.
    // The session failed without stopping GRBL: the scan's zero check, or
    // Find Z 0's descent stopped on contact. The machine is back at clearance
    // (the scan) or where the descent started, with its modes restored; no
    // reset needed. error() says why; no map or zero was made.
    void endedWithError();

    // State for GrblProbeController.
    void busyChanged(bool busy, bool findingZero);
    void samplesChanged(int samples);
    void errorChanged(const QString &error);
    void scanStarted(); // The old map is dropped.
    void scanCompleted(const QtGrbl::StoredHeightMap &map);
    void zeroReferenceChanged(bool found, const QtGrbl::ProbeZeroReference &reference);
    void compensationChanged(bool enabled);

private:
    // What the session is doing. A grid scan first probes the Find Z 0
    // spot (ZeroCheck), then the grid (Scan); a failed check retracts and
    // restores the modes still in ZeroCheck.
    enum class Session : uint8_t { None, ZeroCheck, Scan, FindZero };
    enum class Phase {
        Setup,
        Retract,
        RetractReady,
        Position,
        ProbeReady,
        Probe,
        Restore,
        ZeroSetup,
        ZeroApproach, // The G38.3 descent to ProbeSettings::approachZ.
        ZeroProbe,
        ZeroRetract,
        ZeroRetractReady,
        ZeroWcs,
        ZeroG92,
        ZeroRestore
    };
    void setError(const QString &error);
    bool accessoriesOff(const MachineSnapshot &context);
    void setSamples(int samples);
    void setSession(Session session);
    void zeroFinished(); // Advances Find Z 0 after an ok.
    void requestZeroProbe(); // Find Z 0's G38.2, from where it starts.
    bool zeroContact(const QByteArray &line);
    bool zeroApproach() const { return !std::isnan(m_settings.approachZ); }
    // The approach descent from context's machine Z to m_zeroStart, mm.
    double zeroDescent(const MachineSnapshot &context) const;
    void request(const QByteArray &command, Phase phase);
    void retract();
    QPointF scanPosition() const; // The Find Z 0 spot while checking, else the grid point.
    // Ends the session; busy() turns false (busyChanged() is the caller's).
    void endSession();

    ProbeSettings m_settings;
    HeightMap m_scan;
    MachineSnapshot m_context;
    Session m_session = Session::None;
    bool m_zeroFound = false;
    // Set when the zero check fails, or Find Z 0's descent touches something:
    // retract, restore, then stop.
    QString m_checkFailure;
    ProbeZeroReference m_zeroReference;
    QPointF m_zeroCheckPosition; // Work XY of the Find Z 0 spot for this scan.
    double m_zeroTravel = 0; // This run's probe distance, after the soft-limit clamp.
    // Machine coordinates, mm. m_zeroTop: Z where the descent starts, and
    // where a contact during it retracts to. m_zeroRetractZ: Z Find Z 0
    // retracts to after contact (the probe clearance above the new work Z 0,
    // capped as zeroFinished() says).
    double m_zeroTop = 0;
    double m_zeroRetractZ = 0;
    Numeric::Position m_zeroStart{ };
    Numeric::Position m_zeroHit{ };
    double m_probeZ = 0;
    bool m_receivedProbe = false;
    int m_samples = 0;
    Phase m_phase = Phase::Setup;
    QByteArray m_pending;
    QString m_error;
    // The pending command's deadline, restarted by each held report
    // (holdReported()). A child: it moves with the session.
    QTimer m_timeout;
    StoredHeightMap m_compensation;
    bool m_compensating = false;
};

} // namespace QtGrbl
