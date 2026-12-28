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

#pragma once

#include "grblheightmap.h"
#include "grblheightmapstore.h"
#include "grblmachinesnapshot.h"
#include "grblprobefit.h"
#include "grblprobetypes.h"
#include "../machine/probesession.h"
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QUrl>
#include <QtQmlIntegration>

namespace QtGrbl {

// The probing configuration and the height map, for QML. Probing itself runs
// in GrblProbeSession, beside the transport: busy, progress, the found zero
// and compensation mirror it (attach()), and changes to them are requests it
// answers.
class GrblProbeController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to the active GrblEngine")
    Q_PROPERTY(QRectF dimentions READ dimentions WRITE setDimentions NOTIFY dimentionsChanged FINAL)
    Q_PROPERTY(GridSize gridSize READ gridSize WRITE setGridSize NOTIFY gridSizeChanged FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool hasMap READ hasMap NOTIFY mapChanged)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(double safeZ READ safeZ WRITE setSafeZ NOTIFY configurationChanged)
    Q_PROPERTY(double probeDepth READ probeDepth WRITE setProbeDepth NOTIFY configurationChanged)
    Q_PROPERTY(double feedRate READ feedRate WRITE setFeedRate NOTIFY configurationChanged)
    Q_PROPERTY(double maximumSegmentLength READ maximumSegmentLength WRITE setMaximumSegmentLength
                   NOTIFY configurationChanged)
    // Find Z 0: probe down at most zeroDistance from the current Z, at
    // feedRate, and make the contact work Z = plateThickness.
    Q_PROPERTY(double plateThickness READ plateThickness WRITE setPlateThickness
                   NOTIFY configurationChanged)
    Q_PROPERTY(double zeroDistance READ zeroDistance WRITE setZeroDistance
                   NOTIFY configurationChanged)
    Q_PROPERTY(bool findingZero READ findingZero NOTIFY busyChanged)
    // A Find Z 0 succeeded and nothing since has made its zero stale; the
    // grid scan requires it (GrblProbeSession::begin()).
    Q_PROPERTY(bool zeroFound READ zeroFound NOTIFY zeroFoundChanged)
    // Job recovery (design 2026-12-20 §5.8). canRebind: the map has a zero and the found
    // zero is at its machine XY (ZeroCheckTolerance) in its WCS. needsRebind: a map with a
    // zero and a found zero whose machine Z differs from the map's Z offset beyond the report
    // tolerance. rebindPending: armed, adopted at the next job start.
    Q_PROPERTY(bool canRebind READ canRebind NOTIFY rebindChanged)
    Q_PROPERTY(bool needsRebind READ needsRebind NOTIFY rebindChanged)
    Q_PROPERTY(bool rebindPending READ rebindPending NOTIFY rebindChanged)
public:
    using ZeroReference = ProbeZeroReference;
    static constexpr double ZeroCheckTolerance = ProbeZeroCheckTolerance;

    explicit GrblProbeController(QObject *parent = nullptr);
    // Mirrors the session's state and sends it this controller's requests,
    // instead of the previous session's. Either may live in another thread.
    // nullptr: the backend cannot probe; nothing is heard or asked.
    void attach(QtGrbl::ProbeSession *session);

    QRectF dimentions() const { return m_settings.rect; }
    void setDimentions(const QRectF &rect);
    GridSize gridSize() const { return m_settings.size; }
    void setGridSize(const GridSize &size);
    bool busy() const { return m_busy; }
    bool hasMap() const { return m_map.isValid(); }
    bool enabled() const { return m_enabled; }
    // Asks the session to compensate jobs with this map, or to stop.
    void setEnabled(bool enabled);
    double progress() const
    {
        const auto &size = m_settings.size;
        return size.columns > 0 && size.rows > 0
            ? double(m_samples) / (double(size.columns) * size.rows)
            : 0;
    }
    QString error() const { return m_error; }
    double safeZ() const { return m_settings.safeZ; }
    double probeDepth() const { return m_settings.probeDepth; }
    double feedRate() const { return m_settings.feedRate; }
    double maximumSegmentLength() const { return m_maximumSegmentLength; }
    void setSafeZ(double value);
    void setProbeDepth(double value);
    void setFeedRate(double value);
    void setMaximumSegmentLength(double value);
    double plateThickness() const { return m_settings.plateThickness; }
    double zeroDistance() const { return m_settings.zeroDistance; }
    void setPlateThickness(double value);
    void setZeroDistance(double value);
    bool findingZero() const { return m_findingZero; }
    bool zeroFound() const { return m_zeroFound; }
    const ZeroReference &zeroReference() const { return m_zeroReference; }
    // Asks the session to take this zero (tests start from a known one); a
    // non-finite reference forgets it instead.
    void setZeroReference(const ZeroReference &reference);
    // Asks the session to forget the found zero.
    void forgetZero();
    // What a probing session runs with.
    const ProbeSettings &settings() const { return m_settings; }
    const HeightMap &map() const { return m_map; }
    double referenceZ() const { return m_referenceZ; }
    bool matches(const MachineSnapshot &context) const
    {
        return hasMap() && probeContextMatches(m_mapContext, context);
    }
    void setError(const QString &error);
    bool canRebind() const;
    bool needsRebind() const;
    bool rebindPending() const { return m_rebindPending; }
    // The zero the stored map was made from, if known.
    const std::optional<ZeroReference> &mapZero() const { return m_mapZero; }
    // Asks the session to compensate with the map re-bound to the found zero.
    Q_INVOKABLE void rebind();
    Q_INVOKABLE bool configure(double x, double y, double width, double height, int columns,
                               int rows, double clearance, double depth, double feed);
    Q_INVOKABLE bool save(const QUrl &url);
    Q_INVOKABLE bool load(const QUrl &url);
    Q_INVOKABLE void clear();
    // Numeric::clearanceError(), for the probe dialog: empty when Find Z 0
    // can retract to clearance off a plate that thick.
    Q_INVOKABLE QString clearanceError(double clearance, double plateThickness) const
    {
        return Numeric::clearanceError(clearance, plateThickness);
    }
    // For the probe dialog: the area and grid suggested for a job file's area, and whether one
    // area covers another. They change nothing here.
    Q_INVOKABLE QtGrbl::ProbeFit fit(const QRectF &area) const { return fitProbeGrid(area); }
    Q_INVOKABLE bool covers(const QRectF &outer, const QRectF &inner) const
    {
        return probeAreaCovers(outer, inner);
    }
signals:
    void dimentionsChanged();
    void gridSizeChanged();
    void configurationChanged();
    void busyChanged();
    void enabledChanged();
    void progressChanged();
    void mapChanged();
    void errorChanged();
    void zeroFoundChanged();
    // Every new zero reference, also one replacing a found zero (zeroFound stays true).
    void zeroEstablished();
    void rebindChanged();
    // A re-bind was adopted at a job start: map() holds the re-bound map (GrblEngine saves
    // it as after a scan).
    void mapRebound();
    // A scan completed: its map is here, and jobs are compensated with it.
    void mapProbed();

    // Requests for the session (attach()).
    void compensationRequested(bool enabled, const QtGrbl::StoredHeightMap &map);
    void zeroReferenceRequested(const QtGrbl::ProbeZeroReference &reference);
    void forgetZeroRequested();
    void rebindRequested(const QtGrbl::StoredHeightMap &map);

private:
    StoredHeightMap stored() const { return { m_map, m_mapContext, m_referenceZ, m_mapZero }; }
    void rebindPendingChanged(bool pending);
    void compensationRebound(const StoredHeightMap &map);
    void sessionChanged(bool busy, bool findingZero);
    void setSamples(int samples);
    void scanStarted();
    void scanCompleted(const StoredHeightMap &map);
    void zeroReferenceChanged(bool found, const ZeroReference &reference);
    void compensationChanged(bool enabled);
    void invalidate();
    void resetProgress();
    HeightMap m_map;
    ProbeSettings m_settings;
    MachineSnapshot m_mapContext;
    double m_maximumSegmentLength = 1;
    double m_referenceZ = 0;
    bool m_busy = false;
    bool m_findingZero = false;
    bool m_enabled = false;
    bool m_zeroFound = false;
    ZeroReference m_zeroReference;
    std::optional<ZeroReference> m_mapZero;
    bool m_rebindPending = false;
    int m_samples = 0;
    QString m_error;
    QPointer<ProbeSession> m_session;
};
} // namespace QtGrbl
