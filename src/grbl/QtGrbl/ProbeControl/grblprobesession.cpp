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

#include "grblprobesession.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace QtGrbl {

bool ProbeSettings::valid() const
{
    const double x = rect.x();
    const double y = rect.y();
    const double width = rect.width();
    const double height = rect.height();
    const double clearance = safeZ;
    const double depth = probeDepth;
    const double feed = feedRate;
    const int columns = size.columns;
    const int rows = size.rows;
    HeightMap validator;
    return validator.setRect({ x, y, width, height }) && validator.setSize({ columns, rows })
        && !Numeric::format(x).isEmpty() && !Numeric::format(y).isEmpty()
        && !Numeric::format(x + width).isEmpty() && !Numeric::format(y + height).isEmpty()
        && !Numeric::format(clearance).isEmpty() && !Numeric::format(depth).isEmpty()
        && !(width / (columns - 1) < 0.000001) && !(height / (rows - 1) < 0.000001)
        && !(clearance - depth < 0.000001) && std::isfinite(feed) && !(feed < 0.000001)
        && !(feed > 1e9) && clearance > depth && !((clearance - depth) / feed * 60 + 15 > 86400);
}

GrblProbeSession::GrblProbeSession(QObject *parent) : ProbeSession(parent), m_timeout(this)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { abort(tr("Probe command timed out")); });
}

void GrblProbeSession::setError(const QString &error)
{
    // Announced even when unchanged: GrblProbeController shows errors of its
    // own between them.
    m_error = error;
    emit errorChanged(m_error);
}

void GrblProbeSession::setSamples(int samples)
{
    if (m_samples != samples) {
        m_samples = samples;
        emit samplesChanged(m_samples);
    }
}

void GrblProbeSession::setSession(Session session)
{
    m_session = session;
    m_receivedProbe = false;
}

void GrblProbeSession::dropRebind()
{
    if (std::exchange(m_rebindPending, false))
        emit rebindPendingChanged(false);
}

void GrblProbeSession::setZeroReference(const ProbeZeroReference &reference)
{
    dropRebind();
    if (!std::isfinite(reference.machineZ) || !std::isfinite(reference.machineXY.x())
        || !std::isfinite(reference.machineXY.y())) {
        forgetZero();
        return;
    }
    m_zeroReference = reference;
    m_zeroFound = true;
    emit zeroReferenceChanged(true, m_zeroReference);
}

void GrblProbeSession::forgetZero()
{
    dropRebind();
    if (std::exchange(m_zeroFound, false))
        emit zeroReferenceChanged(false, m_zeroReference);
}

void GrblProbeSession::setCompensation(bool enabled, const StoredHeightMap &map)
{
    dropRebind();
    if (enabled && (busy() || !map.map.isValid()))
        return;
    if (enabled)
        m_compensation = map;
    else
        m_compensation = { };
    if (std::exchange(m_compensating, enabled) != enabled)
        emit compensationChanged(enabled);
}

// The setup line's M5 stops a spindle without waiting for it to spin down
// (GRBL has no spin-down delay), and nothing stops the coolant: probing then
// would touch the plate with a turning tool, or under coolant. Refuse instead.
bool GrblProbeSession::accessoriesOff(const MachineSnapshot &context)
{
    if (!context.spindleOn && !context.coolantOn)
        return true;
    setError(tr("Stop the spindle and coolant before probing"));
    return false;
}

bool GrblProbeSession::begin(const ProbeSettings &settings, const MachineSnapshot &context)
{
    if (busy() || !context.ready())
        return false;
    if (!accessoriesOff(context))
        return false;
    if (!settings.valid()) {
        setError(tr("Invalid probing configuration: finite bounds, 2+ points per axis, positive "
                    "feed, and clearance above depth are required"));
        return false;
    }
    // Clearance and depth are work Z: they mean something only against a
    // zero found on this surface.
    if (!m_zeroFound) {
        setError(tr("Run Find Z 0 before probing the grid"));
        return false;
    }
    // A G10/G92/G43.1 from the console, a job or a startup line, another
    // G54-G59, or a reset (it clears G92 and the tool length offset) moved
    // the zero since: compare the offsets GRBL reports now.
    if (context.coordinateSystem != m_zeroReference.coordinateSystem
        || !(std::abs(context.offset[2] - m_zeroReference.machineZ)
             <= context.positionTolerance(2))) {
        forgetZero();
        setError(tr("The work Z zero changed since Find Z 0; run Find Z 0 again"));
        return false;
    }
    // Work Z 0 is the Find Z 0 surface: rapids must stay above what the
    // check accepts, and the check must be able to reach down to it.
    const double margin = ZeroCheckTolerance + context.positionTolerance(2);
    if (!(settings.safeZ > margin) || !(settings.probeDepth < -margin)) {
        setError(tr("Clearance must be above Z %1 mm and depth below Z -%1 mm: work Z 0 is "
                    "the surface Find Z 0 touched")
                     .arg(margin, 0, 'f', 3));
        return false;
    }
    const QPointF check(m_zeroReference.machineXY.x() - context.offset[0],
                        m_zeroReference.machineXY.y() - context.offset[1]);
    if (Numeric::format(check.x()).isEmpty() || Numeric::format(check.y()).isEmpty()) {
        setError(tr("Invalid Find Z 0 position"));
        return false;
    }
    // Raising to clearance must never start by moving down into the workpiece.
    if (context.position[2] > settings.safeZ + context.positionTolerance(2)) {
        setError(tr("Clearance is below the current work Z; choose a higher clearance"));
        return false;
    }
    HeightMap scan;
    if (!scan.setRect(settings.rect) || !scan.setSize(settings.size)) {
        setError(tr("Invalid scan grid"));
        return false;
    }
    // The map this scan makes replaces the old one.
    setCompensation(false);
    m_scan = std::move(scan);
    m_settings = settings;
    m_context = context;
    m_checkFailure.clear();
    m_zeroCheckPosition = check;
    setSession(Session::ZeroCheck);
    emit scanStarted();
    emit busyChanged(true, false);
    m_samples = -1; // Announced even when it was 0 already.
    setSamples(0);
    setError({ });
    request("G21 G90 G94 M5", Phase::Setup);
    return true;
}

bool GrblProbeSession::beginFindZero(const ProbeSettings &settings, const MachineSnapshot &context)
{
    if (busy())
        return false;
    if (!context.ready()) {
        setError(tr("A complete, idle machine snapshot is required"));
        return false;
    }
    if (!accessoriesOff(context))
        return false;
    for (int i = 0; i < 3; ++i)
        m_zeroStart[i] = context.machine(i);
    if (!Numeric::finite(m_zeroStart)) {
        setError(tr("Invalid machine position"));
        return false;
    }
    double travel = settings.zeroDistance;
    // From a saved position: down to the approach height first, and the probe
    // no lower than the bottom.
    if (!std::isnan(settings.approachZ)) {
        if (!std::isfinite(settings.approachZ) || !std::isfinite(settings.bottomZ)
            || !(settings.approachZ > settings.bottomZ)
            || !(settings.approachFeed >= 0.000001 && settings.approachFeed <= 1e9)) {
            setError(tr("Invalid Find Z 0 approach"));
            return false;
        }
        // Still above the entry: the GUI checked a report that may be one
        // behind (a jog it had not seen); this snapshot is fresh. The descent
        // stops on contact, but only straight down from here is planned.
        const double expected[2] = { settings.approachXY.x(), settings.approachXY.y() };
        for (int axis = 0; axis < 2; ++axis) {
            if (!context.machineAt(axis, expected[axis])) {
                setError(tr("The machine moved away from the saved position"));
                return false;
            }
        }
        // Descending only: the tool must not rise from where it was put.
        if (settings.approachZ > m_zeroStart[2] + context.positionTolerance(2)) {
            setError(tr("The approach height is above the current Z"));
            return false;
        }
        m_zeroStart[2] = settings.approachZ;
    }
    // GRBL checks every target against the soft limits, the probe's and the
    // return's, and one outside them raises ALARM:2 and resets: stop short of
    // the Z limit, and return no higher than machine Z 0.
    double top = context.machine(2);
    if (context.softLimits && context.maxTravel[2] > 0) {
        if (m_zeroStart[2] > context.positionTolerance(2)) {
            setError(tr("The current Z is above the soft limits"));
            return false;
        }
        m_zeroStart[2] = std::min(m_zeroStart[2], 0.0);
        top = std::min(top, 0.0);
        travel = std::min(travel,
                          m_zeroStart[2] + context.maxTravel[2] - context.positionTolerance(2));
    }
    // No lower than the bottom, from the start the descent ends at.
    if (!std::isnan(settings.approachZ))
        travel = std::min(travel, m_zeroStart[2] - settings.bottomZ);
    if (!(travel >= 0.001)) {
        setError(tr("No Z travel left below the current position within the soft limits"));
        return false;
    }
    // As GrblProbeController's setters bound them; NaN fails every check.
    if (Numeric::format(travel).isEmpty() || Numeric::format(m_zeroStart[2]).isEmpty()
        || Numeric::format(top).isEmpty() || Numeric::format(settings.safeZ).isEmpty()
        || !(std::isfinite(settings.safeZ) && std::abs(settings.safeZ) <= 1e9)
        // The contact is never above the start (beyond the tolerance) and
        // the plate is not negative: this bounds the retract.
        || Numeric::format(m_zeroStart[2] + context.positionTolerance(2) + settings.safeZ).isEmpty()
        || (!std::isnan(settings.ceilingZ) && !std::isfinite(settings.ceilingZ))
        || !(settings.feedRate >= 0.000001 && settings.feedRate <= 1e9)
        || !(settings.plateThickness >= 0 && settings.plateThickness <= 1000)
        || !(travel / settings.feedRate * 60 + 15 <= 86400)) {
        setError(tr("Invalid Find Z 0 configuration"));
        return false;
    }
    // Retracting to clearance must lift off the contact rather than drive
    // into the plate or workpiece.
    const QString clearanceError = Numeric::clearanceError(settings.safeZ, settings.plateThickness);
    if (!clearanceError.isEmpty()) {
        setError(clearanceError);
        return false;
    }
    if (!std::isnan(settings.approachZ)
        && !(zeroDescent(context) / settings.approachFeed * 60 + 15 <= 86400)) {
        setError(tr("Invalid Find Z 0 approach"));
        return false;
    }
    m_settings = settings;
    m_context = context;
    m_zeroTravel = travel;
    m_zeroTop = top;
    m_checkFailure.clear();
    dropRebind();
    setSession(Session::FindZero);
    emit busyChanged(true, true);
    setError({ });
    // Like the scan: never touch the work with a spinning tool.
    request("G21 G90 G94 M5", Phase::ZeroSetup);
    return true;
}

// "[PRB:x,y,z(,more axes):result]": one value per axis of the connected
// machine (the snapshot's axis count), X, Y and Z kept.
bool GrblProbeSession::probeHit(const QByteArray &line, Numeric::Position &hit) const
{
    return Numeric::axes(line.mid(5, line.size() - 8), m_context.axisCount, hit,
                         m_context.reportScale);
}

bool GrblProbeSession::zeroContact(const QByteArray &line)
{
    Numeric::Position hit;
    if (!probeHit(line, hit) || !Numeric::finite(hit)) {
        abort(tr("Malformed probe coordinates"));
        return false;
    }
    const double toleranceZ = m_context.positionTolerance(2);
    // A straight move down from the start: XY unchanged, Z within its travel.
    if (std::abs(hit[0] - m_zeroStart[0]) > m_context.positionTolerance(0)
        || std::abs(hit[1] - m_zeroStart[1]) > m_context.positionTolerance(1)
        || hit[2] > m_zeroStart[2] + toleranceZ
        || hit[2] < m_zeroStart[2] - m_zeroTravel - toleranceZ) {
        abort(tr("Probe result is outside the expected position/travel"));
        return false;
    }
    m_zeroHit = hit;
    return true;
}

double GrblProbeSession::zeroDescent(const MachineSnapshot &context) const
{
    return std::max(0.0, context.machine(2) - m_zeroStart[2]);
}

void GrblProbeSession::zeroFinished()
{
    switch (m_phase) {
    case Phase::ZeroSetup: {
        // GRBL refuses a probe to where it is (error:37): at the approach
        // height already (an approach capped at the top), probe from here.
        if (!zeroApproach() || !(zeroDescent(m_context) > m_context.positionTolerance(2))) {
            requestZeroProbe();
            break;
        }
        // A probe toward the approach height that does not fail without
        // contact (G38.3): anything that rose since the position was saved
        // stops it. G53 takes only G0/G1, so in work Z (WPos = MPos - WCS -
        // G92 - TLO, the snapshot's offset). GRBL syncs probing: its ok comes
        // once the descent is over, so no G4 P0 is needed.
        const auto approach = Numeric::format(m_zeroStart[2] - m_context.offset[2]);
        const auto feed = Numeric::format(m_settings.approachFeed);
        if (approach.isEmpty() || feed.isEmpty()) {
            abort(tr("Invalid Find Z 0 approach"));
            return;
        }
        m_receivedProbe = false;
        request("G90 G38.3 Z" + approach + " F" + feed, Phase::ZeroApproach);
        break;
    }
    case Phase::ZeroApproach: {
        // G38.3 always reports, contact or not, before its ok.
        if (!m_receivedProbe) {
            abort(tr("Probe acknowledged without a probe report"));
            return;
        }
        if (m_checkFailure.isEmpty()) {
            requestZeroProbe();
            break;
        }
        // Touched on the way down: GRBL is idle after a probe, so no hold or
        // reset; back up to where the descent started, then restore.
        const auto top = Numeric::format(m_zeroTop);
        if (top.isEmpty()) {
            abort(tr("Invalid Find Z 0 approach"));
            return;
        }
        request("G90 G53 G0 Z" + top, Phase::ZeroRetract);
        break;
    }
    case Phase::ZeroProbe: {
        if (!m_receivedProbe) {
            abort(tr("Probe acknowledged without a successful contact report"));
            return;
        }
        // Retract to the probe clearance (work Z = safeZ) above the new work
        // Z 0, no higher than a height known to be clear: from a saved
        // position, the envelope top the descent started at; when homed, the
        // envelope top (off the Z-top switch, which sits at machine Z 0 after
        // the $27 pull-off), unless the run started higher; under soft
        // limits, machine Z 0, so GRBL never raises ALARM:2 before the zero
        // is stored.
        m_zeroRetractZ = m_zeroHit[2] - m_settings.plateThickness + m_settings.safeZ;
        if (zeroApproach())
            m_zeroRetractZ = std::min(m_zeroRetractZ, m_zeroTop);
        if (std::isfinite(m_settings.ceilingZ))
            m_zeroRetractZ = std::min(m_zeroRetractZ, std::max(m_zeroTop, m_settings.ceilingZ));
        if (m_context.softLimits && m_context.maxTravel[2] > 0)
            m_zeroRetractZ = std::min(m_zeroRetractZ, 0.0);
        const auto retract = Numeric::format(m_zeroRetractZ);
        if (retract.isEmpty()) {
            abort(tr("Invalid Find Z 0 result"));
            return;
        }
        request("G90 G53 G0 Z" + retract, Phase::ZeroRetract);
        break;
    }
    case Phase::ZeroRetract:
        request("G4 P0", Phase::ZeroRetractReady);
        break;
    case Phase::ZeroRetractReady: {
        if (!m_checkFailure.isEmpty()) {
            request(m_context.restoreModes(), Phase::ZeroRestore);
            break;
        }
        // WPos = MPos - WCS - G92 - TLO: put the zero in the active WCS
        // (EEPROM), from the contact the report gives, not from where the
        // machine stopped after it.
        const auto zero = Numeric::format(m_zeroHit[2] - m_context.toolLengthOffset
                                          - m_settings.plateThickness);
        if (zero.isEmpty()) {
            abort(tr("Invalid Find Z 0 result"));
            return;
        }
        request("G10 L2 P0 Z" + zero, Phase::ZeroWcs);
        break;
    }
    case Phase::ZeroWcs:
        // A soft reset (any stop or cancel) clears G92 and would move this
        // zero by its Z: move it into the WCS too. At the retract height,
        // G92 Z<work Z without G92> leaves G92 Z at 0.
        if (m_context.g92Offset()[2] != 0) {
            const auto workZ = Numeric::format(m_zeroRetractZ - m_zeroHit[2]
                                               + m_settings.plateThickness);
            if (workZ.isEmpty()) {
                abort(tr("Invalid Find Z 0 result"));
                return;
            }
            request("G92 Z" + workZ, Phase::ZeroG92);
            break;
        }
        Q_FALLTHROUGH();
    case Phase::ZeroG92:
        request(m_context.restoreModes(), Phase::ZeroRestore);
        break;
    case Phase::ZeroRestore:
        if (!m_checkFailure.isEmpty()) {
            endSession();
            setError(std::exchange(m_checkFailure, { }));
            emit busyChanged(false, false);
            emit endedWithError();
            break;
        }
        endSession();
        // G92 Z is 0 now (ZeroWcs), so the total Z offset is the zero's
        // machine Z: WCS (contact - TLO - plate) + TLO.
        setZeroReference({ m_context.coordinateSystem, m_zeroHit[2] - m_settings.plateThickness,
                           QPointF(m_zeroHit[0], m_zeroHit[1]) });
        emit busyChanged(false, false);
        emit zeroSet();
        break;
    default:
        abort(tr("Unexpected command acknowledgement during probing"));
        break;
    }
}

void GrblProbeSession::requestZeroProbe()
{
    m_receivedProbe = false;
    // Relative: the old zero may be anything, which is why it is found.
    const auto travel = Numeric::format(m_zeroTravel);
    const auto feed = Numeric::format(m_settings.feedRate);
    if (travel.isEmpty() || feed.isEmpty()) {
        abort(tr("Invalid Find Z 0 configuration"));
        return;
    }
    request("G91 G38.2 Z-" + travel + " F" + feed, Phase::ZeroProbe);
}

void GrblProbeSession::request(const QByteArray &command, Phase phase)
{
    m_phase = phase;
    m_pending = command;
    // G38.2 acknowledgement is delayed until the probe motion completes.
    const double seconds = phase == Phase::Probe
            ? (m_settings.safeZ - m_settings.probeDepth) / m_settings.feedRate * 60 + 15
        : phase == Phase::ZeroProbe ? m_zeroTravel / m_settings.feedRate * 60 + 15
        // The descent's ok waits for it, at the jog feed.
        : phase == Phase::ZeroApproach
            ? std::max(300.0, zeroDescent(m_context) / m_settings.approachFeed * 60 + 15)
            : 300;
    if (!std::isfinite(seconds) || seconds > 86400) {
        abort(tr("Probe travel time exceeds 24 hours"));
        return;
    }
    // Held, it starts when the hold ends.
    m_timeout.start(int(std::max(15.0, seconds) * 1000));
    emit commandRequested(command);
}

QPointF GrblProbeSession::scanPosition() const
{
    if (m_session == Session::ZeroCheck)
        return m_zeroCheckPosition;
    const int columns = m_settings.size.columns;
    const int row = m_samples / columns;
    const int offset = m_samples % columns;
    return m_scan.position(row % 2 ? columns - 1 - offset : offset, row);
}

void GrblProbeSession::retract()
{
    request("G0 Z" + Numeric::format(m_settings.safeZ), Phase::Retract);
}

void GrblProbeSession::receiveResponse(const GrblResponse &reply)
{
    if (!busy())
        return;
    using Kind = GrblResponse::Kind;
    if (reply.is(Kind::Alarm) || reply.is(Kind::Error) || reply.is(Kind::Banner)) {
        abort(tr("Controller interrupted probing: %1").arg(QString::fromLatin1(reply.line())));
        return;
    }
    if (!reply.is(Kind::Probe))
        return;
    const auto line = reply.line().toByteArray();
    // Parameter queries contain old PRB records too; only a pending G38.2
    // (or the descent's G38.3) owns one.
    if ((m_phase != Phase::Probe && m_phase != Phase::ZeroProbe && m_phase != Phase::ZeroApproach)
        || m_pending.isEmpty())
        return;
    // The descent's report: :0 reached the approach height, :1 touched
    // something on the way. Never the Find Z 0 contact.
    if (m_phase == Phase::ZeroApproach) {
        if (m_receivedProbe || !(line.endsWith(":0]") || line.endsWith(":1]"))) {
            abort(tr("Probe failed or duplicate result received"));
            return;
        }
        m_receivedProbe = true;
        if (line.endsWith(":1]")) {
            m_checkFailure = tr("Something is in the way above the saved position; the descent "
                                "stopped on contact");
        }
        return;
    }
    if (m_receivedProbe || !line.endsWith(":1]")) {
        abort(tr("Probe failed or duplicate result received"));
        return;
    }
    if (m_phase == Phase::ZeroProbe) {
        m_receivedProbe = zeroContact(line);
        return;
    }
    Numeric::Position hit;
    if (!probeHit(line, hit)) {
        abort(tr("Malformed probe coordinates"));
        return;
    }
    for (int i = 0; i < 3; ++i)
        hit[i] -= m_context.offset[i];
    const auto expected = scanPosition();
    // GRBL moves to the nearest whole step, so XY may be off by half a step.
    const double toleranceZ = m_context.positionTolerance(2);
    if (!Numeric::finite(hit) || std::abs(hit[0] - expected.x()) > m_context.positionTolerance(0)
        || std::abs(hit[1] - expected.y()) > m_context.positionTolerance(1)
        || hit[2] < m_settings.probeDepth - toleranceZ
        || hit[2] > m_settings.safeZ + toleranceZ) {
        abort(tr("Probe result is outside the expected position/travel"));
        return;
    }
    m_probeZ = hit[2];
    m_receivedProbe = true;
}

void GrblProbeSession::commandFinished(const QByteArray &command, bool success)
{
    if (!busy())
        return;
    if (command.trimmed() != m_pending) {
        abort(tr("Unexpected command acknowledgement during probing"));
        return;
    }
    m_timeout.stop();
    m_pending.clear();
    if (!success) {
        abort(tr("Controller rejected a probe command"));
        return;
    }
    if (m_session == Session::FindZero) {
        zeroFinished();
        return;
    }
    const auto &size = m_settings.size;
    switch (m_phase) {
    case Phase::Setup:
        retract();
        break;
    case Phase::Retract:
        request("G4 P0", Phase::RetractReady);
        break;
    case Phase::RetractReady:
        if (!m_checkFailure.isEmpty() || m_samples == size.columns * size.rows) {
            request(m_context.restoreModes(), Phase::Restore);
        } else {
            const auto p = scanPosition();
            request("G0 X" + Numeric::format(p.x()) + " Y" + Numeric::format(p.y()),
                    Phase::Position);
        }
        break;
    case Phase::Position:
        request("G4 P0", Phase::ProbeReady);
        break;
    case Phase::ProbeReady:
        m_receivedProbe = false;
        request("G38.2 Z" + Numeric::format(m_settings.probeDepth) + " F"
                        + Numeric::format(m_settings.feedRate),
                Phase::Probe);
        break;
    case Phase::Probe: {
        if (!m_receivedProbe) {
            abort(tr("Probe acknowledged without a successful contact report"));
            return;
        }
        if (m_session == Session::ZeroCheck) {
            // The surface under the Find Z 0 spot is work Z 0. Off by more,
            // the zero is stale (another bit, lost steps) or the plate is
            // still in place. Nothing goes into the map.
            // GRBL has stopped and acknowledged the probe: no hold or
            // reset (which would clear G92 and the tool length offset), just
            // back to clearance and the modes as they were.
            if (!(std::abs(m_probeZ) <= ZeroCheckTolerance + m_context.positionTolerance(2))) {
                m_checkFailure = tr("Z zero check failed: the Find Z 0 spot reads Z %1 mm "
                                    "instead of 0. Remove the probe plate if it is still in "
                                    "place, or run Find Z 0 again")
                                         .arg(m_probeZ, 0, 'f', 3);
            } else {
                m_session = Session::Scan;
            }
            retract();
            break;
        }
        const int row = m_samples / size.columns;
        const int offset = m_samples % size.columns;
        if (!m_scan.setVertexHeight(row % 2 ? size.columns - 1 - offset : offset, row,
                                    m_probeZ)) {
            abort(tr("Invalid probe height"));
            return;
        }
        setSamples(m_samples + 1);
        retract();
        break;
    }
    case Phase::Restore: {
        if (!m_checkFailure.isEmpty()) {
            endSession();
            m_scan.clear();
            setError(std::exchange(m_checkFailure, { }));
            emit busyChanged(false, false);
            emit endedWithError();
            break;
        }
        endSession();
        emit busyChanged(false, false);
        StoredHeightMap map{ std::exchange(m_scan, { }), m_context, 0 };
        map.zero = m_zeroReference;
        emit scanCompleted(map);
        setCompensation(true, map);
        emit completed();
        break;
    }
    default: // The Find Z 0 phases, handled in zeroFinished().
        break;
    }
}

void GrblProbeSession::holdReported()
{
    if (m_timeout.isActive())
        m_timeout.start();
}

void GrblProbeSession::endSession()
{
    m_session = Session::None;
    m_timeout.stop();
    m_pending.clear();
}

void GrblProbeSession::abort(const QString &reason)
{
    if (!busy()) {
        setError(reason);
        return;
    }
    const bool findingZero = this->findingZero();
    m_checkFailure.clear();
    endSession();
    // Find Z 0 leaves the map, its progress and compensation as they were.
    if (!findingZero) {
        m_scan.clear();
        setSamples(0); // A cancelled scan leaves no usable map.
    }
    setError(reason);
    emit busyChanged(false, false);
    emit abortRequested();
}


// Design §5.8: a pending re-bind is accepted only at the map's own zero.
bool GrblProbeSession::matchCompensation(const MachineSnapshot &context)
{
    if (!m_rebindPending)
        return compensationMatches(context);
    auto expected = m_compensation.context;
    expected.offset[2] = context.offset[2];
    if (!m_compensating || !probeContextMatches(expected, context)
        || !(std::abs(context.offset[2] - m_zeroReference.machineZ)
             <= context.positionTolerance(2)))
        return false;
    m_compensation.context.offset[2] = context.offset[2];
    m_compensation.zero = m_zeroReference;
    m_rebindPending = false;
    emit compensationRebound(m_compensation);
    emit rebindPendingChanged(false);
    return true;
}

// Design §5.8: re-bind only from the spot the height map was made from.
void GrblProbeSession::rebindCompensation(const StoredHeightMap &map)
{
    if (!m_zeroFound || !map.zero
        || !probeZeroRebindable(m_zeroReference, *map.zero)) {
        setError(tr("Find Z 0 at the spot the height map was made from before "
                    "re-binding it"));
        return;
    }
    setCompensation(true, map);
    if (!m_compensating) {
        setError(tr("The height map cannot be re-bound now"));
        return;
    }
    m_rebindPending = true;
    emit rebindPendingChanged(true);
}

} // namespace QtGrbl
