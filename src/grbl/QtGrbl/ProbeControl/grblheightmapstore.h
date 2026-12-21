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
#include "grblmachinesnapshot.h"
#include "grblprobetypes.h"

#include <QString>

#include <optional>

namespace QtGrbl {

// A height map as stored on disk: the grid, the work offsets it was probed
// against and the Z its heights are relative to.
struct StoredHeightMap
{
    HeightMap map;
    MachineSnapshot context; // Only coordinateSystem, reportScale and offset.
    double referenceZ = 0;
    // The Find Z 0 the scan checked (job recovery design 2026-12-20 §5.8): a map can be
    // re-bound to a new zero found at the same XY. Unset in maps saved before it. JSON: an
    // optional top-level "zero" object {"coordinateSystem": int, "machineZ": number,
    // "machineX": number, "machineY": number} (mm, finite); absent when unset.
    std::optional<ProbeZeroReference> zero;
};

// Writes the map as versioned JSON through QSaveFile: a failed write leaves an
// existing file as it was. On failure returns false and sets error.
bool saveHeightMap(const QString &path, const StoredHeightMap &stored, QString *error);
// Reads and validates a file written by saveHeightMap(). On failure returns
// false, sets error and leaves stored as it was.
bool loadHeightMap(const QString &path, StoredHeightMap *stored, QString *error);

} // namespace QtGrbl
