/*
 * MIT License
 *
 * Copyright (c) 2025 Alexey Edelev <semlanik@gmail.com>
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

#include "grblprobecontroller.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace QtGrbl {
GrblProbeController::GrblProbeController(QObject *parent) : QObject(parent)
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, [this] { abort(tr("Probe command timed out")); });
}
void GrblProbeController::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}
void GrblProbeController::setEnabled(bool enabled)
{
    enabled = enabled && hasMap() && !busy();
    if (m_enabled != enabled) {
        m_enabled = enabled;
        emit enabledChanged();
    }
}
void GrblProbeController::invalidate()
{
    setEnabled(false);
    m_map.clear();
    emit mapChanged();
    resetProgress(); // Its samples belonged to the map just dropped.
}
void GrblProbeController::resetProgress()
{
    if (m_samples == 0)
        return;
    m_samples = 0;
    emit progressChanged();
}
void GrblProbeController::clear()
{
    if (busy())
        return;
    invalidate();
    m_samples = 0;
    emit progressChanged();
    setError({ });
}
void GrblProbeController::setDimentions(const QRectF &rect)
{
    if (busy() || rect == m_rect)
        return;
    HeightMap validator;
    if (!validator.setRect(rect)) {
        setError(tr("Map dimensions must be finite and positive"));
        return;
    }
    m_rect = rect;
    invalidate();
    emit dimentionsChanged();
}
void GrblProbeController::setGridSize(const GridSize &size)
{
    if (busy() || size == m_size)
        return;
    HeightMap validator;
    if (!validator.setSize(size)) {
        setError(tr("Grid requires at least 2 by 2 points and at most one million samples"));
        return;
    }
    m_size = size;
    invalidate();
    emit gridSizeChanged();
}
void GrblProbeController::setSafeZ(double value)
{
    if (!busy() && std::isfinite(value) && std::abs(value) <= 1e9) {
        m_safeZ = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setProbeDepth(double value)
{
    if (!busy() && std::isfinite(value) && std::abs(value) <= 1e9) {
        m_probeDepth = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setFeedRate(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0.000001 && value <= 1e9) {
        m_feedRate = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setMaximumSegmentLength(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0.001 && value <= 1000) {
        m_maximumSegmentLength = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setPlateThickness(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0 && value <= 1000) {
        m_plateThickness = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setZeroDistance(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0.001 && value <= 1000) {
        m_zeroDistance = value;
        emit configurationChanged();
    }
}
bool GrblProbeController::configure(double x, double y, double width, double height, int columns,
                                    int rows, double clearance, double depth, double feed)
{
    HeightMap validator;
    if (busy() || !validator.setRect({ x, y, width, height })
        || !validator.setSize({ columns, rows }) || Numeric::format(x).isEmpty()
        || Numeric::format(y).isEmpty() || Numeric::format(x + width).isEmpty()
        || Numeric::format(y + height).isEmpty() || Numeric::format(clearance).isEmpty()
        || Numeric::format(depth).isEmpty() || width / (columns - 1) < 0.000001
        || height / (rows - 1) < 0.000001 || clearance - depth < 0.000001 || !std::isfinite(feed)
        || feed < 0.000001 || feed > 1e9 || !(clearance > depth)
        || (clearance - depth) / feed * 60 + 15 > 86400) {
        setError(tr("Invalid probing configuration: finite bounds, 2+ points per axis, positive "
                    "feed, and clearance above depth are required"));
        return false;
    }
    setDimentions({ x, y, width, height });
    setGridSize({ columns, rows });
    setSafeZ(clearance);
    setProbeDepth(depth);
    setFeedRate(feed);
    setError({ });
    return true;
}
bool GrblProbeController::matches(const MachineSnapshot &context) const
{
    if (!hasMap() || !context.ready() || context.coordinateSystem != m_mapContext.coordinateSystem
        || context.reportScale != m_mapContext.reportScale)
        return false;
    double scale = 1;
    for (int i = 0; i < 3; ++i)
        scale = std::max({ scale, std::abs(context.offset[i]), std::abs(m_mapContext.offset[i]) });
    // Report quantization is for validating a probe hit, not permission to hide
    // a changed work offset. Same-format parameter reports should match to ULPs.
    return Numeric::close(context.offset, m_mapContext.offset,
                          64 * std::numeric_limits<double>::epsilon() * scale);
}
double GrblProbeController::translate(double x, double y, double z) const
{
    if (!enabled() || !std::isfinite(z))
        return std::numeric_limits<double>::quiet_NaN();
    const double corrected = z + m_map.interpolateBilinear(x, y) - m_referenceZ;
    return std::isfinite(corrected) ? corrected : std::numeric_limits<double>::quiet_NaN();
}
void GrblProbeController::setZeroReference(const ZeroReference &reference)
{
    if (!std::isfinite(reference.machineZ) || !std::isfinite(reference.machineXY.x())
        || !std::isfinite(reference.machineXY.y())) {
        forgetZero();
        return;
    }
    m_zeroReference = reference;
    if (!std::exchange(m_zeroFound, true))
        emit zeroFoundChanged();
}
void GrblProbeController::forgetZero()
{
    if (std::exchange(m_zeroFound, false))
        emit zeroFoundChanged();
}
bool GrblProbeController::begin(const MachineSnapshot &context)
{
    if (busy() || !context.ready()
        || !configure(m_rect.x(), m_rect.y(), m_rect.width(), m_rect.height(), m_size.columns,
                      m_size.rows, m_safeZ, m_probeDepth, m_feedRate))
        return false;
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
    if (!(m_safeZ > margin) || !(m_probeDepth < -margin)) {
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
    if (context.position[2] > m_safeZ + context.positionTolerance(2)) {
        setError(tr("Clearance is below the current work Z; choose a higher clearance"));
        return false;
    }
    if (!m_scan.setRect(m_rect) || !m_scan.setSize(m_size)) {
        setError(tr("Invalid scan grid"));
        return false;
    }
    invalidate();
    m_context = context;
    m_samples = 0;
    m_checkingZero = true;
    m_checkFailure.clear();
    m_zeroCheckPosition = check;
    m_busy = true;
    m_receivedProbe = false;
    m_held = m_deadlinePaused = false;
    emit busyChanged();
    emit progressChanged();
    setError({ });
    request("G21 G90 G94 M5", Phase::Setup);
    return true;
}
bool GrblProbeController::beginFindZero(const MachineSnapshot &context)
{
    if (busy())
        return false;
    if (!context.ready()) {
        setError(tr("A complete, idle machine snapshot is required"));
        return false;
    }
    for (int i = 0; i < 3; ++i)
        m_zeroStart[i] = context.position[i] + context.offset[i];
    if (!Numeric::finite(m_zeroStart)) {
        setError(tr("Invalid machine position"));
        return false;
    }
    double travel = m_zeroDistance;
    // GRBL checks every target against the soft limits, the probe's and the
    // return's, and one outside them raises ALARM:2 and resets: stop short of
    // the Z limit, and return no higher than machine Z 0.
    if (context.softLimits && context.maxTravel[2] > 0) {
        if (m_zeroStart[2] > context.positionTolerance(2)) {
            setError(tr("The current Z is above the soft limits"));
            return false;
        }
        m_zeroStart[2] = std::min(m_zeroStart[2], 0.0);
        travel = std::min(travel,
                          m_zeroStart[2] + context.maxTravel[2] - context.positionTolerance(2));
    }
    if (!(travel >= 0.001)) {
        setError(tr("No Z travel left below the current position within the soft limits"));
        return false;
    }
    if (Numeric::format(travel).isEmpty() || Numeric::format(m_zeroStart[2]).isEmpty()
        || travel / m_feedRate * 60 + 15 > 86400) {
        setError(tr("Invalid Find Z 0 configuration"));
        return false;
    }
    m_context = context;
    m_zeroTravel = travel;
    m_receivedProbe = false;
    m_held = m_deadlinePaused = false;
    m_findingZero = true;
    m_busy = true;
    emit busyChanged();
    setError({ });
    // Like the scan: never touch the work with a spinning tool.
    request("G21 G90 G94 M5", Phase::ZeroSetup);
    return true;
}
bool GrblProbeController::zeroContact(const QByteArray &line)
{
    Numeric::Position hit;
    if (!Numeric::triplet(line.mid(5, line.size() - 8), hit, m_context.reportScale)
        || !Numeric::finite(hit)) {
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
void GrblProbeController::zeroFinished()
{
    switch (m_phase) {
    case Phase::ZeroSetup: {
        m_receivedProbe = false;
        // Relative: the old zero may be anything, which is why it is found.
        const auto travel = Numeric::format(m_zeroTravel);
        const auto feed = Numeric::format(m_feedRate);
        if (travel.isEmpty() || feed.isEmpty()) {
            abort(tr("Invalid Find Z 0 configuration"));
            return;
        }
        request("G91 G38.2 Z-" + travel + " F" + feed, Phase::ZeroProbe);
        break;
    }
    case Phase::ZeroProbe: {
        if (!m_receivedProbe) {
            abort(tr("Probe acknowledged without a successful contact report"));
            return;
        }
        // Back to the start height, a position known to be reachable.
        const auto start = Numeric::format(m_zeroStart[2]);
        if (start.isEmpty()) {
            abort(tr("Invalid Find Z 0 configuration"));
            return;
        }
        request("G90 G53 G0 Z" + start, Phase::ZeroRetract);
        break;
    }
    case Phase::ZeroRetract:
        request("G4 P0", Phase::ZeroRetractReady);
        break;
    case Phase::ZeroRetractReady: {
        // WPos = MPos - WCS - G92 - TLO: put the zero in the active WCS
        // (EEPROM), from the contact the report gives, not from where the
        // machine stopped after it.
        const auto zero = Numeric::format(m_zeroHit[2] - m_context.toolLengthOffset
                                          - m_plateThickness);
        if (zero.isEmpty()) {
            abort(tr("Invalid Find Z 0 result"));
            return;
        }
        request("G10 L2 P0 Z" + zero, Phase::ZeroWcs);
        break;
    }
    case Phase::ZeroWcs:
        // A soft reset (any stop or cancel) clears G92 and would move this
        // zero by its Z: move it into the WCS too. At the start height,
        // G92 Z<work Z without G92> leaves G92 Z at 0.
        if (m_context.g92Offset()[2] != 0) {
            const auto workZ = Numeric::format(m_zeroStart[2] - m_zeroHit[2] + m_plateThickness);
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
        m_findingZero = false;
        m_busy = false;
        // G92 Z is 0 now (ZeroWcs), so the total Z offset is the zero's
        // machine Z: WCS (contact - TLO - plate) + TLO.
        setZeroReference({ m_context.coordinateSystem, m_zeroHit[2] - m_plateThickness,
                           QPointF(m_zeroHit[0], m_zeroHit[1]) });
        emit busyChanged();
        emit zeroSet();
        break;
    default:
        abort(tr("Unexpected command acknowledgement during probing"));
        break;
    }
}
void GrblProbeController::request(const QByteArray &command, Phase phase)
{
    m_phase = phase;
    m_pending = command;
    // G38.2 acknowledgement is delayed until the probe motion completes.
    double seconds = phase == Phase::Probe ? (m_safeZ - m_probeDepth) / m_feedRate * 60 + 15
        : phase == Phase::ZeroProbe        ? m_zeroTravel / m_feedRate * 60 + 15
                                           : 300;
    if (!std::isfinite(seconds) || seconds > 86400) {
        abort(tr("Probe travel time exceeds 24 hours"));
        return;
    }
    m_timeout.start(int(std::max(15.0, seconds) * 1000));
    if (m_held) {
        m_timeout.stop();
        m_deadlinePaused = true;
    }
    emit commandRequested(command);
}
QPointF GrblProbeController::scanPosition() const
{
    if (m_checkingZero)
        return m_zeroCheckPosition;
    const int row = m_samples / m_size.columns;
    const int offset = m_samples % m_size.columns;
    return m_scan.position(row % 2 ? m_size.columns - 1 - offset : offset, row);
}
void GrblProbeController::retract()
{
    request("G0 Z" + Numeric::format(m_safeZ), Phase::Retract);
}
void GrblProbeController::receiveResponse(const QByteArray &response)
{
    if (!busy())
        return;
    const auto line = response.trimmed();
    if (line.startsWith("ALARM:") || line.startsWith("error:") || line.startsWith("Grbl ")) {
        abort(tr("Controller interrupted probing: %1").arg(QString::fromLatin1(line)));
        return;
    }
    if (!line.startsWith("[PRB:"))
        return;
    // Parameter queries contain old PRB records too; only a pending G38.2 owns one.
    if ((m_phase != Phase::Probe && m_phase != Phase::ZeroProbe) || m_pending.isEmpty())
        return;
    if (m_receivedProbe || !line.endsWith(":1]")) {
        abort(tr("Probe failed or duplicate result received"));
        return;
    }
    if (m_phase == Phase::ZeroProbe) {
        m_receivedProbe = zeroContact(line);
        return;
    }
    Numeric::Position hit;
    if (!Numeric::triplet(line.mid(5, line.size() - 8), hit, m_context.reportScale)) {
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
        || hit[2] < m_probeDepth - toleranceZ || hit[2] > m_safeZ + toleranceZ) {
        abort(tr("Probe result is outside the expected position/travel"));
        return;
    }
    m_probeZ = hit[2];
    m_receivedProbe = true;
}
void GrblProbeController::commandFinished(const QByteArray &command, bool success)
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
    if (m_findingZero) {
        zeroFinished();
        return;
    }
    switch (m_phase) {
    case Phase::Setup:
        retract();
        break;
    case Phase::Retract:
        request("G4 P0", Phase::RetractReady);
        break;
    case Phase::RetractReady:
        if (!m_checkFailure.isEmpty() || m_samples == m_size.columns * m_size.rows) {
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
        request("G38.2 Z" + Numeric::format(m_probeDepth) + " F" + Numeric::format(m_feedRate),
                Phase::Probe);
        break;
    case Phase::Probe: {
        if (!m_receivedProbe) {
            abort(tr("Probe acknowledged without a successful contact report"));
            return;
        }
        if (m_checkingZero) {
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
            }
            m_checkingZero = false;
            retract();
            break;
        }
        const int row = m_samples / m_size.columns, offset = m_samples % m_size.columns;
        if (!m_scan.setVertexHeight(row % 2 ? m_size.columns - 1 - offset : offset, row,
                                    m_probeZ)) {
            abort(tr("Invalid probe height"));
            return;
        }
        ++m_samples;
        emit progressChanged();
        retract();
        break;
    }
    case Phase::Restore:
        if (!m_checkFailure.isEmpty()) {
            m_busy = false;
            m_scan.clear();
            setError(std::exchange(m_checkFailure, { }));
            emit busyChanged();
            emit zeroCheckFailed();
            break;
        }
        m_map = std::move(m_scan);
        m_referenceZ = 0;
        m_mapContext = m_context;
        m_busy = false;
        emit busyChanged();
        emit mapChanged();
        setEnabled(true);
        emit completed();
        break;
    default: // The Find Z 0 phases, handled in zeroFinished().
        break;
    }
}
void GrblProbeController::setHeld(bool held)
{
    if (held == m_held)
        return;
    m_held = held;
    if (held) {
        m_deadlinePaused = m_timeout.isActive();
        m_timeout.stop();
    } else if (m_deadlinePaused) {
        m_deadlinePaused = false;
        if (busy() && !m_pending.isEmpty())
            m_timeout.start(); // The full interval again.
    }
}
void GrblProbeController::abort(const QString &reason)
{
    if (!busy()) {
        setError(reason);
        return;
    }
    m_timeout.stop();
    m_held = m_deadlinePaused = false;
    m_checkingZero = false;
    m_checkFailure.clear();
    m_pending.clear();
    m_busy = false;
    // Find Z 0 leaves the map, its progress and compensation as they were.
    if (!std::exchange(m_findingZero, false)) {
        m_scan.clear();
        resetProgress(); // A cancelled scan leaves no usable map.
        setEnabled(false);
    }
    setError(reason);
    emit busyChanged();
    emit abortRequested();
}
bool GrblProbeController::save(const QUrl &url)
{
    if (busy() || !hasMap() || !url.isLocalFile()) {
        setError(tr("A completed map and local file are required"));
        return false;
    }
    QJsonArray heights, offset;
    for (int row = 0; row < m_size.rows; ++row)
        for (int column = 0; column < m_size.columns; ++column)
            heights.append(m_map.value(column, row));
    for (double value : m_mapContext.offset)
        offset.append(value);
    const QJsonObject data{
        { "version",          1                             },
        { "units",            "mm"                          },
        { "columns",          m_size.columns                },
        { "rows",             m_size.rows                   },
        { "x",                m_rect.x()                    },
        { "y",                m_rect.y()                    },
        { "width",            m_rect.width()                },
        { "height",           m_rect.height()               },
        { "referenceZ",       m_referenceZ                  },
        { "workOffset",       offset                        },
        { "coordinateSystem", m_mapContext.coordinateSystem },
        { "reportScale",      m_mapContext.reportScale      },
        { "heights",          heights                       }
    };
    QSaveFile file(url.toLocalFile());
    const auto bytes = QJsonDocument(data).toJson();
    if (!file.open(QFile::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        setError(tr("Unable to save height map: %1").arg(file.errorString()));
        return false;
    }
    setError({ });
    return true;
}
bool GrblProbeController::load(const QUrl &url)
{
    if (busy() || !url.isLocalFile()) {
        setError(tr("A local map file is required"));
        return false;
    }
    QFile file(url.toLocalFile());
    if (!file.open(QFile::ReadOnly) || file.size() > 64 * 1024 * 1024) {
        setError(tr("Unable to read map file or file too large"));
        return false;
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
    const auto data = document.object();
    auto number = [&](const char *key) {
        const auto v = data.value(key);
        return v.isDouble() ? v.toDouble() : std::numeric_limits<double>::quiet_NaN();
    };
    auto invalid = [&] {
        setError(tr("Invalid/incomplete height-map file"));
        return false;
    };
    const double columns = number("columns"), rows = number("rows"),
                 wcs = number("coordinateSystem");
    if (parseError.error != QJsonParseError::NoError || !document.isObject()
        || number("version") != 1 || data.value("units") != "mm" || !std::isfinite(columns)
        || !std::isfinite(rows) || columns < 2 || rows < 2 || columns > HeightMap::MaximumVertices
        || rows > HeightMap::MaximumVertices || std::floor(columns) != columns
        || std::floor(rows) != rows || !std::isfinite(wcs) || wcs < 54 || wcs > 59
        || std::floor(wcs) != wcs)
        return invalid();
    HeightMap candidate;
    if (!candidate.setRect({ number("x"), number("y"), number("width"), number("height") })
        || !candidate.setSize({ int(columns), int(rows) }))
        return invalid();
    const auto heights = data.value("heights").toArray(),
               offset = data.value("workOffset").toArray();
    const double reference = number("referenceZ"), scale = number("reportScale");
    if (heights.size() != int(columns) * int(rows) || offset.size() != 3
        || Numeric::format(reference).isEmpty() || Numeric::format(candidate.rect().x()).isEmpty()
        || Numeric::format(candidate.rect().y()).isEmpty()
        || Numeric::format(candidate.rect().right()).isEmpty()
        || Numeric::format(candidate.rect().bottom()).isEmpty() || (scale != 1 && scale != 25.4))
        return invalid();
    MachineSnapshot context;
    context.coordinateSystem = int(wcs);
    context.reportScale = scale;
    for (int i = 0; i < 3; ++i) {
        if (!offset[i].isDouble() || Numeric::format(offset[i].toDouble()).isEmpty())
            return invalid();
        context.offset[i] = offset[i].toDouble();
    }
    for (int i = 0; i < heights.size(); ++i)
        if (!heights[i].isDouble() || Numeric::format(heights[i].toDouble()).isEmpty()
            || !candidate.setVertexHeight(i % int(columns), i / int(columns),
                                          heights[i].toDouble()))
            return invalid();
    if (!candidate.isValid())
        return invalid();
    setEnabled(false);
    m_map = std::move(candidate);
    m_mapContext = context;
    m_rect = m_map.rect();
    m_size = m_map.size();
    m_referenceZ = reference;
    m_samples = int(columns) * int(rows);
    setError({ });
    emit dimentionsChanged();
    emit gridSizeChanged();
    emit mapChanged();
    emit progressChanged();
    // Loaded maps require explicit enablement, and a fresh frame match before use.
    return true;
}
} // namespace QtGrbl
