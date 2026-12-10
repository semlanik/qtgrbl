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
#include "grblmachinesnapshot.h"
#include "grblresponse.h"
#include "pausabletimer.h"
#include <QObject>
#include <QPointF>
#include <QUrl>
#include <QtQmlIntegration>

namespace QtGrbl {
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
    // grid scan requires it (begin()).
    Q_PROPERTY(bool zeroFound READ zeroFound NOTIFY zeroFoundChanged)
public:
    // What a successful Find Z 0 left, in machine coordinates (mm): the
    // active coordinate system, the machine Z of the new work Z 0 (contact
    // minus plate thickness, with G92 Z at 0) and the contact's XY.
    struct ZeroReference
    {
        int coordinateSystem = 54;
        double machineZ = 0;
        QPointF machineXY;
    };
    // The scan re-probes the Find Z 0 spot first and aborts if it reads
    // further than this (plus report and step rounding) from work Z 0.
    static constexpr double ZeroCheckTolerance = 0.1;
    explicit GrblProbeController(QObject *parent = nullptr);
    QRectF dimentions() const { return m_rect; }
    void setDimentions(const QRectF &rect);
    GridSize gridSize() const { return m_size; }
    void setGridSize(const GridSize &size);
    bool busy() const { return m_session != Session::None; }
    bool hasMap() const { return m_map.isValid(); }
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    double progress() const
    {
        return m_size.columns > 0 && m_size.rows > 0
            ? double(m_samples) / (double(m_size.columns) * m_size.rows)
            : 0;
    }
    QString error() const { return m_error; }
    double safeZ() const { return m_safeZ; }
    double probeDepth() const { return m_probeDepth; }
    double feedRate() const { return m_feedRate; }
    double maximumSegmentLength() const { return m_maximumSegmentLength; }
    void setSafeZ(double value);
    void setProbeDepth(double value);
    void setFeedRate(double value);
    void setMaximumSegmentLength(double value);
    double plateThickness() const { return m_plateThickness; }
    double zeroDistance() const { return m_zeroDistance; }
    void setPlateThickness(double value);
    void setZeroDistance(double value);
    bool findingZero() const { return m_session == Session::FindZero; }
    bool zeroFound() const { return m_zeroFound; }
    const ZeroReference &zeroReference() const { return m_zeroReference; }
    // Set by a successful Find Z 0; tests use it to start from a known zero.
    // A non-finite reference forgets the zero instead.
    void setZeroReference(const ZeroReference &reference);
    // The position or the offsets may have changed: disconnect, reboot,
    // homing, an alarm that loses position, "Reset to 0".
    void forgetZero();
    // Starts Find Z 0 at the current XY. Leaves the height map, its progress
    // and compensation alone; the new offset makes matches() fail for a map
    // probed against the old one.
    bool beginFindZero(const MachineSnapshot &context);
    const HeightMap &map() const { return m_map; }
    double referenceZ() const { return m_referenceZ; }
    bool matches(const MachineSnapshot &context) const;
    // Requires zeroFound(), a snapshot whose coordinate system and total Z
    // offset still match it, clearance above and depth below the check's
    // tolerance; probes the Find Z 0 spot before the grid.
    bool begin(const MachineSnapshot &context);
    void receiveResponse(const GrblResponse &reply);
    void receiveResponse(const QByteArray &response) { receiveResponse(GrblResponse(response)); }
    void commandFinished(const QByteArray &command, bool success);
    void abort(const QString &reason);
    // While GRBL holds (feed hold, safety door) nothing completes: the command
    // deadline pauses, and restarts in full when the hold ends.
    void setHeld(bool held);
    void setError(const QString &error);
    // No implicit current XY: Z correction always needs both horizontal coordinates.
    double translate(double x, double y, double z) const;
    Q_INVOKABLE bool configure(double x, double y, double width, double height, int columns,
                               int rows, double clearance, double depth, double feed);
    Q_INVOKABLE bool save(const QUrl &url);
    Q_INVOKABLE bool load(const QUrl &url);
    Q_INVOKABLE void clear();
signals:
    void dimentionsChanged();
    void gridSizeChanged();
    void configurationChanged();
    void busyChanged();
    void enabledChanged();
    void progressChanged();
    void mapChanged();
    void errorChanged();
    void commandRequested(const QByteArray &command);
    void abortRequested();
    void completed();
    void zeroSet(); // Find Z 0 completed: the active WCS holds the new Z zero.
    void zeroFoundChanged();
    // The scan's zero check failed; the machine is back at clearance with its
    // modes restored, no reset needed. error() says why; no map was made.
    void zeroCheckFailed();

private:
    // What the controller is doing. A grid scan first probes the Find Z 0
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
        ZeroProbe,
        ZeroRetract,
        ZeroRetractReady,
        ZeroWcs,
        ZeroG92,
        ZeroRestore
    };
    void zeroFinished(); // Advances Find Z 0 after an ok.
    bool zeroContact(const QByteArray &line);
    void request(const QByteArray &command, Phase phase);
    void retract();
    QPointF scanPosition() const; // The Find Z 0 spot while checking, else the grid point.
    // Ends the session; busy() turns false.
    void endSession();
    void invalidate();
    void resetProgress();
    HeightMap m_map, m_scan;
    QRectF m_rect{ 0, 0, 10, 10 };
    GridSize m_size{ 3, 3 };
    MachineSnapshot m_context, m_mapContext;
    double m_safeZ = 5, m_probeDepth = -1, m_feedRate = 100, m_maximumSegmentLength = 1;
    double m_plateThickness = 0, m_zeroDistance = 10;
    Session m_session = Session::None;
    bool m_zeroFound = false;
    QString m_checkFailure; // Set when the zero check fails: retract, restore, then stop.
    ZeroReference m_zeroReference;
    QPointF m_zeroCheckPosition; // Work XY of the Find Z 0 spot for this scan.
    double m_zeroTravel = 0; // This run's probe distance, after the soft-limit clamp.
    Numeric::Position m_zeroStart{ }, m_zeroHit{ }; // Machine coordinates, mm.
    double m_referenceZ = 0, m_probeZ = 0;
    bool m_enabled = false, m_receivedProbe = false;
    int m_samples = 0;
    Phase m_phase = Phase::Setup;
    QByteArray m_pending;
    QString m_error;
    PausableTimer m_timeout; // The pending command's deadline, paused while held.
};
} // namespace QtGrbl
