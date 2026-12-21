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

#include <cmath>
#include <limits>
#include <utility>

namespace QtGrbl {
GrblProbeController::GrblProbeController(QObject *parent) : QObject(parent) { }

void GrblProbeController::attach(ProbeSession *session)
{
    if (m_session) {
        m_session->disconnect(this);
        disconnect(this, nullptr, m_session, nullptr);
    }
    m_session = session;
    rebindPendingChanged(false);
    if (!session)
        return;
    connect(session, &ProbeSession::busyChanged, this, &GrblProbeController::sessionChanged);
    connect(session, &ProbeSession::samplesChanged, this, &GrblProbeController::setSamples);
    connect(session, &ProbeSession::errorChanged, this, &GrblProbeController::setError);
    connect(session, &ProbeSession::scanStarted, this, &GrblProbeController::scanStarted);
    connect(session, &ProbeSession::scanCompleted, this, &GrblProbeController::scanCompleted);
    connect(session, &ProbeSession::zeroReferenceChanged, this,
            &GrblProbeController::zeroReferenceChanged);
    connect(session, &ProbeSession::compensationChanged, this,
            &GrblProbeController::compensationChanged);
    connect(this, &GrblProbeController::compensationRequested, session,
            &ProbeSession::setCompensation);
    connect(this, &GrblProbeController::zeroReferenceRequested, session,
            &ProbeSession::setZeroReference);
    connect(this, &GrblProbeController::forgetZeroRequested, session, &ProbeSession::forgetZero);
    connect(session, &ProbeSession::rebindPendingChanged, this,
            &GrblProbeController::rebindPendingChanged);
    connect(session, &ProbeSession::compensationRebound, this,
            &GrblProbeController::compensationRebound);
    connect(this, &GrblProbeController::rebindRequested, session,
            &ProbeSession::rebindCompensation);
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
    // Always asked, even when it looks unchanged: in another thread the
    // session may not have answered an earlier request yet.
    enabled = enabled && hasMap() && !busy();
    emit compensationRequested(enabled, enabled ? stored() : StoredHeightMap{ });
}
void GrblProbeController::compensationChanged(bool enabled)
{
    if (m_enabled != enabled) {
        m_enabled = enabled;
        emit enabledChanged();
    }
}
void GrblProbeController::sessionChanged(bool busy, bool findingZero)
{
    if (m_busy == busy && m_findingZero == findingZero)
        return;
    m_busy = busy;
    m_findingZero = findingZero;
    emit busyChanged();
}
void GrblProbeController::setSamples(int samples)
{
    if (m_samples != samples) {
        m_samples = samples;
        emit progressChanged();
    }
}
void GrblProbeController::scanStarted()
{
    // The session turned compensation off: the scan replaces the map.
    m_map.clear();
    emit mapChanged();
}
void GrblProbeController::scanCompleted(const StoredHeightMap &map)
{
    m_map = map.map;
    m_mapContext = map.context;
    m_referenceZ = map.referenceZ;
    m_mapZero = map.zero;
    // The scan used the grid it was started with. A change made before this
    // side heard it had started is overruled, as a loaded map does.
    const bool rectChanged = m_settings.rect != m_map.rect();
    const bool sizeChanged = m_settings.size != m_map.size();
    m_settings.rect = m_map.rect();
    m_settings.size = m_map.size();
    if (rectChanged)
        emit dimentionsChanged();
    if (sizeChanged)
        emit gridSizeChanged();
    emit mapChanged();
    emit rebindChanged();
    emit progressChanged();
    emit mapProbed();
}
void GrblProbeController::zeroReferenceChanged(bool found, const ZeroReference &reference)
{
    m_zeroReference = reference;
    if (std::exchange(m_zeroFound, found) != found)
        emit zeroFoundChanged();
    if (found)
        emit zeroEstablished();
    emit rebindChanged();
}
void GrblProbeController::setZeroReference(const ZeroReference &reference)
{
    emit zeroReferenceRequested(reference);
}
void GrblProbeController::forgetZero()
{
    emit forgetZeroRequested();
}
void GrblProbeController::invalidate()
{
    setEnabled(false);
    m_map.clear();
    m_mapZero.reset();
    emit mapChanged();
    emit rebindChanged();
    resetProgress(); // Its samples belonged to the map just dropped.
}
void GrblProbeController::resetProgress()
{
    setSamples(0);
}
void GrblProbeController::clear()
{
    if (busy())
        return;
    invalidate();
    emit progressChanged();
    setError({ });
}
void GrblProbeController::setDimentions(const QRectF &rect)
{
    if (busy() || rect == m_settings.rect)
        return;
    HeightMap validator;
    if (!validator.setRect(rect)) {
        setError(tr("Map dimensions must be finite and positive"));
        return;
    }
    m_settings.rect = rect;
    invalidate();
    emit dimentionsChanged();
}
void GrblProbeController::setGridSize(const GridSize &size)
{
    if (busy() || size == m_settings.size)
        return;
    HeightMap validator;
    if (!validator.setSize(size)) {
        setError(tr("Grid requires at least 2 by 2 points and at most one million samples"));
        return;
    }
    m_settings.size = size;
    invalidate();
    emit gridSizeChanged();
}
void GrblProbeController::setSafeZ(double value)
{
    if (!busy() && std::isfinite(value) && std::abs(value) <= 1e9) {
        m_settings.safeZ = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setProbeDepth(double value)
{
    if (!busy() && std::isfinite(value) && std::abs(value) <= 1e9) {
        m_settings.probeDepth = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setFeedRate(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0.000001 && value <= 1e9) {
        m_settings.feedRate = value;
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
        m_settings.plateThickness = value;
        emit configurationChanged();
    }
}
void GrblProbeController::setZeroDistance(double value)
{
    if (!busy() && std::isfinite(value) && value >= 0.001 && value <= 1000) {
        m_settings.zeroDistance = value;
        emit configurationChanged();
    }
}
bool GrblProbeController::configure(double x, double y, double width, double height, int columns,
                                    int rows, double clearance, double depth, double feed)
{
    ProbeSettings candidate = m_settings;
    candidate.rect = { x, y, width, height };
    candidate.size = { columns, rows };
    candidate.safeZ = clearance;
    candidate.probeDepth = depth;
    candidate.feedRate = feed;
    if (busy() || !candidate.valid()) {
        setError(tr("Invalid probing configuration: finite bounds, 2+ points per axis, positive "
                    "feed, and clearance above depth are required"));
        return false;
    }
    setDimentions(candidate.rect);
    setGridSize(candidate.size);
    setSafeZ(clearance);
    setProbeDepth(depth);
    setFeedRate(feed);
    setError({ });
    return true;
}
bool GrblProbeController::save(const QUrl &url)
{
    if (busy() || !hasMap() || !url.isLocalFile()) {
        setError(tr("A completed map and local file are required"));
        return false;
    }
    QString error;
    if (!saveHeightMap(url.toLocalFile(), stored(), &error)) {
        setError(error);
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
    StoredHeightMap stored;
    QString error;
    if (!loadHeightMap(url.toLocalFile(), &stored, &error)) {
        setError(error);
        return false;
    }
    setEnabled(false);
    m_map = std::move(stored.map);
    m_mapContext = stored.context;
    m_settings.rect = m_map.rect();
    m_settings.size = m_map.size();
    m_referenceZ = stored.referenceZ;
    m_mapZero = stored.zero;
    m_samples = m_settings.size.columns * m_settings.size.rows;
    setError({ });
    emit dimentionsChanged();
    emit gridSizeChanged();
    emit mapChanged();
    emit rebindChanged();
    emit progressChanged();
    // Loaded maps require explicit enablement, and a fresh frame match before use.
    return true;
}

void GrblProbeController::rebindPendingChanged(bool pending)
{
    if (std::exchange(m_rebindPending, pending) != pending)
        emit rebindChanged();
}
void GrblProbeController::compensationRebound(const StoredHeightMap &map)
{
    m_map = map.map;
    m_mapContext = map.context;
    m_referenceZ = map.referenceZ;
    m_mapZero = map.zero;
    emit mapChanged();
    emit rebindChanged();
    emit mapRebound();
}
bool GrblProbeController::canRebind() const
{
    return hasMap() && m_mapZero && m_zeroFound
           && probeZeroRebindable(m_zeroReference, *m_mapZero);
}

bool GrblProbeController::needsRebind() const
{
    // Negated so that a non-finite difference counts as one to re-bind.
    return hasMap() && m_mapZero && m_zeroFound
           && !(std::abs(m_zeroReference.machineZ - m_mapContext.offset[2])
                <= m_mapContext.reportTolerance());
}

void GrblProbeController::rebind()
{
    if (busy() || !hasMap()) {
        setError(tr("A height map is required, and no probing may be running"));
        return;
    }
    emit rebindRequested(stored());
}

} // namespace QtGrbl
