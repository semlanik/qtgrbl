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

#include "../ProbeControl/grblheightmapstore.h"
#include "../ProbeControl/grblprobetypes.h"

#include <QObject>

namespace QtGrbl {

// The probing session a backend runs (grid scan, Find Z 0, the found zero and the height map
// that compensates jobs), as GrblProbeController sees it. It lives in the backend's thread;
// the controller connects to its signals and requests (queued across threads).
class ProbeSession : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // Requests from GrblProbeController.
    virtual void setCompensation(bool enabled, const QtGrbl::StoredHeightMap &map = {}) = 0;
    virtual void setZeroReference(const QtGrbl::ProbeZeroReference &reference) = 0;
    virtual void forgetZero() = 0;
    // Job recovery (design 2026-12-20 §5.8): compensate with map, re-bound to the current
    // Find Z 0 at the next job start. Refused (errorChanged) unless the current zero was
    // found at map.zero's machine XY within ProbeZeroCheckTolerance, in its WCS.
    virtual void rebindCompensation(const QtGrbl::StoredHeightMap &map) = 0;

signals:
    void busyChanged(bool busy, bool findingZero);
    void samplesChanged(int samples);
    void errorChanged(const QString &error);
    void scanStarted(); // The old map is dropped.
    void scanCompleted(const QtGrbl::StoredHeightMap &map);
    void zeroReferenceChanged(bool found, const QtGrbl::ProbeZeroReference &reference);
    void compensationChanged(bool enabled);
    // A pending re-bind was armed (true) or dropped/adopted (false).
    void rebindPendingChanged(bool pending);
    // A pending re-bind was adopted at a job start: map is the re-bound map to keep.
    void compensationRebound(const QtGrbl::StoredHeightMap &map);
};

} // namespace QtGrbl
